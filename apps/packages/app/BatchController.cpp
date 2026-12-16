#include "BatchController.h"

#include "TransactionController.h"

#include <QVariantMap>

#include <algorithm>
#include <set>
#include <utility>

using holonight_packages_application::BatchFlow;
using holonight_packages_domain::AurClassification;
using holonight_packages_domain::BatchState;
using holonight_packages_domain::MemberSummary;
using State = BatchFlow::State;
using Notice = BatchFlow::Notice;

namespace {

QStringList toQStringList(const std::vector<std::string>& names) {
  QStringList list;
  list.reserve(static_cast<qsizetype>(names.size()));
  for (const std::string& name : names) {
    list.push_back(QString::fromStdString(name));
  }
  return list;
}

}  // namespace

BatchController::BatchController(holonight_packages_domain::BatchPipelinePort& batches,
                                 holonight_packages_domain::BuildPipelinePort& builds,
                                 TransactionController& transactions, std::function<std::string()> trust_notice,
                                 QObject* parent)
    : QObject(parent),
      transactions_(transactions),
      batches_(batches),
      trust_notice_(trust_notice ? std::move(trust_notice) : [] { return std::string(); }),
      flow_(batches, builds, transactions, trust_notice_),
      checklist_(new BatchChecklistModel(this)),
      members_(new BatchMemberModel(this)),
      review_files_(new ReviewFileModel(this)),
      log_(new BuildLogModel(this)) {
  flow_.setObserver([this] { onFlowChanged(); });
  flow_.setLogObserver([this](const holonight_packages_domain::BuildLogLine& line) { log_->apply(line); },
                       [this](const holonight_packages_domain::BuildAttachReply& reply) { log_->refill(reply); });
  connect(log_, &BuildLogModel::gapDetected, this, [this](quint64 after) { flow_.refillLog(after); });
  connect(checklist_, &BatchChecklistModel::checkedChanged, this, &BatchController::changed);
  connect(members_, &BatchMemberModel::checkRequested, this,
          [this](const QString& pkgbase, bool checked) { flow_.setChecked(pkgbase.toStdString(), checked); });
  connect(&transactions_, &TransactionController::changed, this, &BatchController::changed);
  if (batches_.available()) {
    flow_.reattach();  // REQ-F-033; later owners are followed by the flow
  }
}

BatchController::~BatchController() = default;

void BatchController::onFlowChanged() {
  const State now = flow_.state();
  if (now == State::Checklist && last_state_ == State::LoadingCandidates) {
    checklist_->setCandidates(flow_.candidates());
  }
  if (now == State::Notice && last_state_ != State::Notice) {
    transactions_.probeForBuild();  // the version decides plan (a)'s install reason (4b D-10)
  }
  if (now == State::InstallingDependencies && last_state_ != State::InstallingDependencies) {
    // REQ-F-025: the confirmation of plan (a) names, for each dependency, the members that need it. The flow requests
    // the plan right after this change.
    QStringList lines;
    for (const auto& missing : flow_.missing()) {
      lines.push_back(
          tr("%1: needed by %2")
              .arg(QString::fromStdString(missing.name), toQStringList(missing.members).join(QStringLiteral(", "))));
    }
    transactions_.setNextPlanNote(lines.join(QLatin1Char('\n')));
  }
  last_state_ = now;
  if (flow_.attachedBuild() != shown_log_) {
    shown_log_ = flow_.attachedBuild();
    log_->clear();
  }
  const MemberSummary* reviewed = flow_.reviewed();
  const std::string member = reviewed != nullptr ? reviewed->pkgbase : std::string();
  if (member != shown_member_) {
    shown_member_ = member;
    review_index_ = -1;
  }
  const bool diff_review = flow_.reviewPlan().review_kind == holonight_packages_domain::ReviewKind::Diff;
  review_files_->setFiles(flow_.reviewFiles(), diff_review);
  if (now != State::Reviewing || flow_.reviewFiles().empty()) {
    review_index_ = -1;
  } else if (const int first = review_files_->firstIndex(); review_index_ < 0 && first >= 0) {
    showReviewFile(first, diff_review);  // the first entry opens at once, as in 4b (REQ-F-016)
  }
  members_->setMembers(flow_.batch(), flow_.checked(), flow_.flagged());
  emit changed();
}

bool BatchController::available() const { return batches_.available(); }

bool BatchController::open() const { return flow_.state() != State::Idle; }

