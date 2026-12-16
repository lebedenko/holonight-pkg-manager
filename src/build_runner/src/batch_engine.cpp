#include "holonight_packages_build_runner/batch_engine.h"

#include "holonight_packages_build/batch_rules.h"
#include "holonight_packages_build/batch_state_machine.h"
#include "holonight_packages_build/build_reasons.h"
#include "holonight_packages_build/dependency_planning.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace holonight_packages_build_runner {
namespace {

using holonight_packages_build::ReasonArguments;
using holonight_packages_domain::BatchMember;
using holonight_packages_domain::BatchRecord;
using holonight_packages_domain::BatchState;
using holonight_packages_domain::BuildKind;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildRecord;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::Candidate;
using holonight_packages_domain::DependencyClass;
using holonight_packages_domain::DependencyEntry;
using holonight_packages_domain::MemberState;
using holonight_packages_domain::OutputKind;

EngineResult result(BuildReason reason, const ReasonArguments& arguments = {}) {
  return EngineResult{.reason = reason, .text = holonight_packages_build::buildReasonText(reason, arguments)};
}

ReasonArguments named(std::string name) {
  return ReasonArguments{.name = std::move(name), .repository = {}, .names = {}, .detail = {}};
}

// The package that the engine plans for a member: the pkgbase when it is an installed output, else the first one.
std::string primaryOf(const BatchMember& member) {
  return std::ranges::contains(member.pkgnames, member.pkgbase) ? member.pkgbase : member.pkgnames.front();
}

std::string boundedReason(const std::string& text) {
  auto length = std::min(text.size(), holonight_packages_domain::kBatchReasonTextBytes);
  // Keep a complete UTF-8 prefix even for long dependency lists.
  while (length > 0 && length < text.size() && (static_cast<unsigned char>(text[length]) & 0xc0U) == 0x80U) {
    --length;
  }
  return text.substr(0, length);
}

bool unbuilt(MemberState state) {
  return state == MemberState::Queued || state == MemberState::Checking || state == MemberState::Pending ||
         state == MemberState::Approved;
}

}  // namespace

std::string batchJournalLine(std::string_view batch, std::string_view pkgbase, std::string_view state,
                             std::string_view outcome, BuildReason reason) {
  const std::string_view code = holonight_packages_domain::buildReasonName(reason);
  std::string line = "batch ";
  line.append(batch)
      .append(" pkgbase=")
      .append(pkgbase.empty() ? std::string_view("-") : pkgbase)
      .append(" state=")
      .append(state)
      .append(" outcome=")
      .append(outcome)
      .append(" reason=")
      .append(code.empty() ? std::string_view("-") : code);
  return line;
}

BatchEngine::BatchEngine(BatchEngineOptions options, BatchEngineEvents events)
    : options_(std::move(options)), events_(std::move(events)), alive_(std::make_shared<bool>(true)) {
  retry_.setSingleShot(true);
  QObject::connect(&retry_, &QTimer::timeout, [this] { retryTerminal(); });
  options_.engine->setBatchWriteFailure([this, alive = std::weak_ptr<bool>(alive_)](const BuildRecord& build) {
    if (alive.expired() || pending_) {
      return;
    }
    memberWriteFailed(build);
  });
  idle_.setSingleShot(true);
  QObject::connect(&idle_, &QTimer::timeout, [this] {
    // REQ-F-022: the review was left alone for the whole interval; the approvals already written stay.
    for (const BatchRecord& record : list()) {
      if (record.state == BatchState::Created || record.state == BatchState::Reviewing ||
          record.state == BatchState::AwaitingDependencies) {
        (void)end(record.id, BuildReason::ReviewTimedOut);
      }
    }
  });
}

BatchEngine::~BatchEngine() = default;

std::int64_t BatchEngine::now() const {
  return std::chrono::duration_cast<std::chrono::seconds>(options_.clock->now().time_since_epoch()).count();
}

void BatchEngine::journal(const BatchRecord& record, std::string_view pkgbase, std::string_view state,
                          std::string_view outcome, BuildReason reason) const {
  if (options_.journal) {
    options_.journal(batchJournalLine(record.id, pkgbase, state, outcome, reason));
  }
}

std::optional<BatchRecord> BatchEngine::load(std::string_view batch) const {
  if (pending_ && pending_->id == batch) {
    return std::nullopt;
  }
  return holonight_packages_domain::isValidBuildRef(batch) ? options_.store->loadBatch(batch) : std::nullopt;
}

void BatchEngine::memberWriteFailed(const BuildRecord& build) {
  auto record = load(build.batch);
  if (!record || !holonight_packages_build::batchHoldsSlot(record->state)) {
    return;
  }
  for (auto& member : record->members) {
    if (member.state == MemberState::Checking) {
      member.build = build.id;
    }
    if (member.build == build.id && member.state == MemberState::Building &&
        (build.state == BuildState::Ready || build.state == BuildState::Failed)) {
      completed_ = build;
      moveMember(*record, member, build.state == BuildState::Ready ? MemberState::Built : MemberState::Failed,
                 build.reason);
    }
  }
  storageFailure(std::move(*record));
}

