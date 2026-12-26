#pragma once

#include "holonight_packages_application/package_list_refresh.h"
#include "holonight_packages_domain/transaction_service.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace holonight_packages_application {

// REQ-F-007: exactly these twelve states (install-provider-choice appends ChoosingProvider).
enum class FlowState : std::uint8_t {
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
  ChoosingProvider,  // install-provider-choice: a single install waits for the user's pick of providers
};

// install-provider-choice REQ-F-018: at most this many PreparePlan calls for one install.
inline constexpr int kMaxProviderRounds = 8;

// The buttons a result or confirmation page may offer (REQ-F-021..024). The run-time Cancel control of the progress
// page is not here: it is cancelEnabled()/cancelling().
// UpdateSystem: the PartialUpgradeRequired refusal of an install offers the system upgrade (system-upgrade REQ-F-089).
// Continue: the provider choice page sends the picks (install-provider-choice REQ-F-016).
enum class FlowAction : std::uint8_t { Confirm, Cancel, TryAgain, Close, UpdateSystem, Continue };

// What the window may do when the user asks to close it (REQ-F-033..035).
enum class CloseDecision : std::uint8_t {
  AcceptNow,              // nothing to wait for
  DeferUntilCancelReply,  // a Cancel call is in flight; the close-ready handler runs when it ends
  Ignore,                 // past the point of no return: keep the window open
};

// Why a message is shown besides the state's own text.
enum class FlowNotice : std::uint8_t { None, NotAuthorized, CloseUnavailable };

struct ProgressView {
  bool seen = false;  // at least one event applied for this execution
  holonight_packages_domain::ProgressPhase phase = holonight_packages_domain::ProgressPhase::Resolving;
  std::uint32_t current = 0;
  std::uint32_t total = 0;
  std::string item;
  // system-upgrade: the step of the last KeyringStep or MainStep marker ("step 1 of 2"); 0 before any marker.
  std::uint8_t step_index = 0;
  std::uint8_t step_count = 0;
};

// The state machine of one install or remove request, from preparation to result. Qt-free and single-threaded: every
// method and every service callback runs on the GUI thread. DESIGN sections 4.3 and 5 define the transitions (T1..T27).
class TransactionFlow {
 public:
  TransactionFlow(holonight_packages_domain::TransactionService& service, PackageListRefresh& refresh);
  ~TransactionFlow();  // invalidates callbacks still held by the service
  TransactionFlow(const TransactionFlow&) = delete;
  TransactionFlow& operator=(const TransactionFlow&) = delete;
  TransactionFlow(TransactionFlow&&) = delete;
  TransactionFlow& operator=(TransactionFlow&&) = delete;

  void setProgressObserver(std::function<void()> changed);
  void setObserver(std::function<void()> changed);         // after every state or data change
  void setCloseReadyHandler(std::function<void()> ready);  // after a deferred close may proceed

  // User intents. Each does nothing when the current state does not allow it (REQ-F-030).
  bool request(const holonight_packages_domain::PlanRequest& request);  // REQ-F-001, 002
  // aur-build-workflow DESIGN 5.7: the plans of a build (tools, build dependencies, the built files, the cleanup) may
  // name several packages. Install, Remove or InstallLocal only; `local` is set exactly for InstallLocal, with one
  // file per name.
  bool requestPlan(const holonight_packages_domain::PlanRequest& request);
  // system-upgrade: a full system upgrade, which takes no package names (REQ-F-080).
  bool requestUpgrade(std::optional<holonight_packages_domain::ServiceError> probe_error = std::nullopt);
  // The PartialUpgradeRequired refusal of an install: back to Idle, then the upgrade; the install is not retried.
  void updateSystem();
  // Cancel("") while the upgrade's databases sync (REQ-F-080); the Cancelled reply ends the preparation.
  void cancelPreparation();
  // install-provider-choice: ChoosingProvider -> Preparing with the picks merged into the request's answers. One pick
  // (subject, candidate) per offered subject, each naming one of its candidates; anything else is ignored.
  void chooseProviders(const std::vector<std::pair<std::string, std::string>>& picks);
  void confirm();    // Previewed -> Authorizing (REQ-F-005, 026)
  void dismiss();    // Previewed: Cancel call, -> Idle; terminal states: -> Idle  (REQ-F-006)
  void cancelRun();  // Authorizing/Executing with cancelEnabled                 (REQ-F-013)
  void tryAgain(std::optional<holonight_packages_domain::ServiceError> probe_error =
                    std::nullopt);               // Refused/Failed with Busy, PlanNotFound, PlanExpired      (REQ-F-023)
  [[nodiscard]] CloseDecision closeRequested();  // window close request        (REQ-F-033..036)
  // A Progress signal from the service (the controller connects the service's handler to this).
  void onProgress(const std::string& plan_id, const holonight_packages_domain::ProgressUpdate& update);