QString BatchController::state() const {
  switch (flow_.state()) {
    case State::Idle:
      return QStringLiteral("idle");
    case State::LoadingCandidates:
      return QStringLiteral("loadingCandidates");
    case State::Checklist:
      return QStringLiteral("checklist");
    case State::Beginning:
      return QStringLiteral("beginning");
    case State::ToolchainOffer:
      return QStringLiteral("toolchainOffer");
    case State::Notice:
      return QStringLiteral("notice");
    case State::Preparing:
      return QStringLiteral("preparing");
    case State::Reviewing:
      return QStringLiteral("reviewing");
    case State::Summary:
      return QStringLiteral("summary");
    case State::InstallingDependencies:
      return QStringLiteral("installingDependencies");
    case State::Building:
      return QStringLiteral("building");
    case State::Built:
      return QStringLiteral("built");
    case State::Staging:
      return QStringLiteral("staging");
    case State::Installing:
      return QStringLiteral("installing");
    case State::Ended:
      return QStringLiteral("ended");
    case State::Cleanup:
      return QStringLiteral("cleanup");
    case State::Unknown:
      return QStringLiteral("unknown");
  }
  return QStringLiteral("idle");
}

QString BatchController::textFor(State state) const {
  switch (state) {
    case State::Idle:
      return {};
    case State::LoadingCandidates:
      return tr("Reading the AUR updates…");
    case State::Checklist:
      return tr("Choose the packages to update. Each one is reviewed before it is built.");
    case State::Beginning:
      return tr("Starting the batch update…");
    case State::ToolchainOffer:
      return tr("Building needs these tools. They are installed from the official repositories.");
    case State::Notice:
      return {};  // the trust notice is the text
    case State::Preparing:
      return tr("Downloading and checking the build recipes…");
    case State::Reviewing:
      return tr("Read the recipe. Nothing is built until you approve this commit.");
    case State::Summary:
      return tr("Check your decisions. Continue builds the approved packages, one after another.");
    case State::InstallingDependencies:
      return tr("Installing the build dependencies…");
    case State::Building:
      return tr("Building in a sandbox, one package at a time…");
    case State::Built:
      return tr("Choose the packages to install.");
    case State::Staging:
    case State::Installing:
      return tr("Installing the built packages…");
    case State::Ended:
      return flow_.batch().reason_text.empty() ? tr("The batch update ended.")
                                               : QString::fromStdString(flow_.batch().reason_text);
    case State::Cleanup:
      return tr("These packages were installed only to build. Remove them?");
    case State::Unknown:
      return tr("The outcome is unknown: the service did not answer in time. Check the installed packages.");
  }
  return {};
}

QString BatchController::stateText() const {
  if (flow_.batch().reason == holonight_packages_domain::BuildReason::DiskSpace && flow_.active()) {
    return QString::fromStdString(flow_.batch().reason_text);
  }
  return flow_.notice() == Notice::CheckingHelper ? tr("Checking the package helper…") : textFor(flow_.state());
}

QString BatchController::endedText() const {
  switch (flow_.state()) {
    case State::Ended:
    case State::Cleanup:
      return textFor(State::Ended);
    case State::Unknown:
      return textFor(State::Unknown);
    default:
      return {};
  }
}

QString BatchController::noticeText() const {
  switch (flow_.notice()) {
    case Notice::None:
    case Notice::CheckingHelper:
      return {};
    case Notice::Refused:
      return resultText();
    case Notice::ToolchainFailed:
      return tr("The build tools were not installed. Nothing was built.");
    case Notice::DependenciesFailed:
      return tr("The build dependencies were not installed. Nothing was built; your approvals are kept.");
    case Notice::DependenciesExplicit:
      return tr("The package helper is older: the build dependencies are installed as explicitly installed packages.");
    case Notice::InstallRejected:
      return tr("Conflict or unmet dependency: %1. Uncheck the named packages to install the rest.")
          .arg(toQStringList(flow_.flaggedNames()).join(QStringLiteral(", ")));
    case Notice::NotAuthorized:
      return tr("Installation was not authorized. The built packages are kept.");
    case Notice::HelperBusy:
      return tr("The package helper is busy with another change. The built packages are kept; try again later.");
    case Notice::InstallDismissed:
      return tr("The installation was closed. The built packages are kept.");
    case Notice::InstallFailed:
      return tr("The built packages were not installed. They are kept.");
    case Notice::OutcomeUnknown:
      return tr("The installation outcome is unknown. Check the installed packages.");
    case Notice::HelperProbeFailed:
      return tr("Could not contact the package helper. Try again.");
    case Notice::OlderHelper:
      return tr(kOlderHelperText);
    case Notice::Unavailable:
      return tr("The build service is not available.");
  }
  return {};
}