// Keep the durable phase visible with an error until both stores have recovered. Defer
// cancellation because a failed write can be reported from inside a BuildEngine callback.
void BatchEngine::storageFailure(BatchRecord record) {
  if (pending_) {
    return;
  }
  idle_.stop();
  cancelling_ = false;
  record.current.clear();
  for (auto& member : record.members) {
    if (unbuilt(member.state) || member.state == MemberState::Building) {
      moveMember(record, member, MemberState::Cancelled, BuildReason::DiskSpace);
    }
  }
  record.reason = BuildReason::DiskSpace;
  record.state = BatchState::Ended;
  record.ended_at = record.last_activity_at = now();
  pending_ = std::move(record);
  journal(*pending_, {}, "storage", "failed", BuildReason::DiskSpace);
  if (events_.changed) {
    if (auto status = get(pending_->id)) {
      events_.changed(*status);
    }
  }
  delay_ms_ = 0;
  retry_.start(0);
  if (auto done = std::exchange(plan_done_, {})) {
    done(result(BuildReason::DiskSpace));
  }
}

void BatchEngine::retryTerminal() {
  if (!options_.engine->releaseBatchWork(pending_->id, completed_) || !options_.store->saveBatch(*pending_)) {
    delay_ms_ = std::clamp(delay_ms_ * 2, 100, 5000);
    retry_.start(delay_ms_);
    return;
  }
  auto ended = std::move(*pending_);
  pending_.reset();
  completed_.reset();
  journal(ended, {}, "ended", "ended", BuildReason::DiskSpace);
  if (events_.changed) {
    events_.changed(ended);
  }
  options_.store->prune();
}

// REQ-NF-002: the record is written before the step it announces starts, then announced.
bool BatchEngine::save(BatchRecord& record) {
  if (pending_ && pending_->id == record.id) {
    return false;
  }
  record.last_activity_at = now();
  if (!options_.store->saveBatch(record)) {
    if (const auto previous = options_.store->loadBatch(record.id);
        previous && holonight_packages_build::batchHoldsSlot(previous->state) &&
        previous->state != BatchState::Installing) {
      storageFailure(record);
    }
    return false;
  }
  if (events_.changed) {
    events_.changed(record);
  }
  return true;
}

bool BatchEngine::moveBatch(BatchRecord& record, BatchState state, BuildReason reason) {
  BatchRecord next = record;
  if (!holonight_packages_build::transitionBatch(next, state, reason, now()) || !save(next)) {
    return false;
  }
  record = std::move(next);
  journal(record, {}, holonight_packages_domain::batchStateName(state),
          state == BatchState::Ended && reason != BuildReason::Installed ? "ended" : "ok", reason);
  if (state != BatchState::Created && state != BatchState::Reviewing && state != BatchState::AwaitingDependencies) {
    idle_.stop();
  }
  if (state == BatchState::Ended) {
    options_.store->prune();
  }
  return true;
}

// Member changes are written with the next batch save; the journal gets one line per change.
void BatchEngine::moveMember(BatchRecord& record, BatchMember& member, MemberState state, BuildReason reason) {
  if (!holonight_packages_build::transitionMember(member, state, reason)) {
    return;
  }
  std::string_view outcome = "ok";
  if (state == MemberState::Refused) {
    outcome = "refused";
  } else if (state == MemberState::Failed) {
    outcome = "failed";
  }
  journal(record, member.pkgbase, holonight_packages_domain::memberStateName(state), outcome, reason);
}

std::vector<Candidate> BatchEngine::candidates() const { return options_.candidates->candidates(); }

holonight_packages_domain::BatchSummary BatchEngine::summaryOf(const BatchRecord& record) {
  holonight_packages_domain::BatchSummary summary{
      .id = record.id,
      .state = record.state,
      .reason = record.reason,
      .reason_text = record.reason == BuildReason::None ? std::string() : result(record.reason).text,
      .current = record.current,
      .created_at = record.created_at,
      .ended_at = record.ended_at,
      .members = {},
      .build_only = record.build_only,
  };
  summary.members.reserve(record.members.size());
  for (const BatchMember& member : record.members) {
    std::string text = member.reason_text;
    if (text.empty() && member.reason == BuildReason::BatchDependency) {
      // "needs bar >= 2, which this batch is updating; update bar first, then foo" (REQ-F-010)
      const std::string other = member.reason_arg.substr(0, member.reason_arg.find_first_of(" <>="));
      text = result(member.reason,
                    ReasonArguments{
                        .name = member.pkgbase,
                        .repository = {},
                        .names = {other},
                        .detail = member.reason_arg,
                    })
                 .text;
    } else if (text.empty() && member.reason != BuildReason::None) {
      text = result(member.reason, named(member.pkgbase)).text;
    }
    summary.members.push_back(holonight_packages_domain::MemberSummary{
        .pkgbase = member.pkgbase,
        .pkgnames = member.pkgnames,
        .build = member.build,
        .state = member.state,
        .reason = member.reason,
        .reason_text = std::move(text),
        .installed_version = member.installed_version,
        .new_version = member.new_version,
    });
  }
  return summary;
}

holonight_packages_domain::CandidateSummary BatchEngine::summaryOf(const Candidate& candidate) {
  return {
      .candidate = candidate,
      .reason_text = candidate.reason == BuildReason::None ? std::string() : result(candidate.reason).text,
  };
}

bool BatchEngine::running() const {
  return pending_ || std::ranges::any_of(options_.store->loadBatches(), [](const BatchRecord& record) {
           return holonight_packages_build::batchHoldsSlot(record.state);
         });
}

