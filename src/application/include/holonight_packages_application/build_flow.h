#pragma once

#include "holonight_packages_domain/build_pipeline.h"
#include "holonight_packages_domain/transaction_error.h"
#include "holonight_packages_domain/transaction_service.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace holonight_packages_application {

// Why the build flow asks the helper for a plan (DESIGN 5.7): the dialog shows a title and a notice for each.
enum class HelperPlanPurpose : std::uint8_t {
  Toolchain,     // git and base-devel members, explicit reason (REQ-F-024)
  Dependencies,  // plan (a): the missing official dependencies, as dependencies (REQ-F-011)
  LocalInstall,  // plan (b): the built files (REQ-F-049)
  Cleanup,       // remove the build-only packages (REQ-F-044)
};

// How a helper plan ended, from the transaction dialog.
enum class HelperPlanEnd : std::uint8_t {
  Succeeded,
  Dismissed,  // the user closed the preview or cancelled the run
  NotAuthorized,
  Busy,
  Refused,
  Failed,
  Unknown,  // a timeout: the outcome is not known (REQ-NF-002)
  HelperUnavailable,
};

// The helper side of the build flow: TransactionController in the GUI, a fake in tests.
class HelperPlans {
 public:
  HelperPlans() = default;
  HelperPlans(const HelperPlans&) = delete;
  HelperPlans& operator=(const HelperPlans&) = delete;
  HelperPlans(HelperPlans&&) = delete;
  HelperPlans& operator=(HelperPlans&&) = delete;
  virtual ~HelperPlans();

  // Opens the transaction dialog for `request`; `done` runs once when the dialog's flow ends. False (and no call of
  // `done`) when another transaction is open.
  virtual bool requestPlan(const holonight_packages_domain::PlanRequest& request, HelperPlanPurpose purpose,
                           std::function<void(HelperPlanEnd)> done) = 0;
  // The helper speaks protocol 4: PrepareLocalPlan and the install_reason option (REQ-F-067, D-10).
  [[nodiscard]] virtual bool localInstallAvailable() const = 0;
  [[nodiscard]] virtual bool localInstallUnsupported() const = 0;
  // The selection owns the lifetime of the probe result.
  virtual void probeLocalInstall(std::weak_ptr<void> attempt,
                                 holonight_packages_domain::TransactionService::VersionDone done) = 0;
  // The failure that ended the last plan (its code and the names it gives); valid inside that plan's `done`, empty
  // after a success (aur-bulk-update DESIGN 5.4 step 8: a rejected batch install names its packages).
  [[nodiscard]] virtual std::optional<holonight_packages_domain::TransactionFailure> lastFailure() const = 0;
};

// The GUI side of one AUR build (DESIGN 5.7). Qt-free and single-threaded: every method and every port callback runs
// on the GUI thread. One build at a time; a new begin() is accepted only when the flow is idle or ended.
class BuildFlow {
 public:
  enum class State : std::uint8_t {
    Idle,
    CheckingToolchain,
    ToolchainOffer,
    Notice,
    Planning,
    Refused,
    Reviewing,
    Approved,
    InstallingDependencies,
    Building,
    Ready,
    ConfirmingInstall,
    Staging,
    Installing,
    Installed,
    Failed,
    Cancelled,
    Cleanup,
    Unknown,
  };

  // Why a state is shown besides its own text.
  enum class Notice : std::uint8_t {
    None,
    ToolchainFailed,       // the toolchain plan did not succeed; nothing else was started
    DependenciesFailed,    // plan (a) did not succeed; the build was not started
    DependenciesExplicit,  // an older helper installs plan (a) as explicit packages
    NotAuthorized,         // plan (b) was not authorized; the artifact stays
    HelperBusy,            // the helper is busy; no retry is sent
    InstallFailed,         // plan (b) failed or was refused; the artifact stays
    CancelFailed,          // the service could not cancel the current build
    InstallDismissed,      // the helper confirmation was closed; the artifact stays
    CheckingHelper,
    HelperProbeFailed,
    OlderHelper,  // Install is disabled: the helper cannot install built packages
    Unavailable,  // the build service is not available
  };

