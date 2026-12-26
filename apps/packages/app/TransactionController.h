#pragma once

#include "AdvisorController.h"
#include "TransactionRowModel.h"
#include "holonight_packages_application/build_flow.h"
#include "holonight_packages_application/package_list_refresh.h"
#include "holonight_packages_application/transaction_flow.h"
#include "holonight_packages_domain/sync_package.h"
#include "holonight_packages_domain/transaction_service.h"

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtQmlIntegration/qqmlintegration.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>

// The transaction view-model (SPEC glossary): it owns a TransactionFlow, turns its state into QML properties and
// texts, and owns the row models of the dialogs. It holds no D-Bus type: everything goes through the port.
class TransactionController : public QObject, public holonight_packages_application::HelperPlans {
  Q_OBJECT
  QML_NAMED_ELEMENT(TransactionController)
  QML_UNCREATABLE("TransactionController is provided by the application")

  Q_PROPERTY(State state READ state NOTIFY changed)
  Q_PROPERTY(Page page READ page NOTIFY changed)
  Q_PROPERTY(bool dialogOpen READ dialogOpen NOTIFY changed)
  Q_PROPERTY(int openDialogCount READ openDialogCount NOTIFY changed)
  Q_PROPERTY(bool allowAction READ allowAction NOTIFY changed)
  Q_PROPERTY(bool closable READ closable NOTIFY changed)
  Q_PROPERTY(QString actionKind READ actionKind NOTIFY changed)
  Q_PROPERTY(QString packageName READ packageName NOTIFY changed)
  Q_PROPERTY(QString title READ title NOTIFY changed)
  Q_PROPERTY(QString message READ message NOTIFY progressChanged)
  Q_PROPERTY(QString noticeText READ noticeText NOTIFY changed)
  Q_PROPERTY(QStringList actions READ actions NOTIFY changed)
  Q_PROPERTY(QString confirmLabel READ confirmLabel NOTIFY changed)
  Q_PROPERTY(bool confirmEnabled READ confirmEnabled NOTIFY changed)
  Q_PROPERTY(QDateTime expiresAt READ expiresAt NOTIFY changed)
  Q_PROPERTY(QString expiresText READ expiresText NOTIFY changed)
  Q_PROPERTY(TransactionRowModel* previewRows READ previewRows CONSTANT)
  Q_PROPERTY(TransactionRowModel* hookRows READ hookRows CONSTANT)
  Q_PROPERTY(TransactionRowModel* resultRows READ resultRows CONSTANT)
  Q_PROPERTY(bool hasHookWarning READ hasHookWarning NOTIFY changed)
  Q_PROPERTY(QString phaseLabel READ phaseLabel NOTIFY progressChanged)
  Q_PROPERTY(QString currentItem READ currentItem NOTIFY progressChanged)
  Q_PROPERTY(qreal progressValue READ progressValue NOTIFY progressChanged)
  Q_PROPERTY(bool progressIndeterminate READ progressIndeterminate NOTIFY progressChanged)
  Q_PROPERTY(bool cancelEnabled READ cancelEnabled NOTIFY progressChanged)
  Q_PROPERTY(QString cancelLabel READ cancelLabel NOTIFY progressChanged)
  // system-upgrade
  Q_PROPERTY(bool isUpgrade READ isUpgrade NOTIFY changed)
  Q_PROPERTY(bool upgradeEnabled READ upgradeEnabled NOTIFY changed)
  Q_PROPERTY(QString upgradeDisabledReason READ upgradeDisabledReason NOTIFY changed)
  Q_PROPERTY(QString stepText READ stepText NOTIFY progressChanged)
  Q_PROPERTY(QString keyringNotice READ keyringNotice NOTIFY changed)
  Q_PROPERTY(QString downloadText READ downloadText NOTIFY changed)
  Q_PROPERTY(QString sizeChangeText READ sizeChangeText NOTIFY changed)
  Q_PROPERTY(QString previewHeading READ previewHeading NOTIFY changed)
  // install-provider-choice: the choice page's groups, [{subject, candidates: [{name, detail}]}] in helper order, and
  // the Download and Disk usage lines of an install, remove or local preview (empty until GetPlanTotals answered).
  Q_PROPERTY(QVariantList providerGroups READ providerGroups NOTIFY changed)
  Q_PROPERTY(QString totalsDownloadText READ totalsDownloadText NOTIFY changed)
  Q_PROPERTY(QString totalsDiskText READ totalsDiskText NOTIFY changed)
  Q_PROPERTY(QString heldBackHeading READ heldBackHeading CONSTANT)
  // deterministic-advisor: null when the application runs without an advisor (every pre-existing test).
  Q_PROPERTY(AdvisorController* advisor READ advisor NOTIFY advisorChanged)

