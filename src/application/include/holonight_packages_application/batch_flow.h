#pragma once

#include "holonight_packages_application/build_flow.h"
#include "holonight_packages_domain/batch_pipeline.h"
#include "holonight_packages_domain/build_pipeline.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace holonight_packages_application {

// aur-bulk-update DESIGN 5.4: the GUI side of a batch update of AUR packages. Qt-free and single-threaded: every
// method and every port callback runs on the GUI thread. The batch itself lives in holonight-packaged; this flow
// follows it through BatchChanged and drives the user's steps: the checklist, the toolchain offer, the trust notice,
// the review of each member (on the Builds interface, F-8), the summary, plan (a), the builds, the install of every
// built file in one helper plan, and the cleanup offer. It never calls a blocking method, never runs a process and
// never sends a path.
class BatchFlow {
 public:
  enum class State : std::uint8_t {
    Idle,
    LoadingCandidates,
    Checklist,
    Beginning,
    ToolchainOffer,
    Notice,
    Preparing,
    Reviewing,
    Summary,
    InstallingDependencies,
    Building,
    Built,
    Staging,
    Installing,
    Ended,
    Cleanup,
    Unknown,
  };

  // Why a state is shown besides its own text.
  enum class Notice : std::uint8_t {
    None,
    Refused,               // the service refused the last request; result() holds its text
    ToolchainFailed,       // the toolchain plan did not succeed: the batch ended before any review
    DependenciesFailed,    // plan (a) did not succeed: the batch ended, the approvals stay
    DependenciesExplicit,  // an older helper installs plan (a) as explicit packages
    InstallRejected,       // the helper rejected the preview: flagged() names the members
    NotAuthorized,         // the install was not authorized: the built packages stay
    HelperBusy,            // the helper is busy: nothing is retried
    InstallDismissed,      // the install confirmation was closed: the built packages stay
    InstallFailed,         // the install failed: the built packages stay
    OutcomeUnknown,        // the install outcome is not known
    CheckingHelper,
    HelperProbeFailed,
    OlderHelper,  // the helper cannot install a batch (below protocol 5)
    Unavailable,  // the batch service is not available
  };

  static constexpr std::uint32_t kBatchHelperVersion = 5;

  BatchFlow(holonight_packages_domain::BatchPipelinePort& batches, holonight_packages_domain::BuildPipelinePort& builds,
            HelperPlans& helper, std::function<std::string()> trust_notice);
  ~BatchFlow();
  BatchFlow(const BatchFlow&) = delete;
  BatchFlow& operator=(const BatchFlow&) = delete;
  BatchFlow(BatchFlow&&) = delete;
  BatchFlow& operator=(BatchFlow&&) = delete;

  void setObserver(std::function<void()> changed);  // after every state or data change
  // Log lines of the member that builds now, and the attach replies that (re)fill the log (BuildLogModel).
  void setLogObserver(std::function<void(const holonight_packages_domain::BuildLogLine& line)> line,
                      std::function<void(const holonight_packages_domain::BuildAttachReply& reply)> refill);

  // User intents. Each does nothing when the current state does not allow it.
  bool open();                                           // Idle, Ended: LoadingCandidates, then Checklist
  void start(const std::vector<std::string>& pkgbases);  // Checklist: Begin
  void installToolchain();                               // ToolchainOffer: the toolchain plan
  void declineToolchain();                               // ToolchainOffer: End("toolchain_declined")
  void continueAfterNotice();                            // Notice: Plan
  void approve();                                        // Reviewing: Decide(approve, the reviewed commit)
  void drop();                                           // Reviewing: Decide(drop)
  void back();                                           // Reviewing: the previous member; Summary: the last one
  void next();                                           // Reviewing: the next member, or the summary
  void loadReviewText(std::uint32_t index, bool diff);
  void clearReviewText();
  void continueAfterSummary();                                // Summary: Continue, then plan (a) or the builds
  void skip();                                                // Building: the current member
  void requestCancel();                                       // Building: show the page's own confirmation (no call)
  void keepBuilding();                                        // Building: hide that confirmation
  void confirmCancel();                                       // Building: Cancel batch (REQ-F-036)
  void cancel();                                              // Notice, Preparing, Reviewing, Summary: end the batch
  void setChecked(const std::string& pkgbase, bool checked);  // Built
  void uncheckFlagged();                                      // Built: uncheck the named packages in one step
  void install();                                             // Built: BeginInstall, then one helper plan
  void discard();                                             // Built
  void removeBuildOnly();                                     // Cleanup: the remove plan
  void dismissCleanup();                                      // Cleanup: no remove
  void close();  // ends a checklist, a refusal or a result; the flow becomes Idle
  // REQ-F-033: at start and after the service owner changed, show the open batch again.
  void reattach();
  void refillLog(std::uint64_t after);