std::string BatchEngine::batchOf(std::string_view build) const {
  for (const BatchRecord& record : options_.store->loadBatches()) {
    if (record.state != BatchState::Ended &&
        std::ranges::any_of(record.members, [build](const BatchMember& member) { return member.build == build; })) {
      return record.id;
    }
  }
  return {};
}

std::optional<BatchRecord> BatchEngine::get(std::string_view batch) const {
  auto record = options_.store->loadBatch(batch);
  if (record && pending_ && pending_->id == batch) {
    record->reason = BuildReason::DiskSpace;
  }
  return record;
}

std::vector<BatchRecord> BatchEngine::list() const {
  auto records = options_.store->loadBatches();
  for (auto& record : records) {
    if (pending_ && pending_->id == record.id) {
      record.reason = BuildReason::DiskSpace;
    }
  }
  std::ranges::reverse(records);
  return records;
}

std::optional<std::chrono::milliseconds> BatchEngine::idleTimeout() const {
  return idle_.isActive() ? std::optional(std::chrono::milliseconds(idle_.interval())) : std::nullopt;
}

void BatchEngine::armIdle(const std::string& batch) {
  static_cast<void>(batch);  // one batch holds the slot, so one timer serves it
  idle_.start(std::chrono::duration_cast<std::chrono::milliseconds>(options_.limits.review_idle_timeout));
}

void BatchEngine::touch(std::string_view batch) {
  const auto record = load(batch);
  if (record && (record->state == BatchState::Created || record->state == BatchState::Reviewing ||
                 record->state == BatchState::AwaitingDependencies)) {
    armIdle(record->id);
  }
}

// ---- begin (DESIGN 5.3 step 1) ----

BeginReply BatchEngine::begin(const std::vector<std::string>& pkgbases) {
  BeginReply reply{.result = {}, .batch = {}, .toolchain_missing = {}};
  if (!options_.aur_enabled || !options_.aur_enabled()) {
    reply.result = result(BuildReason::AurDisabled);
    return reply;
  }
  if (running()) {
    reply.result = result(BuildReason::BatchRunning);
    return reply;
  }
  if (options_.engine->busy()) {
    reply.result = result(BuildReason::Busy);
    return reply;
  }
  if (auto refused = options_.engine->probeRefusal()) {
    reply.result = std::move(*refused);
    return reply;
  }
  const auto rows = candidates();
  std::vector<Candidate> selected;
  std::set<std::string> seen;
  for (const std::string& pkgbase : pkgbases) {
    const auto row = std::ranges::find(rows, pkgbase, &Candidate::pkgbase);
    if (!holonight_packages_domain::isValidBuildPackageName(pkgbase) || row == rows.end() || row->disabled ||
        !seen.insert(pkgbase).second) {
      reply.result = result(BuildReason::NotCandidate, named(pkgbase));
      return reply;
    }
    selected.push_back(*row);
  }
  if (selected.empty()) {
    reply.result = result(BuildReason::NotCandidate, named({}));
    return reply;
  }
  if (holonight_packages_build::selectionLimit(selected, options_.limits) != BuildReason::None) {
    reply.result = result(BuildReason::BatchTooLarge);
    return reply;
  }
  const std::string batch = options_.new_id ? options_.new_id() : std::string();
  if (!holonight_packages_domain::isValidBuildRef(batch)) {
    reply.result = result(BuildReason::BuildUnavailable);
    return reply;
  }
  BatchRecord record;
  record.id = batch;
  record.created_at = now();
  for (const Candidate& row : selected) {
    record.members.push_back(BatchMember{
        .pkgbase = row.pkgbase,
        .pkgnames = row.pkgnames,
        .installed_version = row.installed_version,
        .new_version = {},
        .build = {},
        .state = MemberState::Queued,
        .reason = BuildReason::None,
        .reason_arg = {},
        .reason_text = {},
    });
  }
  reply.toolchain_missing = options_.engine->checkToolchain();
  record.toolchain_installed = reply.toolchain_missing;
  if (!save(record)) {
    reply.result = result(BuildReason::DiskSpace);
    return reply;
  }
  journal(record, {}, "created", "ok", BuildReason::None);
  armIdle(batch);  // the toolchain offer is open (DESIGN 4.2)
  reply.batch = batch;
  return reply;
}

// ---- the pre-checks (DESIGN 5.3 step 2) ----

void BatchEngine::plan(std::string_view batch, std::function<void(EngineResult)> done) {
  if (auto started = startPlan(batch); !started.ok()) {
    done(std::move(started));
    return;
  }
  plan_done_ = std::move(done);
}

EngineResult BatchEngine::startPlan(std::string_view batch) {
  auto record = load(batch);
  if (!record) {
    return result(BuildReason::UnknownBuild);
  }
  if (record->state != BatchState::Created) {
    return result(BuildReason::WrongState);
  }
  if (auto missing = options_.engine->checkToolchain(); !missing.empty()) {
    return result(BuildReason::ToolchainMissing,
                  ReasonArguments{.name = {}, .repository = {}, .names = std::move(missing), .detail = {}});
  }
  if (!moveBatch(*record, BatchState::Planning, BuildReason::None)) {
    return result(BuildReason::DiskSpace);
  }
  plan_done_ = nullptr;
  later(&BatchEngine::planNext, record->id);
  return {};
}

