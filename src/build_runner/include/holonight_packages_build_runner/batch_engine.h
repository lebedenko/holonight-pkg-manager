#pragma once

#include "holonight_packages_application/update_check_ports.h"
#include "holonight_packages_build/batch_rules.h"
#include "holonight_packages_build/build_limits.h"
#include "holonight_packages_build_runner/build_engine.h"
#include "holonight_packages_domain/aur_status.h"
#include "holonight_packages_domain/batch_ports.h"
#include "holonight_packages_domain/batch_types.h"
#include "holonight_packages_domain/build_ports.h"

#include <QTimer>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace holonight_packages_build_runner {

struct BatchEngineOptions {
  BuildEngine* engine = nullptr;  // not owned; the same thread
  std::shared_ptr<holonight_packages_domain::BatchStore> store;
  std::shared_ptr<const holonight_packages_domain::CandidateSource> candidates;
  std::shared_ptr<const holonight_packages_domain::InstallStateSource> installed;
  std::shared_ptr<holonight_packages_domain::DependencyOracle> oracle;
  std::shared_ptr<const holonight_packages_application::Clock> clock;
  std::function<void(const std::string& line)> journal;  // one line per batch event (REQ-NF-003); may be empty
  std::function<std::string()> new_id;                   // 32 lowercase hex characters from a CSPRNG
  std::function<bool()> aur_enabled;
  holonight_packages_build::BuildLimits limits;
  holonight_packages_domain::VersionCompare compare;  // libalpm vercmp in production
};

struct BatchEngineEvents {
  // Every persisted change of a batch record (REQ-NF-005: the signal is sent from here).
  std::function<void(const holonight_packages_domain::BatchRecord& batch)> changed;
};

struct BeginReply {
  EngineResult result;
  std::string batch;
  std::vector<std::string> toolchain_missing;  // offered as one toolchain plan before the pre-checks (REQ-F-013)
};

using holonight_packages_domain::MissingDependency;

struct ContinueReply {
  EngineResult result;
  std::vector<MissingDependency> missing;  // empty: the builds started (REQ-F-027)
};

enum class BatchDecision : std::uint8_t { Approve, Drop };

// The result of the helper's local-package install of a batch, as the GUI reports it (DESIGN 5.1).
enum class BatchInstallOutcome : std::uint8_t { Installed, Refused, Busy, Dismissed, NotAuthorized, Failed, Unknown };

struct BatchInstallReply {
  EngineResult result;
  std::vector<OpenedArtifact> files;
};

// aur-bulk-update DESIGN 5.3: the batch pipeline on the `build` thread, beside the BuildEngine it drives. Each member
// runs the single-build path of the engine (plan, approve, start); this class keeps the order, the decisions, one
// idle timer and the batch record.
class BatchEngine {
 public:
  BatchEngine(BatchEngineOptions options, BatchEngineEvents events);
  ~BatchEngine();
  BatchEngine(const BatchEngine&) = delete;
  BatchEngine& operator=(const BatchEngine&) = delete;
  BatchEngine(BatchEngine&&) = delete;
  BatchEngine& operator=(BatchEngine&&) = delete;

  // After BuildEngine::recover(): a running batch ends with service_restarted; nothing resumes (REQ-F-037).
  void recover();

  [[nodiscard]] std::vector<holonight_packages_domain::Candidate> candidates() const;
  // The wire view: the reason texts of the batch and of each member (DESIGN 5.1).
  [[nodiscard]] static holonight_packages_domain::BatchSummary summaryOf(
      const holonight_packages_domain::BatchRecord& record);
  [[nodiscard]] static holonight_packages_domain::CandidateSummary summaryOf(
      const holonight_packages_domain::Candidate& candidate);
  [[nodiscard]] BeginReply begin(const std::vector<std::string>& pkgbases);
  // The pre-checks, one member at a time; `done` runs once, when the batch reaches reviewing or ended, or for a
  // refusal before the first member.
  void plan(std::string_view batch, std::function<void(EngineResult)> done);
  // The same, answered once `planning` is written; the progress goes out through `changed` (the bus Plan method).
  [[nodiscard]] EngineResult startPlan(std::string_view batch);
  [[nodiscard]] EngineResult decide(std::string_view batch, std::string_view pkgbase, BatchDecision decision,
                                    std::string_view commit);
  [[nodiscard]] ContinueReply continueReview(std::string_view batch);
  [[nodiscard]] EngineResult startBuilds(std::string_view batch);
  // Before the builds: the toolchain or plan (a) declined or failed, a cancel (REQ-F-014, REQ-F-026).
  [[nodiscard]] EngineResult end(std::string_view batch, holonight_packages_domain::BuildReason reason);
  [[nodiscard]] EngineResult skip(std::string_view batch);
  [[nodiscard]] EngineResult cancel(std::string_view batch);
  [[nodiscard]] BatchInstallReply beginInstall(std::string_view batch, const std::vector<std::string>& pkgbases,
                                               std::string_view caller = {});
  [[nodiscard]] EngineResult endInstall(std::string_view batch, BatchInstallOutcome outcome,
                                        std::string_view caller = {});
  // The client that began the install left the bus: the outcome is unknown (DESIGN 5.3 step 11).
  void installCallerLeft(std::string_view caller);
  [[nodiscard]] EngineResult discard(std::string_view batch);
  [[nodiscard]] std::vector<std::string> cleanup(std::string_view batch) const;
  [[nodiscard]] EngineResult dismissCleanup(std::string_view batch);
  // A review read on a member restarts the idle timer (REQ-F-022: "back" is a review action).
  void touch(std::string_view batch);
  // Expired artifacts of a built batch (aur-build-workflow REQ-F-043).
  void sweep();