  [[nodiscard]] State state() const noexcept { return state_; }
  [[nodiscard]] Notice notice() const noexcept { return notice_; }
  [[nodiscard]] const std::vector<holonight_packages_domain::CandidateSummary>& candidates() const noexcept {
    return candidates_;
  }
  [[nodiscard]] const holonight_packages_domain::BatchSummary& batch() const noexcept { return batch_; }
  [[nodiscard]] const holonight_packages_domain::BuildResult& result() const noexcept { return result_; }
  [[nodiscard]] const std::vector<std::string>& toolchainMissing() const noexcept { return toolchain_; }
  [[nodiscard]] const std::string& trustNotice() const noexcept { return notice_text_; }
  [[nodiscard]] const std::vector<holonight_packages_domain::MissingDependency>& missing() const noexcept {
    return missing_;
  }
  [[nodiscard]] const std::vector<std::string>& cleanupNames() const noexcept { return cleanup_; }
  [[nodiscard]] bool active() const noexcept;  // the batch is open in the service (the indicator)

  // The review: the member shown, its plan and files, and the counter "N of M" (REQ-F-015).
  [[nodiscard]] const holonight_packages_domain::MemberSummary* reviewed() const;
  [[nodiscard]] std::size_t reviewPosition() const;
  [[nodiscard]] std::size_t reviewCount() const;
  [[nodiscard]] const holonight_packages_domain::BuildPlanReply& reviewPlan() const noexcept { return review_plan_; }
  [[nodiscard]] const std::vector<holonight_packages_domain::ReviewFileInfo>& reviewFiles() const noexcept {
    return review_files_;
  }
  [[nodiscard]] const std::optional<holonight_packages_domain::BuildReviewTextReply>& reviewText() const noexcept {
    return review_text_;
  }
  [[nodiscard]] bool reviewTextLoading() const noexcept { return review_text_loading_; }
  [[nodiscard]] bool reviewTextFailed() const noexcept { return review_text_failed_; }
  [[nodiscard]] bool canApprove() const;

  [[nodiscard]] bool cancelPending() const noexcept { return cancel_pending_; }
  [[nodiscard]] const std::string& attachedBuild() const noexcept { return attached_build_; }

  // The install step: the checked members and the members that a rejected preview named.
  [[nodiscard]] const std::vector<std::string>& checked() const noexcept { return checked_; }
  [[nodiscard]] const std::vector<std::string>& flagged() const noexcept { return flagged_; }
  [[nodiscard]] const std::vector<std::string>& flaggedNames() const noexcept { return flagged_names_; }
  [[nodiscard]] bool helperTooOld() const noexcept { return helper_too_old_; }
  [[nodiscard]] bool installEnabled() const;

 private:
  struct Alive {};
  template <typename T>
  using Reply = std::expected<T, holonight_packages_domain::PipelineFailure>;

  // Wraps a callback so it does nothing after the flow was destroyed or a newer generation began.
  template <typename T>
  holonight_packages_domain::BuildPipelinePort::Done<T> guarded(std::function<void(Reply<T>)> handler);
  bool submitPlan(const holonight_packages_domain::PlanRequest& request, HelperPlanPurpose purpose,
                  std::function<void(HelperPlanEnd)> handler);