 public:
  // Mirrors holonight_packages_application::FlowState one to one (REQ-F-007).
  enum class State : quint8 {
    Idle,
    Preparing,
    Previewed,
    Refused,
    Authorizing,
    Executing,
    Succeeded,
    Failed,
    Cancelled,
    Unknown,
    HelperUnavailable,
    ChoosingProvider,
  };
  Q_ENUM(State)

  enum class Page : quint8 { None, Preparing, Confirm, Progress, Result, Choice };
  Q_ENUM(Page)

  TransactionController(holonight_packages_domain::TransactionService& service,
                        holonight_packages_application::PackageListRefresh& refresh, QObject* parent = nullptr);
  ~TransactionController() override;

  TransactionController(const TransactionController&) = delete;
  TransactionController& operator=(const TransactionController&) = delete;
  TransactionController(TransactionController&&) = delete;
  TransactionController& operator=(TransactionController&&) = delete;

  [[nodiscard]] State state() const;
  [[nodiscard]] Page page() const;
  [[nodiscard]] bool dialogOpen() const;
  [[nodiscard]] int openDialogCount() const;
  [[nodiscard]] bool allowAction() const;
  [[nodiscard]] bool closable() const;
  [[nodiscard]] QString actionKind() const;
  [[nodiscard]] QString packageName() const;
  [[nodiscard]] QString title() const;
  [[nodiscard]] QString message() const;
  [[nodiscard]] QString noticeText() const;
  [[nodiscard]] QStringList actions() const;
  [[nodiscard]] QString confirmLabel() const;
  [[nodiscard]] bool confirmEnabled() const;
  [[nodiscard]] QDateTime expiresAt() const;
  [[nodiscard]] QString expiresText() const;
  [[nodiscard]] TransactionRowModel* previewRows() const { return preview_rows_; }
  [[nodiscard]] TransactionRowModel* hookRows() const { return hook_rows_; }
  [[nodiscard]] TransactionRowModel* resultRows() const { return result_rows_; }
  [[nodiscard]] bool hasHookWarning() const;
  [[nodiscard]] QString phaseLabel() const;
  [[nodiscard]] QString currentItem() const;
  [[nodiscard]] qreal progressValue() const;
  [[nodiscard]] bool progressIndeterminate() const;
  [[nodiscard]] bool cancelEnabled() const;
  [[nodiscard]] QString cancelLabel() const;
  [[nodiscard]] bool isUpgrade() const;
  [[nodiscard]] bool upgradeEnabled() const;
  [[nodiscard]] QString upgradeDisabledReason() const;
  [[nodiscard]] QString stepText() const;
  [[nodiscard]] QString keyringNotice() const;
  [[nodiscard]] QString downloadText() const;
  [[nodiscard]] QString sizeChangeText() const;
  [[nodiscard]] QString previewHeading() const;
  [[nodiscard]] static QString heldBackHeading();
  [[nodiscard]] QVariantList providerGroups() const { return provider_groups_; }
  [[nodiscard]] QString totalsDownloadText() const;
  [[nodiscard]] QString totalsDiskText() const;
  // The catalog entry of a candidate, for its detail line; nullopt when the catalog does not list it (REQ-F-015).
  using CandidateLookup = std::function<std::optional<holonight_packages_domain::SyncPackage>(std::string_view name)>;
  void setCandidateLookup(CandidateLookup lookup) { candidate_lookup_ = std::move(lookup); }
  [[nodiscard]] AdvisorController* advisor() const noexcept { return advisor_; }
  // Non-owning; the composition root owns the advisor. Set before the QML loads.
  void setAdvisor(AdvisorController* advisor);

  Q_INVOKABLE bool requestInstall(const QString& name);
  Q_INVOKABLE bool requestRemove(const QString& name);
  Q_INVOKABLE void confirm();
  // The choice page's Continue: chosen[i] is the picked candidate of providerGroups[i] (REQ-F-016).
  Q_INVOKABLE void continueProviders(const QStringList& chosen);
  Q_INVOKABLE void dismiss();
  Q_INVOKABLE void cancelRun();
  Q_INVOKABLE void tryAgain();
  // system-upgrade: the "Update system…" button (REQ-F-078..080). A click probes the helper with auto start and
  // starts the upgrade only from protocol version 2 (DESIGN D-11).
  Q_INVOKABLE bool requestUpgrade();
  // The "Update system…" action of a PartialUpgradeRequired refusal (REQ-F-089).
  Q_INVOKABLE void updateSystem();
  // The Updates page asks the protocol version without starting the helper.
  Q_INVOKABLE void probeHelper();