void BatchEngine::planNext(const std::string& batch) {
  auto record = load(batch);
  if (!record || record->state != BatchState::Planning) {
    return;  // ended while a member was checked
  }
  const auto next = std::ranges::find(record->members, MemberState::Queued, &BatchMember::state);
  if (next == record->members.end()) {
    finishPlanning(*record);
    return;
  }
  const auto index = static_cast<std::size_t>(next - record->members.begin());
  moveMember(*record, *next, MemberState::Checking, BuildReason::None);
  if (!save(*record)) {
    return;
  }
  options_.engine->plan(
      primaryOf(*next), BuildKind::Update,
      [this, alive = std::weak_ptr<bool>(alive_), batch, index](PlanReply reply) {
        if (alive.expired()) {
          return;
        }
        // The next member starts after the engine has finished with this one.
        QTimer::singleShot(0, [this, alive, batch, index, reply = std::move(reply)] {
          if (!alive.expired()) {
            planAnswered(batch, index, reply);
          }
        });
      },
      BatchTag{.batch = batch});
}

void BatchEngine::planAnswered(const std::string& batch, std::size_t index, const PlanReply& reply) {
  auto record = load(batch);
  if (!record || index >= record->members.size()) {
    return;
  }
  BatchMember& member = record->members[index];
  if (reply.build) {
    member.build = reply.build->id;
  }
  if (record->state != BatchState::Planning || member.state != MemberState::Checking) {
    // The batch ended while the member was checked: its parked clone goes too.
    if (reply.result.ok() && reply.build) {
      (void)options_.engine->cancel(reply.build->id, record->reason);
    }
    if (record->reason != BuildReason::DiskSpace) {
      (void)save(*record);
    }
    return;
  }
  if (!reply.result.ok()) {
    BuildReason reason = reply.result.reason;
    if (reason == BuildReason::UnsatisfiedDependencies) {
      if (const auto refusal = batchDependency(*record, member, reply)) {
        reason = BuildReason::BatchDependency;
        member.reason_arg = refusal->arguments.detail;
      }
    }
    moveMember(*record, member, MemberState::Refused, reason);
    if (reason != BuildReason::BatchDependency) {
      member.reason_text = boundedReason(reply.result.text);
    }
  } else if (std::ranges::none_of(reply.outputs, [&](const OutputInfo& output) {
               return std::ranges::contains(member.pkgnames, output.pkgname);
             })) {
    // G-C4: the recipe must still build an installed package of the pkgbase.
    (void)options_.engine->cancel(member.build, BuildReason::NoInstalledOutput);
    moveMember(*record, member, MemberState::Refused, BuildReason::NoInstalledOutput);
  } else {
    member.new_version = reply.outputs.empty() ? std::string() : reply.outputs.front().version;
    moveMember(*record, member, MemberState::Pending, BuildReason::None);
  }
  if (save(*record)) {
    later(&BatchEngine::planNext, batch);
  }
}

void BatchEngine::later(void (BatchEngine::*step)(const std::string&), const std::string& batch) {
  QTimer::singleShot(0, [this, alive = std::weak_ptr<bool>(alive_), step, batch] {
    if (!alive.expired()) {
      (this->*step)(batch);
    }
  });
}

// REQ-F-010: every unmet entry names another member, with a version that only the batch would bring.
std::optional<holonight_packages_build::MemberRefusal> BatchEngine::batchDependency(const BatchRecord& record,
                                                                                    const BatchMember& member,
                                                                                    const PlanReply& reply) const {
  std::vector<holonight_packages_build::BatchPeer> peers;
  for (const BatchMember& peer : record.members) {
    if (peer.pkgbase == member.pkgbase) {
      continue;
    }
    holonight_packages_build::BatchPeer item{.pkgbase = peer.pkgbase, .pkgnames = peer.pkgnames, .installed = {}};
    for (const std::string& name : peer.pkgnames) {
      if (const auto facts = options_.installed->factsOf(name)) {
        item.installed[name] = facts->version;
      }
    }
    peers.push_back(std::move(item));
  }
  std::vector<DependencyEntry> unmet;
  for (const DependencyEntry& entry : reply.dependencies) {
    if (entry.klass == DependencyClass::AurOnly || entry.klass == DependencyClass::NotFound) {
      unmet.push_back(entry);
    }
  }
  const auto namesPeer = [&peers](const DependencyEntry& entry) {
    const std::string name = holonight_packages_build::parseDependency(entry.text).name;
    return std::ranges::any_of(peers, [&name](const holonight_packages_build::BatchPeer& peer) {
      return peer.pkgbase == name || std::ranges::contains(peer.pkgnames, name);
    });
  };
  auto refusal = holonight_packages_build::memberDependencyRefusal(member.pkgbase, unmet, peers, options_.compare);
  if (!refusal || unmet.empty() || !std::ranges::all_of(unmet, namesPeer)) {
    return std::nullopt;
  }
  return refusal;
}

void BatchEngine::finishPlanning(BatchRecord& record) {
  const bool anyPending = std::ranges::any_of(
      record.members, [](const BatchMember& member) { return member.state == MemberState::Pending; });
  if (anyPending) {
    if (!moveBatch(record, BatchState::Reviewing, BuildReason::None)) {
      return;
    }
    armIdle(record.id);
  } else {
    (void)moveBatch(record, BatchState::Ended, BuildReason::NothingToDo);  // REQ-F-012
  }
  if (plan_done_) {
    auto done = std::move(plan_done_);
    plan_done_ = nullptr;
    done(anyPending ? EngineResult{} : result(BuildReason::NothingToDo));
  }
}

