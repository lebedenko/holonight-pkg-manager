#include "holonight_packages_build_runner/build_engine.h"

#include "holonight_packages_build/build_state_machine.h"
#include "holonight_packages_build/dependency_planning.h"
#include "holonight_packages_build/git_commands.h"
#include "holonight_packages_build/review_listing.h"
#include "holonight_packages_build/srcinfo.h"
#include "holonight_packages_build/toolchain.h"
#include "holonight_packages_build_runner/git_runner.h"
#include "holonight_packages_domain/aur_status.h"
#include "holonight_packages_persistence/state_locations.h"

#include <QString>
#include <QTimer>

#include <algorithm>
#include <fstream>
#include <map>
#include <set>
#include <utility>

namespace holonight_packages_build_runner {

using holonight_packages_build::LineSplitter;
using holonight_packages_build::LogBuffer;
using holonight_packages_build::ProcessOutcome;
using holonight_packages_build::ProcessResult;
using holonight_packages_build::ReasonArguments;
using holonight_packages_build::Srcinfo;
using holonight_packages_build::SrcinfoSection;
using holonight_packages_domain::ArtifactFile;
using holonight_packages_domain::ArtifactRecord;
using holonight_packages_domain::BuildKind;
using holonight_packages_domain::BuildReason;
using holonight_packages_domain::BuildRecord;
using holonight_packages_domain::BuildState;
using holonight_packages_domain::DependencyClass;
using holonight_packages_domain::OutputKind;
using holonight_packages_domain::ReviewKind;

// A failed plan step: the reason the record fails with, or a cancel (interrupt) during a git step.
struct StepOutcome {
  holonight_packages_domain::BuildReason reason = holonight_packages_domain::BuildReason::None;
  bool interrupted = false;
};

namespace {

constexpr std::size_t kOutputHeadBytes = 4096;
constexpr std::size_t kLinkTargetBytes = 4096;

EngineResult result(BuildReason reason, const ReasonArguments& arguments = {}) {
  return EngineResult{.reason = reason, .text = holonight_packages_build::buildReasonText(reason, arguments)};
}

// Replaces invalid UTF-8 with U+FFFD and keeps line breaks and tabs: review text for D-Bus.
std::string validUtf8(const std::string& bytes) {
  return QString::fromUtf8(bytes.data(), static_cast<qsizetype>(bytes.size())).toStdString();
}

std::uint64_t directorySize(const std::filesystem::path& directory) {
  std::uint64_t total = 0;
  std::error_code error;
  for (auto it = std::filesystem::recursive_directory_iterator(directory, error);
       !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
    if (it->is_regular_file(error) && !it->is_symlink(error)) {
      total += it->file_size(error);
    }
  }
  return total;
}

struct VersionParts {
  std::string epoch;
  std::string pkgver;
  std::string pkgrel;
};

VersionParts splitVersion(std::string_view version) {
  VersionParts parts;
  if (const auto colon = version.find(':'); colon != std::string_view::npos) {
    parts.epoch = std::string(version.substr(0, colon));
    version.remove_prefix(colon + 1);
  }
  if (const auto dash = version.rfind('-'); dash != std::string_view::npos) {
    parts.pkgrel = std::string(version.substr(dash + 1));
    version = version.substr(0, dash);
  }
  parts.pkgver = std::string(version);
  return parts;
}

std::string_view changeName(char status) {
  switch (status) {
    case 'A':
      return "added";
    case 'D':
      return "deleted";
    case 0:
      return "unchanged";
    default:
      return "modified";
  }
}

PlanReply refusedReply(EngineResult outcome) {
  return PlanReply{
      .result = std::move(outcome),
      .build = std::nullopt,
      .review_kind = ReviewKind::Full,
      .baseline = {},
      .dependencies = {},
      .outputs = {},
      .missing_official = {},
  };
}

StepOutcome gitStepFailure(const GitFailure& failure) {
  if (failure.error == GitError::Interrupted) {
    return {
        .reason = BuildReason::None,
        .interrupted = true,
    };
  }
  return {
      .reason = failure.error == GitError::NotFound ? BuildReason::NotFound : BuildReason::CloneFailed,
      .interrupted = false,
  };
}

struct ListedFile {
  holonight_packages_build::ReviewEntry entry;
  std::string kind;
  std::string detail;
};

// One review entry: its kind, the hash of a binary or other file, the target of a link (REQ-F-019).
ListedFile describeEntry(const GitRunner& git, const std::filesystem::path& repo,
                         const holonight_packages_build::BuildLimits& limits,
                         holonight_packages_build::ReviewEntry entry, const std::string& mode) {
  using holonight_packages_build::ReviewEntryKind;
  ListedFile item{.entry = std::move(entry), .kind = "other", .detail = {}};
  const std::string& object = item.entry.object;
  if (mode == "120000") {
    item.kind = "symlink";
    if (auto target = git.readBlob(repo, object, kLinkTargetBytes)) {
      item.detail = holonight_packages_build::sanitizeLogLine(target->content);
    }
    return item;
  }
  if (mode == "160000") {
    item.kind = "submodule";
    return item;
  }
  if (item.entry.change == 'D') {
    item.kind = "text";
    item.entry.kind = ReviewEntryKind::Text;
    return item;
  }
  auto head = git.readBlob(repo, object, limits.review_text_max);
  const auto kind =
      head ? holonight_packages_build::classifyBlob(head->content, limits.binary_probe_bytes, head->truncated)
           : ReviewEntryKind::Other;
  item.entry.kind = kind;
  if (kind == ReviewEntryKind::Text) {
    item.kind = "text";
  } else if (auto digest = git.hashBlob(repo, object, limits.review_hash_max)) {
    item.kind = kind == ReviewEntryKind::Binary ? "binary" : "other";
    item.entry.sha256 = std::move(*digest);
  }
  return item;
}

// makepkg removes read and write permission from its package directory while it runs (`chmod a-srw`) and restores
// it only when it ends normally, so a stopped build leaves a directory that `remove_all` cannot list. Give the owner
// full access to `directory` and every directory below it; links are never followed.
void restoreOwnerAccess(const std::filesystem::path& directory) {
  std::error_code ignored;
  std::filesystem::permissions(directory, std::filesystem::perms::owner_all,
                               std::filesystem::perm_options::add | std::filesystem::perm_options::nofollow, ignored);
  std::error_code error;
  for (std::filesystem::directory_iterator entry(directory, error), end; !error && entry != end;
       entry.increment(error)) {
    if (entry->symlink_status(ignored).type() == std::filesystem::file_type::directory) {
      restoreOwnerAccess(entry->path());
    }
  }
}

// DESIGN 4.4: the kind of a built output, or nullopt when its identity, architecture or version does not match the
// reviewed recipe. Only pkgver may differ, and only in a development rebuild (REQ-F-040).
std::optional<OutputKind> outputKindOf(const Srcinfo& srcinfo, const holonight_packages_domain::BuiltPackageInfo& info,
                                       const std::string& pkgbase, const std::string& hostArch, bool development) {
  if (info.base != pkgbase) {
    return std::nullopt;
  }
  const auto section = std::ranges::find(srcinfo.packages, info.name, &SrcinfoSection::name);
  const bool debug = section == srcinfo.packages.end() && info.name == pkgbase + "-debug";
  if (section == srcinfo.packages.end() && !debug) {
    return std::nullopt;
  }
  const auto archMatches = [&](const SrcinfoSection& recipeSection) {
    const auto architectures = srcinfo.architecturesOf(recipeSection);
    const bool listsAny = std::ranges::find(architectures, "any") != architectures.end();
    return listsAny ? info.arch == "any"
                    : info.arch == hostArch && std::ranges::find(architectures, hostArch) != architectures.end();
  };
  // For a single output, makepkg can retain the architecture override from package().
  const bool archOk =
      debug ? archMatches(srcinfo.base) || (srcinfo.packages.size() == 1 && archMatches(srcinfo.packages.front()))
            : archMatches(*section);
  const VersionParts expected = splitVersion(srcinfo.fullVersion());
  const VersionParts built = splitVersion(info.version);
  const bool versionOk = info.version == srcinfo.fullVersion() ||
                         (development && built.epoch == expected.epoch && built.pkgrel == expected.pkgrel);
  if (!archOk || !versionOk) {
    return std::nullopt;
  }
  return debug ? OutputKind::Debug : OutputKind::Regular;
}

}  // namespace

struct BuildEngine::Active {
  explicit Active(const holonight_packages_build::BuildLimits& limits)
      : splitter(limits.line_max_bytes), buffer(limits.buffer_lines, limits.buffer_bytes) {}