  BuildFlow(holonight_packages_domain::BuildPipelinePort& pipeline, HelperPlans& helper,
            std::function<std::string()> trust_notice);
  ~BuildFlow();
  BuildFlow(const BuildFlow&) = delete;
  BuildFlow& operator=(const BuildFlow&) = delete;
  BuildFlow(BuildFlow&&) = delete;
  BuildFlow& operator=(BuildFlow&&) = delete;

  void setObserver(std::function<void()> changed);  // after every state or data change
  // Log lines of the current build, and the attach replies that (re)fill the log (BuildLogModel).
  void setLogObserver(std::function<void(const holonight_packages_domain::BuildLogLine& line)> line,
                      std::function<void(const holonight_packages_domain::BuildAttachReply& reply)> refill);

  // User intents. Each does nothing when the current state does not allow it.
  bool begin(const std::string& pkgname, holonight_packages_domain::BuildKind intent);
  void installToolchain();     // ToolchainOffer
  void continueAfterNotice();  // Notice -> Planning
  void loadReviewText(std::uint32_t index, bool diff);
  void approve();        // Reviewing -> Approved
  void cancel();         // Reviewing, Building (and Planning): Cancel; closing the review approves nothing
  void chooseInstall();  // Ready -> ConfirmingInstall
  void setSelected(const std::string& pkgname, bool selected);
  void cancelSelection();  // ConfirmingInstall -> Ready, no helper call (REQ-F-054)
  void install();          // ConfirmingInstall -> probe, then Staging (plan (b))
  void discard();          // Ready, ConfirmingInstall
  void removeBuildOnly();  // Cleanup: the remove plan
  void dismissCleanup();   // Cleanup: no remove
  void close();            // ends an offer, a refusal or a result; the flow becomes Idle
  // REQ-F-038: at start and after the service owner changed, show a build that is still active or waiting.
  void reattach();
  // The log was found to have a gap (BuildLogModel): Attach(after).
  void refillLog(std::uint64_t after);

  [[nodiscard]] State state() const noexcept { return state_; }
  [[nodiscard]] Notice notice() const noexcept { return notice_; }
  [[nodiscard]] holonight_packages_domain::BuildKind intent() const noexcept { return intent_; }
  [[nodiscard]] const std::string& pkgname() const noexcept { return pkgname_; }
  [[nodiscard]] const holonight_packages_domain::BuildRef& build() const noexcept { return summary_.id; }
  [[nodiscard]] const holonight_packages_domain::BuildSummary& summary() const noexcept { return summary_; }
  [[nodiscard]] const std::vector<std::string>& toolchainMissing() const noexcept { return toolchain_; }
  [[nodiscard]] const std::string& trustNotice() const noexcept { return notice_text_; }
  [[nodiscard]] const holonight_packages_domain::BuildResult& result() const noexcept { return result_; }
  [[nodiscard]] const holonight_packages_domain::BuildPlanReply& planned() const noexcept { return planned_; }
  [[nodiscard]] const std::vector<holonight_packages_domain::ReviewFileInfo>& reviewFiles() const noexcept {
    return review_files_;
  }
  [[nodiscard]] bool reviewTextLoading() const { return review_text_loading_; }
  [[nodiscard]] bool reviewTextFailed() const { return review_text_failed_; }
  [[nodiscard]] bool canApprove() const {
    return !review_files_.empty() && !review_text_loading_ && !review_text_failed_;
  }
  void clearReviewText();
  [[nodiscard]] bool outcomeUnknown() const;
  [[nodiscard]] bool retryAllowed() const { return !outcomeUnknown() || helper_idle_; }
  void setHelperIdle(bool idle);
  [[nodiscard]] const std::optional<holonight_packages_domain::BuildSummary>& retained() const { return retained_; }
  void openRetained();
  [[nodiscard]] const std::optional<holonight_packages_domain::BuildReviewTextReply>& reviewText() const noexcept {
    return review_text_;
  }
  [[nodiscard]] const std::vector<holonight_packages_domain::BuildOutput>& outputs() const noexcept { return outputs_; }
  [[nodiscard]] const std::vector<std::string>& selected() const noexcept { return selected_; }
  [[nodiscard]] const std::vector<std::string>& cleanupNames() const noexcept { return cleanup_; }
  // The end (Installed, Failed or Cancelled) that a cleanup offer follows; Idle before an end.
  [[nodiscard]] State endedState() const noexcept { return ended_; }
  [[nodiscard]] bool installAvailable() const;  // selection can proceed while the helper version is unknown
  [[nodiscard]] bool active() const noexcept;   // a build of this flow is not ended (the indicator)