  // aur-build-workflow (DESIGN 5.7): the helper side of a build. Each plan opens the usual dialog with a title for its
  // purpose; `done` runs once when that dialog closes, with the last result it showed (a polkit denial keeps the
  // confirmation open and ends as NotAuthorized when it is closed).
  bool requestPlan(const holonight_packages_domain::PlanRequest& request,
                   holonight_packages_application::HelperPlanPurpose purpose,
                   std::function<void(holonight_packages_application::HelperPlanEnd)> done) override;
  // Protocol 4 or later (PrepareLocalPlan, the install_reason option). False until a probe answered.
  [[nodiscard]] bool localInstallAvailable() const override;
  // Probes the helper with auto start, for a build that is about to need it.
  void probeForBuild();
  // aur-bulk-update REQ-F-025: a text the confirmation of the next requestPlan shows (the members that need each
  // dependency of plan (a)). It is used once.
  void setNextPlanNote(QString note) { next_plan_note_ = std::move(note); }
  void probeLocalInstall(std::weak_ptr<void> attempt,
                         holonight_packages_domain::TransactionService::VersionDone done) override;
  [[nodiscard]] bool localInstallUnsupported() const override { return helper_version_ && *helper_version_ < 4; }
  [[nodiscard]] std::optional<holonight_packages_domain::TransactionFailure> lastFailure() const override {
    return last_failure_;
  }
  // The answered protocol version of the helper; nullopt before a probe answered.
  [[nodiscard]] std::optional<std::uint32_t> helperVersion() const { return helper_version_; }
  void queryHelperIdle(const std::function<void(bool)>& done) { service_.queryIdle(done); }
  // The trust notice shown on the confirmation of the built files (the AUR descriptor's text).
  void setLocalInstallNotice(std::function<QString()> notice) { local_notice_ = std::move(notice); }

  // For WindowCloseGuard (not invokable from QML).
  [[nodiscard]] holonight_packages_application::CloseDecision handleCloseRequest();

 signals:
  void changed();
  void advisorChanged();
  void progressChanged();
  void closeReady();

 private:
  void onFlowChanged();
  void informAdvisor(holonight_packages_application::FlowState previous,
                     holonight_packages_application::FlowState state);
  void syncRows();
  [[nodiscard]] QVariantList buildProviderGroups() const;
  enum class UpgradeEntry : quint8 { Page, Retry, PartialUpgrade };
  void probeUpgrade(UpgradeEntry entry);
  void refreshHelper();
  void probeBuildHelper(std::weak_ptr<void> attempt, holonight_packages_domain::TransactionService::VersionDone done);
  [[nodiscard]] bool helperTooOld() const;
  [[nodiscard]] bool keyringChanged() const;

  holonight_packages_domain::TransactionService& service_;
  holonight_packages_application::TransactionFlow flow_;
  TransactionRowModel* preview_rows_;
  TransactionRowModel* hook_rows_;
  TransactionRowModel* result_rows_;
  std::optional<std::uint32_t> helper_version_;
  holonight_packages_application::FlowState previous_state_ = holonight_packages_application::FlowState::Idle;
  bool has_preview_rows_ = false;
  bool helper_observed_ = false;
  quint64 probe_generation_ = 0;
  bool build_probe_pending_ = false;
  bool upgrade_probe_pending_ = false;
  AdvisorController* advisor_ = nullptr;
  struct PlanWatch {
    holonight_packages_application::HelperPlanPurpose purpose;
    std::function<void(holonight_packages_application::HelperPlanEnd)> done;
    holonight_packages_application::HelperPlanEnd end = holonight_packages_application::HelperPlanEnd::Dismissed;
    std::optional<holonight_packages_domain::TransactionFailure> failure;
    QString note;
  };
  void watchPlan(holonight_packages_application::FlowState state);
  std::optional<PlanWatch> plan_watch_;
  std::optional<holonight_packages_domain::TransactionFailure> last_failure_;
  std::function<QString()> local_notice_;
  QString next_plan_note_;
  CandidateLookup candidate_lookup_;
  QVariantList provider_groups_;
  std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};