  // The engine's state_changed hook calls this for every published build record.
  void onBuildChanged(const holonight_packages_domain::BuildRecord& build);

  [[nodiscard]] std::optional<holonight_packages_domain::BatchRecord> get(std::string_view batch) const;
  // Every kept batch, newest creation first.
  [[nodiscard]] std::vector<holonight_packages_domain::BatchRecord> list() const;
  // A batch holds the build slot (REQ-F-031).
  [[nodiscard]] bool running() const;
  // The batch that a build belongs to, while that batch holds its members ("" otherwise).
  [[nodiscard]] std::string batchOf(std::string_view build) const;
  // The interval of the idle timer while it runs, for the production-value test.
  [[nodiscard]] std::optional<std::chrono::milliseconds> idleTimeout() const;

 private:
  [[nodiscard]] std::optional<holonight_packages_domain::BatchRecord> load(std::string_view batch) const;
  [[nodiscard]] bool save(holonight_packages_domain::BatchRecord& record);
  [[nodiscard]] bool moveBatch(holonight_packages_domain::BatchRecord& record,
                               holonight_packages_domain::BatchState state,
                               holonight_packages_domain::BuildReason reason);
  void moveMember(holonight_packages_domain::BatchRecord& record, holonight_packages_domain::BatchMember& member,
                  holonight_packages_domain::MemberState state, holonight_packages_domain::BuildReason reason);
  void planNext(const std::string& batch);
  void planAnswered(const std::string& batch, std::size_t index, const PlanReply& reply);
  void finishPlanning(holonight_packages_domain::BatchRecord& record);
  void later(void (BatchEngine::*step)(const std::string&), const std::string& batch);
  [[nodiscard]] std::optional<holonight_packages_build::MemberRefusal> batchDependency(
      const holonight_packages_domain::BatchRecord& record, const holonight_packages_domain::BatchMember& member,
      const PlanReply& reply) const;
  [[nodiscard]] EngineResult installNames(const holonight_packages_domain::BatchMember& member,
                                          std::vector<std::string>& names) const;
  void startNext(const std::string& batch);
  void finishBuilds(holonight_packages_domain::BatchRecord& record);
  void cancelMemberBuilds(holonight_packages_domain::BatchRecord& record,
                          holonight_packages_domain::BuildReason reason);
  void recordBuildOnly(holonight_packages_domain::BatchRecord& record) const;
  [[nodiscard]] std::vector<std::string> missingNow(const holonight_packages_domain::BatchRecord& record) const;
  void armIdle(const std::string& batch);
  void journal(const holonight_packages_domain::BatchRecord& record, std::string_view pkgbase, std::string_view state,
               std::string_view outcome, holonight_packages_domain::BuildReason reason) const;
  [[nodiscard]] std::int64_t now() const;

  BatchEngineOptions options_;
  BatchEngineEvents events_;
  std::shared_ptr<bool> alive_;
  void memberWriteFailed(const holonight_packages_domain::BuildRecord& build);
  void storageFailure(holonight_packages_domain::BatchRecord record);
  void retryTerminal();
  QTimer retry_;
  int delay_ms_ = 0;
  std::optional<holonight_packages_domain::BatchRecord> pending_;
  std::optional<holonight_packages_domain::BuildRecord> completed_;
  QTimer idle_;
  std::function<void(EngineResult)> plan_done_;
  bool cancelling_ = false;
};

// "batch <id> pkgbase=<p|-> state=<s> outcome=<o> reason=<code|->": no recipe text (REQ-NF-003).
[[nodiscard]] std::string batchJournalLine(std::string_view batch, std::string_view pkgbase, std::string_view state,
                                           std::string_view outcome, holonight_packages_domain::BuildReason reason);

}  // namespace holonight_packages_build_runner
