#include "holonight_packages_application/transaction_flow.h"

#include <algorithm>
#include <array>
#include <utility>

namespace holonight_packages_application {

namespace {

using holonight_packages_domain::ExecutionOutcome;
using holonight_packages_domain::ProgressPhase;
using holonight_packages_domain::ServiceError;
using holonight_packages_domain::TransactionErrorCode;
using holonight_packages_domain::TransactionFailure;

constexpr std::array<FlowAction, 2> kConfirmActions{FlowAction::Confirm, FlowAction::Cancel};
constexpr std::array<FlowAction, 2> kRetryActions{FlowAction::TryAgain, FlowAction::Close};
constexpr std::array<FlowAction, 1> kCloseOnly{FlowAction::Close};
constexpr std::array<FlowAction, 2> kUpdateSystemActions{FlowAction::UpdateSystem, FlowAction::Close};
constexpr std::array<FlowAction, 2> kChoiceActions{FlowAction::Continue, FlowAction::Cancel};

// install-provider-choice REQ-F-013: the helper version that takes the providers option.
constexpr std::uint32_t kProviderProtocolVersion = 6;

// SyncDatabaseChanged only comes from an upgrade: a new preparation starts from fresh databases (REQ-F-091).
bool isRetryCode(TransactionErrorCode code) {
  return code == TransactionErrorCode::Busy || code == TransactionErrorCode::PlanNotFound ||
         code == TransactionErrorCode::PlanExpired || code == TransactionErrorCode::SyncDatabaseChanged;
}

bool isStepMarker(ProgressPhase phase) {
  return phase == ProgressPhase::KeyringStep || phase == ProgressPhase::MainStep;
}

bool isPreCommitPhase(ProgressPhase phase) {
  return phase == ProgressPhase::Resolving || phase == ProgressPhase::Downloading || phase == ProgressPhase::Verifying;
}

TransactionFailure internalError() {
  return TransactionFailure{.code = TransactionErrorCode::InternalError, .names = {}, .choices = {}};
}

}  // namespace

TransactionFlow::TransactionFlow(holonight_packages_domain::TransactionService& service, PackageListRefresh& refresh)
    : service_(service), refresh_(refresh) {}

TransactionFlow::~TransactionFlow() = default;

void TransactionFlow::setObserver(std::function<void()> changed) { observer_ = std::move(changed); }

void TransactionFlow::setCloseReadyHandler(std::function<void()> ready) { close_ready_ = std::move(ready); }

bool TransactionFlow::allowNewRequest() const noexcept {
  switch (state_) {
    case FlowState::Preparing:
    case FlowState::Previewed:
    case FlowState::Authorizing:
    case FlowState::Executing:
    case FlowState::ChoosingProvider:
      return false;
    default:
      return true;
  }
}

int TransactionFlow::openDialogCount() const noexcept { return state_ == FlowState::Idle ? 0 : 1; }

bool TransactionFlow::closable() const noexcept {
  return state_ != FlowState::Preparing && state_ != FlowState::Authorizing && state_ != FlowState::Executing;
}

bool TransactionFlow::cancelEnabled() const noexcept { return inRun() && cancel_latch_ && !cancel_pending_; }

bool TransactionFlow::preparationCancelEnabled() const noexcept {
  return state_ == FlowState::Preparing && isUpgrade() && !preparation_cancel_pending_;
}

bool TransactionFlow::retryable() const noexcept {
  return provider_rounds_ < kMaxProviderRounds && (state_ == FlowState::Refused || state_ == FlowState::Failed) &&
         failure_ && isRetryCode(failure_->code);
}

std::span<const FlowAction> TransactionFlow::actions() const noexcept {
  switch (state_) {
    case FlowState::Previewed:
      return kConfirmActions;
    case FlowState::ChoosingProvider:
      return kChoiceActions;
    case FlowState::Refused:
      if (failure_ && failure_->code == TransactionErrorCode::PartialUpgradeRequired && !isUpgrade()) {
        return kUpdateSystemActions;
      }
      return retryable() ? std::span<const FlowAction>(kRetryActions) : std::span<const FlowAction>(kCloseOnly);
    case FlowState::Failed:
      return retryable() ? std::span<const FlowAction>(kRetryActions) : std::span<const FlowAction>(kCloseOnly);
    case FlowState::Succeeded:
    case FlowState::Cancelled:
    case FlowState::Unknown:
    case FlowState::HelperUnavailable:
      return kCloseOnly;
    case FlowState::Idle:
    case FlowState::Preparing:
    case FlowState::Authorizing:
    case FlowState::Executing:
      break;
  }
  return {};
}

void TransactionFlow::notify() {
  if (observer_) {
    observer_();
  }
}

void TransactionFlow::requestRefresh() {
  ++refresh_requests_;
  if (isUpgrade()) {
    refresh_.refreshAfterUpgrade();
  } else {
    refresh_.refreshAfterOutcome();
  }
}

void TransactionFlow::changeState(FlowState next) {
  if (next == FlowState::Idle) {
    request_.providers.clear();
    provider_rounds_ = 0;
  }
  state_ = next;
  notify();
}

void TransactionFlow::clearRequestData() {
  prepared_.reset();
  failure_.reset();
  progress_ = ProgressView{};
  cancel_latch_ = false;
  cancel_pending_ = false;
  close_pending_ = false;
  preparation_cancel_pending_ = false;
  notice_ = FlowNotice::None;
  changed_.clear();
  warnings_.clear();
  facts_ = {};
  provider_choices_.clear();
  totals_.reset();
}

void TransactionFlow::startPrepare(std::optional<ServiceError> probe_error) {
  ++generation_;
  clearRequestData();
  state_ = FlowState::Preparing;
  if (probe_error) {
    onPrepared(generation_, std::unexpected(std::move(*probe_error)));
    return;
  }
  const int generation = generation_;
  const std::weak_ptr<Alive> alive = alive_;
  // Mutate first, notify second: a service that called back synchronously would still see consistent state.
  if (choice_allowed_) {
    ++provider_rounds_;
  }
  service_.preparePlan(request_, [this, generation, alive](holonight_packages_domain::PrepareReply reply) {
    if (alive.expired()) {
      return;
    }
    onPrepared(generation, std::move(reply));
  });
  notify();
}

bool TransactionFlow::request(const holonight_packages_domain::PlanRequest& request) {
  const bool upgrade = request.action == holonight_packages_domain::PlanAction::Upgrade;
  const bool shape = upgrade ? request.names.empty() : request.names.size() == 1 && !request.names.front().empty();
  if (!allowNewRequest() || !shape) {
    return false;
  }
  request_ = request;
  // install-provider-choice: only a single install may offer a choice; a new install starts with no answers.
  choice_allowed_ = request.action == holonight_packages_domain::PlanAction::Install;
  provider_rounds_ = 0;
  request_.providers.clear();
  startPrepare();
  return true;
}

bool TransactionFlow::requestPlan(const holonight_packages_domain::PlanRequest& request) {
  using holonight_packages_domain::PlanAction;
  const bool local = request.action == PlanAction::InstallLocal;
  const bool shape = request.action != PlanAction::Upgrade && !request.names.empty() &&
                     std::ranges::none_of(request.names, [](const std::string& name) { return name.empty(); }) &&
                     (local ? request.local.has_value() && request.local->packages.size() == request.names.size()
                            : !request.local.has_value());
  if (!allowNewRequest() || !shape) {
    return false;
  }
  request_ = request;
  choice_allowed_ = false;  // REQ-C-001: the build and batch plans never send providers
  provider_rounds_ = 0;
  request_.providers.clear();
  startPrepare();
  return true;
}

bool TransactionFlow::requestUpgrade(std::optional<ServiceError> probe_error) {
  if (!allowNewRequest()) {
    return false;
  }
  request_ = {.action = holonight_packages_domain::PlanAction::Upgrade, .names = {}};
  choice_allowed_ = false;
  provider_rounds_ = 0;
  startPrepare(std::move(probe_error));
  return true;
}

void TransactionFlow::updateSystem() {
  if (state_ != FlowState::Refused || !failure_ || failure_->code != TransactionErrorCode::PartialUpgradeRequired ||
      isUpgrade()) {
    return;
  }
  ++generation_;
  clearRequestData();
  changeState(FlowState::Idle);
  requestUpgrade();
}

void TransactionFlow::cancelPreparation() {
  if (!preparationCancelEnabled()) {
    return;
  }
  preparation_cancel_pending_ = true;
  // The Cancelled reply of PrepareUpgrade ends the preparation; the Cancel reply itself carries nothing more.
  service_.cancel(std::string(), [](const holonight_packages_domain::CancelReply&) {});
  notify();
}

void TransactionFlow::tryAgain(std::optional<ServiceError> probe_error) {
  if (!retryable()) {
    return;
  }
  startPrepare(std::move(probe_error));
}

void TransactionFlow::chooseProviders(const std::vector<std::pair<std::string, std::string>>& picks) {
  if (state_ != FlowState::ChoosingProvider || provider_rounds_ >= kMaxProviderRounds ||
      picks.size() != provider_choices_.size()) {
    return;
  }
  const bool complete = std::ranges::all_of(provider_choices_, [&picks](const auto& choice) {
    const auto pick = std::ranges::find(picks, choice.subject, &std::pair<std::string, std::string>::first);
    return pick != picks.end() && std::ranges::find(choice.candidates, pick->second) != choice.candidates.end();
  });
  if (!complete) {
    return;
  }
  for (const auto& [subject, chosen] : picks) {
    request_.providers.insert_or_assign(subject, chosen);  // REQ-F-016: the answers of every round so far
  }
  startPrepare();
}

void TransactionFlow::confirm() {
  if (state_ != FlowState::Previewed || !prepared_) {
    return;
  }
  cancel_latch_ = true;
  cancel_pending_ = false;
  notice_ = FlowNotice::None;
  progress_ = ProgressView{};
  state_ = FlowState::Authorizing;
  const int generation = generation_;
  const std::weak_ptr<Alive> alive = alive_;
  service_.execute(prepared_->plan_id, [this, generation, alive](holonight_packages_domain::ExecuteReply reply) {
    if (alive.expired()) {
      return;
    }
    onExecuted(generation, std::move(reply));
  });
  notify();
}

void TransactionFlow::dismiss() {
  if (state_ == FlowState::ChoosingProvider) {
    // REQ-F-019: no plan exists, so nothing is sent; the answers and the round count are dropped.
    ++generation_;
    clearRequestData();
    changeState(FlowState::Idle);
    return;
  }
  if (state_ == FlowState::Previewed) {
    if (prepared_) {
      service_.cancel(prepared_->plan_id, [](const holonight_packages_domain::CancelReply&) {});
    }
    ++generation_;
    clearRequestData();
    changeState(FlowState::Idle);
    return;
  }
  if (allowNewRequest() && state_ != FlowState::Idle) {
    ++generation_;
    clearRequestData();
    changeState(FlowState::Idle);
  }
}

void TransactionFlow::cancelRun() {
  if (!cancelEnabled() || !prepared_) {
    return;
  }
  cancel_pending_ = true;
  const int generation = generation_;
  const std::weak_ptr<Alive> alive = alive_;
  service_.cancel(prepared_->plan_id, [this, generation, alive](const holonight_packages_domain::CancelReply& reply) {
    if (alive.expired()) {
      return;
    }
    onCancelled(generation, reply);
  });
  notify();
}

CloseDecision TransactionFlow::closeRequested() {
  switch (state_) {
    case FlowState::Idle:
    case FlowState::ChoosingProvider:
    case FlowState::Refused:
    case FlowState::Succeeded:
    case FlowState::Failed:
    case FlowState::Cancelled:
    case FlowState::Unknown:
    case FlowState::HelperUnavailable:
      return CloseDecision::AcceptNow;
    case FlowState::Preparing:
      cancelPreparation();  // nothing changed yet; the helper stops syncing for no one
      return CloseDecision::AcceptNow;
    case FlowState::Previewed:
    case FlowState::Authorizing:
    case FlowState::Executing:
      break;
  }
  if (close_pending_) {
    return CloseDecision::DeferUntilCancelReply;
  }
  if (state_ != FlowState::Previewed && !cancel_latch_) {
    notice_ = FlowNotice::CloseUnavailable;
    notify();
    return CloseDecision::Ignore;
  }
  close_pending_ = true;
  if (state_ == FlowState::Previewed || !cancel_pending_) {
    if (prepared_) {
      const int generation = generation_;
      const std::weak_ptr<Alive> alive = alive_;
      if (state_ != FlowState::Previewed) {
        cancel_pending_ = true;
      }
      service_.cancel(prepared_->plan_id,
                      [this, generation, alive](const holonight_packages_domain::CancelReply& reply) {
                        if (alive.expired()) {
                          return;
                        }
                        onCancelled(generation, reply);
                      });
    }
  }
  notify();
  return CloseDecision::DeferUntilCancelReply;
}

void TransactionFlow::resolveDeferredClose() {
  close_pending_ = false;
  if (close_ready_) {
    close_ready_();
  }
}

void TransactionFlow::setProgressObserver(std::function<void()> changed) { progress_observer_ = std::move(changed); }

void TransactionFlow::onProgress(const std::string& plan_id, const holonight_packages_domain::ProgressUpdate& update) {
  const auto notifyProgress = [this] {
    if (progress_observer_) {
      progress_observer_();
    } else {
      notify();
    }
  };
  // The upgrade's database sync reports with an empty plan ID while it is being prepared (REQ-F-080).
  if (state_ == FlowState::Preparing && isUpgrade() && plan_id.empty() && update.phase == ProgressPhase::Syncing) {
    progress_ = ProgressView{
        .seen = true,
        .phase = update.phase,
        .current = update.current,
        .total = update.total,
        .item = update.item,
        .step_index = 0,
        .step_count = 0,
    };
    notifyProgress();
    return;
  }
  if (!inRun() || !prepared_ || plan_id != prepared_->plan_id) {
    return;
  }
  if (progress_.seen && update.phase == progress_.phase && update.current < progress_.current) {
    return;
  }
  // A step marker carries the step in current and total; the step then stays until the next marker (REQ-F-057).
  const bool marker = isStepMarker(update.phase);
  progress_ = ProgressView{
      .seen = true,
      .phase = update.phase,
      .current = marker ? 0 : update.current,
      .total = marker ? 0 : update.total,
      .item = update.item,
      .step_index = marker ? static_cast<std::uint8_t>(update.current) : progress_.step_index,
      .step_count = marker ? static_cast<std::uint8_t>(update.total) : progress_.step_count,
  };
  cancel_latch_ = cancel_latch_ && isPreCommitPhase(update.phase);
  if (state_ != FlowState::Executing && progress_observer_) {
    changeState(FlowState::Executing);
  } else {
    state_ = FlowState::Executing;
    notifyProgress();
  }
}

void TransactionFlow::onPrepared(int generation, holonight_packages_domain::PrepareReply reply) {
  if (generation != generation_ || state_ != FlowState::Preparing) {
    return;
  }
  if (reply) {
    prepared_ = std::move(*reply);
    notice_ = FlowNotice::None;
    changeState(FlowState::Previewed);
    if (!isUpgrade()) {
      startTotals();
    }
    return;
  }
  switch (reply.error().kind) {
    case ServiceError::Kind::Refused:
      failure_ = std::move(reply.error().failure);
      if (asksOnlyForProviders() && provider_rounds_ < kMaxProviderRounds) {
        // REQ-F-013: a page only for a helper that takes the answers; ask without starting it. Stay in Preparing.
        const int probe_generation = generation_;
        const std::weak_ptr<Alive> alive = alive_;
        service_.queryProtocolVersion(holonight_packages_domain::ProbeMode::NoAutoStart,
                                      [this, probe_generation, alive](holonight_packages_domain::VersionReply version) {
                                        if (!alive.expired()) {
                                          onProviderProbe(probe_generation, version);
                                        }
                                      });
        return;
      }
      if (isUpgrade() && failure_->code == TransactionErrorCode::Cancelled) {
        failure_.reset();
        changeState(FlowState::Cancelled);  // Cancel("") ended the preparation
      } else {
        changeState(FlowState::Refused);
      }
      if (isUpgrade()) {
        requestRefresh();  // after every upgrade outcome, refusals and NothingToDo included (REQ-F-088)
      }
      return;
    case ServiceError::Kind::HelperUnavailable:
      changeState(FlowState::HelperUnavailable);
      return;
    case ServiceError::Kind::NoReply:
    case ServiceError::Kind::Rejected:
      failure_ = internalError();
      changeState(FlowState::Refused);
      return;
  }
}

bool TransactionFlow::asksOnlyForProviders() const {
  using Kind = holonight_packages_domain::NeedsDecisionChoice::Kind;
  return choice_allowed_ && failure_ && failure_->code == TransactionErrorCode::NeedsDecision &&
         !failure_->choices.empty() &&
         std::ranges::all_of(failure_->choices, [](const auto& choice) { return choice.kind == Kind::Provider; });
}

void TransactionFlow::onProviderProbe(int generation, const holonight_packages_domain::VersionReply& reply) {
  if (generation != generation_ || state_ != FlowState::Preparing || !failure_) {
    return;
  }
  if (reply && *reply >= kProviderProtocolVersion) {
    // Later questions can depend on libalpm's speculative first choice. Resolve again after each answer.
    provider_choices_.push_back(std::move(failure_->choices.front()));
    failure_.reset();
    changeState(FlowState::ChoosingProvider);
    return;
  }
  changeState(FlowState::Refused);  // an older helper, or no answer: the provider refusal text (REQ-F-021)
}

// REQ-F-023: one GetPlanTotals per preview; a late or failed reply changes nothing but the totals (DESIGN 4.7).
void TransactionFlow::startTotals() {
  if (!prepared_) {
    return;
  }
  const int generation = generation_;
  const std::weak_ptr<Alive> alive = alive_;
  service_.planTotals(prepared_->plan_id, [this, generation, alive](holonight_packages_domain::TotalsReply reply) {
    if (alive.expired() || generation != generation_ || state_ != FlowState::Previewed || !reply) {
      return;
    }
    totals_ = *reply;
    notify();
  });
}

void TransactionFlow::failWith(holonight_packages_domain::TransactionFailure failure) {
  failure_ = std::move(failure);
  changed_.clear();
  changeState(FlowState::Failed);
  requestRefresh();
}

void TransactionFlow::onExecuted(int generation, holonight_packages_domain::ExecuteReply reply) {
  if (generation != generation_ || !inRun()) {
    return;
  }
  cancel_pending_ = false;
  if (!reply) {
    switch (reply.error().kind) {
      case ServiceError::Kind::NoReply:
        changeState(FlowState::Unknown);
        requestRefresh();
        return;
      case ServiceError::Kind::HelperUnavailable:
        changeState(FlowState::HelperUnavailable);
        return;
      case ServiceError::Kind::Refused:
      case ServiceError::Kind::Rejected:
        failWith(internalError());
        return;
    }
    return;
  }
  facts_ = std::move(reply->facts);
  switch (reply->outcome) {
    case ExecutionOutcome::Succeeded:
      changed_ = std::move(reply->changed);
      warnings_ = std::move(reply->warnings);
      changeState(FlowState::Succeeded);
      requestRefresh();
      return;
    case ExecutionOutcome::Cancelled:
      changed_.clear();
      warnings_.clear();
      changeState(FlowState::Cancelled);
      requestRefresh();
      return;
    case ExecutionOutcome::Failed:
      break;
  }
  if (reply->failure.code == TransactionErrorCode::NotAuthorized) {
    notice_ = FlowNotice::NotAuthorized;
    progress_ = ProgressView{};
    changeState(FlowState::Previewed);
    return;
  }
  failure_ = std::move(reply->failure);
  changed_ = std::move(reply->changed);
  changeState(FlowState::Failed);
  requestRefresh();
}

void TransactionFlow::onCancelled(int generation, const holonight_packages_domain::CancelReply& reply) {
  if (generation != generation_) {
    return;
  }
  const bool past_point = !reply && reply.error().kind == ServiceError::Kind::Refused &&
                          reply.error().failure.code == TransactionErrorCode::PastPointOfNoReturn;
  if (past_point) {
    cancel_pending_ = false;
    cancel_latch_ = false;
    notice_ = FlowNotice::CloseUnavailable;
    close_pending_ = false;
    notify();
    return;
  }
  if (close_pending_) {
    resolveDeferredClose();
    return;
  }
  if (reply) {
    return;  // accepted: wait for the Execute outcome
  }
  cancel_pending_ = false;
  notify();
}

}  // namespace holonight_packages_application
