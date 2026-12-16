#include "holonight_packages_application/build_flow.h"

#include <algorithm>
#include <utility>

namespace holonight_packages_application {

using holonight_packages_domain::BuildArtifactsReply;
using holonight_packages_domain::BuildAttachReply;
using holonight_packages_domain::BuildBeginInstallReply;
using holonight_packages_domain::BuildKind;
using holonight_packages_domain::BuildLogEvent;
using holonight_packages_domain::BuildPlanReply;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildResult;
using holonight_packages_domain::BuildReviewFilesReply;
using holonight_packages_domain::BuildReviewTextReply;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::BuildStateChange;
using holonight_packages_domain::BuildSummary;
using holonight_packages_domain::InstallOutcome;
using holonight_packages_domain::LocalInstall;
using holonight_packages_domain::LocalPackage;
using holonight_packages_domain::PipelineFailure;
using holonight_packages_domain::PlanAction;
using holonight_packages_domain::PlanRequest;

HelperPlans::~HelperPlans() = default;

namespace {

bool contains(const std::vector<std::string>& names, const std::string& name) {
  return std::ranges::find(names, name) != names.end();
}

// A build the indicator shows and the flow takes over after a restart of the GUI or the service (REQ-F-038).
bool resumable(BuildState state) {
  return state == BuildState::Planning || state == BuildState::Reviewing || state == BuildState::Building ||
         state == BuildState::Ready || state == BuildState::Installing;
}

}  // namespace

BuildFlow::BuildFlow(holonight_packages_domain::BuildPipelinePort& pipeline, HelperPlans& helper,
                     std::function<std::string()> trust_notice)
    : pipeline_(pipeline), helper_(helper), trust_notice_(std::move(trust_notice)) {
  const std::weak_ptr<Alive> alive = alive_;
  listener_ = pipeline_.listen({
      .state_changed =
          [this, alive](const BuildStateChange& change) {
            if (!alive.expired()) {
              onStateChange(change);
            }
          },
      .log_line =
          [this, alive](const BuildLogEvent& event) {
            if (!alive.expired()) {
              onLogLine(event);
            }
          },
      .availability_changed =
          [this, alive](bool available) {
            if (!alive.expired()) {
              onAvailability(available);
            }
          },
  });
}

BuildFlow::~BuildFlow() { pipeline_.unlisten(listener_); }

template <typename T>
holonight_packages_domain::BuildPipelinePort::Done<T> BuildFlow::guarded(std::function<void(Reply<T>)> handler) {
  return [this, alive = std::weak_ptr<Alive>(alive_), generation = generation_,
          handler = std::move(handler)](Reply<T> reply) {
    if (!alive.expired() && generation == generation_) {
      handler(std::move(reply));
    }
  };
}

void BuildFlow::setObserver(std::function<void()> changed) { observer_ = std::move(changed); }

void BuildFlow::setLogObserver(std::function<void(const holonight_packages_domain::BuildLogLine& line)> line,
                               std::function<void(const BuildAttachReply& reply)> refill) {
  log_line_ = std::move(line);
  log_refill_ = std::move(refill);
}

void BuildFlow::notify() {
  if (observer_) {
    observer_();
  }
}

void BuildFlow::changeState(State next, Notice notice) {
  if (next != State::ConfirmingInstall) {
    install_probe_.reset();
  }
  state_ = next;
  notice_ = notice;
  notify();
}

void BuildFlow::reset() {
  install_probe_.reset();
  ++generation_;  // replies of the previous build are ignored
  state_ = State::Idle;
  notice_ = Notice::None;
  pkgname_.clear();
  intent_ = BuildKind::Install;
  toolchain_.clear();
  notice_text_.clear();
  result_ = {};
  summary_ = {};
  helper_idle_ = false;
  planned_ = {};
  review_files_.clear();
  review_text_.reset();
  review_text_loading_ = false;
  review_text_failed_ = false;
  outputs_.clear();
  selected_.clear();
  cleanup_.clear();
  ended_ = State::Idle;
}

bool BuildFlow::active() const noexcept {
  switch (state_) {
    case State::Planning:
    case State::Reviewing:
    case State::Approved:
    case State::InstallingDependencies:
    case State::Building:
    case State::Ready:
    case State::ConfirmingInstall:
    case State::Staging:
    case State::Installing:
      return true;
    default:
      return false;
  }
}

bool BuildFlow::outcomeUnknown() const { return summary_.reason == BuildReason::InstallOutcomeUnknown; }

void BuildFlow::setHelperIdle(bool idle) {
  if (helper_idle_ != idle) {
    helper_idle_ = idle;
    notify();
  }
}

bool BuildFlow::installAvailable() const { return !helper_.localInstallUnsupported() && !install_probe_; }

void BuildFlow::failCall(PipelineFailure failure) {
  if (failure == PipelineFailure::Timeout) {
    changeState(State::Unknown);  // REQ-NF-002: not a failure
    return;
  }
  changeState(State::Failed, Notice::Unavailable);
}

void BuildFlow::adoptSummary(const BuildSummary& summary) {
  summary_ = summary;
  if (pkgname_.empty()) {
    pkgname_ = summary.pkgname;
    intent_ = summary.kind;
  }
}

// Step 1: the toolchain (REQ-F-024), then the trust notice (REQ-F-022).
bool BuildFlow::begin(const std::string& pkgname, BuildKind intent) {
  if (active() || state_ == State::CheckingToolchain || state_ == State::ToolchainOffer || state_ == State::Notice ||
      state_ == State::Cleanup) {
    return false;
  }
  reset();
  pkgname_ = pkgname;
  intent_ = intent;
  checkToolchain();
  return true;
}

void BuildFlow::checkToolchain() {
  changeState(State::CheckingToolchain);
  pipeline_.checkToolchain(guarded<std::vector<std::string>>([this](Reply<std::vector<std::string>> missing) {
    if (!missing) {
      failCall(missing.error());
      return;
    }
    if (missing->empty()) {
      showNotice();
      return;
    }
    toolchain_ = std::move(*missing);
    changeState(State::ToolchainOffer);
  }));
}

void BuildFlow::installToolchain() {
  if (state_ != State::ToolchainOffer) {
    return;
  }
  // Explicit reason: the toolchain is never removed by the cleanup offer.
  const PlanRequest request{.action = PlanAction::Install, .names = toolchain_, .reason = {}, .local = {}};
  const int generation = generation_;
  (void)helper_.requestPlan(request, HelperPlanPurpose::Toolchain,
                            [this, alive = std::weak_ptr<Alive>(alive_), generation](HelperPlanEnd end) {
                              if (alive.expired() || generation != generation_) {
                                return;
                              }
                              if (end == HelperPlanEnd::Succeeded) {
                                checkToolchain();
                              } else if (end == HelperPlanEnd::Dismissed) {
                                reset();
                                notify();
                              } else {
                                changeState(State::Failed, Notice::ToolchainFailed);
                              }
                            });
}

void BuildFlow::showNotice() {
  notice_text_ = trust_notice_ ? trust_notice_() : std::string();
  changeState(State::Notice);
}

void BuildFlow::continueAfterNotice() {
  if (state_ != State::Notice) {
    return;
  }
  changeState(State::Planning);
  pipeline_.plan(pkgname_, intent_,
                 guarded<BuildPlanReply>([this](Reply<BuildPlanReply> reply) { onPlanned(std::move(reply)); }));
}

void BuildFlow::onPlanned(Reply<BuildPlanReply> reply) {
  if (state_ != State::Planning && state_ != State::Reviewing) {
    return;  // cancelled meanwhile
  }
  if (!reply) {
    failCall(reply.error());
    return;
  }
  planned_ = std::move(*reply);
  result_ = planned_.result;
  if (!planned_.summary.id.empty()) {
    adoptSummary(planned_.summary);
  }
  if (!result_.ok()) {
    changeState(State::Refused);
    return;
  }
  changeState(State::Reviewing);
  loadReviewFiles();
}

void BuildFlow::loadReviewFiles() {
  pipeline_.reviewFiles(summary_.id, guarded<BuildReviewFilesReply>([this](Reply<BuildReviewFilesReply> files) {
                          if (state_ != State::Reviewing) {
                            return;
                          }
                          if (!files) {
                            failCall(files.error());
                            return;
                          }
                          if (!files->result.ok()) {
                            result_ = files->result;
                            changeState(State::Refused);
                            return;
                          }
                          review_files_ = std::move(files->files);
                          notify();
                        }));
}

void BuildFlow::clearReviewText() {
  ++review_request_;
  review_text_.reset();
  review_text_loading_ = false;
  review_text_failed_ = false;
  notify();
}

void BuildFlow::loadReviewText(std::uint32_t index, bool diff) {
  if (state_ != State::Reviewing) {
    return;
  }
  const auto request = ++review_request_;
  review_text_.reset();
  review_text_loading_ = true;
  review_text_failed_ = false;
  notify();
  pipeline_.reviewText(
      summary_.id, index, diff,
      guarded<BuildReviewTextReply>([this, request, build = summary_.id](Reply<BuildReviewTextReply> text) {
        if (request != review_request_ || build != summary_.id || state_ != State::Reviewing) {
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

// Step 3 (REQ-F-021): only this call approves; plan (a) runs only after its reply (REQ-F-011).
void BuildFlow::approve() {
  if (state_ != State::Reviewing || !canApprove()) {
    return;
  }
  pipeline_.approve(summary_.id, summary_.commit,
                    guarded<BuildResult>([this](Reply<BuildResult> reply) { onApproved(std::move(reply)); }));
}

void BuildFlow::onApproved(Reply<BuildResult> reply) {
  if (state_ != State::Reviewing) {
    return;
  }
  if (!reply) {
    failCall(reply.error());
    return;
  }
  if (!reply->ok()) {
    result_ = std::move(*reply);
    notify();
    return;
  }
  summary_.approved = true;
  changeState(State::Approved);
  if (planned_.missing_official.empty()) {
    startBuild();
    return;
  }
  // Plan (a): the missing official dependencies, marked as dependencies. An older helper has no such option; the
  // plan then installs them explicitly and says so (D-10, REQ-C-005).
  const bool dependency_reason = helper_.localInstallAvailable();
  const PlanRequest request{
      .action = PlanAction::Install,
      .names = planned_.missing_official,
      .reason = dependency_reason ? holonight_packages_domain::InstallReason::Dependency
                                  : holonight_packages_domain::InstallReason::Explicit,
      .local = {},
  };
  changeState(State::InstallingDependencies, dependency_reason ? Notice::None : Notice::DependenciesExplicit);
  const int generation = generation_;
  const bool opened = helper_.requestPlan(
      request, HelperPlanPurpose::Dependencies,
      [this, alive = std::weak_ptr<Alive>(alive_), generation](HelperPlanEnd end) {
        if (alive.expired() || generation != generation_ || state_ != State::InstallingDependencies) {
          return;
        }
        if (end == HelperPlanEnd::Succeeded) {
          startBuild();
          return;
        }
        // The unit is never started without its dependencies (REQ-F-011); the review is closed.
        pipeline_.cancel(summary_.id, [](const Reply<BuildResult>&) {});
        changeState(State::Failed, Notice::DependenciesFailed);
      });
  if (!opened) {
    pipeline_.cancel(summary_.id, [](const Reply<BuildResult>&) {});
    changeState(State::Failed, Notice::DependenciesFailed);
  }
}

void BuildFlow::startBuild() {
  changeState(State::Approved, notice_);
  pipeline_.start(summary_.id, guarded<BuildResult>([this](Reply<BuildResult> reply) { onStarted(std::move(reply)); }));
}

void BuildFlow::onStarted(Reply<BuildResult> reply) {
  if (state_ != State::Approved) {
    return;  // a StateChanged that arrived first already moved on
  }
  if (!reply) {
    failCall(reply.error());
    return;
  }
  if (!reply->ok()) {
    result_ = std::move(*reply);  // the record stays reviewing; closing the result cancels it
    changeState(State::Refused);
    return;
  }
  enterBuilding();
}

void BuildFlow::enterBuilding() {
  summary_.state = BuildState::Building;
  changeState(State::Building);
  refillLog(0);
}

void BuildFlow::refillLog(std::uint64_t after) {
  if (summary_.id.empty()) {
    return;
  }
  pipeline_.attach(summary_.id, after, guarded<BuildAttachReply>([this](Reply<BuildAttachReply> reply) {
                     if (reply && reply->result.ok() && log_refill_) {
                       log_refill_(*reply);
                     }
                   }));
}

void BuildFlow::onLogLine(const BuildLogEvent& event) {
  if (event.build == summary_.id && log_line_) {
    log_line_(event.line);
  }
}

void BuildFlow::onStateChange(const BuildStateChange& change) {
  // A cancel during planning needs the id before Plan's reply: the first planning record is this flow's.
  if (state_ == State::Planning && summary_.id.empty() && change.state == BuildState::Planning) {
    summary_.id = change.build;
  }
  if (change.build.empty() || change.build != summary_.id) {
    return;
  }
  summary_.state = change.state;
  summary_.reason = change.reason;
  summary_.reason_text = change.reason_text;
  switch (change.state) {
    case BuildState::Ready:
      if (state_ == State::Building || state_ == State::Approved ||
          (change.reason == BuildReason::InstallOutcomeUnknown &&
           (state_ == State::Unknown || state_ == State::Installing))) {
        enterReady(Notice::None);
      } else {
        notify();
      }
      return;
    case BuildState::Failed:
    case BuildState::Cancelled:
      if (state_ == State::Cleanup || state_ == State::Failed || state_ == State::Cancelled ||
          state_ == State::Installed || state_ == State::Idle) {
        notify();
        return;
      }
      result_ = {.reason = change.reason, .text = change.reason_text};
      enterEnded(change.state == BuildState::Failed ? State::Failed : State::Cancelled);
      return;
    default:
      notify();
      return;
  }
}

void BuildFlow::onAvailability(bool available) {
  if (!available && active()) {
    notice_ = Notice::Unavailable;
  }
  notify();
  if (available) {
    reattach();
  }
}

void BuildFlow::reattach() {
  pipeline_.list(guarded<std::vector<BuildSummary>>([this](Reply<std::vector<BuildSummary>> builds) {
    if (!builds) {
      return;
    }
    if (!summary_.id.empty()) {
      const auto ours = std::ranges::find(*builds, summary_.id, &BuildSummary::id);
      if (ours != builds->end()) {
        resume(*ours);
      }
      return;
    }
    if (state_ != State::Idle) {
      return;
    }
    const auto active = std::ranges::find_if(*builds, [](const BuildSummary& summary) {
      return resumable(summary.state) && summary.state != BuildState::Ready;
    });
    if (active != builds->end()) {
      resume(*active);
      return;
    }
    const auto ready = std::ranges::find(*builds, BuildState::Ready, &BuildSummary::state);
    if (ready != builds->end()) {
      resume(*ready);
      return;
    }
    std::ranges::sort(*builds, std::greater{}, &BuildSummary::ended_at);
    findRetained(std::move(*builds), 0);
  }));
}

void BuildFlow::findRetained(std::vector<BuildSummary> builds, std::size_t index) {
  if (state_ != State::Idle) {
    return;
  }
  if (index >= builds.size()) {
    retained_.reset();
    notify();
    return;
  }
  const auto build = builds[index].id;
  pipeline_.attach(
      build, 0,
      guarded<BuildAttachReply>([this, builds = std::move(builds), index](Reply<BuildAttachReply> log) mutable {
        if (state_ != State::Idle) {
          return;
        }
        if (log && log->result.ok() && !log->lines.empty()) {
          retained_ = std::move(builds[index]);
          notify();
          return;
        }
        findRetained(std::move(builds), index + 1);
      }));
}

void BuildFlow::openRetained() {
  if (!retained_ || state_ != State::Idle) {
    return;
  }
  adoptSummary(*retained_);
  result_ = {.reason = summary_.reason, .text = summary_.reason_text};
  State state = State::Failed;
  if (summary_.state == BuildState::Installed) {
    state = State::Installed;
  } else if (summary_.state == BuildState::Cancelled) {
    state = State::Cancelled;
  }
  changeState(state);
  refillLog(0);
}

void BuildFlow::resume(const BuildSummary& summary) {
  adoptSummary(summary);
  switch (summary.state) {
    case BuildState::Planning:
      changeState(State::Planning);
      return;
    case BuildState::Reviewing:
      review_files_.clear();
      ++review_request_;
      review_text_.reset();
      review_text_loading_ = false;
      review_text_failed_ = false;
      changeState(State::Reviewing);
      pipeline_.reviewPlan(summary_.id,
                           guarded<BuildPlanReply>([this, build = summary_.id](Reply<BuildPlanReply> plan) {
                             if (build == summary_.id && state_ == State::Reviewing) {
                               onPlanned(std::move(plan));
                             }
                           }));
      return;
    case BuildState::Building:
      enterBuilding();
      return;
    case BuildState::Ready:
      if (state_ != State::ConfirmingInstall && state_ != State::Staging) {
        enterReady(Notice::None);
      }
      return;
    case BuildState::Installing:
      changeState(State::Installing);
      return;
    case BuildState::Failed:
    case BuildState::Cancelled:
      if (active()) {
        result_ = {.reason = summary.reason, .text = summary.reason_text};
        enterEnded(summary.state == BuildState::Failed ? State::Failed : State::Cancelled);
      }
      return;
    case BuildState::Installed:
      if (active() || state_ == State::Unknown) {
        enterEnded(State::Installed);
      }
      return;
  }
}

// Step 6: the outputs; the service preselects the requested package, an update also its installed siblings
// (REQ-F-041, REQ-F-042).
void BuildFlow::enterReady(Notice notice) {
  if (outcomeUnknown()) {
    result_ = {.reason = summary_.reason, .text = summary_.reason_text};
  }

  changeState(State::Ready, helper_.localInstallUnsupported() ? Notice::OlderHelper : notice);
  refillLog(0);
  pipeline_.artifacts(summary_.id, guarded<BuildArtifactsReply>([this](Reply<BuildArtifactsReply> reply) {
                        if (!reply) {
                          failCall(reply.error());
                          return;
                        }
                        outputs_ = std::move(reply->outputs);
                        selected_.clear();
                        for (const auto& output : outputs_) {
                          if (output.preselected || (intent_ == BuildKind::Update && output.installed)) {
                            selected_.push_back(output.pkgname);
                          }
                        }
                        notify();
                      }));
}

void BuildFlow::chooseInstall() {
  if (state_ == State::Ready && retryAllowed() && installAvailable()) {
    changeState(State::ConfirmingInstall);
  }
}

void BuildFlow::setSelected(const std::string& pkgname, bool selected) {
  if (state_ != State::Ready && state_ != State::ConfirmingInstall) {
    return;
  }
  if (std::ranges::find(outputs_, pkgname, &holonight_packages_domain::BuildOutput::pkgname) == outputs_.end()) {
    return;
  }
  if (selected && !contains(selected_, pkgname)) {
    selected_.push_back(pkgname);
  } else if (!selected) {
    std::erase(selected_, pkgname);
  }
  notify();
}

void BuildFlow::cancelSelection() {
  if (state_ == State::ConfirmingInstall) {
    changeState(State::Ready,
                helper_.localInstallUnsupported() ? Notice::OlderHelper : Notice::None);  // no helper call (REQ-F-054)
  }
}

// Step 7: the descriptors of the selected files, then plan (b) with exactly those files (REQ-F-041, REQ-F-049).
void BuildFlow::install() {
  if (state_ != State::ConfirmingInstall || selected_.empty() || !installAvailable() || !retryAllowed()) {
    return;
  }
  install_probe_ = std::make_shared<Alive>();
  const std::weak_ptr<Alive> attempt = install_probe_;
  changeState(State::ConfirmingInstall, Notice::CheckingHelper);
  if (attempt.expired()) {
    return;
  }
  helper_.probeLocalInstall(attempt, [this, attempt](holonight_packages_domain::VersionReply reply) {
    if (!attempt.expired()) {
      onInstallProbe(std::move(reply));
    }
  });
}

void BuildFlow::onInstallProbe(holonight_packages_domain::VersionReply reply) {
  install_probe_.reset();
  if (!reply) {
    changeState(State::ConfirmingInstall, Notice::HelperProbeFailed);
    return;
  }
  if (*reply < 4) {
    changeState(State::ConfirmingInstall, Notice::OlderHelper);
    return;
  }
  if (!retryAllowed() || selected_.empty()) {
    changeState(State::ConfirmingInstall);
    return;
  }
  changeState(State::Staging);
  pipeline_.beginInstall(summary_.id, selected_,
                         guarded<BuildBeginInstallReply>(
                             [this](Reply<BuildBeginInstallReply> reply) { onBeginInstall(std::move(reply)); }));
}

void BuildFlow::onBeginInstall(Reply<BuildBeginInstallReply> reply) {
  if (state_ != State::Staging) {
    return;
  }
  if (!reply) {
    endInstall(InstallOutcome::Unknown, State::Unknown, Notice::None);
    return;
  }
  if (!reply->result.ok()) {
    result_ = reply->result;
    enterReady(Notice::InstallFailed);
    return;
  }
  LocalInstall local{.build = summary_.id, .packages = {}};
  PlanRequest request{.action = PlanAction::InstallLocal, .names = {}, .reason = {}, .local = {}};
  for (auto& file : reply->files) {
    if (!contains(selected_, file.pkgname)) {
      continue;  // only the selected files reach the helper
    }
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
  const int generation = generation_;
  const bool opened =
      helper_.requestPlan(request, HelperPlanPurpose::LocalInstall,
                          [this, alive = std::weak_ptr<Alive>(alive_), generation](HelperPlanEnd end) {
                            if (!alive.expired() && generation == generation_ && state_ == State::Staging) {
                              onInstallEnded(end);
                            }
                          });
  if (!opened) {
    endInstall(InstallOutcome::Refused, State::Ready, Notice::InstallFailed);
  }
}

// Step 9: every end but success keeps the artifact; Busy is not retried; a timeout is unknown.
void BuildFlow::onInstallEnded(HelperPlanEnd end) {
  switch (end) {
    case HelperPlanEnd::Succeeded:
      endInstall(InstallOutcome::Installed, State::Installed, Notice::None);
      return;
    case HelperPlanEnd::NotAuthorized:
      endInstall(InstallOutcome::NotAuthorized, State::Ready, Notice::NotAuthorized);
      return;
    case HelperPlanEnd::Busy:
      endInstall(InstallOutcome::Busy, State::Ready, Notice::HelperBusy);
      return;
    case HelperPlanEnd::Dismissed:
      endInstall(InstallOutcome::Refused, State::Ready, Notice::InstallDismissed);
      return;
    case HelperPlanEnd::Refused:
      endInstall(InstallOutcome::Refused, State::Ready, Notice::InstallFailed);
      return;
    case HelperPlanEnd::Failed:
    case HelperPlanEnd::HelperUnavailable:
      endInstall(InstallOutcome::Failed, State::Ready, Notice::InstallFailed);
      return;
    case HelperPlanEnd::Unknown:
      endInstall(InstallOutcome::Unknown, State::Unknown, Notice::None);
      return;
  }
}

void BuildFlow::endInstall(InstallOutcome outcome, State next, Notice notice) {
  if (next == State::Unknown) {
    changeState(State::Unknown);
  }
  pipeline_.endInstall(summary_.id, outcome,
                       guarded<BuildResult>([this, next, notice](const Reply<BuildResult>& reply) {
                         if (!reply) {
                           failCall(reply.error());
                           return;
                         }
                         if (!reply->ok()) {
                           result_ = *reply;
                           changeState(State::Unknown);
                           return;
                         }
                         if (next == State::Unknown) {
                           summary_.reason = BuildReason::InstallOutcomeUnknown;
                           enterReady(Notice::None);
                         } else if (next == State::Installed) {
                           summary_.state = BuildState::Installed;
                           enterEnded(State::Installed);
                         } else {
                           enterReady(notice);
                         }
                       }));
}

void BuildFlow::discard() {
  if (state_ != State::Ready && state_ != State::ConfirmingInstall) {
    return;
  }
  pipeline_.discard(summary_.id, guarded<BuildResult>([this](Reply<BuildResult> reply) {
                      if (!reply) {
                        failCall(reply.error());
                        return;
                      }
                      if (!reply->ok()) {
                        result_ = std::move(*reply);
                        notify();
                        return;
                      }
                      result_ = {};
                      enterEnded(State::Cancelled);
                    }));
}

// Closing the review, or the Cancel of a running build (REQ-F-021, REQ-F-045).
void BuildFlow::cancel() {
  const bool cancellable =
      state_ == State::Planning || state_ == State::Reviewing || state_ == State::Building || state_ == State::Approved;
  if (!cancellable) {
    return;
  }
  if (summary_.id.empty()) {
    reset();
    notify();
    return;
  }
  pipeline_.cancel(summary_.id, guarded<BuildResult>([this](Reply<BuildResult> reply) {
                     if (!reply) {
                       failCall(reply.error());
                       return;
                     }
                     if (state_ == State::Cancelled || state_ == State::Failed || state_ == State::Cleanup) {
                       return;  // StateChanged was first
                     }
                     if (!reply->ok()) {
                       result_ = std::move(*reply);
                       changeState(state_, Notice::CancelFailed);
                       return;
                     }
                     result_ = {};
                     enterEnded(State::Cancelled);
                   }));
}

// Step 8: after an end, the build-only packages that nothing requires (REQ-F-044). Nothing is removed before the
// user confirms the remove plan.
void BuildFlow::enterEnded(State state) {
  ended_ = state;
  changeState(state);
  if (!summary_.id.empty()) {
    refillLog(0);
    offerCleanup();
  }
}

void BuildFlow::offerCleanup() {
  pipeline_.cleanup(summary_.id, guarded<std::vector<std::string>>([this](Reply<std::vector<std::string>> names) {
                      if (!names || names->empty() || state_ != ended_) {
                        return;
                      }
                      cleanup_ = std::move(*names);
                      changeState(State::Cleanup);
                    }));
}

void BuildFlow::removeBuildOnly() {
  if (state_ != State::Cleanup) {
    return;
  }
  const PlanRequest request{.action = PlanAction::Remove, .names = cleanup_, .reason = {}, .local = {}};
  const int generation = generation_;
  (void)helper_.requestPlan(request, HelperPlanPurpose::Cleanup,
                            [this, alive = std::weak_ptr<Alive>(alive_), generation](HelperPlanEnd end) {
                              if (alive.expired() || generation != generation_ || state_ != State::Cleanup) {
                                return;
                              }
                              if (end == HelperPlanEnd::Succeeded) {
                                dismissCleanup();
                              }
                            });
}

void BuildFlow::dismissCleanup() {
  if (state_ != State::Cleanup) {
    return;
  }
  pipeline_.dismissCleanup(summary_.id, [](const Reply<void>&) {});
  cleanup_.clear();
  changeState(ended_);
}

void BuildFlow::close() {
  if (active() || state_ == State::Idle || state_ == State::CheckingToolchain) {
    return;
  }
  if (state_ == State::Cleanup) {
    dismissCleanup();
  }
  // A refused start leaves the record reviewing: it is cancelled, so the single build slot is free.
  if (!summary_.id.empty() && summary_.state == BuildState::Reviewing) {
    pipeline_.cancel(summary_.id, [](const Reply<BuildResult>&) {});
  }
  reset();
  notify();
  if (pipeline_.available()) {
    reattach();
  }
}

}  // namespace holonight_packages_application