// ---- review (DESIGN 5.3 steps 4 and 5) ----

EngineResult BatchEngine::decide(std::string_view batch, std::string_view pkgbase, BatchDecision decision,
                                 std::string_view commit) {
  auto record = load(batch);
  if (!record) {
    return result(BuildReason::UnknownBuild);
  }
  const auto member = std::ranges::find(record->members, pkgbase, &BatchMember::pkgbase);
  if (record->state != BatchState::Reviewing || member == record->members.end() ||
      (member->state != MemberState::Pending && member->state != MemberState::Approved &&
       member->state != MemberState::Dropped)) {
    return result(BuildReason::WrongState);
  }
  armIdle(record->id);
  if (decision == BatchDecision::Approve) {
    // REQ-F-017: the approval record is written before the reply.
    if (auto approved = options_.engine->approve(member->build, commit); !approved.ok()) {
      return approved;
    }
    if (member->state == MemberState::Dropped) {
      moveMember(*record, *member, MemberState::Pending, BuildReason::None);
    }
    if (member->state == MemberState::Pending) {
      moveMember(*record, *member, MemberState::Approved, BuildReason::None);
    }
  } else {
    // REQ-F-018, REQ-F-019: a drop writes nothing and keeps an approval already written.
    if (member->state == MemberState::Approved) {
      moveMember(*record, *member, MemberState::Pending, BuildReason::None);
    }
    if (member->state == MemberState::Pending) {
      moveMember(*record, *member, MemberState::Dropped, BuildReason::DroppedByUser);
    }
  }
  return save(*record) ? EngineResult{} : result(BuildReason::DiskSpace);
}

ContinueReply BatchEngine::continueReview(std::string_view batch) {
  ContinueReply reply{.result = {}, .missing = {}};
  auto record = load(batch);
  if (!record) {
    reply.result = result(BuildReason::UnknownBuild);
    return reply;
  }
  if (record->state != BatchState::Reviewing) {
    reply.result = result(BuildReason::WrongState);
    return reply;
  }
  if (std::ranges::any_of(record->members,
                          [](const BatchMember& member) { return member.state == MemberState::Pending; })) {
    armIdle(record->id);
    reply.result = result(BuildReason::UndecidedMembers);
    return reply;
  }
  for (const BatchMember& member : record->members) {
    if (member.state == MemberState::Dropped && !member.build.empty()) {
      (void)options_.engine->cancel(member.build, BuildReason::DroppedByUser);  // removes its clone
    }
  }
  const bool anyApproved = std::ranges::any_of(
      record->members, [](const BatchMember& member) { return member.state == MemberState::Approved; });
  if (!anyApproved) {
    if (!moveBatch(*record, BatchState::Ended, BuildReason::NoApprovedMembers)) {
      reply.result = result(BuildReason::DiskSpace);  // REQ-F-021
    }
    return reply;
  }
  std::map<std::string, std::vector<std::string>> missing;
  for (const BatchMember& member : record->members) {
    if (member.state == MemberState::Approved) {
      for (const std::string& name : options_.engine->reviewPlan(member.build).missing_official) {
        missing[name].push_back(member.pkgbase);
      }
    }
  }
  if (missing.empty()) {
    // REQ-F-027: nothing to install first.
    if (!moveBatch(*record, BatchState::Building, BuildReason::None)) {
      reply.result = result(BuildReason::DiskSpace);
      return reply;
    }
    later(&BatchEngine::startNext, record->id);
    return reply;
  }
  if (!moveBatch(*record, BatchState::AwaitingDependencies, BuildReason::None)) {
    reply.result = result(BuildReason::DiskSpace);
    return reply;
  }
  armIdle(record->id);
  for (auto& [name, members] : missing) {
    reply.missing.push_back(MissingDependency{.name = name, .members = std::move(members)});
  }
  return reply;
}

// The official dependencies of the approved members that are not installed now.
std::vector<std::string> BatchEngine::missingNow(const BatchRecord& record) const {
  options_.oracle->refresh();
  std::set<std::string> missing;
  for (const BatchMember& member : record.members) {
    if (member.state != MemberState::Approved) {
      continue;
    }
    for (const DependencyEntry& entry : options_.engine->reviewPlan(member.build).dependencies) {
      if (entry.klass == DependencyClass::Sync && !options_.oracle->installedSatisfier(entry.text)) {
        missing.insert(entry.target);
      }
    }
  }
  return {missing.begin(), missing.end()};
}

// REQ-F-028: the build-only packages of the approved members that plan (a) installed. Only Sync entries at plan time
// are candidates, so a package installed before the batch is never recorded.
void BatchEngine::recordBuildOnly(BatchRecord& record) const {
  std::set<std::string> names(record.build_only.begin(), record.build_only.end());
  for (const BatchMember& member : record.members) {
    if (member.state != MemberState::Approved || member.build.empty()) {
      continue;
    }
    for (const std::string& name :
         holonight_packages_build::buildOnlyNames(options_.engine->reviewPlan(member.build).dependencies)) {
      if (options_.installed->factsOf(name)) {
        names.insert(name);
      }
    }
  }
  record.build_only.assign(names.begin(), names.end());
}

