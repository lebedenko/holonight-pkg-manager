#include "holonight_packages_application/batch_flow.h"

#include <algorithm>
#include <map>
#include <utility>

namespace holonight_packages_application {

using holonight_packages_domain::BatchBeginReply;
using holonight_packages_domain::BatchContinueReply;
using holonight_packages_domain::BatchEndReason;
using holonight_packages_domain::BatchGetReply;
using holonight_packages_domain::BatchInstallEnd;
using holonight_packages_domain::BatchState;
using holonight_packages_domain::BatchSummary;
using holonight_packages_domain::BuildAttachReply;
using holonight_packages_domain::BuildBeginInstallReply;
using holonight_packages_domain::BuildLogEvent;
using holonight_packages_domain::BuildPlanReply;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::BuildReviewFilesReply;
using holonight_packages_domain::BuildReviewTextReply;
using holonight_packages_domain::CandidateSummary;
using holonight_packages_domain::InstallReason;
using holonight_packages_domain::LocalInstall;
using holonight_packages_domain::LocalPackage;
using holonight_packages_domain::MemberDecision;
using holonight_packages_domain::MemberState;
using holonight_packages_domain::MemberSummary;
using holonight_packages_domain::MissingDependency;
using holonight_packages_domain::PipelineFailure;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::PlanRequest;
using holonight_packages_domain::TransactionErrorCode;

namespace {

bool contains(const std::vector<std::string>& names, const std::string& name) {
  return std::ranges::find(names, name) != names.end();
}

// The helper codes that name the packages a local plan cannot take (DESIGN 5.4 step 8, helper protocol 5).
bool rejectionCode(TransactionErrorCode code) {
  return code == TransactionErrorCode::PackageNotFound || code == TransactionErrorCode::PartialUpgradeRequired ||
         code == TransactionErrorCode::NeedsDecision || code == TransactionErrorCode::FileConflicts;
}

}  // namespace

BatchFlow::BatchFlow(holonight_packages_domain::BatchPipelinePort& batches,
                     holonight_packages_domain::BuildPipelinePort& builds, HelperPlans& helper,
                     std::function<std::string()> trust_notice)
    : batches_(batches), builds_(builds), helper_(helper), trust_notice_(std::move(trust_notice)) {
  const std::weak_ptr<Alive> alive = alive_;
  batches_.setEvents({
      .batch_changed =
          [this, alive](const BatchSummary& batch) {
            if (!alive.expired()) {
              onBatchChanged(batch);
            }
          },
      .availability_changed =
          [this, alive](bool available) {
            if (!alive.expired()) {
              onAvailability(available);
            }
          },
  });
  listener_ = builds_.listen({
      .state_changed = {},
      .log_line =
          [this, alive](const BuildLogEvent& event) {
            if (!alive.expired()) {
              onLogLine(event);
            }
          },
      .availability_changed = {},
  });
}

BatchFlow::~BatchFlow() {
  batches_.setEvents({});
  builds_.unlisten(listener_);
}

template <typename T>
holonight_packages_domain::BuildPipelinePort::Done<T> BatchFlow::guarded(std::function<void(Reply<T>)> handler) {
  return [this, alive = std::weak_ptr<Alive>(alive_), generation = generation_,
          handler = std::move(handler)](Reply<T> reply) {
    if (!alive.expired() && generation == generation_) {
      handler(std::move(reply));
    }
  };
}

// One helper plan at a time: the flag is set while the transaction dialog of this flow is open.
bool BatchFlow::submitPlan(const PlanRequest& request, HelperPlanPurpose purpose,
                           std::function<void(HelperPlanEnd)> handler) {
  if (plan_open_) {
    return false;
  }
  plan_open_ = true;
  const bool opened = helper_.requestPlan(request, purpose,
                                          [this, alive = std::weak_ptr<Alive>(alive_), generation = generation_,
                                           handler = std::move(handler)](HelperPlanEnd end) {
                                            if (!alive.expired() && generation == generation_) {
                                              plan_open_ = false;
                                              handler(end);
                                            }
                                          });
  if (!opened) {
    plan_open_ = false;
  }
  return opened;
}

void BatchFlow::setObserver(std::function<void()> changed) { observer_ = std::move(changed); }

void BatchFlow::setLogObserver(std::function<void(const holonight_packages_domain::BuildLogLine& line)> line,
                               std::function<void(const BuildAttachReply& reply)> refill) {
  log_line_ = std::move(line);
  log_refill_ = std::move(refill);
}

void BatchFlow::notify() {
  if (observer_) {
    observer_();
  }
}

void BatchFlow::changeState(State next, Notice notice) {
  if (next != State::Built) {
    install_probe_.reset();
  }
  if (next != State::Building) {
    cancel_pending_ = false;
  }
  state_ = next;
  notice_ = notice;
  notify();
}

void BatchFlow::reset() {
  install_probe_.reset();
  plan_open_ = false;
  pending_cleanup_.clear();
  ++generation_;  // replies for the previous batch are ignored
  state_ = State::Idle;
  notice_ = Notice::None;
  candidates_.clear();
  batch_ = {};
  result_ = {};
  toolchain_.clear();
  notice_text_.clear();
  missing_.clear();
  cleanup_.clear();
  attached_build_.clear();
  checked_.clear();
  flagged_.clear();
  flagged_names_.clear();
  review_plan_ = {};
  review_files_.clear();
  review_text_.reset();
  review_index_ = 0;
  review_loaded_ = false;
  review_text_loading_ = false;
  review_text_failed_ = false;
  cancel_pending_ = false;
  helper_too_old_ = false;
  ended_offered_ = false;
}

bool BatchFlow::active() const noexcept {
  return !batch_.id.empty() && batch_.state != BatchState::Ended && state_ != State::Idle && state_ != State::Ended &&
         state_ != State::Cleanup;
}

void BatchFlow::failCall(PipelineFailure failure) {
  if (failure == PipelineFailure::Timeout) {
    changeState(State::Unknown);  // REQ-NF-002: not a failure
    return;
  }
  changeState(State::Ended, Notice::Unavailable);
}

void BatchFlow::refuse(BuildResult result) {
  result_ = std::move(result);
  changeState(state_, Notice::Refused);
}

// ---- Following the service ----

void BatchFlow::onBatchChanged(const BatchSummary& batch) {
  if (batch.id.empty() || batch.id != batch_.id) {
    return;
  }
  adopt(batch);
}

void BatchFlow::adopt(const BatchSummary& batch) {
  const std::string reviewed_pkgbase = reviewed() != nullptr ? reviewed()->pkgbase : std::string();
  batch_ = batch;
  // Keep the shown member by name: the list never reorders, but stay robust (REQ-F-011).
  const auto shown = std::ranges::find(batch_.members, reviewed_pkgbase, &MemberSummary::pkgbase);
  if (shown != batch_.members.end()) {
    review_index_ = static_cast<std::size_t>(shown - batch_.members.begin());
  }
  follow();
}

// The flow moves with the batch state; steps that wait on the user or on the helper stay where they are.
void BatchFlow::follow() {
  switch (batch_.state) {
    case BatchState::Ended:
      if (state_ != State::Ended && state_ != State::Cleanup && state_ != State::Idle) {
        enterEnded(notice_ == Notice::Unavailable ? Notice::None : notice_);
        return;
      }
      break;
    case BatchState::Built:
      if (state_ == State::Building || state_ == State::Preparing || state_ == State::Summary ||
          state_ == State::InstallingDependencies || state_ == State::Unknown) {
        enterBuilt(Notice::None);
        return;
      }
      break;
    case BatchState::Building:
      if (state_ == State::Building) {
        attachCurrent();
        break;
      }
      if (state_ == State::Preparing || state_ == State::Summary || state_ == State::InstallingDependencies ||
          state_ == State::Unknown) {
        enterBuilding();
        return;
      }
      break;
    case BatchState::Reviewing:
      if (state_ == State::Preparing) {
        const auto first = std::ranges::find(batch_.members, MemberState::Pending, &MemberSummary::state);
        if (first == batch_.members.end()) {
          changeState(State::Summary);
        } else {
          enterReview(static_cast<std::size_t>(first - batch_.members.begin()));
        }
        return;
      }
      break;
    case BatchState::Created:
    case BatchState::Planning:
    case BatchState::AwaitingDependencies:
    case BatchState::Installing:
      break;
  }
  notify();
}

void BatchFlow::refresh() {
  batches_.get(batch_.id, guarded<BatchGetReply>([this](Reply<BatchGetReply> reply) {
                 if (!reply) {
                   failCall(reply.error());
                   return;
                 }
                 if (reply->result.ok() && reply->batch.id == batch_.id) {
                   adopt(reply->batch);
                 }
               }));
}

void BatchFlow::onAvailability(bool available) {
  if (!available && active()) {
    notice_ = Notice::Unavailable;
  }
  notify();
  if (available) {
    reattach();
  }
}

void BatchFlow::onLogLine(const BuildLogEvent& event) {
  if (!attached_build_.empty() && event.build == attached_build_ && log_line_) {
    log_line_(event.line);
  }
}

void BatchFlow::reattach() {
  const auto recovery = ++recovery_;
  batches_.list(guarded<std::vector<BatchSummary>>([this, recovery](Reply<std::vector<BatchSummary>> batches) {
    if (!batches || recovery != recovery_) {
      return;
    }
    if (!batch_.id.empty()) {
      const auto ours = std::ranges::find(*batches, batch_.id, &BatchSummary::id);
      if (ours != batches->end()) {
        resume(*ours);
      } else {
        recoverFollowed();
      }
      return;
    }
    if (state_ != State::Idle) {
      return;
    }
    pending_cleanup_.clear();
    for (const auto& batch : *batches) {
      if (batch.state != BatchState::Ended) {
        pending_cleanup_.clear();
        resume(batch);
        return;
      }
      if (!batch.build_only.empty() &&
          std::ranges::find(pending_cleanup_, batch.id, &BatchSummary::id) == pending_cleanup_.end()) {
        pending_cleanup_.push_back(batch);
      }
    }
    nextCleanup();
  }));
}

void BatchFlow::recoverFollowed() {
  batches_.get(batch_.id, guarded<BatchGetReply>([this, recovery = recovery_](Reply<BatchGetReply> reply) {
                 if (recovery != recovery_) {
                   return;
                 }
                 if (!reply) {
                   failCall(reply.error());
                   return;
                 }
                 if (!reply->result.ok() || reply->batch.id != batch_.id) {
                   reset();
                   changeState(State::Ended, Notice::Unavailable);
                   return;
                 }
                 resume(reply->batch);
               }));
}

void BatchFlow::nextCleanup() {
  if (pending_cleanup_.empty()) {
    return;
  }
  auto candidate = std::move(pending_cleanup_.front());
  pending_cleanup_.erase(pending_cleanup_.begin());
  const auto batchId = candidate.id;
  batches_.cleanup(batchId,
                   guarded<std::vector<std::string>>([this, recovery = recovery_, candidate = std::move(candidate)](
                                                         Reply<std::vector<std::string>> names) {
                     if (recovery != recovery_ || (state_ != State::Idle && state_ != State::Ended)) {
                       return;
                     }
                     if (!names || names->empty()) {
                       nextCleanup();
                       return;
                     }
                     batch_ = candidate;
                     ended_offered_ = true;
                     cleanup_ = std::move(*names);
                     changeState(State::Cleanup);
                   }));
}

void BatchFlow::resume(const BatchSummary& batch) {
  const bool following = batch_.id == batch.id && state_ != State::Idle;
  batch_ = batch;
  switch (batch.state) {
    case BatchState::Created:
      if (!following) {
        showNotice();
      }
      return;
    case BatchState::Planning:
      changeState(State::Preparing);
      return;
    case BatchState::Reviewing:
      if (!following || state_ == State::Preparing || state_ == State::Unknown) {
        changeState(State::Preparing);
        follow();
      } else {
        notify();
      }
      return;
    case BatchState::AwaitingDependencies:
      if (state_ != State::InstallingDependencies) {
        recoverMissing();
      }
      return;
    case BatchState::Building:
      if (state_ != State::Building) {
        enterBuilding();
      } else {
        attachCurrent();
      }
      return;
    case BatchState::Built:
      if (state_ != State::Built && state_ != State::Staging && state_ != State::Installing) {
        enterBuilt(Notice::None);
      }
      return;
    case BatchState::Installing:
      if (state_ != State::Staging && state_ != State::Installing) {
        changeState(State::Unknown);  // the helper plan of another GUI: its outcome is not known here
      }
      return;
    case BatchState::Ended:
      if (state_ != State::Ended && state_ != State::Cleanup) {
        enterEnded(Notice::None);
      }
      return;
  }
}

// ---- Checklist, toolchain and notice ----

bool BatchFlow::open() {
  if (active() || state_ == State::LoadingCandidates || state_ == State::Beginning || state_ == State::ToolchainOffer ||
      state_ == State::Notice || state_ == State::Cleanup) {
    return false;
  }
  reset();
  changeState(State::LoadingCandidates);
  batches_.listCandidates(guarded<std::vector<CandidateSummary>>([this](Reply<std::vector<CandidateSummary>> rows) {
    if (!rows) {
      failCall(rows.error());
      return;
    }
    candidates_ = std::move(*rows);
    changeState(State::Checklist);
  }));
  return true;
}

void BatchFlow::start(const std::vector<std::string>& pkgbases) {
  if (state_ != State::Checklist || pkgbases.empty()) {
    return;
  }
  result_ = {};
  changeState(State::Beginning);
  batches_.begin(pkgbases,
                 guarded<BatchBeginReply>([this](Reply<BatchBeginReply> reply) { onBegun(std::move(reply)); }));
}

void BatchFlow::onBegun(Reply<BatchBeginReply> reply) {
  if (!reply) {
    failCall(reply.error());
    return;
  }
  if (!reply->result.ok()) {
    result_ = reply->result;  // shown on the checklist
    changeState(State::Checklist, Notice::Refused);
    return;
  }
  batch_.id = reply->batch;
  batch_.state = BatchState::Created;
  toolchain_ = std::move(reply->toolchain_missing);
  if (toolchain_.empty()) {
    showNotice();
  } else {
    changeState(State::ToolchainOffer);  // once for the batch (REQ-F-013)
  }
  refresh();
}

void BatchFlow::installToolchain() {
  if (state_ != State::ToolchainOffer || plan_open_) {
    return;
  }
  // Explicit reason: the toolchain is never offered for cleanup.
  const PlanRequest request{.action = PlanAction::Install, .names = toolchain_, .reason = {}, .local = {}};
  const bool opened = submitPlan(request, HelperPlanPurpose::Toolchain, [this](HelperPlanEnd end) {
    if (state_ != State::ToolchainOffer) {
      return;
    }
    if (end == HelperPlanEnd::Succeeded) {
      showNotice();
    } else if (end == HelperPlanEnd::Dismissed) {
      endBatch(BatchEndReason::ToolchainDeclined, Notice::None);
    } else {
      endBatch(BatchEndReason::ToolchainFailed, Notice::ToolchainFailed);  // REQ-F-014
    }
  });
  if (!opened) {
    endBatch(BatchEndReason::ToolchainFailed, Notice::ToolchainFailed);
  }
}

void BatchFlow::declineToolchain() {
  if (state_ == State::ToolchainOffer) {
    endBatch(BatchEndReason::ToolchainDeclined, Notice::None);
  }
}

void BatchFlow::endBatch(BatchEndReason reason, Notice notice) {
  batches_.end(batch_.id, reason, guarded<BuildResult>([this, notice](const Reply<BuildResult>& reply) {
                 if (!reply) {
                   failCall(reply.error());
                   return;
                 }
                 batch_.state = BatchState::Ended;
                 enterEnded(notice);
                 refresh();
               }));
}

void BatchFlow::showNotice() {
  notice_text_ = trust_notice_ ? trust_notice_() : std::string();  // REQ-F-023: before the first review
  changeState(State::Notice);
}

void BatchFlow::continueAfterNotice() {
  if (state_ != State::Notice) {
    return;
  }
  changeState(State::Preparing);
  batches_.plan(batch_.id, guarded<BuildResult>([this](Reply<BuildResult> reply) {
                  if (!reply) {
                    failCall(reply.error());
                    return;
                  }
                  if (!reply->ok()) {
                    result_ = std::move(*reply);
                    batches_.cancel(batch_.id, [](const Reply<BuildResult>&) {});
                    enterEnded(Notice::Refused);
                    return;
                  }
                  refresh();  // the progress arrives through BatchChanged
                }));
}

// ---- Review ----

bool BatchFlow::reviewable(std::size_t index) const {
  if (index >= batch_.members.size()) {
    return false;
  }
  const MemberState state = batch_.members[index].state;
  return state == MemberState::Pending || state == MemberState::Approved || state == MemberState::Dropped;
}

// REQ-F-015: the counter counts the members that remain in the batch (pending and approved) and the one shown.
bool BatchFlow::counted(std::size_t index) const {
  if (index >= batch_.members.size()) {
    return false;
  }
  const MemberState state = batch_.members[index].state;
  return state == MemberState::Pending || state == MemberState::Approved ||
         (index == review_index_ && reviewable(index));
}

const MemberSummary* BatchFlow::reviewed() const {
  if (state_ != State::Reviewing || review_index_ >= batch_.members.size()) {
    return nullptr;
  }
  return &batch_.members[review_index_];
}

std::size_t BatchFlow::reviewPosition() const {
  std::size_t position = 0;
  for (std::size_t index = 0; index <= review_index_ && index < batch_.members.size(); ++index) {
    position += counted(index) ? 1 : 0;
  }
  return position;
}

std::size_t BatchFlow::reviewCount() const {
  std::size_t count = 0;
  for (std::size_t index = 0; index < batch_.members.size(); ++index) {
    count += counted(index) ? 1 : 0;
  }
  return count;
}

MemberSummary* BatchFlow::member(const std::string& pkgbase) {
  const auto found = std::ranges::find(batch_.members, pkgbase, &MemberSummary::pkgbase);
  return found == batch_.members.end() ? nullptr : &*found;
}

bool BatchFlow::canApprove() const {
  return state_ == State::Reviewing && review_loaded_ && !review_files_.empty() && !review_text_loading_ &&
         !review_text_failed_ && !review_plan_.summary.commit.empty();
}

void BatchFlow::enterReview(std::size_t index) {
  if (!reviewable(index)) {
    return;  // the service ends a batch with nothing to review
  }
  review_index_ = index;
  changeState(State::Reviewing);
  loadReview();
}

// The 4b review over the member's build: the plan before the files, the text on demand (REQ-F-016). Each read is a
// review action for the batch's idle timer.
void BatchFlow::loadReview() {
  const MemberSummary* shown = reviewed();
  if (shown == nullptr) {
    return;
  }
  ++review_request_;
  review_loaded_ = false;
  review_plan_ = {};
  review_files_.clear();
  review_text_.reset();
  review_text_loading_ = false;
  review_text_failed_ = false;
  notify();
  const auto build = shown->build;
  const auto request = review_request_;
  builds_.reviewPlan(build, guarded<BuildPlanReply>([this, build, request](Reply<BuildPlanReply> plan) {
                       if (request != review_request_ || state_ != State::Reviewing) {
                         return;
                       }
                       if (!plan) {
                         failCall(plan.error());
                         return;
                       }
                       if (!plan->result.ok()) {
                         refuse(plan->result);
                         return;
                       }
                       review_plan_ = std::move(*plan);
                       builds_.reviewFiles(
                           build, guarded<BuildReviewFilesReply>([this, request](Reply<BuildReviewFilesReply> files) {
                             if (request != review_request_ || state_ != State::Reviewing) {
                               return;
                             }
                             if (!files) {
                               failCall(files.error());
                               return;
                             }
                             if (!files->result.ok()) {
                               refuse(files->result);
                               return;
                             }
                             review_files_ = std::move(files->files);
                             review_loaded_ = true;
                             notify();
                           }));
                     }));
}

void BatchFlow::clearReviewText() {
  ++review_request_;
  review_text_.reset();
  review_text_loading_ = false;
  review_text_failed_ = false;
  notify();
}

void BatchFlow::loadReviewText(std::uint32_t index, bool diff) {
  const MemberSummary* shown = reviewed();
  if (shown == nullptr || !review_loaded_) {
    return;
  }
  const auto request = ++review_request_;
  review_text_.reset();
  review_text_loading_ = true;
  review_text_failed_ = false;
  notify();
  builds_.reviewText(shown->build, index, diff,
                     guarded<BuildReviewTextReply>([this, request](Reply<BuildReviewTextReply> text) {
                       if (request != review_request_ || state_ != State::Reviewing) {
                         return;
                       }
                       review_text_loading_ = false;
                       review_text_failed_ = !text || !text->result.ok();
                       if (!review_text_failed_) {
                         review_text_ = std::move(*text);
                       }
                       notify();
                     }));
}

void BatchFlow::approve() {
  if (canApprove()) {
    decide(MemberDecision::Approve);
  }
}

void BatchFlow::drop() {
  if (state_ == State::Reviewing && reviewed() != nullptr) {
    decide(MemberDecision::Drop);
  }
}

// REQ-F-017, REQ-F-018: the service writes the approval before it answers; only then the next member is shown.
void BatchFlow::decide(MemberDecision decision) {
  const std::string pkgbase = reviewed()->pkgbase;
  const std::string commit = decision == MemberDecision::Approve ? review_plan_.summary.commit : std::string();
  batches_.decide(
      batch_.id, pkgbase, decision, commit, guarded<BuildResult>([this, pkgbase, decision](Reply<BuildResult> reply) {
        if (state_ != State::Reviewing) {
          return;
        }
        if (!reply) {
          failCall(reply.error());
          return;
        }
        if (!reply->ok()) {
          refuse(std::move(*reply));
          return;
        }
        if (MemberSummary* decided = member(pkgbase)) {
          decided->state = decision == MemberDecision::Approve ? MemberState::Approved : MemberState::Dropped;
        }
        advance();
      }));
}

// The next undecided member after the shown one, then any undecided one, then the summary.
void BatchFlow::advance() {
  const auto pending = [this](std::size_t index) { return batch_.members[index].state == MemberState::Pending; };
  for (std::size_t index = review_index_ + 1; index < batch_.members.size(); ++index) {
    if (pending(index)) {
      enterReview(index);
      return;
    }
  }
  for (std::size_t index = 0; index < batch_.members.size(); ++index) {
    if (pending(index)) {
      enterReview(index);
      return;
    }
  }
  changeState(State::Summary);
}

void BatchFlow::back() {
  if (state_ == State::Summary) {
    for (std::size_t index = batch_.members.size(); index > 0; --index) {
      if (reviewable(index - 1)) {
        enterReview(index - 1);
        return;
      }
    }
    return;
  }
  if (state_ != State::Reviewing) {
    return;
  }
  for (std::size_t index = review_index_; index > 0; --index) {
    if (reviewable(index - 1)) {
      enterReview(index - 1);  // REQ-F-019: shown with its present state
      return;
    }
  }
}

void BatchFlow::next() {
  if (state_ != State::Reviewing) {
    return;
  }
  for (std::size_t index = review_index_ + 1; index < batch_.members.size(); ++index) {
    if (reviewable(index)) {
      enterReview(index);
      return;
    }
  }
  const bool decided = std::ranges::none_of(
      batch_.members, [](const MemberSummary& shown) { return shown.state == MemberState::Pending; });
  if (decided) {
    changeState(State::Summary);
  }
}

// ---- Summary and plan (a) ----

void BatchFlow::continueAfterSummary() {
  if (state_ != State::Summary) {
    return;
  }
  batches_.continueReview(batch_.id, guarded<BatchContinueReply>([this](Reply<BatchContinueReply> reply) {
                            if (state_ != State::Summary) {
                              return;
                            }
                            if (!reply) {
                              failCall(reply.error());
                              return;
                            }
                            if (!reply->result.ok()) {
                              refuse(reply->result);
                              return;
                            }
                            missing_ = std::move(reply->missing);
                            if (missing_.empty()) {
                              refresh();  // the builds start (REQ-F-027) or the batch ended (REQ-F-021)
                              return;
                            }
                            installDependencies();
                          }));
}

// REQ-F-024: one plan (a) with the union of the missing official dependencies, as dependencies. An older helper has
// no such option; the plan then installs them explicitly and says so (4b D-10).
void BatchFlow::installDependencies() {
  const bool dependency_reason = helper_.localInstallAvailable();
  PlanRequest request{
      .action = PlanAction::Install,
      .names = {},
      .reason = dependency_reason ? InstallReason::Dependency : InstallReason::Explicit,
      .local = {},
  };
  request.names.reserve(missing_.size());
  for (const MissingDependency& missing : missing_) {
    request.names.push_back(missing.name);
  }
  changeState(State::InstallingDependencies, dependency_reason ? Notice::None : Notice::DependenciesExplicit);
  const bool opened = submitPlan(request, HelperPlanPurpose::Dependencies, [this](HelperPlanEnd end) {
    if (state_ != State::InstallingDependencies) {
      return;
    }
    if (end == HelperPlanEnd::Succeeded) {
      startBuilds();
    } else if (end == HelperPlanEnd::Dismissed) {
      endBatch(BatchEndReason::DependenciesDeclined, Notice::DependenciesFailed);
    } else {
      endBatch(BatchEndReason::DependenciesFailed, Notice::DependenciesFailed);  // REQ-F-026
    }
  });
  if (!opened) {
    endBatch(BatchEndReason::DependenciesFailed, Notice::DependenciesFailed);
  }
}

// A GUI that reattaches to a batch waiting for plan (a) reads the approved members' plans again.
void BatchFlow::recoverMissing() {
  changeState(State::InstallingDependencies);
  missing_.clear();
  auto names = std::make_shared<std::map<std::string, std::vector<std::string>>>();
  auto remaining = std::make_shared<std::size_t>(0);
  std::vector<MemberSummary> approved;
  for (const MemberSummary& shown : batch_.members) {
    if (shown.state == MemberState::Approved) {
      approved.push_back(shown);
    }
  }
  *remaining = approved.size();
  if (approved.empty()) {
    refresh();
    return;
  }
  for (const MemberSummary& shown : approved) {
    builds_.reviewPlan(shown.build, guarded<BuildPlanReply>([this, names, remaining,
                                                             pkgbase = shown.pkgbase](Reply<BuildPlanReply> plan) {
                         if (plan && plan->result.ok()) {
                           for (const std::string& name : plan->missing_official) {
                             (*names)[name].push_back(pkgbase);
                           }
                         }
                         if (--*remaining > 0 || state_ != State::InstallingDependencies) {
                           return;
                         }
                         for (auto& [name, members] : *names) {
                           missing_.push_back(MissingDependency{.name = name, .members = std::move(members)});
                         }
                         if (missing_.empty()) {
                           startBuilds();
                         } else {
                           installDependencies();
                         }
                       }));
  }
}

void BatchFlow::startBuilds() {
  batches_.startBuilds(batch_.id, guarded<BuildResult>([this](Reply<BuildResult> reply) {
                         if (!reply) {
                           failCall(reply.error());
                           return;
                         }
                         if (!reply->ok()) {
                           result_ = std::move(*reply);
                           endBatch(BatchEndReason::DependenciesFailed, Notice::DependenciesFailed);
                           return;
                         }
                         refresh();
                       }));
}

// ---- Builds ----

void BatchFlow::enterBuilding() {
  changeState(State::Building);
  attachCurrent();
}

// REQ-F-033: the log of the member that builds now, from the earliest kept line.
void BatchFlow::attachCurrent() {
  const auto current = std::ranges::find(batch_.members, batch_.current, &MemberSummary::pkgbase);
  if (batch_.current.empty() || current == batch_.members.end() || current->build.empty() ||
      current->build == attached_build_) {
    notify();
    return;
  }
  attached_build_ = current->build;
  notify();
  refillLog(0);
}

void BatchFlow::refillLog(std::uint64_t after) {
  if (attached_build_.empty()) {
    return;
  }
  builds_.attach(attached_build_, after,
                 guarded<BuildAttachReply>([this, build = attached_build_](Reply<BuildAttachReply> reply) {
                   if (build == attached_build_ && reply && reply->result.ok() && log_refill_) {
                     log_refill_(*reply);
                   }
                 }));
}

void BatchFlow::skip() {
  if (state_ != State::Building) {
    return;
  }
  batches_.skip(batch_.id, guarded<BuildResult>([this](Reply<BuildResult> reply) {
                  if (!reply) {
                    failCall(reply.error());
                    return;
                  }
                  if (!reply->ok()) {
                    refuse(std::move(*reply));
                  }
                }));
}

void BatchFlow::requestCancel() {
  if (state_ == State::Building && !cancel_pending_) {
    cancel_pending_ = true;
    notify();
  }
}

void BatchFlow::keepBuilding() {
  if (cancel_pending_) {
    cancel_pending_ = false;
    notify();
  }
}

// REQ-F-036: sent only after the page's own confirmation.
void BatchFlow::confirmCancel() {
  if (state_ != State::Building || !cancel_pending_) {
    return;
  }
  cancel_pending_ = false;
  notify();
  batches_.cancel(batch_.id, guarded<BuildResult>([this](Reply<BuildResult> reply) {
                    if (!reply) {
                      failCall(reply.error());
                      return;
                    }
                    if (!reply->ok()) {
                      refuse(std::move(*reply));
                      return;
                    }
                    refresh();
                  }));
}

void BatchFlow::cancel() {
  const bool cancellable =
      state_ == State::Notice || state_ == State::Preparing || state_ == State::Reviewing || state_ == State::Summary;
  if (!cancellable || batch_.id.empty()) {
    return;
  }
  batches_.cancel(batch_.id, guarded<BuildResult>([this](Reply<BuildResult> reply) {
                    if (!reply) {
                      failCall(reply.error());
                      return;
                    }
                    if (!reply->ok()) {
                      refuse(std::move(*reply));
                      return;
                    }
                    refresh();
                  }));
}

// ---- Install ----

void BatchFlow::enterBuilt(Notice notice) {
  std::vector<std::string> built;
  for (const MemberSummary& shown : batch_.members) {
    if (shown.state == MemberState::Built) {
      built.push_back(shown.pkgbase);
    }
  }
  if (state_ != State::Built && state_ != State::Staging && state_ != State::Installing) {
    checked_ = std::move(built);  // every built member is checked when the step opens (REQ-F-040)
  } else {
    std::erase_if(checked_, [&](const std::string& pkgbase) { return !contains(built, pkgbase); });
  }
  if (helper_too_old_ && notice == Notice::None) {
    notice = Notice::OlderHelper;
  }
  changeState(State::Built, notice);
}

void BatchFlow::setChecked(const std::string& pkgbase, bool checked) {
  if (state_ != State::Built) {
    return;
  }
  const MemberSummary* shown = member(pkgbase);
  if (shown == nullptr || shown->state != MemberState::Built) {
    return;
  }
  if (checked && !contains(checked_, pkgbase)) {
    checked_.push_back(pkgbase);
    std::ranges::stable_sort(checked_, {}, [this](const std::string& name) {
      return std::ranges::find(batch_.members, name, &MemberSummary::pkgbase) - batch_.members.begin();
    });
  } else if (!checked) {
    std::erase(checked_, pkgbase);
  }
  notify();
}

void BatchFlow::uncheckFlagged() {
  if (state_ != State::Built) {
    return;
  }
  std::erase_if(checked_, [this](const std::string& pkgbase) { return contains(flagged_, pkgbase); });
  notify();
}

// REQ-F-041: Install stays disabled while a member that the helper named is checked.
bool BatchFlow::installEnabled() const {
  return state_ == State::Built && !checked_.empty() && !install_probe_ && !helper_too_old_ &&
         std::ranges::none_of(checked_, [this](const std::string& pkgbase) { return contains(flagged_, pkgbase); });
}

void BatchFlow::install() {
  if (!installEnabled()) {
    return;
  }
  install_probe_ = std::make_shared<Alive>();
  const std::weak_ptr<Alive> attempt = install_probe_;
  changeState(State::Built, Notice::CheckingHelper);
  helper_.probeLocalInstall(attempt, [this, attempt](holonight_packages_domain::VersionReply reply) {
    if (!attempt.expired()) {
      onInstallProbe(std::move(reply));
    }
  });
}

void BatchFlow::onInstallProbe(holonight_packages_domain::VersionReply reply) {
  install_probe_.reset();
  if (!reply) {
    changeState(State::Built, Notice::HelperProbeFailed);
    return;
  }
  if (*reply < kBatchHelperVersion) {
    helper_too_old_ = true;  // "Update the package helper to install batches"
    changeState(State::Built, Notice::OlderHelper);
    return;
  }
  changeState(State::Staging);
  batches_.beginInstall(batch_.id, checked_,
                        guarded<BuildBeginInstallReply>(
                            [this](Reply<BuildBeginInstallReply> reply) { onBeginInstall(std::move(reply)); }));
}

// REQ-F-038: every built file of the checked members in one PrepareLocalPlan, the batch id as its build id.
void BatchFlow::onBeginInstall(Reply<BuildBeginInstallReply> reply) {
  if (state_ != State::Staging) {
    return;
  }
  if (!reply) {
    if (reply.error() == PipelineFailure::Timeout) {
      endInstall(BatchInstallEnd::Unknown, Notice::OutcomeUnknown);
    } else {
      failCall(reply.error());
    }
    return;
  }
  if (!reply->result.ok()) {
    result_ = reply->result;
    enterBuilt(Notice::Refused);
    return;
  }
  LocalInstall local{.build = batch_.id, .packages = {}};
  PlanRequest request{.action = PlanAction::InstallLocal, .names = {}, .reason = {}, .local = {}};
  request.names.reserve(reply->files.size());
  local.packages.reserve(reply->files.size());
  for (auto& file : reply->files) {
    request.names.push_back(file.pkgname);
    local.packages.push_back(LocalPackage{
        .name = file.pkgname,
        .base = file.pkgbase,
        .version = file.version,
        .arch = file.arch,
        .sha256 = file.sha256,
        .staged = {},
        .descriptor = std::move(file.descriptor),
    });
  }
  request.local = std::move(local);
  const bool opened = submitPlan(request, HelperPlanPurpose::LocalInstall, [this](HelperPlanEnd end) {
    if (state_ == State::Installing) {
      onInstallEnded(end);
    }
  });
  if (!opened) {
    endInstall(BatchInstallEnd::Busy, Notice::HelperBusy);
    return;
  }
  changeState(State::Installing);
}

// DESIGN 5.4 step 8.
void BatchFlow::onInstallEnded(HelperPlanEnd end) {
  switch (end) {
    case HelperPlanEnd::Succeeded:
      endInstall(BatchInstallEnd::Installed, Notice::None);
      return;
    case HelperPlanEnd::Dismissed:
      endInstall(BatchInstallEnd::Dismissed, Notice::InstallDismissed);
      return;
    case HelperPlanEnd::Busy:
      endInstall(BatchInstallEnd::Busy, Notice::HelperBusy);
      return;
    case HelperPlanEnd::NotAuthorized:
      endInstall(BatchInstallEnd::NotAuthorized, Notice::NotAuthorized);
      return;
    case HelperPlanEnd::Refused:
    case HelperPlanEnd::Failed:
      if (flagRejection()) {
        endInstall(BatchInstallEnd::Refused, Notice::InstallRejected);
      } else {
        endInstall(BatchInstallEnd::Failed, Notice::InstallFailed);
      }
      return;
    case HelperPlanEnd::HelperUnavailable:
      endInstall(BatchInstallEnd::Failed, Notice::InstallFailed);
      return;
    case HelperPlanEnd::Unknown:
      endInstall(BatchInstallEnd::Unknown, Notice::OutcomeUnknown);
      return;
  }
}

// A rejection names packages of the checked members: those members are flagged for the user to uncheck (REQ-F-041).
bool BatchFlow::flagRejection() {
  const auto failure = helper_.lastFailure();
  if (!failure || !rejectionCode(failure->code)) {
    return false;
  }
  std::vector<std::string> members;
  std::vector<std::string> names;
  for (const std::string& pkgbase : checked_) {
    const MemberSummary* shown = member(pkgbase);
    if (shown == nullptr) {
      continue;
    }
    for (const std::string& name : shown->pkgnames) {
      if (contains(failure->names, name)) {
        names.push_back(name);
        if (!contains(members, pkgbase)) {
          members.push_back(pkgbase);
        }
      }
    }
  }
  if (members.empty()) {
    return false;
  }
  flagged_ = std::move(members);
  flagged_names_ = std::move(names);
  return true;
}

void BatchFlow::endInstall(BatchInstallEnd end, Notice notice) {
  batches_.endInstall(batch_.id, end, guarded<BuildResult>([this, end, notice](const Reply<BuildResult>& reply) {
                        if (!reply) {
                          failCall(reply.error());
                          return;
                        }
                        if (!reply->ok()) {
                          result_ = *reply;
                          changeState(State::Unknown, Notice::Refused);
                          return;
                        }
                        const bool back_to_built = end == BatchInstallEnd::Dismissed || end == BatchInstallEnd::Busy ||
                                                   end == BatchInstallEnd::Refused;
                        if (back_to_built) {
                          batch_.state = BatchState::Built;
                          for (MemberSummary& shown : batch_.members) {
                            if (shown.state == MemberState::Installing) {
                              shown.state = MemberState::Built;
                            }
                          }
                          enterBuilt(notice);
                        } else {
                          batch_.state = BatchState::Ended;
                          enterEnded(notice);
                        }
                        refresh();
                      }));
}

void BatchFlow::discard() {
  if (state_ != State::Built) {
    return;
  }
  batches_.discard(batch_.id, guarded<BuildResult>([this](Reply<BuildResult> reply) {
                     if (!reply) {
                       failCall(reply.error());
                       return;
                     }
                     if (!reply->ok()) {
                       refuse(std::move(*reply));
                       return;
                     }
                     batch_.state = BatchState::Ended;
                     enterEnded(Notice::None);
                     refresh();
                   }));
}

// ---- End and cleanup ----

void BatchFlow::enterEnded(Notice notice) {
  attached_build_.clear();
  if (state_ == State::Cleanup) {
    return;  // the offer stays until it is answered
  }
  changeState(State::Ended, notice);
  offerCleanup();
}

// REQ-F-043: one remove plan for the batch's build-only packages; nothing is removed before its confirmation.
void BatchFlow::offerCleanup() {
  if (ended_offered_ || batch_.id.empty()) {
    return;
  }
  ended_offered_ = true;
  batches_.cleanup(batch_.id, guarded<std::vector<std::string>>([this](Reply<std::vector<std::string>> names) {
                     if (!names || names->empty() || state_ != State::Ended) {
                       return;
                     }
                     cleanup_ = std::move(*names);
                     changeState(State::Cleanup, notice_);
                   }));
}

void BatchFlow::removeBuildOnly() {
  if (state_ != State::Cleanup || plan_open_) {
    return;
  }
  const PlanRequest request{.action = PlanAction::Remove, .names = cleanup_, .reason = {}, .local = {}};
  const bool opened = submitPlan(request, HelperPlanPurpose::Cleanup, [this, batchId = batch_.id](HelperPlanEnd end) {
    if (state_ == State::Cleanup && batch_.id == batchId && end == HelperPlanEnd::Succeeded) {
      dismissCleanup();
    }
  });
  if (!opened) {
    changeState(State::Cleanup, Notice::HelperBusy);
  } else if (notice_ == Notice::HelperBusy) {
    changeState(State::Cleanup);
  }
}

void BatchFlow::dismissCleanup() {
  if (state_ != State::Cleanup) {
    return;
  }
  batches_.dismissCleanup(batch_.id, [](const Reply<void>&) {});
  cleanup_.clear();
  changeState(State::Ended, notice_);
  nextCleanup();
}

// Closing the dialog before the builds ends the batch and approves nothing; once the builds run, the batch goes on in
// the service and the dialog only hides (REQ-F-033).
void BatchFlow::close() {
  if (state_ == State::ToolchainOffer) {
    declineToolchain();
    return;
  }
  if (state_ == State::Notice || state_ == State::Preparing || state_ == State::Reviewing || state_ == State::Summary) {
    cancel();
    return;
  }
  if (active() || state_ == State::Idle || state_ == State::LoadingCandidates || state_ == State::Beginning) {
    return;
  }
  if (state_ == State::Cleanup) {
    if (!pending_cleanup_.empty()) {
      dismissCleanup();
      return;
    }
    dismissCleanup();
  }
  reset();
  notify();
}

}  // namespace holonight_packages_application