  BuildRecord record;
  std::filesystem::path work;
  std::filesystem::path repo;
  std::filesystem::path box;
  std::unique_ptr<GitRunner> git;
  std::optional<Srcinfo> srcinfo;
  std::vector<holonight_packages_build::TreeEntry> tree;
  std::vector<holonight_packages_domain::DependencyEntry> dependencies;
  ReviewKind review_kind = ReviewKind::Full;
  std::string baseline;
  std::vector<OutputInfo> outputs;
  std::vector<std::string> missing_official;
  std::optional<std::vector<ReviewFile>> files;
  std::vector<std::string> objects;  // per review file: the object to read
  std::map<std::string, char, std::less<>> changes;
  std::shared_ptr<holonight_packages_build::RunningProcess> unit;
  LineSplitter splitter;
  LogBuffer buffer;
  std::ofstream log;
  std::uint64_t log_bytes = 0;
  bool unit_inactive = false;
  std::optional<BuildReason> stop_reason;  // why the engine stopped the unit
  std::optional<BuildReason> line_reason;  // a failure named by a log line
  std::string output_head;                 // the start of the unit's output, for systemd-run's own errors
  QTimer timeout;
  QTimer idle;
};

BuildEngine::BuildEngine(BuildEngineOptions options, BuildEngineEvents events)
    : options_(std::move(options)), events_(std::move(events)), alive_(std::make_shared<bool>(true)) {
  if (!options_.free_space) {
    options_.free_space = [](const std::filesystem::path& path) -> std::uint64_t {
      std::error_code error;
      const auto space = std::filesystem::space(path, error);
      return error ? 0 : space.available;
    };
  }
}

BuildEngine::~BuildEngine() {
  if (active_ && active_->unit && active_->unit->running()) {
    options_.units->stop(active_->record.unit);
    active_->unit->terminate();
  }
}

std::int64_t BuildEngine::now() const {
  return std::chrono::duration_cast<std::chrono::seconds>(options_.clock->now().time_since_epoch()).count();
}

std::filesystem::path BuildEngine::workOf(std::string_view build) const {
  return options_.cache_dir / "builds" / std::string(build);
}

void BuildEngine::removeWork(std::string_view build) const {
  if (!holonight_packages_domain::isValidBuildRef(build)) {
    return;
  }
  std::error_code error;
  const std::filesystem::path work = workOf(build);
  std::filesystem::remove_all(work, error);
  if (error == std::errc::permission_denied &&
      std::filesystem::symlink_status(work, error).type() == std::filesystem::file_type::directory) {
    restoreOwnerAccess(work);
    std::filesystem::remove_all(work, error);
  }
}

BuildEngine::Active* BuildEngine::activeFor(std::string_view build) const {
  if (active_ && active_->record.id == build) {
    return active_.get();
  }
  const auto parked = parked_.find(build);
  return parked != parked_.end() ? parked->second.get() : nullptr;
}

std::optional<BuildRecord> BuildEngine::findRecord(std::string_view build) const {
  if (const Active* active = activeFor(build)) {
    return active->record;
  }
  return options_.store->loadBuild(build);
}

std::expected<void, std::string> BuildEngine::persist(const BuildRecord& record) {
  auto saved = options_.store->saveBuild(record);
  if (!saved && !record.batch.empty() && batch_write_failure_ && activeFor(record.id) != nullptr) {
    batch_write_failure_(record);
  }
  return saved;
}

void BuildEngine::setBatchWriteFailure(std::function<void(const BuildRecord&)> handler) {
  batch_write_failure_ = std::move(handler);
}

bool BuildEngine::releaseBatchWork(std::string_view batch, const std::optional<BuildRecord>& completed) {
  bool released = !lookup_pending_;
  if (active_ && active_->record.batch == batch) {
    if (completed && active_->record.id == completed->id) {
      released = endActive(completed->state, completed->reason) && released;
    } else {
      const auto buildId = active_->record.id;
      released = cancel(buildId, BuildReason::DiskSpace).ok() && released;
    }
  }
  for (auto it = parked_.begin(); it != parked_.end();) {
    const auto current = it++;
    if (current->second->record.batch == batch) {
      const auto buildId = current->first;
      released = cancel(buildId, BuildReason::DiskSpace).ok() && released;
    }
  }
  return released;
}

void BuildEngine::publish(const BuildRecord& record) {
  if (events_.state_changed) {
    events_.state_changed(record);
  }
  // One journal line per state change (an approval rewrites the record without one).
  if (const auto last = journaled_.find(record.id); last == journaled_.end() || last->second != record.state) {
    journaled_.insert_or_assign(record.id, record.state);
    if (options_.journal) {
      options_.journal->write({
          .build = record.id,
          .pkgbase = record.pkgbase,
          .state = record.state,
          .outcome = record.state == BuildState::Failed ? "failed" : "ok",
          .reason = record.reason,
          .batch = record.batch,
      });
    }
  }
}

void BuildEngine::journalRefusal(std::string_view build, std::string_view pkgbase, BuildReason reason) {
  if (options_.journal) {
    options_.journal->write({
        .build = std::string(build),
        .pkgbase = std::string(pkgbase),
        .state = std::nullopt,
        .outcome = "refused",
        .reason = reason,
        .batch = {},
    });
  }
}

bool BuildEngine::setState(BuildState state, BuildReason reason) {
  if (!writeState(active_->record, state, reason)) {
    return false;
  }
  publish(active_->record);
  return true;
}

bool BuildEngine::endActive(BuildState state, BuildReason reason) {
  if (active_->log.is_open()) {
    active_->log.flush();
  }
  if (!writeState(active_->record, state, reason)) {
    return false;
  }
  std::unique_ptr<Active> ended = std::move(active_);
  ended->timeout.stop();
  ended->idle.stop();
  if (ended->log.is_open()) {
    ended->log.close();
  }
  removeWork(ended->record.id);
  publish(ended->record);
  options_.store->prune();
  // The timers and the process may be inside their own callbacks: delete on the next turn of the loop.
  QTimer::singleShot(0, [ended = std::shared_ptr<Active>(std::move(ended))] {});
  return true;
}

// A parked batch member ends without a unit: its clone is removed and nothing else runs (aur-bulk-update D-C4).
bool BuildEngine::endParked(std::string_view build, BuildState state, BuildReason reason) {
  const auto parked = parked_.find(build);
  if (parked == parked_.end() || !writeState(parked->second->record, state, reason)) {
    return false;
  }
  std::unique_ptr<Active> ended = std::move(parked->second);
  parked_.erase(parked);
  removeWork(ended->record.id);
  publish(ended->record);
  options_.store->prune();
  QTimer::singleShot(0, [ended = std::shared_ptr<Active>(std::move(ended))] {});
  return true;
}

PlanReply BuildEngine::planReplyOf(EngineResult outcome, const Active& active) {
  return PlanReply{
      .result = std::move(outcome),
      .build = active.record,
      .review_kind = active.review_kind,
      .baseline = active.baseline,
      .dependencies = active.dependencies,
      .outputs = active.outputs,
      .missing_official = active.missing_official,
  };
}

PlanReply BuildEngine::planReply(EngineResult outcome) const {
  return active_ ? planReplyOf(std::move(outcome), *active_) : refusedReply(std::move(outcome));
}

PlanReply BuildEngine::reviewPlan(std::string_view build) const {
  const Active* active = activeFor(build);
  if (active == nullptr || active->record.state != BuildState::Reviewing) {
    return refusedReply(result(findRecord(build) ? BuildReason::WrongState : BuildReason::UnknownBuild));
  }
  return planReplyOf({}, *active);
}

void BuildEngine::recover() {
  std::set<std::string> known;
  for (BuildRecord record : options_.store->loadBuilds()) {
    known.insert(record.id);
    const auto finish = [&](BuildState state) {
      if (writeState(record, state, BuildReason::ServiceRestarted)) {
        removeWork(record.id);
        publish(record);
      }
    };
    switch (record.state) {
      case BuildState::Building:
        if (!record.unit.empty() && (!options_.units->exists(record.unit) || options_.units->stop(record.unit))) {
          finish(BuildState::Failed);
        }
        break;
      case BuildState::Planning:
      case BuildState::Reviewing:
        finish(BuildState::Cancelled);
        break;
      case BuildState::Installing:
        if (writeState(record, BuildState::Ready, BuildReason::InstallOutcomeUnknown)) {
          publish(record);
        }
        break;
      default:
        break;
    }
  }
  // Work directories without a record, and nothing else (only names that are build ids).
  std::error_code error;
  for (const auto& entry : std::filesystem::directory_iterator(options_.cache_dir / "builds", error)) {
    const std::string name = entry.path().filename().string();
    if (holonight_packages_domain::isValidBuildRef(name) && !known.contains(name)) {
      const auto unit = SandboxRunner::unitName(name);
      if (!options_.units->exists(unit) || options_.units->stop(unit)) {
        removeWork(name);
      }
    }
  }
  sweepArtifacts();
  options_.store->prune();
}

std::vector<std::string> BuildEngine::checkToolchain() const {
  options_.oracle->refresh();
  return holonight_packages_build::planToolchain(*options_.oracle);
}

std::optional<EngineResult> BuildEngine::probeRefusal() const {
  if (const auto failure = options_.probe ? options_.probe() : std::nullopt) {
    return result(failure->reason, ReasonArguments{
                                       .name = failure->property,
                                       .repository = {},
                                       .names = {},
                                       .detail = "the user service manager did not start the probe",
                                   });
  }
  return std::nullopt;
}

std::optional<EngineResult> BuildEngine::planRefusal(const std::string& pkgname, BuildKind intent) {
  if (auto refused = probeRefusal()) {
    return refused;
  }
  options_.oracle->refresh();
  if (auto missing = holonight_packages_build::planToolchain(*options_.oracle); !missing.empty()) {
    return result(BuildReason::ToolchainMissing,
                  ReasonArguments{.name = {}, .repository = {}, .names = std::move(missing), .detail = {}});
  }
  sweepArtifacts();
  if (options_.artifacts->totalBytes() >= options_.limits.artifact_store_max) {
    return result(BuildReason::ArtifactStoreFull);
  }
  if (const auto repository = options_.oracle->syncRepositoryOf(pkgname)) {
    return result(BuildReason::InRepository,
                  ReasonArguments{.name = pkgname, .repository = *repository, .names = {}, .detail = {}});
  }
  const auto facts = options_.installed->factsOf(pkgname);
  const ReasonArguments named{.name = pkgname, .repository = {}, .names = {}, .detail = {}};
  if (intent == BuildKind::Install && facts) {
    return result(BuildReason::AlreadyInstalled, named);
  }
  if (intent != BuildKind::Install && !facts) {
    return result(BuildReason::NotForeign, named);
  }
  if (intent == BuildKind::Rebuild && !holonight_packages_domain::isDevelopmentName(pkgname)) {
    return result(BuildReason::WrongState);
  }
  return std::nullopt;
}

void BuildEngine::plan(const std::string& pkgname, BuildKind intent, std::function<void(PlanReply)> reply,
                       std::optional<BatchTag> batch) {
  const std::string batchId = batch ? batch->batch : std::string();
  // Every refusal without a record gets a journal line; a valid name is the only request text written.
  auto done = [this, valid = holonight_packages_domain::isValidBuildPackageName(pkgname) ? pkgname : std::string(),
               reply = std::move(reply)](PlanReply answer) {
    if (!answer.result.ok() && !answer.build) {
      journalRefusal({}, valid, answer.result.reason);
    }
    reply(std::move(answer));
  };
  if (!holonight_packages_domain::isValidBuildPackageName(pkgname)) {
    done(refusedReply(result(BuildReason::InvalidName,
                             ReasonArguments{.name = pkgname, .repository = {}, .names = {}, .detail = {}})));
    return;
  }
  if (!options_.aur_enabled || !options_.aur_enabled()) {
    done(refusedReply(result(BuildReason::AurDisabled)));
    return;
  }
  if (!batchId.empty() && !holonight_packages_domain::isValidBuildRef(batchId)) {
    done(refusedReply(result(BuildReason::WrongState)));
    return;
  }
  if (slotBusy(batchId)) {
    done(refusedReply(result(BuildReason::Busy)));
    return;
  }
  if (auto refused = planRefusal(pkgname, intent)) {
    done(refusedReply(std::move(*refused)));
    return;
  }
  lookup_pending_ = true;
  options_.aur->lookup({pkgname}, [this, alive = std::weak_ptr<bool>(alive_), pkgname, intent, batchId,
                                   done = std::move(done)](const AurAnswer& answer) mutable {
    if (!alive.expired()) {
      lookup_pending_ = false;
      planFound(pkgname, intent, answer, std::move(done), batchId);
    }
  });
}

void BuildEngine::planFound(const std::string& pkgname, BuildKind intent, const AurAnswer& answer,
                            std::function<void(PlanReply)> done, const std::string& batch) {
  if (!answer) {
    done(refusedReply(result(BuildReason::CloneFailed)));  // the AUR could not be asked; DESIGN 8 has no own code
    return;
  }
  const auto found = std::ranges::find(*answer, pkgname, &holonight_packages_domain::AurInfoPort::Record::name);
  if (found == answer->end() || !holonight_packages_domain::isValidBuildPackageName(found->package_base)) {
    done(refusedReply(result(BuildReason::NotFound)));
    return;
  }
  if (slotBusy(batch)) {
    done(refusedReply(result(BuildReason::Busy)));
    return;
  }
  const auto builds = options_.store->loadBuilds();
  if (std::ranges::any_of(builds, [&](const BuildRecord& kept) {
        return kept.state == BuildState::Ready && kept.pkgbase == found->package_base;
      })) {
    done(refusedReply(result(BuildReason::ArtifactWaiting)));
    return;
  }
  planWithRecord(pkgname, intent, found->package_base, std::move(done), batch);
}

void BuildEngine::planWithRecord(const std::string& pkgname, BuildKind intent, std::string pkgbase,
                                 std::function<void(PlanReply)> done, const std::string& batch) {
  const std::string build = options_.new_id ? options_.new_id() : std::string();
  if (!holonight_packages_domain::isValidBuildRef(build)) {
    done(planReply(result(BuildReason::BuildUnavailable)));
    return;
  }
  interrupted_ = false;
  active_ = std::make_unique<Active>(options_.limits);
  Active& active = *active_;
  active.record = BuildRecord{
      .id = build,
      .pkgbase = std::move(pkgbase),
      .pkgname = pkgname,
      .kind = intent,
      .state = BuildState::Planning,
      .reason = BuildReason::None,
      .commit = {},
      .baseline = {},
      .approved = false,
      .started_at = now(),
      .ended_at = 0,
      .last_activity_at = now(),
      .unit = {},
      .log_lines = 0,
      .dependencies = {},
      .build_only = {},
      .outputs = {},
      .batch = batch,
  };
  if (!persist(active.record)) {
    active_.reset();
    done(refusedReply(result(BuildReason::DiskSpace)));
    return;
  }
  publish(active.record);
  active.work = workOf(build);
  active.repo = active.work / "repo";
  active.box = active.work / "box";
  active.git = std::make_unique<GitRunner>(options_.processes, holonight_packages_build::GitContext{
                                                                   .base = options_.git_base,
                                                                   .home = active.work / "gitenv",
                                                                   .limits = options_.limits,
                                                               });

  if (const auto failure = fetchRecipe(active)) {
    failPlan(*failure, done);
    return;
  }
  const std::string arch = options_.oracle->hostArchitecture();
  active.dependencies = holonight_packages_build::hostDependencies(*active.srcinfo, arch);
  const auto self = holonight_packages_build::selfNames(*active.srcinfo, arch);
  auto unresolved = holonight_packages_build::namesNeedingAurLookup(active.dependencies, self, *options_.oracle);
  if (unresolved.empty()) {
    planDependencies(build, done, {});
    return;
  }
  // One AUR batch for the names that neither the local nor the sync databases satisfy (REQ-F-010).
  options_.aur->lookup(
      unresolved, [this, alive = std::weak_ptr<bool>(alive_), build, done = std::move(done)](
                      const std::expected<std::vector<holonight_packages_domain::AurInfoPort::Record>, std::string>&
                          answer) mutable {
        if (alive.expired()) {
          return;
        }
        std::vector<std::string> found;
        if (answer) {
          for (const auto& record : *answer) {
            found.push_back(record.name);
          }
        }
        planDependencies(build, done, std::move(found));
      });
}

// Plan steps 2 to 4: the work directory, the clone, the pin, the tree and the .SRCINFO of the pinned commit.
std::optional<StepOutcome> BuildEngine::fetchRecipe(Active& active) const {
  const auto fail = [](BuildReason reason) { return StepOutcome{.reason = reason, .interrupted = false}; };
  const StepOutcome cancelled{.reason = BuildReason::None, .interrupted = true};
  if (!holonight_packages_persistence::ensurePrivateDirectory(options_.cache_dir, active.work)) {
    return fail(BuildReason::DiskSpace);
  }
  if (auto cloned = active.git->clone(active.record.pkgbase, active.repo); !cloned) {
    return gitStepFailure(cloned.error());
  }
  if (interrupted_) {
    return cancelled;
  }
  auto pinned = active.git->pin(active.repo);
  if (!pinned) {
    return gitStepFailure(pinned.error());
  }
  active.record.commit = *pinned;
  if (interrupted_) {
    return cancelled;
  }
  auto tree = active.git->listTree(active.repo, active.record.commit);
  if (!tree) {
    return gitStepFailure(tree.error());
  }
  active.tree = std::move(*tree);
  if (active.tree.size() > options_.limits.review_files_max ||
      directorySize(active.repo) > options_.limits.clone_size_max) {
    return fail(BuildReason::ReviewTooLarge);
  }
  const auto entry = std::ranges::find(active.tree, ".SRCINFO", &holonight_packages_build::TreeEntry::path);
  if (entry == active.tree.end() || !holonight_packages_build::isRegularBlob(*entry)) {
    return fail(BuildReason::BadSrcinfo);
  }
  if (interrupted_) {
    return cancelled;
  }
  auto text = active.git->readBlob(active.repo, entry->object, options_.limits.review_text_max);
  if (!text) {
    return gitStepFailure(text.error());
  }
  auto srcinfo = holonight_packages_build::parseSrcinfo(text->content, options_.limits.srcinfo_packages_max);
  if (text->truncated || !srcinfo || srcinfo->base.name != active.record.pkgbase) {
    return fail(BuildReason::BadSrcinfo);
  }
  active.srcinfo = std::move(*srcinfo);
  if (!holonight_packages_build::supportsArchitecture(*active.srcinfo, options_.oracle->hostArchitecture())) {
    return fail(BuildReason::ArchUnsupported);
  }
  return std::nullopt;
}

// A failed plan ends the record: failed with the reason, or cancelled when a cancel interrupted a git step.
void BuildEngine::failPlan(const StepOutcome& failure, const std::function<void(PlanReply)>& done) {
  PlanReply reply = planReply(result(failure.interrupted ? BuildReason::WrongState : failure.reason));
  const BuildState state = failure.interrupted ? BuildState::Cancelled : BuildState::Failed;
  if (!endActive(state, failure.reason)) {
    done(refusedReply(result(BuildReason::DiskSpace)));
    return;
  }
  reply.build->state = state;
  reply.build->reason = failure.reason;
  done(std::move(reply));
}

void BuildEngine::planDependencies(const std::string& build, const std::function<void(PlanReply)>& done,
                                   std::vector<std::string> aurNames) {
  Active* active = activeFor(build);
  if (active == nullptr || active->record.state != BuildState::Planning) {
    // Cancelled while the AUR was asked.
    PlanReply reply = planReply(result(BuildReason::WrongState));
    reply.build = findRecord(build);
    done(std::move(reply));
    return;
  }
  const std::string arch = options_.oracle->hostArchitecture();
  const auto self = holonight_packages_build::selfNames(*active->srcinfo, arch);
  auto plan = holonight_packages_build::planDependencies(active->dependencies, self, *options_.oracle,
                                                         std::set<std::string>(aurNames.begin(), aurNames.end()));
  active->dependencies = plan.entries;
  active->record.dependencies = plan.entries;
  if (!plan.satisfiable()) {
    PlanReply reply =
        planReply(result(BuildReason::UnsatisfiedDependencies,
                         ReasonArguments{.name = {}, .repository = {}, .names = plan.unsatisfied, .detail = {}}));
    // Keep the original Planning record readable if the dependency details exceed its size budget.
    if (!endActive(BuildState::Failed, BuildReason::UnsatisfiedDependencies)) {
      done(refusedReply(result(BuildReason::DiskSpace)));
      return;
    }
    reply.build->state = BuildState::Failed;
    reply.build->reason = BuildReason::UnsatisfiedDependencies;
    done(std::move(reply));
    return;
  }
  active->missing_official = plan.install_targets;

  // The baseline of an update or rebuild is the newest approval of the pkgbase (REQ-F-020, REQ-F-053).
  if (active->record.kind != BuildKind::Install) {
    if (const auto approval = options_.store->latestApproval(active->record.pkgbase)) {
      if (active->git->hasCommit(active->repo, approval->commit)) {
        active->review_kind = ReviewKind::Diff;
        active->baseline = approval->commit;
        active->record.baseline = approval->commit;
      } else {
        active->review_kind = ReviewKind::FullBaselineMissing;
      }
    }
  }

  // The outputs of the recipe; the requested one, and for an update its installed siblings, are preselected.
  const auto siblings = options_.installed->installedOfBase(active->record.pkgbase);
  for (const SrcinfoSection& section : active->srcinfo->packages) {
    const auto architectures = active->srcinfo->architecturesOf(section);
    const bool any = std::ranges::find(architectures, "any") != architectures.end();
    const bool installed = std::ranges::find(siblings, section.name) != siblings.end();
    active->outputs.push_back(OutputInfo{
        .pkgname = section.name,
        .version = active->srcinfo->fullVersion(),
        .arch = any ? "any" : arch,
        .kind = OutputKind::Regular,
        .preselected =
            section.name == active->record.pkgname || (active->record.kind != BuildKind::Install && installed),
        .installed = installed,
        .size = 0,
    });
    active->record.outputs.push_back(section.name);
  }
  if (!setState(BuildState::Reviewing, BuildReason::None)) {
    done(refusedReply(result(BuildReason::DiskSpace)));
    return;
  }
  if (!active->record.batch.empty()) {
    // A batch member waits parked for the batch's review; the slot is free for the next member's plan.
    PlanReply reply = planReply(EngineResult{});
    const std::string parked = active_->record.id;
    parked_.insert_or_assign(parked, std::move(active_));
    done(std::move(reply));
    return;
  }
  armIdle(*active);
  done(planReply(EngineResult{}));
}

void BuildEngine::armIdle(Active& active) {
  if (!active.record.batch.empty()) {
    return;  // the batch owns the idle timer of its members (aur-bulk-update REQ-F-022)
  }
  if (!active.idle.isActive()) {
    active.idle.setSingleShot(true);
    QObject::disconnect(&active.idle, nullptr, nullptr, nullptr);
    QObject::connect(&active.idle, &QTimer::timeout, [this, build = active.record.id] {
      // D-17: a review with no call for an hour is cancelled; the approval record is not touched.
      if (Active* idle = activeFor(build); idle != nullptr && idle->record.state == BuildState::Reviewing) {
        endActive(BuildState::Cancelled, BuildReason::TimedOut);
      }
    });
  }
  active.idle.start(std::chrono::duration_cast<std::chrono::milliseconds>(options_.limits.review_idle_timeout));
}

ReviewFilesReply BuildEngine::reviewFiles(std::string_view build) {
  Active* active = activeFor(build);
  if (active == nullptr) {
    return ReviewFilesReply{
        .result = result(findRecord(build) ? BuildReason::WrongState : BuildReason::UnknownBuild),
        .files = {},
    };
  }
  if (active->record.state != BuildState::Reviewing) {
    return ReviewFilesReply{.result = result(BuildReason::WrongState), .files = {}};
  }
  armIdle(*active);
  if (active->files) {
    return ReviewFilesReply{.result = {}, .files = *active->files};
  }
  const auto& limits = options_.limits;
  std::map<std::string, char, std::less<>> changes;
  std::vector<holonight_packages_build::DiffEntry> deleted;
  if (active->review_kind == ReviewKind::Diff) {
    auto diff = active->git->rawDiff(active->repo, active->baseline, active->record.commit);
    if (!diff) {
      return ReviewFilesReply{.result = result(BuildReason::CloneFailed), .files = {}};
    }
    for (const auto& entry : *diff) {
      changes[entry.path] = entry.status;
      if (entry.status == 'D') {
        deleted.push_back(entry);
      }
    }
  }
  std::vector<ListedFile> listed;
  listed.reserve(active->tree.size() + deleted.size());
  for (const auto& entry : active->tree) {
    const auto change = changes.find(entry.path);
    listed.push_back(describeEntry(*active->git, active->repo, limits,
                                   holonight_packages_build::ReviewEntry{
                                       .path = entry.path,
                                       .object = entry.object,
                                       .size = entry.size,
                                       .kind = holonight_packages_build::ReviewEntryKind::Other,
                                       .sha256 = {},
                                       .change = change == changes.end() ? char{0} : change->second,
                                   },
                                   entry.mode));
  }
  for (const auto& entry : deleted) {
    listed.push_back(describeEntry(*active->git, active->repo, limits,
                                   holonight_packages_build::ReviewEntry{
                                       .path = entry.path,
                                       .object = entry.old_object,
                                       .size = 0,
                                       .kind = holonight_packages_build::ReviewEntryKind::Text,
                                       .sha256 = {},
                                       .change = 'D',
                                   },
                                   entry.old_mode));
  }
  std::vector<holonight_packages_build::ReviewEntry> ordered;
  ordered.reserve(listed.size());
  for (const ListedFile& item : listed) {
    ordered.push_back(item.entry);
  }
  holonight_packages_build::orderReviewEntries(ordered);
  std::vector<ReviewFile> files;
  files.reserve(ordered.size());
  active->objects.clear();
  for (const auto& entry : ordered) {
    const auto item = std::ranges::find_if(listed, [&](const ListedFile& candidate) {
      return candidate.entry.path == entry.path && candidate.entry.change == entry.change;
    });
    files.push_back(ReviewFile{
        .path = entry.path,
        .kind = item->kind,
        .change = std::string(active->review_kind == ReviewKind::Diff ? changeName(entry.change) : "unchanged"),
        .size = entry.size,
        .sha256 = entry.sha256,
        .detail = item->detail,
    });
    active->objects.push_back(entry.object);
  }
  active->changes = std::move(changes);
  active->files = files;
  return ReviewFilesReply{.result = {}, .files = std::move(files)};
}

ReviewTextReply BuildEngine::reviewText(std::string_view build, std::size_t index, bool diff) {
  ReviewTextReply reply{.result = {}, .text = {}, .truncated = false, .total = 0};
  Active* active = activeFor(build);
  if (active == nullptr || active->record.state != BuildState::Reviewing) {
    reply.result =
        result(active == nullptr && !findRecord(build) ? BuildReason::UnknownBuild : BuildReason::WrongState);
    return reply;
  }
  if (!active->files) {
    (void)reviewFiles(build);
  }
  if (!active->files || index >= active->files->size()) {
    reply.result = result(BuildReason::WrongState);
    return reply;
  }
  armIdle(*active);
  const ReviewFile& file = (*active->files)[index];
  const std::size_t cap = options_.limits.review_text_max;
  if (diff) {
    if (active->review_kind != ReviewKind::Diff) {
      reply.result = result(BuildReason::WrongState);
      return reply;
    }
    auto read = active->git->fileDiff(active->repo, active->baseline, active->record.commit, file.path, cap);
    if (!read) {
      reply.result = result(BuildReason::CloneFailed);
      return reply;
    }
    reply.text = validUtf8(read->content);
    reply.truncated = read->truncated;
    reply.total = read->content.size();
    return reply;
  }
  if (file.kind != "text") {
    reply.result = result(BuildReason::NotText);
    return reply;
  }
  if (file.change == "deleted") {
    return reply;
  }
  auto read = active->git->readBlob(active->repo, active->objects[index], cap);
  if (!read) {
    reply.result = result(BuildReason::CloneFailed);
    return reply;
  }
  reply.text = validUtf8(read->content);
  reply.truncated = read->truncated;
  reply.total = file.size;
  return reply;
}

EngineResult BuildEngine::approve(std::string_view build, std::string_view commit) {
  Active* active = activeFor(build);
  if (active == nullptr) {
    return result(findRecord(build) ? BuildReason::WrongState : BuildReason::UnknownBuild);
  }
  if (active->record.state != BuildState::Reviewing) {
    return result(BuildReason::WrongState);
  }
  if (commit != active->record.commit) {
    return result(BuildReason::CommitMismatch);
  }
  armIdle(*active);
  if (active->record.approved) {
    return {};  // idempotent
  }
  if (!options_.store->saveApproval(holonight_packages_domain::ApprovalRecord{
          .pkgbase = active->record.pkgbase,
          .commit = active->record.commit,
          .approved_at = now(),
          .build = active->record.id,
          .review = active->review_kind,
      })) {
    return result(BuildReason::DiskSpace);
  }
  auto approved = active->record;
  approved.approved = true;
  approved.last_activity_at = now();
  if (!persist(approved)) {
    return result(BuildReason::DiskSpace);
  }
  active->record = std::move(approved);
  publish(active->record);
  return {};
}

// Start steps 1 to 4: the approval, the space, the store, the installed official dependencies (REQ-F-011, REQ-F-023).
std::optional<EngineResult> BuildEngine::startRefusal(Active& active) const {
  // REQ-F-023: the approval record of exactly this commit must exist.
  const auto approval = options_.store->latestApproval(active.record.pkgbase);
  if (!active.record.approved || !approval || approval->commit != active.record.commit) {
    return result(BuildReason::NoApproval);
  }
  if (options_.free_space(options_.cache_dir) < options_.limits.free_space) {
    return result(BuildReason::DiskSpace);
  }
  if (options_.artifacts->totalBytes() >= options_.limits.artifact_store_max) {
    return result(BuildReason::ArtifactStoreFull);
  }
  // Plan (a) must have installed every official dependency (REQ-F-011).
  options_.oracle->refresh();
  std::vector<std::string> missing;
  for (const auto& entry : active.dependencies) {
    if (entry.klass == DependencyClass::Sync && !options_.oracle->installedSatisfier(entry.text)) {
      missing.push_back(entry.target);
    }
  }
  if (!missing.empty()) {
    std::ranges::sort(missing);
    missing.erase(std::ranges::unique(missing).begin(), missing.end());
    return result(BuildReason::DependenciesMissing,
                  ReasonArguments{.name = {}, .repository = {}, .names = std::move(missing), .detail = {}});
  }
  // REQ-F-012: the build-only packages that plan (a) installed.
  active.record.build_only.clear();
  for (const std::string& name : holonight_packages_build::buildOnlyNames(active.dependencies)) {
    if (options_.installed->factsOf(name)) {
      active.record.build_only.push_back(name);
    }
  }
  return std::nullopt;
}

// Start step 5: the box, the export of exactly the approved commit and its check, makepkg.conf, the log (REQ-F-018).
std::optional<EngineResult> BuildEngine::prepareBox(Active& active) const {
  // REQ-F-018: export the approved commit and check the work tree.
  for (const char* directory : {"src", "build", "srcdest", "pkgdest", "srcpkgdest", "logdest", "gnupg", "home"}) {
    if (!holonight_packages_persistence::ensurePrivateDirectory(options_.cache_dir, active.box / directory)) {
      return result(BuildReason::DiskSpace);
    }
  }
  if (!active.git->exportTree(active.repo, active.box / "src", active.record.commit)) {
    return result(BuildReason::WorktreeMismatch);
  }
  const auto matches = active.git->treeMatches(active.repo, active.box / "src", active.record.commit);
  if (!matches || !*matches) {
    return result(BuildReason::WorktreeMismatch);
  }
  {
    std::ofstream conf(active.box / "makepkg.conf", std::ios::trunc);
    conf << holonight_packages_build::makepkgConfText(active.box);
  }
  std::filesystem::permissions(active.box / "makepkg.conf",
                               std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
  const auto log = options_.store->createLog(active.record.id);
  if (!log) {
    return result(BuildReason::DiskSpace);
  }
  active.log.open(*log, std::ios::app | std::ios::binary);

  return std::nullopt;
}

EngineResult BuildEngine::start(std::string_view build) {
  EngineResult outcome = startChecked(build);
  if (!outcome.ok()) {
    const Active* active = activeFor(build);
    journalRefusal(active != nullptr ? std::string_view(active->record.id) : std::string_view(),
                   active != nullptr ? std::string_view(active->record.pkgbase) : std::string_view(), outcome.reason);
  }
  return outcome;
}

EngineResult BuildEngine::startChecked(std::string_view build) {
  Active* active = activeFor(build);
  if (active == nullptr) {
    return result(findRecord(build) ? BuildReason::WrongState : BuildReason::UnknownBuild);
  }
  if (active->record.state != BuildState::Reviewing) {
    return result(BuildReason::WrongState);
  }
  if (active != active_.get()) {
    // aur-bulk-update D-C4: a parked batch member becomes the active build; from here the single-build path runs.
    if (active_) {
      return result(BuildReason::Busy);
    }
    const auto parked = parked_.find(build);
    active_ = std::move(parked->second);
    parked_.erase(parked);
  }
  armIdle(*active);
  if (auto refused = startRefusal(*active)) {
    return std::move(*refused);
  }
  if (auto refused = prepareBox(*active)) {
    return std::move(*refused);
  }
  active->record.unit = SandboxRunner::unitName(active->record.id);
  if (!setState(BuildState::Building, BuildReason::None)) {
    active->record.unit.clear();
    return result(BuildReason::DiskSpace);
  }
  active->idle.stop();
  const SandboxRunner sandbox(options_.processes, options_.units, options_.client);
  active->unit = sandbox.start(
      holonight_packages_build::SandboxSettings{
          .box = active->box,
          .cpu_count = options_.cpu_count,
          .limits = options_.limits,
      },
      active->record.id, active->record.pkgbase,
      holonight_packages_build::ProcessEvents{
          .output =
              [this, alive = std::weak_ptr<bool>(alive_), build = active->record.id](std::string_view chunk) {
                if (!alive.expired() && activeFor(build) != nullptr) {
                  onOutput(chunk);
                }
              },
          .finished =
              [this, alive = std::weak_ptr<bool>(alive_), build = active->record.id](const ProcessResult& finished) {
                if (!alive.expired() && activeFor(build) != nullptr) {
                  onUnitFinished(finished);
                }
              },
      });
  active->timeout.setSingleShot(true);
  QObject::connect(&active->timeout, &QTimer::timeout, [this] { stopUnit(BuildReason::TimedOut); });
  active->timeout.start(std::chrono::duration_cast<std::chrono::milliseconds>(options_.limits.build_timeout));
  return {};
}

void BuildEngine::onOutput(std::string_view chunk) {
  Active& active = *active_;
  if (active.output_head.size() < kOutputHeadBytes) {
    active.output_head.append(chunk.substr(0, kOutputHeadBytes - active.output_head.size()));
  }
  for (const std::string& line : active.splitter.feed(chunk)) {
    acceptLine(line);
    if (!active_ || active_->stop_reason) {
      return;
    }
  }
}

void BuildEngine::acceptLine(const std::string& line) {
  Active& active = *active_;
  std::string text = holonight_packages_build::sanitizeLogLine(line);
  if (!active.line_reason) {
    active.line_reason = holonight_packages_build::failureLineReason(text);
  }
  active.log_bytes += text.size() + 1;
  if (active.log_bytes > options_.limits.log_file_max) {
    stopUnit(BuildReason::LogTooLarge);  // REQ-F-034
    return;
  }
  active.log << text << '\n';
  const std::uint64_t sequence = active.buffer.append(text);
  ++active.record.log_lines;
  if (events_.log_line) {
    events_.log_line(active.record.id, holonight_packages_build::LogLine{
                                           .sequence = sequence,
                                           .text = active.buffer.lines().back().text,
                                       });
  }
}

void BuildEngine::stopUnit(BuildReason reason) {
  if (!active_ || active_->stop_reason) {
    return;
  }
  active_->stop_reason = reason;
  active_->timeout.stop();
  active_->unit_inactive = options_.units->stop(active_->record.unit);
  if (active_->unit && active_->unit_inactive) {
    active_->unit->terminate();
  }
}

void BuildEngine::onUnitFinished(const ProcessResult& finished) {
  Active& active = *active_;
  for (const std::string& line : active.splitter.finish()) {
    if (active.stop_reason) {
      break;
    }
    acceptLine(line);
  }
  active.timeout.stop();
  active.log.flush();
  if (!active.unit_inactive && options_.units->exists(active.record.unit) &&
      !options_.units->stop(active.record.unit)) {
    return;
  }
  active.unit_inactive = true;
  active.log.close();
  if (active.stop_reason) {
    endActive(BuildState::Failed, *active.stop_reason);
    return;
  }
  if (!finished.succeeded()) {
    BuildReason reason = BuildReason::BuildFailed;
    if (finished.outcome == ProcessOutcome::Exited) {
      if (const auto sandbox =
              holonight_packages_build::parseSystemdRunFailure(true, finished.exit_code, active.output_head)) {
        reason = sandbox->reason;
      }
    } else if (finished.outcome == ProcessOutcome::FailedToStart) {
      reason = BuildReason::SandboxUnavailable;
    }
    if (active.line_reason && reason == BuildReason::BuildFailed) {
      reason = *active.line_reason;
    }
    endActive(BuildState::Failed, reason);
    return;
  }
  const BuildReason kept = keepOutputs();
  if (kept != BuildReason::None) {
    const auto build = active.record.id;
    if (endActive(BuildState::Failed, kept)) {
      (void)options_.artifacts->discard(build);
    }
    return;
  }
  endActive(BuildState::Ready, BuildReason::None);
}

BuildReason BuildEngine::keepOutputs() {
  Active& active = *active_;
  std::vector<std::filesystem::path> files;
  std::error_code error;
  for (const auto& entry : std::filesystem::directory_iterator(active.box / "pkgdest", error)) {
    files.push_back(entry.path());
  }
  std::ranges::sort(files);
  if (files.empty()) {
    return BuildReason::PackageInvalid;
  }
  auto moved = options_.artifacts->moveIn(active.record.id, files);
  if (!moved) {
    return moved.error() == holonight_packages_persistence::MoveInError::StoreFull ? BuildReason::ArtifactStoreFull
                                                                                   : BuildReason::PackageInvalid;
  }
  // DESIGN 4.4: identity, kind, architecture and version of every output.
  const std::string hostArch = options_.oracle->hostArchitecture();
  const bool development =
      active.record.kind == BuildKind::Rebuild && holonight_packages_domain::isDevelopmentName(active.record.pkgname);
  bool regular = false;
  for (ArtifactFile& file : *moved) {
    const auto info = options_.reader->read(options_.artifacts->directoryOf(active.record.id) / file.file_name);
    const auto kind =
        info ? outputKindOf(*active.srcinfo, *info, active.record.pkgbase, hostArch, development) : std::nullopt;
    if (!kind) {
      return BuildReason::PackageInvalid;
    }
    regular = regular || *kind == OutputKind::Regular;
    file.pkgname = info->name;
    file.pkgbase = info->base;
    file.version = info->version;
    file.arch = info->arch;
    file.kind = *kind;
    if (std::ranges::find(active.record.outputs, info->name) == active.record.outputs.end()) {
      active.record.outputs.push_back(info->name);
    }
  }
  if (!regular) {
    return BuildReason::PackageInvalid;
  }
  if (!options_.artifacts->commit(ArtifactRecord{
          .build = active.record.id,
          .pkgbase = active.record.pkgbase,
          .commit = active.record.commit,
          .created_at = now(),
          .files = std::move(*moved),
      })) {
    return BuildReason::PackageInvalid;
  }
  return BuildReason::None;
}

EngineResult BuildEngine::cancel(std::string_view build, BuildReason reason) {
  Active* active = activeFor(build);
  if (active != nullptr && active != active_.get()) {
    return endParked(build, BuildState::Cancelled, reason) ? EngineResult{} : result(BuildReason::DiskSpace);
  }
  if (active == nullptr) {
    auto record = options_.store->loadBuild(build);
    if (!record) {
      return result(BuildReason::UnknownBuild);
    }
    if (record->state != BuildState::Building) {
      return result(BuildReason::WrongState);
    }
    if (record->unit.empty() || !options_.units->stop(record->unit)) {
      return result(BuildReason::SandboxUnavailable);
    }
    if (!writeState(*record, BuildState::Cancelled, BuildReason::ServiceRestarted)) {
      return result(BuildReason::DiskSpace);
    }
    removeWork(record->id);
    publish(*record);
    return {};
  }
  switch (active->record.state) {
    case BuildState::Planning:
    case BuildState::Reviewing:
      return endActive(BuildState::Cancelled, reason) ? EngineResult{} : result(BuildReason::DiskSpace);
    case BuildState::Building: {
      const auto process = active->unit;
      if (!active->unit_inactive && !options_.units->stop(active->record.unit)) {
        return result(BuildReason::SandboxUnavailable);
      }
      active->unit_inactive = true;
      if (!endActive(BuildState::Cancelled, reason)) {
        return result(BuildReason::DiskSpace);
      }
      if (process) {
        process->terminate();
      }
      return {};
    }
    default:
      return result(BuildReason::WrongState);
  }
}

void BuildEngine::interrupt() {
  interrupted_ = true;
  options_.processes->interrupt();
}

std::vector<BuildRecord> BuildEngine::list() const {
  auto records = options_.store->loadBuilds();
  if (active_) {
    std::erase_if(records, [&](const BuildRecord& record) { return record.id == active_->record.id; });
    records.push_back(active_->record);
  }
  std::ranges::sort(records, [](const BuildRecord& left, const BuildRecord& right) {
    return left.started_at != right.started_at ? left.started_at > right.started_at : left.id > right.id;
  });
  return records;
}

std::vector<OutputInfo> BuildEngine::outputs(std::string_view build) const {
  const auto record = findRecord(build);
  const auto artifact = options_.artifacts->load(std::string(build));
  if (!record || !artifact) {
    return {};
  }
  const auto siblings = options_.installed->installedOfBase(record->pkgbase);
  std::vector<OutputInfo> result;
  for (const ArtifactFile& file : artifact->files) {
    const bool installed = std::ranges::find(siblings, file.pkgname) != siblings.end();
    result.push_back(OutputInfo{
        .pkgname = file.pkgname,
        .version = file.version,
        .arch = file.arch,
        .kind = file.kind,
        .preselected = file.kind == OutputKind::Regular &&
                       (file.pkgname == record->pkgname || (record->kind != BuildKind::Install && installed)),
        .installed = installed,
        .size = file.size,
    });
  }
  return result;
}

std::optional<std::chrono::milliseconds> BuildEngine::buildTimeout() const {
  if (!active_ || !active_->timeout.isActive()) {
    return std::nullopt;
  }
  return std::chrono::milliseconds(active_->timeout.interval());
}

const LogBuffer* BuildEngine::buffer(std::string_view build) const {
  const Active* active = activeFor(build);
  return active != nullptr ? &active->buffer : nullptr;
}

}  // namespace holonight_packages_build_runner

namespace holonight_packages_build_runner {

bool BuildEngine::writeState(BuildRecord& record, BuildState state, BuildReason reason) {
  auto next = record;
  if (!holonight_packages_build::transition(next, state, reason, now()) || !persist(next)) {
    return false;
  }
  record = std::move(next);
  return true;
}

holonight_packages_domain::BuildSummary BuildEngine::summaryOf(const BuildRecord& record) {
  return {
      .id = record.id,
      .pkgbase = record.pkgbase,
      .pkgname = record.pkgname,
      .kind = record.kind,
      .state = record.state,
      .reason = record.reason,
      .reason_text = record.reason == BuildReason::None ? std::string() : result(record.reason).text,
      .commit = record.commit,
      .approved = record.approved,
      .started_at = record.started_at,
      .ended_at = record.ended_at,
      .batch = record.batch,
  };
}

void BuildEngine::sweepArtifacts() {
  std::set<std::string> keep;
  for (BuildRecord record : options_.store->loadBuilds()) {
    if (holonight_packages_domain::isActiveBuildState(record.state)) {
      keep.insert(record.id);
    } else if (record.state == BuildState::Ready) {
      const auto artifact = options_.artifacts->load(record.id);
      if ((artifact && !options_.artifacts->expired(*artifact, now())) ||
          !writeState(record, BuildState::Cancelled, BuildReason::Expired)) {
        keep.insert(record.id);
      } else {
        (void)options_.artifacts->discard(record.id);
        publish(record);
      }
    }
  }
  (void)options_.artifacts->sweep(now(), keep);
}

bool BuildEngine::slotBusy(std::string_view batch) const {
  if (active_ || lookup_pending_) {
    return true;
  }
  return std::ranges::any_of(options_.store->loadBuilds(), [batch](const BuildRecord& record) {
    return (batch.empty() || record.batch != batch) &&
           (record.state == BuildState::Planning || record.state == BuildState::Reviewing ||
            record.state == BuildState::Building || record.state == BuildState::Installing);
  });
}

BeginInstallReply BuildEngine::beginInstall(std::string_view build, const std::vector<std::string>& selected,
                                            std::string_view caller) {
  BeginInstallReply reply{.result = {}, .files = {}};
  auto record = options_.store->loadBuild(build);
  // The members of one batch install together: their own installing records do not make the slot busy.
  if (slotBusy(record ? std::string_view(record->batch) : std::string_view())) {
    reply.result = result(BuildReason::Busy);
    return reply;
  }
  if (!record) {
    reply.result = result(BuildReason::UnknownBuild);
    return reply;
  }
  if (!install_builds_.empty() && (record->batch.empty() || caller != install_owner_)) {
    reply.result = result(BuildReason::Busy);
    return reply;
  }
  const auto artifact = options_.artifacts->load(record->id);
  if (record->state != BuildState::Ready || !artifact || selected.empty()) {
    reply.result = result(BuildReason::WrongState);
    return reply;
  }
  for (const std::string& name : selected) {
    const auto file = std::ranges::find(artifact->files, name, &ArtifactFile::pkgname);
    if (file == artifact->files.end()) {
      reply.files.clear();
      reply.result = result(BuildReason::WrongState);
      return reply;
    }
    auto opened = options_.artifacts->open(record->id, file->file_name);
    const auto digest = opened ? holonight_packages_persistence::fileSha256(opened->descriptor()) : std::nullopt;
    if (!opened || digest != file->sha256) {
      reply.files.clear();
      reply.result = result(BuildReason::PackageInvalid);
      return reply;
    }
    reply.files.push_back(OpenedArtifact{.file = *file, .descriptor = std::move(*opened)});
  }
  if (!writeState(*record, BuildState::Installing, BuildReason::None)) {
    reply.files.clear();
    reply.result = result(BuildReason::DiskSpace);
  } else {
    install_owner_ = caller;
    install_builds_.insert(std::string(build));
    publish(*record);
  }
  return reply;
}

void BuildEngine::installCallerLeft(std::string_view caller) {
  if (install_builds_.empty() || install_owner_ != caller) {
    return;
  }
  for (const std::string& build : std::set<std::string, std::less<>>(install_builds_)) {
    (void)endInstall(build, false, BuildReason::InstallOutcomeUnknown, caller);
  }
}

EngineResult BuildEngine::endInstall(std::string_view build, bool installed, BuildReason reason,
                                     std::string_view caller) {
  auto record = options_.store->loadBuild(build);
  if (!record) {
    return result(BuildReason::UnknownBuild);
  }
  if (record->state != BuildState::Installing || caller != install_owner_ ||
      (!install_builds_.empty() && !install_builds_.contains(build))) {
    return result(BuildReason::WrongState);
  }
  if (!writeState(*record, installed ? BuildState::Installed : BuildState::Ready, reason)) {
    return result(BuildReason::DiskSpace);
  }
  if (const auto entry = install_builds_.find(build); entry != install_builds_.end()) {
    install_builds_.erase(entry);
  }
  if (install_builds_.empty()) {
    install_owner_.clear();
  }
  if (installed) {
    (void)options_.artifacts->discard(record->id);  // installed: the files are no longer needed
    options_.store->prune();
  }
  publish(*record);
  return {};
}

EngineResult BuildEngine::discard(std::string_view build) {
  auto record = options_.store->loadBuild(build);
  if (!record) {
    return result(BuildReason::UnknownBuild);
  }
  if (record->state != BuildState::Ready) {
    return result(BuildReason::WrongState);
  }
  if (!writeState(*record, BuildState::Cancelled, BuildReason::Discarded)) {
    return result(BuildReason::DiskSpace);
  }
  (void)options_.artifacts->discard(record->id);
  publish(*record);
  options_.store->prune();
  return {};
}

std::vector<std::string> BuildEngine::cleanup(std::string_view build) const {
  const auto record = findRecord(build);
  if (!record || holonight_packages_domain::isActiveBuildState(record->state)) {
    return {};
  }
  return cleanupOf(record->build_only);
}

std::vector<std::string> BuildEngine::cleanupOf(const std::vector<std::string>& recorded) const {
  options_.oracle->refresh();
  std::set<std::string> toolchain{"git", "base-devel"};
  for (const std::string& member : options_.oracle->groupOrMetaMembers("base-devel")) {
    toolchain.insert(member.substr(0, member.find_first_of("<>=")));
  }
  std::vector<std::string> offered;
  for (const std::string& name : recorded) {
    const auto facts = options_.installed->factsOf(name);
    if (facts && facts->dependency_reason && facts->required_by.empty() && !toolchain.contains(name)) {
      offered.push_back(name);
    }
  }
  std::ranges::sort(offered);
  offered.erase(std::ranges::unique(offered).begin(), offered.end());
  return offered;
}

void BuildEngine::dismissCleanup(std::string_view build) {
  auto record = options_.store->loadBuild(build);
  if (!record || record->build_only.empty() || holonight_packages_domain::isActiveBuildState(record->state)) {
    return;
  }
  record->build_only.clear();
  (void)options_.store->saveBuild(*record);
}

}  // namespace holonight_packages_build_runner