  [[nodiscard]] FlowState state() const noexcept { return state_; }
  [[nodiscard]] bool allowNewRequest() const noexcept;  // REQ-F-029: true in Idle and the terminal result states
  [[nodiscard]] int openDialogCount() const noexcept;   // 0 in Idle, otherwise 1 (REQ-F-031)
  [[nodiscard]] bool closable() const noexcept;         // REQ-F-032: false in Preparing, Authorizing, Executing
  [[nodiscard]] const holonight_packages_domain::PlanRequest& currentRequest() const noexcept { return request_; }
  [[nodiscard]] const std::optional<holonight_packages_domain::PreparedPlan>& prepared() const noexcept {
    return prepared_;
  }
  [[nodiscard]] const std::optional<holonight_packages_domain::TransactionFailure>& failure() const noexcept {
    return failure_;
  }
  [[nodiscard]] const ProgressView& progress() const noexcept { return progress_; }
  [[nodiscard]] bool cancelEnabled() const noexcept;  // REQ-F-012 (the "cancel flag")
  [[nodiscard]] bool preparationCancelEnabled() const noexcept;
  [[nodiscard]] bool isUpgrade() const noexcept {
    return request_.action == holonight_packages_domain::PlanAction::Upgrade;
  }
  [[nodiscard]] bool cancelling() const noexcept { return cancel_pending_ && inRun(); }  // REQ-F-013
  [[nodiscard]] FlowNotice notice() const noexcept { return notice_; }
  [[nodiscard]] const std::vector<holonight_packages_domain::ChangedPackage>& changed() const noexcept {
    return changed_;
  }
  [[nodiscard]] const std::vector<holonight_packages_domain::WarningToken>& warnings() const noexcept {
    return warnings_;
  }
  // deterministic-advisor: the execution facts of the last Execute result, whatever its outcome (DESIGN 9).
  [[nodiscard]] const holonight_packages_domain::ExecutionFacts& facts() const noexcept { return facts_; }
  [[nodiscard]] std::span<const FlowAction> actions() const noexcept;  // REQ-F-021..024
  // install-provider-choice: the first unanswered provider question; valid in ChoosingProvider.
  [[nodiscard]] const std::vector<holonight_packages_domain::NeedsDecisionChoice>& providerChoices() const noexcept {
    return provider_choices_;
  }
  [[nodiscard]] int providerRounds() const noexcept { return provider_rounds_; }
  // The GetPlanTotals reply of the previewed plan; empty while pending and on any failure (REQ-F-023, REQ-F-026).
  [[nodiscard]] const std::optional<holonight_packages_domain::PlanTotals>& totals() const noexcept { return totals_; }
  [[nodiscard]] int refreshRequests() const noexcept { return refresh_requests_; }

 private:
  struct Alive {};

  [[nodiscard]] bool inRun() const noexcept {
    return state_ == FlowState::Authorizing || state_ == FlowState::Executing;
  }
  [[nodiscard]] bool retryable() const noexcept;
  void startPrepare(std::optional<holonight_packages_domain::ServiceError> probe_error = std::nullopt);
  void changeState(FlowState next);
  void notify();
  void requestRefresh();
  void onPrepared(int generation, holonight_packages_domain::PrepareReply reply);
  [[nodiscard]] bool asksOnlyForProviders() const;
  void onProviderProbe(int generation, const holonight_packages_domain::VersionReply& reply);
  void startTotals();
  void onExecuted(int generation, holonight_packages_domain::ExecuteReply reply);
  void onCancelled(int generation, const holonight_packages_domain::CancelReply& reply);
  void resolveDeferredClose();
  void clearRequestData();
  void failWith(holonight_packages_domain::TransactionFailure failure);

  holonight_packages_domain::TransactionService& service_;
  PackageListRefresh& refresh_;
  std::shared_ptr<Alive> alive_ = std::make_shared<Alive>();
  std::function<void()> observer_;
  std::function<void()> progress_observer_;
  std::function<void()> close_ready_;

  FlowState state_ = FlowState::Idle;
  holonight_packages_domain::PlanRequest request_;
  std::optional<holonight_packages_domain::PreparedPlan> prepared_;
  std::optional<holonight_packages_domain::TransactionFailure> failure_;
  ProgressView progress_;
  bool cancel_latch_ = false;                // true from Authorizing until the first phase at or after Hooks
  bool cancel_pending_ = false;              // a Cancel call is in flight for the running plan
  bool close_pending_ = false;               // a window close waits for a Cancel reply
  bool preparation_cancel_pending_ = false;  // Cancel("") was sent for the upgrade preparation
  FlowNotice notice_ = FlowNotice::None;
  std::vector<holonight_packages_domain::ChangedPackage> changed_;
  std::vector<holonight_packages_domain::WarningToken> warnings_;
  holonight_packages_domain::ExecutionFacts facts_;
  int generation_ = 0;
  int refresh_requests_ = 0;
  // install-provider-choice (DESIGN 7): set only by request() for an install; a build, batch or upgrade plan never
  // offers a choice page.
  bool choice_allowed_ = false;
  int provider_rounds_ = 0;
  std::vector<holonight_packages_domain::NeedsDecisionChoice> provider_choices_;
  std::optional<holonight_packages_domain::PlanTotals> totals_;
};

}  // namespace holonight_packages_application
