#include "BuildsController.h"

#include "TransactionController.h"

#include <QPointer>
#include <QVariantMap>

#include <algorithm>
#include <utility>

using holonight_packages_application::BuildFlow;
using holonight_packages_domain::AurClassification;
using holonight_packages_domain::BuildKind;
using State = BuildFlow::State;
using Notice = BuildFlow::Notice;

namespace {

QStringList toQStringList(const std::vector<std::string>& names) {
  QStringList list;
  list.reserve(static_cast<qsizetype>(names.size()));
  for (const std::string& name : names) {
    list.push_back(QString::fromStdString(name));
  }
  return list;
}

std::optional<BuildKind> intentOf(const QString& intent) {
  if (intent == u"install") {
    return BuildKind::Install;
  }
  if (intent == u"update") {
    return BuildKind::Update;
  }
  if (intent == u"rebuild") {
    return BuildKind::Rebuild;
  }
  return std::nullopt;
}

}  // namespace

BuildsController::BuildsController(holonight_packages_domain::BuildPipelinePort& pipeline,
                                   TransactionController& transactions, std::function<std::string()> trust_notice,
                                   QObject* parent)
    : QObject(parent),
      transactions_(transactions),
      pipeline_(pipeline),
      flow_(pipeline, transactions, std::move(trust_notice)),
      review_files_(new ReviewFileModel(this)),
      log_(new BuildLogModel(this)),
      outputs_(new BuildOutputModel(this)) {
  flow_.setObserver([this] { onFlowChanged(); });
  flow_.setLogObserver([this](const holonight_packages_domain::BuildLogLine& line) { log_->apply(line); },
                       [this](const holonight_packages_domain::BuildAttachReply& reply) { log_->refill(reply); });
  connect(log_, &BuildLogModel::gapDetected, this, [this](quint64 after) { flow_.refillLog(after); });
  connect(outputs_, &BuildOutputModel::selectionRequested, this,
          [this](const QString& pkgname, bool selected) { flow_.setSelected(pkgname.toStdString(), selected); });
  // The helper version decides the install control (REQ-F-067); a probe answer changes it.
  connect(&transactions_, &TransactionController::changed, this, &BuildsController::changed);
  idle_probe_.setInterval(1000);
  connect(&idle_probe_, &QTimer::timeout, this, [this] {
    if (idle_probe_pending_) {
      return;
    }
    idle_probe_pending_ = true;
    transactions_.queryHelperIdle([self = QPointer<BuildsController>(this)](bool idle) {
      if (self) {
        self->idle_probe_pending_ = false;
        self->flow_.setHelperIdle(self->idle_probe_.isActive() && idle);
      }
    });
  });
  if (pipeline_.available()) {
    flow_.reattach();  // REQ-F-038; later owners are followed by the flow
  }
}

BuildsController::~BuildsController() = default;

void BuildsController::onFlowChanged() {
  if (flow_.build() != shown_build_) {
    shown_build_ = flow_.build();
    log_->clear();
    review_index_ = -1;
  }
  const bool diff_review = flow_.planned().review_kind == holonight_packages_domain::ReviewKind::Diff;
  review_files_->setFiles(flow_.reviewFiles(), diff_review);
  if (flow_.state() != State::Reviewing || flow_.reviewFiles().empty()) {
    review_index_ = -1;
  } else if (const int first = review_files_->firstIndex(); review_index_ < 0 && first >= 0) {
    // The first entry opens at once: for a diff review the first changed file, as its diff (REQ-F-020).
    showReviewFile(first, diff_review);
  }
  outputs_->setOutputs(flow_.outputs(), flow_.selected());
  const bool now_active = flow_.active() || flow_.state() == State::CheckingToolchain;
  if (now_active && !was_active_) {
    transactions_.probeForBuild();  // the version decides plan (a)'s option and plan (b) (D-10, REQ-F-067)
  }
  was_active_ = now_active;
  const bool checking_idle =
      flow_.outcomeUnknown() && (flow_.state() == State::Ready || flow_.state() == State::ConfirmingInstall);
  if (checking_idle && !idle_probe_.isActive()) {
    idle_probe_.start();
  } else if (!checking_idle) {
    idle_probe_.stop();
    flow_.setHelperIdle(false);
  }
  emit changed();
}

QString BuildsController::retainedPackage() const {
  return flow_.retained() ? QString::fromStdString(flow_.retained()->pkgname) : QString();
}

bool BuildsController::available() const { return pipeline_.available(); }