EngineResult BatchEngine::startBuilds(std::string_view batch) {
  auto record = load(batch);
  if (!record) {
    return result(BuildReason::UnknownBuild);
  }
  if (record->state != BatchState::AwaitingDependencies) {
    return result(BuildReason::WrongState);
  }
  if (auto missing = missingNow(*record); !missing.empty()) {
    armIdle(record->id);
    return result(BuildReason::DependenciesMissing,
                  ReasonArguments{.name = {}, .repository = {}, .names = std::move(missing), .detail = {}});
  }
  recordBuildOnly(*record);
  if (!moveBatch(*record, BatchState::Building, BuildReason::None)) {
    return result(BuildReason::DiskSpace);
  }
  later(&BatchEngine::startNext, record->id);
  return {};
}

// ---- the build loop (DESIGN 5.3 step 7) ----

void BatchEngine::startNext(const std::string& batch) {
  auto record = load(batch);
  if (!record || record->state != BatchState::Building || !record->current.empty()) {
    return;
  }
  const auto next = std::ranges::find(record->members, MemberState::Approved, &BatchMember::state);
  if (cancelling_ || next == record->members.end()) {
    finishBuilds(*record);
    return;
  }
  moveMember(*record, *next, MemberState::Building, BuildReason::None);
  record->current = next->pkgbase;
  if (!save(*record)) {
    return;
  }
  const std::string build = next->build;
  if (const auto started = options_.engine->start(build); !started.ok()) {
    // A refused start (disk space, artifact store, dependencies) drops only this member (REQ-F-032). The engine ends
    // the parked or adopted build with that reason; onBuildChanged then moves the member and starts the next one.
    if (pending_) {
      return;
    }
    if (!options_.engine->cancel(build, started.reason).ok() && !pending_) {
      if (auto refused = load(batch)) {
        const auto member = std::ranges::find(refused->members, build, &BatchMember::build);
        if (member != refused->members.end() && member->state == MemberState::Building) {
          moveMember(*refused, *member, MemberState::Failed, started.reason);
          refused->current.clear();
          (void)save(*refused);
        }
      }
      later(&BatchEngine::startNext, batch);
    }
  }
}

void BatchEngine::onBuildChanged(const BuildRecord& build) {
  if (build.batch.empty() ||
      (build.state != BuildState::Ready && build.state != BuildState::Failed && build.state != BuildState::Cancelled)) {
    return;
  }
  auto record = load(build.batch);
  if (!record || record->state != BatchState::Building) {
    return;
  }
  const auto member = std::ranges::find(record->members, build.id, &BatchMember::build);
  if (member == record->members.end() || member->state != MemberState::Building) {
    return;
  }
  switch (build.state) {
    case BuildState::Ready:
      moveMember(*record, *member, MemberState::Built, BuildReason::None);
      break;
    case BuildState::Failed:
      moveMember(*record, *member, MemberState::Failed, build.reason);
      break;
    default:
      if (build.reason == BuildReason::SkippedByUser) {
        moveMember(*record, *member, MemberState::Skipped, BuildReason::SkippedByUser);
      } else if (build.reason == BuildReason::BatchCancelled) {
        moveMember(*record, *member, MemberState::Cancelled, BuildReason::BatchCancelled);
      } else {
        moveMember(*record, *member, MemberState::Failed, build.reason);
      }
      break;
  }
  record->current.clear();
  if (save(*record)) {
    later(&BatchEngine::startNext, record->id);  // after the engine has ended this build (no overlap, REQ-F-029)
  }
}

void BatchEngine::finishBuilds(BatchRecord& record) {
  // REQ-F-034: the move out of Building is the one BatchChanged that ends the build phase; its member states carry
  // the ready and dropped counts, and the shell turns it into a desktop notification.
  std::size_t built = 0;
  for (BatchMember& member : record.members) {
    if (member.state == MemberState::Approved) {
      (void)options_.engine->cancel(member.build, BuildReason::BatchCancelled);
      moveMember(record, member, MemberState::Cancelled, BuildReason::BatchCancelled);
    }
    built += member.state == MemberState::Built ? 1 : 0;
  }
  const bool cancelled = cancelling_;
  cancelling_ = false;
  if (built > 0) {
    (void)moveBatch(record, BatchState::Built, BuildReason::None);
  } else {
    (void)moveBatch(record, BatchState::Ended, cancelled ? BuildReason::Cancelled : BuildReason::NothingBuilt);
  }
}

EngineResult BatchEngine::skip(std::string_view batch) {
  auto record = load(batch);
  if (!record) {
    return result(BuildReason::UnknownBuild);
  }
  const auto member = std::ranges::find(record->members, record->current, &BatchMember::pkgbase);
  if (record->state != BatchState::Building || member == record->members.end()) {
    return result(BuildReason::WrongState);
  }
  // REQ-F-035: the engine stops the unit and removes the work directory; onBuildChanged moves on.
  return options_.engine->cancel(member->build, BuildReason::SkippedByUser);
}

EngineResult BatchEngine::cancel(std::string_view batch) {
  auto record = load(batch);
  if (!record) {
    return result(BuildReason::UnknownBuild);
  }
  if (record->state != BatchState::Building) {
    return end(batch, BuildReason::Cancelled);
  }
  // REQ-F-036: stop the current build, start no more, go to the install step with what was built.
  cancelling_ = true;
  for (BatchMember& member : record->members) {
    if (member.state == MemberState::Approved) {
      (void)options_.engine->cancel(member.build, BuildReason::BatchCancelled);
      moveMember(*record, member, MemberState::Cancelled, BuildReason::BatchCancelled);
    }
  }
  if (!save(*record)) {
    return result(BuildReason::DiskSpace);
  }
  const auto current = std::ranges::find(record->members, record->current, &BatchMember::pkgbase);
  if (current != record->members.end()) {
    return options_.engine->cancel(current->build, BuildReason::BatchCancelled);
  }
  finishBuilds(*record);
  return {};
}