  void changeState(State next, Notice notice = Notice::None);
  void notify();
  void reset();
  void failCall(holonight_packages_domain::PipelineFailure failure);
  void refuse(holonight_packages_domain::BuildResult result);

  void onBatchChanged(const holonight_packages_domain::BatchSummary& batch);
  void onAvailability(bool available);
  void onLogLine(const holonight_packages_domain::BuildLogEvent& event);
  void adopt(const holonight_packages_domain::BatchSummary& batch);
  void follow();
  void refresh();  // Get: the batch as the service has it now
  void resume(const holonight_packages_domain::BatchSummary& batch);

  void onBegun(Reply<holonight_packages_domain::BatchBeginReply> reply);
  void showNotice();
  void endBatch(holonight_packages_domain::BatchEndReason reason, Notice notice);

  void enterReview(std::size_t index);
  void loadReview();
  void decide(holonight_packages_domain::MemberDecision decision);
  void advance();
  [[nodiscard]] bool reviewable(std::size_t index) const;
  [[nodiscard]] bool counted(std::size_t index) const;
  [[nodiscard]] holonight_packages_domain::MemberSummary* member(const std::string& pkgbase);

  void installDependencies();
  void recoverMissing();
  void startBuilds();
  void enterBuilding();
  void attachCurrent();
  void enterBuilt(Notice notice);

  void onInstallProbe(holonight_packages_domain::VersionReply reply);
  void onBeginInstall(Reply<holonight_packages_domain::BuildBeginInstallReply> reply);
  void onInstallEnded(HelperPlanEnd end);
  [[nodiscard]] bool flagRejection();
  void endInstall(holonight_packages_domain::BatchInstallEnd end, Notice notice);

  void enterEnded(Notice notice);
  void offerCleanup();

  holonight_packages_domain::BatchPipelinePort& batches_;
  holonight_packages_domain::BuildPipelinePort& builds_;
  holonight_packages_domain::BuildPipelinePort::ListenerId listener_ = 0;
  HelperPlans& helper_;
  std::function<std::string()> trust_notice_;
  std::shared_ptr<Alive> alive_ = std::make_shared<Alive>();
  std::shared_ptr<Alive> install_probe_;
  std::function<void()> observer_;
  std::function<void(const holonight_packages_domain::BuildLogLine&)> log_line_;
  std::function<void(const holonight_packages_domain::BuildAttachReply&)> log_refill_;

  std::vector<holonight_packages_domain::CandidateSummary> candidates_;
  holonight_packages_domain::BatchSummary batch_;
  holonight_packages_domain::BuildResult result_;
  std::vector<std::string> toolchain_;
  std::string notice_text_;
  std::vector<holonight_packages_domain::MissingDependency> missing_;
  std::vector<std::string> cleanup_;
  std::string attached_build_;
  std::vector<std::string> checked_;
  std::vector<std::string> flagged_;
  std::vector<std::string> flagged_names_;
  holonight_packages_domain::BuildPlanReply review_plan_;
  std::vector<holonight_packages_domain::ReviewFileInfo> review_files_;
  std::optional<holonight_packages_domain::BuildReviewTextReply> review_text_;

  // Scalars last, to keep the class free of padding gaps.
  std::size_t review_index_ = 0;
  std::uint64_t review_request_ = 0;
  void recoverFollowed();
  void nextCleanup();
  std::vector<holonight_packages_domain::BatchSummary> pending_cleanup_;
  unsigned recovery_ = 0;
  int generation_ = 0;
  State state_ = State::Idle;
  Notice notice_ = Notice::None;
  bool review_loaded_ = false;
  bool review_text_loading_ = false;
  bool review_text_failed_ = false;
  bool cancel_pending_ = false;
  bool helper_too_old_ = false;
  bool ended_offered_ = false;  // the cleanup of this end was asked for
  bool plan_open_ = false;      // a helper plan of this flow waits for its end
};

}  // namespace holonight_packages_application