QStringList BatchController::toolchainMissing() const { return toQStringList(flow_.toolchainMissing()); }

// REQ-F-003, REQ-F-045: Start needs a checked row and stays disabled above the limit.
bool BatchController::startEnabled() const {
  return flow_.state() == State::Checklist && checklist_->checkedCount() > 0 && !checklist_->overLimit();
}

QString BatchController::limitText() const { return checklist_->overLimit() ? tr(kLimitText) : QString(); }

QString BatchController::counterText() const {
  if (flow_.reviewed() == nullptr) {
    return {};
  }
  return tr("%1 of %2").arg(flow_.reviewPosition()).arg(flow_.reviewCount());
}

QString BatchController::reviewPackage() const {
  return flow_.reviewed() != nullptr ? QString::fromStdString(flow_.reviewed()->pkgbase) : QString();
}

QString BatchController::reviewState() const {
  return flow_.reviewed() != nullptr
             ? QString::fromStdString(std::string(holonight_packages_domain::memberStateName(flow_.reviewed()->state)))
             : QString();
}

QString BatchController::reviewKind() const {
  return QString::fromStdString(std::string(holonight_packages_domain::reviewKindName(flow_.reviewPlan().review_kind)));
}

bool BatchController::canGoBack() const {
  if (flow_.state() == State::Summary) {
    return true;
  }
  const MemberSummary* reviewed = flow_.reviewed();
  if (reviewed == nullptr) {
    return false;
  }
  const auto& members = flow_.batch().members;
  const auto shown = std::ranges::find(members, reviewed->pkgbase, &MemberSummary::pkgbase);
  return std::any_of(members.begin(), shown, [](const MemberSummary& member) {
    return member.state == holonight_packages_domain::MemberState::Pending ||
           member.state == holonight_packages_domain::MemberState::Approved ||
           member.state == holonight_packages_domain::MemberState::Dropped;
  });
}

QString BatchController::reviewText() const {
  return flow_.reviewText() ? QString::fromStdString(flow_.reviewText()->text) : QString();
}

bool BatchController::reviewTextTruncated() const { return flow_.reviewText() && flow_.reviewText()->truncated; }

QVariantList BatchController::missingRows() const {
  QVariantList rows;
  for (const auto& missing : flow_.missing()) {
    rows.push_back(QVariantMap{
        {QStringLiteral("name"), QString::fromStdString(missing.name)},
        {QStringLiteral("members"), toQStringList(missing.members)},
    });
  }
  return rows;
}

QString BatchController::installDisabledReason() const {
  if (flow_.state() != State::Built) {
    return {};
  }
  if (flow_.helperTooOld()) {
    return tr(kOlderHelperText);
  }
  const auto& flagged = flow_.flagged();
  if (std::ranges::any_of(flow_.checked(),
                          [&](const std::string& pkgbase) { return std::ranges::contains(flagged, pkgbase); })) {
    return tr("Uncheck the named packages to install the rest.");
  }
  return flow_.checked().empty() ? tr("Choose at least one package.") : QString();
}

QStringList BatchController::cleanupNames() const { return toQStringList(flow_.cleanupNames()); }

void BatchController::start() {
  if (startEnabled()) {
    flow_.start(checklist_->checkedList());
  }
}

void BatchController::setAurStatus(const std::optional<holonight_packages_domain::AurStatus>& status) {
  std::set<std::string> pkgbases;
  if (status) {
    for (const auto& entry : status->entries) {
      if (entry.classification == AurClassification::AurUpdate) {
        pkgbases.insert(entry.package_base.empty() ? entry.name : entry.package_base);
      }
    }
  }
  const int count = static_cast<int>(pkgbases.size());
  if (count != candidate_count_) {
    candidate_count_ = count;
    emit aurStatusChanged();
  }
}

void BatchController::showReviewFile(int index, bool diff) {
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
  review_diff_ = diff && changed && flow_.reviewPlan().review_kind == holonight_packages_domain::ReviewKind::Diff;
  flow_.loadReviewText(static_cast<std::uint32_t>(index), review_diff_);
}
