#pragma once

#include "holonight_packages_application/update_check_ports.h"
#include "holonight_packages_build/build_limits.h"
#include "holonight_packages_build/build_reasons.h"
#include "holonight_packages_build/log_buffer.h"
#include "holonight_packages_build/process_runner.h"
#include "holonight_packages_build/sandbox_command.h"
#include "holonight_packages_build_runner/sandbox_runner.h"
#include "holonight_packages_domain/build_ports.h"
#include "holonight_packages_domain/build_types.h"
#include "holonight_packages_persistence/artifact_store.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_build_runner {

struct StepOutcome;  // a failed plan step (build_engine.cpp)

struct BuildEngineOptions {
  std::shared_ptr<holonight_packages_build::ProcessRunner> processes;
  std::shared_ptr<holonight_packages_domain::UserUnitManager> units;
  std::shared_ptr<holonight_packages_domain::BuildStore> store;
  std::shared_ptr<holonight_packages_persistence::ArtifactStore> artifacts;
  std::shared_ptr<holonight_packages_domain::DependencyOracle> oracle;
  std::shared_ptr<const holonight_packages_domain::InstallStateSource> installed;
  std::shared_ptr<const holonight_packages_domain::BuiltPackageReader> reader;
  holonight_packages_domain::AurInfoPort* aur = nullptr;  // not owned; outlives the engine
  std::function<bool()> aur_enabled;
  // The sandbox probe (SandboxProbe::check in production): nullopt when the sandbox works.
  std::function<std::optional<holonight_packages_build::SandboxFailure>()> probe;
  std::string git_base;             // "https://aur.archlinux.org/" or the validated Phase 4a override
  std::filesystem::path cache_dir;  // C: the work directories are C/builds/<id>
  holonight_packages_build::BuildLimits limits;
  std::shared_ptr<const holonight_packages_application::Clock> clock;
  std::function<std::string()> new_id;  // 32 lowercase hex characters from a CSPRNG
  std::uint32_t cpu_count = 1;
  SandboxClient client;
  std::shared_ptr<holonight_packages_domain::BuildJournal> journal;  // may be null
  // Free bytes on the file system of `path`; std::filesystem::space when empty.
  std::function<std::uint64_t(const std::filesystem::path& path)> free_space;
};

using EngineResult = holonight_packages_domain::BuildResult;

// aur-bulk-update DESIGN 5.3 (D-C4): a plan made for a member of a batch. The record carries the batch id, the busy
// refusal ignores the other members of the same batch, and a member that reaches reviewing is parked: it keeps its
// clone and gets no idle timer (the batch owns one).
struct BatchTag {
  std::string batch;
};

using OutputInfo = holonight_packages_domain::BuildOutput;

struct PlanReply {
  EngineResult result;
  std::optional<holonight_packages_domain::BuildRecord> build;  // empty when no record was created
  holonight_packages_domain::ReviewKind review_kind = holonight_packages_domain::ReviewKind::Full;
  std::string baseline;
  std::vector<holonight_packages_domain::DependencyEntry> dependencies;
  std::vector<OutputInfo> outputs;
  std::vector<std::string> missing_official;  // what plan (a) installs, sorted
};

using ReviewFile = holonight_packages_domain::ReviewFileInfo;

struct ReviewFilesReply {
  EngineResult result;
  std::vector<ReviewFile> files;
};

struct ReviewTextReply {
  EngineResult result;
  std::string text;  // valid UTF-8, at most the review text cap
  bool truncated = false;
  std::uint64_t total = 0;
};

// One file handed to the helper: its record and a read-only descriptor checked against the record.
struct OpenedArtifact {
  holonight_packages_domain::ArtifactFile file;
  holonight_packages_persistence::ReadOnlyFile descriptor;
};

struct BeginInstallReply {
  EngineResult result;
  std::vector<OpenedArtifact> files;
};

// What the service relays: every state change (after it is persisted) and every accepted log line.
struct BuildEngineEvents {
  std::function<void(const holonight_packages_domain::BuildRecord& build)> state_changed;
  std::function<void(std::string_view build, const holonight_packages_build::LogLine& line)> log_line;
};