 private:
  void loadReviewFiles();
  void findRetained(std::vector<holonight_packages_domain::BuildSummary> builds, std::size_t index);
  struct Alive {};
  template <typename T>
  using Reply = std::expected<T, holonight_packages_domain::PipelineFailure>;

  // Wraps a callback so it does nothing after the flow was destroyed or a newer generation began.
  template <typename T>
  holonight_packages_domain::BuildPipelinePort::Done<T> guarded(std::function<void(Reply<T>)> handler);

  void changeState(State next, Notice notice = Notice::None);
  void notify();
  void reset();
  void checkToolchain();
  void showNotice();
  void onPlanned(Reply<holonight_packages_domain::BuildPlanReply> reply);
  void onApproved(Reply<holonight_packages_domain::BuildResult> reply);
  void startBuild();
  void onStarted(Reply<holonight_packages_domain::BuildResult> reply);
  void onStateChange(const holonight_packages_domain::BuildStateChange& change);
  void onLogLine(const holonight_packages_domain::BuildLogEvent& event);
  void onAvailability(bool available);
  void resume(const holonight_packages_domain::BuildSummary& summary);
  void enterBuilding();
  void enterReady(Notice notice);
  void onInstallProbe(holonight_packages_domain::VersionReply reply);
  void onBeginInstall(Reply<holonight_packages_domain::BuildBeginInstallReply> reply);
  void onInstallEnded(HelperPlanEnd end);
  void endInstall(holonight_packages_domain::InstallOutcome outcome, State next, Notice notice);
  void enterEnded(State state);
  void offerCleanup();
  void adoptSummary(const holonight_packages_domain::BuildSummary& summary);
  // A call without a reply: Timeout gives Unknown, anything else Failed with Unavailable.
  void failCall(holonight_packages_domain::PipelineFailure failure);

  holonight_packages_domain::BuildPipelinePort& pipeline_;
  holonight_packages_domain::BuildPipelinePort::ListenerId listener_ = 0;
  HelperPlans& helper_;
  std::function<std::string()> trust_notice_;
  std::shared_ptr<Alive> alive_ = std::make_shared<Alive>();
  std::function<void()> observer_;
  std::function<void(const holonight_packages_domain::BuildLogLine&)> log_line_;
  std::function<void(const holonight_packages_domain::BuildAttachReply&)> log_refill_;

  std::shared_ptr<Alive> install_probe_;
  std::optional<holonight_packages_domain::BuildSummary> retained_;
  std::string pkgname_;
  std::vector<std::string> toolchain_;
  std::string notice_text_;
  holonight_packages_domain::BuildResult result_;
  holonight_packages_domain::BuildSummary summary_;
  holonight_packages_domain::BuildPlanReply planned_;
  std::vector<holonight_packages_domain::ReviewFileInfo> review_files_;
  std::optional<holonight_packages_domain::BuildReviewTextReply> review_text_;
  std::vector<holonight_packages_domain::BuildOutput> outputs_;
  std::vector<std::string> selected_;
  std::vector<std::string> cleanup_;

  // Scalars last, to keep the class free of padding gaps.
  std::uint64_t review_request_ = 0;
  int generation_ = 0;
  State state_ = State::Idle;
  Notice notice_ = Notice::None;
  State ended_ = State::Idle;  // the end state that a cleanup offer returns to
  holonight_packages_domain::BuildKind intent_ = holonight_packages_domain::BuildKind::Install;
  bool helper_idle_ = false;
  bool review_text_loading_ = false;
  bool review_text_failed_ = false;
};

}  // namespace holonight_packages_application