// ---- end before the builds (DESIGN 5.3 step 9) ----

void BatchEngine::cancelMemberBuilds(BatchRecord& record, BuildReason reason) {
  for (BatchMember& member : record.members) {
    if (!unbuilt(member.state) && member.state != MemberState::Dropped) {
      continue;
    }
    if (!member.build.empty()) {
      (void)options_.engine->cancel(member.build, reason);  // a parked clone is removed
    }
    if (unbuilt(member.state)) {
      moveMember(record, member, MemberState::Cancelled, reason);
    }
  }
}

EngineResult BatchEngine::end(std::string_view batch, BuildReason reason) {
  auto record = load(batch);
  if (!record) {
    return result(BuildReason::UnknownBuild);
  }
  if (record->state != BatchState::Created && record->state != BatchState::Planning &&
      record->state != BatchState::Reviewing && record->state != BatchState::AwaitingDependencies) {
    return result(BuildReason::WrongState);
  }
  if (reason == BuildReason::DependenciesDeclined || reason == BuildReason::DependenciesFailed) {
    recordBuildOnly(*record);  // what a partly applied plan (a) installed is offered for cleanup
  }
  if (record->state == BatchState::Planning) {
    options_.engine->interrupt();
  }
  cancelMemberBuilds(*record, reason);
  if (!moveBatch(*record, BatchState::Ended, reason)) {
    return result(BuildReason::DiskSpace);
  }
  if (plan_done_) {
    auto done = std::move(plan_done_);
    plan_done_ = nullptr;
    done(result(reason));
  }
  return {};
}

// ---- install and cleanup (DESIGN 5.3 steps 11 and 12) ----

BatchInstallReply BatchEngine::beginInstall(std::string_view batch, const std::vector<std::string>& pkgbases,
                                            std::string_view caller) {
  BatchInstallReply reply{.result = {}, .files = {}};
  auto record = load(batch);
  if (!record) {
    reply.result = result(BuildReason::UnknownBuild);
    return reply;
  }
  if (record->state != BatchState::Built || pkgbases.empty()) {
    reply.result = result(BuildReason::WrongState);
    return reply;
  }
  std::vector<std::pair<BatchMember*, std::vector<std::string>>> chosen;
  std::size_t files = 0;
  for (const std::string& pkgbase : pkgbases) {
    const auto member = std::ranges::find(record->members, pkgbase, &BatchMember::pkgbase);
    if (member == record->members.end() || member->state != MemberState::Built) {
      reply.result = result(BuildReason::WrongState);
      return reply;
    }
    std::vector<std::string> names;
    if (auto refused = installNames(*member, names); !refused.ok()) {
      reply.result = std::move(refused);
      return reply;
    }
    files += names.size();
    chosen.emplace_back(&*member, std::move(names));
  }
  if (files > options_.limits.batch_files_max) {
    reply.result = result(BuildReason::BatchTooLarge);
    return reply;
  }
  std::vector<std::string> opened;
  for (auto& [member, names] : chosen) {
    auto one = options_.engine->beginInstall(member->build, names, caller);
    if (!one.result.ok()) {
      for (const std::string& build : opened) {
        (void)options_.engine->endInstall(build, false, BuildReason::None, caller);
      }
      reply.files.clear();
      reply.result = std::move(one.result);
      return reply;
    }
    opened.push_back(member->build);
    for (OpenedArtifact& file : one.files) {
      reply.files.push_back(std::move(file));
    }
  }
  for (auto& [member, names] : chosen) {
    moveMember(*record, *member, MemberState::Installing, BuildReason::None);
  }
  if (!moveBatch(*record, BatchState::Installing, BuildReason::None)) {
    for (const std::string& build : opened) {
      (void)options_.engine->endInstall(build, false, BuildReason::None, caller);
    }
    reply.files.clear();
    reply.result = result(BuildReason::DiskSpace);
  }
  return reply;
}

// REQ-F-039: the regular outputs whose pkgname is installed; never a debug output.
EngineResult BatchEngine::installNames(const BatchMember& member, std::vector<std::string>& names) const {
  for (const OutputInfo& output : options_.engine->outputs(member.build)) {
    if (output.kind == OutputKind::Regular && output.installed) {
      names.push_back(output.pkgname);
    }
  }
  return names.empty() ? result(BuildReason::NoInstalledOutput, named(member.pkgbase)) : EngineResult{};
}