// aur-build-workflow DESIGN 5.5: the build pipeline on the `build` thread. Every call except interrupt() runs on that
// thread. Git steps run synchronously there; the sandbox unit runs asynchronously, so a cancel and the timers are
// served while it builds.
class BuildEngine {
 public:
  BuildEngine(BuildEngineOptions options, BuildEngineEvents events);
  ~BuildEngine();
  BuildEngine(const BuildEngine&) = delete;
  BuildEngine& operator=(const BuildEngine&) = delete;
  BuildEngine(BuildEngine&&) = delete;
  BuildEngine& operator=(BuildEngine&&) = delete;

  // Step 8: at service start, before the first call is served (REQ-F-046).
  void recover();

  // The names that git or the base-devel members need and that are not installed.
  [[nodiscard]] std::vector<std::string> checkToolchain() const;
  // The cached sandbox probe as a refusal (aur-bulk-update DESIGN 5.3: Begin runs it once).
  [[nodiscard]] std::optional<EngineResult> probeRefusal() const;
  // A build holds the slot: one is planned, reviewed, built or installed (aur-bulk-update REQ-F-031).
  [[nodiscard]] bool busy() const { return slotBusy() || !parked_.empty(); }

  // Step 1. `reply` runs once, on this thread's event loop or inline for a refusal before any request.
  void plan(const std::string& pkgname, holonight_packages_domain::BuildKind intent,
            std::function<void(PlanReply)> reply, std::optional<BatchTag> batch = std::nullopt);
  [[nodiscard]] ReviewFilesReply reviewFiles(std::string_view build);
  [[nodiscard]] ReviewTextReply reviewText(std::string_view build, std::size_t index, bool diff);
  // Step 2 (REQ-F-021).
  [[nodiscard]] EngineResult approve(std::string_view build, std::string_view commit);
  // Step 3: returns once the unit was started or the start was refused.
  [[nodiscard]] EngineResult start(std::string_view build);
  // BatchEngine owns recovery. Never release an active member until its final write succeeds.
  void setBatchWriteFailure(std::function<void(const holonight_packages_domain::BuildRecord&)> handler);
  [[nodiscard]] bool releaseBatchWork(std::string_view batch,
                                      const std::optional<holonight_packages_domain::BuildRecord>& completed);

  // Step 6. `reason` is written on the record (a skip, a drop, a batch cancel); a parked member is ended too.
  [[nodiscard]] EngineResult cancel(std::string_view build, holonight_packages_domain::BuildReason reason =
                                                                holonight_packages_domain::BuildReason::None);
  // Thread-safe: ends the git step in progress and the plan steps after it, so a queued cancel() is served at once.
  void interrupt();

  // Step 7 (DESIGN 5.5). beginInstall moves a ready build to installing and opens each selected output read-only,
  // checking type, size and SHA-256 against the artifact record (REQ-F-025).
  [[nodiscard]] BeginInstallReply beginInstall(std::string_view build, const std::vector<std::string>& selected,
                                               std::string_view caller = {});
  void installCallerLeft(std::string_view caller);
  [[nodiscard]] PlanReply reviewPlan(std::string_view build) const;
  // installed: installing to installed; otherwise back to ready, so the artifact stays.
  [[nodiscard]] EngineResult endInstall(
      std::string_view build, bool installed,
      holonight_packages_domain::BuildReason reason = holonight_packages_domain::BuildReason::None,
      std::string_view caller = {});
  // Deletes the artifact, keeps the log; a ready build becomes cancelled with the reason discarded (REQ-F-048).
  [[nodiscard]] EngineResult discard(std::string_view build);
  // REQ-F-044: the recorded build-only packages still installed as dependencies, required by nothing, and not git,
  // base-devel or a base-devel member.
  [[nodiscard]] std::vector<std::string> cleanup(std::string_view build) const;
  // The same filter for any list of recorded names (a batch's union, aur-bulk-update REQ-F-043, REQ-F-044).
  [[nodiscard]] std::vector<std::string> cleanupOf(const std::vector<std::string>& recorded) const;
  void dismissCleanup(std::string_view build);
  // Deletes expired artifacts (never of an installing build) and ends their ready builds with the reason expired.
  void sweepArtifacts();

  // A record as the interface shows it.
  [[nodiscard]] static holonight_packages_domain::BuildSummary summaryOf(
      const holonight_packages_domain::BuildRecord& record);