QString BuildsController::state() const {
  switch (flow_.state()) {
    case State::Idle:
      return QStringLiteral("idle");
    case State::CheckingToolchain:
      return QStringLiteral("checkingToolchain");
    case State::ToolchainOffer:
      return QStringLiteral("toolchainOffer");
    case State::Notice:
      return QStringLiteral("notice");
    case State::Planning:
      return QStringLiteral("planning");
    case State::Refused:
      return QStringLiteral("refused");
    case State::Reviewing:
      return QStringLiteral("reviewing");
    case State::Approved:
      return QStringLiteral("approved");
    case State::InstallingDependencies:
      return QStringLiteral("installingDependencies");
    case State::Building:
      return QStringLiteral("building");
    case State::Ready:
      return QStringLiteral("ready");
    case State::ConfirmingInstall:
      return QStringLiteral("confirmingInstall");
    case State::Staging:
      return QStringLiteral("staging");
    case State::Installing:
      return QStringLiteral("installing");
    case State::Installed:
      return QStringLiteral("installed");
    case State::Failed:
      return QStringLiteral("failed");
    case State::Cancelled:
      return QStringLiteral("cancelled");
    case State::Cleanup:
      return QStringLiteral("cleanup");
    case State::Unknown:
      return QStringLiteral("unknown");
  }
  return QStringLiteral("idle");
}

bool BuildsController::open() const { return flow_.state() != State::Idle; }

QString BuildsController::intent() const {
  switch (flow_.intent()) {
    case BuildKind::Install:
      return QStringLiteral("install");
    case BuildKind::Update:
      return QStringLiteral("update");
    case BuildKind::Rebuild:
      return QStringLiteral("rebuild");
  }
  return QStringLiteral("install");
}

QString BuildsController::title() const {
  if (flow_.state() == State::Idle) {
    return {};
  }
  const QString name = packageName();
  switch (flow_.intent()) {
    case BuildKind::Update:
      return tr("Update %1 from the AUR").arg(name);
    case BuildKind::Rebuild:
      return tr("Rebuild %1 from the AUR").arg(name);
    case BuildKind::Install:
      break;
  }
  return tr("Build %1 from the AUR").arg(name);
}

QString BuildsController::endedText() const {
  return flow_.state() == State::Cleanup ? textFor(flow_.endedState()) : QString();
}

QString BuildsController::textFor(State state) const {
  switch (state) {
    case State::Idle:
      return {};
    case State::CheckingToolchain:
      return tr("Checking the build tools…");
    case State::ToolchainOffer:
      return tr("Building needs these tools. They are installed from the official repositories.");
    case State::Notice:
      return {};  // the trust notice is the text
    case State::Planning:
      return tr("Downloading the build recipe…");
    case State::Refused:
      return resultText();
    case State::Reviewing:
      return tr("Read the recipe. Nothing is built until you approve this commit.");
    case State::Approved:
      return tr("Approved. Preparing the build…");
    case State::InstallingDependencies:
      return tr("Installing the build dependencies…");
    case State::Building:
      return tr("Building in a sandbox…");
    case State::Ready:
      return tr("The build is ready to install.");
    case State::ConfirmingInstall:
      return tr("Choose the packages to install.");
    case State::Staging:
    case State::Installing:
      return tr("Installing the built packages…");
    case State::Installed:
      return tr("Installed.");
    case State::Failed:
      return resultText().isEmpty() ? tr("The build failed.") : resultText();
    case State::Cancelled:
      return tr("The build was cancelled.");
    case State::Cleanup:
      return tr("These packages were installed only to build. Remove them?");
    case State::Unknown:
      return tr("The outcome is unknown: the service did not answer in time. Check the installed packages.");
  }
  return {};
}

QString BuildsController::noticeText() const {
  switch (flow_.notice()) {
    case Notice::None:
      return {};
    case Notice::ToolchainFailed:
      return tr("The build tools were not installed. Nothing was built.");
    case Notice::DependenciesFailed:
      return tr("The build dependencies were not installed. The build did not start.");
    case Notice::DependenciesExplicit:
      return tr("The package helper is older: the build dependencies are installed as explicitly installed packages.");
    case Notice::NotAuthorized:
      return tr("Installation was not authorized. The built package is kept.");
    case Notice::HelperBusy:
      return tr("The package helper is busy with another change. The built package is kept; try again later.");
    case Notice::InstallFailed:
      return tr("The built package was not installed. It is kept.");
    case Notice::CancelFailed:
      return resultText();
    case Notice::InstallDismissed:
      return tr("The installation was closed. The built package is kept.");
    case Notice::OlderHelper:
      // A later probe may have found a newer helper.
      return transactions_.localInstallAvailable() ? QString() : tr(kOlderHelperText);
    case Notice::Unavailable:
      return tr("The build service is not available.");
  }
  return {};
}

QStringList BuildsController::toolchainMissing() const { return toQStringList(flow_.toolchainMissing()); }

QStringList BuildsController::missingDependencies() const { return toQStringList(flow_.planned().missing_official); }