EngineResult BatchEngine::endInstall(std::string_view batch, BatchInstallOutcome outcome, std::string_view caller) {
  auto record = load(batch);
  if (!record) {
    return result(BuildReason::UnknownBuild);
  }
  if (record->state != BatchState::Installing) {
    return result(BuildReason::WrongState);
  }
  const bool installed = outcome == BatchInstallOutcome::Installed;
  const BuildReason memberReason =
      outcome == BatchInstallOutcome::Unknown ? BuildReason::InstallOutcomeUnknown : BuildReason::None;
  for (BatchMember& member : record->members) {
    if (member.state != MemberState::Installing) {
      continue;
    }
    if (auto ended = options_.engine->endInstall(member.build, installed, memberReason, caller); !ended.ok()) {
      return ended;
    }
    moveMember(*record, member, installed ? MemberState::Installed : MemberState::Built, memberReason);
  }
  switch (outcome) {
    case BatchInstallOutcome::Installed:
      return moveBatch(*record, BatchState::Ended, BuildReason::Installed) ? EngineResult{}
                                                                           : result(BuildReason::DiskSpace);
    case BatchInstallOutcome::Refused:
    case BatchInstallOutcome::Busy:
    case BatchInstallOutcome::Dismissed:
      // REQ-F-041: back to built, so the user can uncheck the named packages and prepare again.
      return moveBatch(*record, BatchState::Built, BuildReason::None) ? EngineResult{} : result(BuildReason::DiskSpace);
    case BatchInstallOutcome::NotAuthorized:
    case BatchInstallOutcome::Failed:
    case BatchInstallOutcome::Unknown:
      break;
  }
  // REQ-F-042: the artifacts stay ready to install for 7 days.
  return moveBatch(*record, BatchState::Ended,
                   outcome == BatchInstallOutcome::Unknown ? BuildReason::InstallOutcomeUnknown : BuildReason::None)
             ? EngineResult{}
             : result(BuildReason::DiskSpace);
}

void BatchEngine::installCallerLeft(std::string_view caller) {
  for (const BatchRecord& record : options_.store->loadBatches()) {
    if (record.state == BatchState::Installing) {
      (void)endInstall(record.id, BatchInstallOutcome::Unknown, caller);
    }
  }
}

EngineResult BatchEngine::discard(std::string_view batch) {
  auto record = load(batch);
  if (!record) {
    return result(BuildReason::UnknownBuild);
  }
  if (record->state != BatchState::Built) {
    return result(BuildReason::WrongState);
  }
  for (BatchMember& member : record->members) {
    if (member.state == MemberState::Built) {
      (void)options_.engine->discard(member.build);
      moveMember(*record, member, MemberState::Cancelled, BuildReason::Discarded);
    }
  }
  return moveBatch(*record, BatchState::Ended, BuildReason::Discarded) ? EngineResult{}
                                                                       : result(BuildReason::DiskSpace);
}

std::vector<std::string> BatchEngine::cleanup(std::string_view batch) const {
  const auto record = load(batch);
  if (!record || record->state != BatchState::Ended || record->cleanup_dismissed) {
    return {};
  }
  return options_.engine->cleanupOf(record->build_only);
}

EngineResult BatchEngine::dismissCleanup(std::string_view batch) {
  auto record = load(batch);
  if (!record) {
    return result(BuildReason::UnknownBuild);
  }
  if (record->state != BatchState::Ended) {
    return result(BuildReason::WrongState);
  }
  record->cleanup_dismissed = true;
  record->build_only.clear();
  for (const BatchMember& member : record->members) {
    if (!member.build.empty()) {
      options_.engine->dismissCleanup(member.build);
    }
  }
  if (!save(*record)) {
    return result(BuildReason::DiskSpace);
  }
  options_.store->prune();
  return {};
}

// ---- restart and expiry (DESIGN 5.3 step 13) ----

void BatchEngine::recover() {
  for (BatchRecord record : options_.store->loadBatches()) {
    switch (record.state) {
      case BatchState::Created:
      case BatchState::Planning:
      case BatchState::Reviewing:
      case BatchState::AwaitingDependencies:
      case BatchState::Building:
        for (BatchMember& member : record.members) {
          if (member.state == MemberState::Building) {
            moveMember(record, member, MemberState::Failed, BuildReason::ServiceRestarted);
          } else if (unbuilt(member.state)) {
            moveMember(record, member, MemberState::Cancelled, BuildReason::ServiceRestarted);
          }
        }
        record.current.clear();
        (void)moveBatch(record, BatchState::Ended, BuildReason::ServiceRestarted);
        break;
      case BatchState::Installing:
        for (BatchMember& member : record.members) {
          if (member.state == MemberState::Installing) {
            moveMember(record, member, MemberState::Built, BuildReason::InstallOutcomeUnknown);
          }
        }
        (void)moveBatch(record, BatchState::Built, BuildReason::None);
        break;
      case BatchState::Built:
      case BatchState::Ended:
        break;
    }
  }
  sweep();
  options_.store->prune();
}

void BatchEngine::sweep() {
  for (BatchRecord record : options_.store->loadBatches()) {
    if (record.state != BatchState::Built) {
      continue;
    }
    bool changed = false;
    for (BatchMember& member : record.members) {
      if (member.state != MemberState::Built) {
        continue;
      }
      const auto builds = options_.engine->list();
      const auto build = std::ranges::find(builds, member.build, &BuildRecord::id);
      if (build == builds.end() || build->state != BuildState::Ready) {
        moveMember(record, member, MemberState::Cancelled, BuildReason::Expired);
        changed = true;
      }
    }
    const bool anyBuilt = std::ranges::any_of(
        record.members, [](const BatchMember& member) { return member.state == MemberState::Built; });
    if (!anyBuilt) {
      (void)moveBatch(record, BatchState::Ended, BuildReason::Expired);
    } else if (changed) {
      (void)save(record);
    }
  }
}

}  // namespace holonight_packages_build_runner