  // Every kept build, newest start first.
  [[nodiscard]] std::vector<holonight_packages_domain::BuildRecord> list() const;
  // The outputs of a ready build (debug outputs are never preselected).
  [[nodiscard]] std::vector<OutputInfo> outputs(std::string_view build) const;
  // The interval of the running build's timer, for the production-value test.
  [[nodiscard]] std::optional<std::chrono::milliseconds> buildTimeout() const;
  // The kept log lines of the running build.
  [[nodiscard]] const holonight_packages_build::LogBuffer* buffer(std::string_view build) const;

 private:
  struct Active;

  using AurAnswer = std::expected<std::vector<holonight_packages_domain::AurInfoPort::Record>, std::string>;

  [[nodiscard]] std::optional<EngineResult> planRefusal(const std::string& pkgname,
                                                        holonight_packages_domain::BuildKind intent);
  void planFound(const std::string& pkgname, holonight_packages_domain::BuildKind intent, const AurAnswer& answer,
                 std::function<void(PlanReply)> done, const std::string& batch);
  [[nodiscard]] std::optional<StepOutcome> fetchRecipe(Active& active) const;
  void failPlan(const StepOutcome& failure, const std::function<void(PlanReply)>& done);
  [[nodiscard]] std::optional<EngineResult> startRefusal(Active& active) const;
  [[nodiscard]] std::optional<EngineResult> prepareBox(Active& active) const;
  void planWithRecord(const std::string& pkgname, holonight_packages_domain::BuildKind intent, std::string pkgbase,
                      std::function<void(PlanReply)> done, const std::string& batch);
  void planDependencies(const std::string& build, const std::function<void(PlanReply)>& done,
                        std::vector<std::string> aurNames);
  [[nodiscard]] PlanReply planReply(EngineResult outcome) const;
  [[nodiscard]] static PlanReply planReplyOf(EngineResult outcome, const Active& active);
  bool endParked(std::string_view build, holonight_packages_domain::BuildState state,
                 holonight_packages_domain::BuildReason reason);
  [[nodiscard]] std::int64_t now() const;
  [[nodiscard]] Active* activeFor(std::string_view build) const;
  [[nodiscard]] std::expected<void, std::string> persist(const holonight_packages_domain::BuildRecord& record);
  void publish(const holonight_packages_domain::BuildRecord& record);
  // Ignores the records of `batch` when it is not empty.
  [[nodiscard]] bool slotBusy(std::string_view batch = {}) const;
  bool lookup_pending_ = false;
  std::string install_owner_;
  std::set<std::string, std::less<>> install_builds_;  // one build, or the members of one batch
  void journalRefusal(std::string_view build, std::string_view pkgbase, holonight_packages_domain::BuildReason reason);
  [[nodiscard]] EngineResult startChecked(std::string_view build);
  // Commit the transition before cleanup and publication.
  [[nodiscard]] bool writeState(holonight_packages_domain::BuildRecord& record,
                                holonight_packages_domain::BuildState state,
                                holonight_packages_domain::BuildReason reason);
  bool setState(holonight_packages_domain::BuildState state, holonight_packages_domain::BuildReason reason);
  bool endActive(holonight_packages_domain::BuildState state, holonight_packages_domain::BuildReason reason);
  void removeWork(std::string_view build) const;
  [[nodiscard]] std::filesystem::path workOf(std::string_view build) const;
  void armIdle(Active& active);
  void onOutput(std::string_view chunk);
  void acceptLine(const std::string& line);
  void stopUnit(holonight_packages_domain::BuildReason reason);
  void onUnitFinished(const holonight_packages_build::ProcessResult& finished);
  [[nodiscard]] holonight_packages_domain::BuildReason keepOutputs();
  [[nodiscard]] std::optional<holonight_packages_domain::BuildRecord> findRecord(std::string_view build) const;

  BuildEngineOptions options_;
  BuildEngineEvents events_;
  std::function<void(const holonight_packages_domain::BuildRecord&)> batch_write_failure_;
  std::unique_ptr<Active> active_;
  std::map<std::string, std::unique_ptr<Active>, std::less<>> parked_;  // batch members in reviewing
  std::shared_ptr<bool> alive_;
  std::atomic<bool> interrupted_{false};
  std::map<std::string, holonight_packages_domain::BuildState, std::less<>> journaled_;  // last state per build
};

}  // namespace holonight_packages_build_runner