QString BuildsController::reviewKind() const {
  return QString::fromStdString(std::string(holonight_packages_domain::reviewKindName(flow_.planned().review_kind)));
}

QString BuildsController::reviewText() const {
  return flow_.reviewText() ? QString::fromStdString(flow_.reviewText()->text) : QString();
}

bool BuildsController::reviewTextTruncated() const { return flow_.reviewText() && flow_.reviewText()->truncated; }

QStringList BuildsController::cleanupNames() const { return toQStringList(flow_.cleanupNames()); }

bool BuildsController::installEnabled() const {
  return (flow_.state() == State::Ready || flow_.state() == State::ConfirmingInstall) &&
         (transactions_.localInstallAvailable() ||
          (flow_.state() == State::Ready && flow_.outcomeUnknown() && !transactions_.localInstallUnsupported())) &&
         flow_.retryAllowed() && !retry_probe_pending_ && !flow_.outputs().empty();
}

void BuildsController::chooseInstall() {
  if (!installEnabled()) {
    return;
  }
  if (transactions_.localInstallAvailable()) {
    flow_.chooseInstall();
    return;
  }
  retry_probe_pending_ = true;
  emit changed();
  transactions_.probeForBuild([self = QPointer<BuildsController>(this), build = flow_.build()] {
    if (self) {
      self->retry_probe_pending_ = false;
      if (self->flow_.build() == build && self->transactions_.localInstallAvailable()) {
        self->flow_.chooseInstall();
      }
      emit self->changed();
    }
  });
}

QString BuildsController::installDisabledReason() const {
  const bool ready = flow_.state() == State::Ready || flow_.state() == State::ConfirmingInstall;
  if (ready && !flow_.retryAllowed()) {
    return tr("Waiting for the package helper to become idle before retrying.");
  }
  return ready && !transactions_.localInstallAvailable() &&
                 (!flow_.outcomeUnknown() || transactions_.localInstallUnsupported())
             ? tr(kOlderHelperText)
             : QString();
}

void BuildsController::setAurStatus(std::optional<holonight_packages_domain::AurStatus> status) {
  if (status == aur_status_) {
    return;
  }
  aur_status_ = std::move(status);
  ++aur_status_revision_;
  emit aurStatusChanged();
}

QString BuildsController::actionFor(const QString& name) const {
  if (!aur_status_) {
    return {};
  }
  const std::string wanted = name.toStdString();
  const auto entry = std::ranges::find(aur_status_->entries, wanted, &holonight_packages_domain::AurEntry::name);
  if (entry == aur_status_->entries.end() || !entry->classification) {
    return {};
  }
  switch (*entry->classification) {
    case AurClassification::AurUpdate:
      return QStringLiteral("update");
    case AurClassification::Development:
      return QStringLiteral("rebuild");
    case AurClassification::UpToDate:
    case AurClassification::InstalledNewer:
    case AurClassification::NotFound:
      break;
  }
  return {};
}

bool BuildsController::begin(const QString& name, const QString& intent) {
  const auto kind = intentOf(intent);
  if (!kind || name.isEmpty()) {
    return false;
  }
  // Update and rebuild follow the Phase 4a status; one package at a time (REQ-F-052).
  if (*kind != BuildKind::Install && actionFor(name) != intent) {
    return false;
  }
  return flow_.begin(name.toStdString(), *kind);
}

void BuildsController::showReviewFile(int index, bool diff) {
  if (index < 0 || static_cast<std::size_t>(index) >= flow_.reviewFiles().size()) {
    return;
  }
  const auto& file = flow_.reviewFiles()[static_cast<std::size_t>(index)];
  if (file.kind == "binary") {
    return;
  }
  review_index_ = index;
  if (file.kind != "text") {
    review_diff_ = false;
    flow_.clearReviewText();
    return;
  }
  const bool changed = file.change != "unchanged";
  review_diff_ = diff && changed &&
                 flow_.planned().review_kind == holonight_packages_domain::ReviewKind::Diff;  // only a diff review
  flow_.loadReviewText(static_cast<std::uint32_t>(index), review_diff_);
}

void BuildsController::showFullText() { showReviewFile(review_index_, false); }

QVariantList BuildsController::dependencyRows() const {
  QVariantList rows;
  for (const auto& dependency : flow_.planned().dependencies) {
    rows.push_back(QVariantMap{
        {QStringLiteral("text"), QString::fromStdString(dependency.text)},
        {
            QStringLiteral("kind"),
            QString::fromStdString(std::string(holonight_packages_domain::dependencyKindName(dependency.kind))),
        },
        {
            QStringLiteral("klass"),
            QString::fromStdString(std::string(holonight_packages_domain::dependencyClassName(dependency.klass))),
        },
        {QStringLiteral("repository"), QString::fromStdString(dependency.repository)},
    });
  }
  return rows;
}
