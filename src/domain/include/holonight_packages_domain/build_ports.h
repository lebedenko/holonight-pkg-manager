#pragma once

#include "holonight_packages_domain/build_types.h"

#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The ports of the AUR build workflow (aur-build-workflow DESIGN 4.1). The libalpm implementations live in
// holonight_packages_backends, so the pure build library never links libalpm.
namespace holonight_packages_domain {

struct SatisfierInfo {
  std::string package;
  std::string repository;
  bool compatible = true;  // empty for an installed package

  bool operator==(const SatisfierInfo&) const = default;
};

// Answers dependency questions from the local and sync databases.
class DependencyOracle {
 public:
  DependencyOracle() = default;
  DependencyOracle(const DependencyOracle&) = default;
  DependencyOracle(DependencyOracle&&) = default;
  DependencyOracle& operator=(const DependencyOracle&) = default;
  DependencyOracle& operator=(DependencyOracle&&) = default;
  virtual ~DependencyOracle();

  // Forgets cached local database state, so the next question sees the latest install (plan (a) ran in between).
  virtual void refresh() {}

  // An installed package that satisfies `dependency` (name, provides, version rule).
  [[nodiscard]] virtual std::optional<SatisfierInfo> installedSatisfier(std::string_view dependency) const = 0;
  // A sync package that satisfies it: the exact name first, else the first provider in database order (D-11).
  [[nodiscard]] virtual std::optional<SatisfierInfo> syncSatisfier(std::string_view dependency) const = 0;
  // The sync repository that holds a package of exactly this name (REQ-F-014).
  [[nodiscard]] virtual std::optional<std::string> syncRepositoryOf(std::string_view package) const = 0;
  // The members of a sync group of this name, or else the dependency names of a sync package of this name.
  [[nodiscard]] virtual std::vector<std::string> groupOrMetaMembers(std::string_view name) const = 0;
  [[nodiscard]] virtual bool isInstalled(std::string_view package) const = 0;
  [[nodiscard]] virtual std::string hostArchitecture() const = 0;
};

// Local database facts for the cleanup offer and the installed siblings of a pkgbase.
class InstallStateSource {
 public:
  InstallStateSource() = default;
  InstallStateSource(const InstallStateSource&) = default;
  InstallStateSource(InstallStateSource&&) = default;
  InstallStateSource& operator=(const InstallStateSource&) = default;
  InstallStateSource& operator=(InstallStateSource&&) = default;
  virtual ~InstallStateSource();

  struct Facts {
    std::string version;
    bool dependency_reason = false;
    std::vector<std::string> required_by;
    std::string base;

    bool operator==(const Facts&) const = default;
  };
  [[nodiscard]] virtual std::optional<Facts> factsOf(std::string_view package) const = 0;
  [[nodiscard]] virtual std::vector<std::string> installedOfBase(std::string_view pkgbase) const = 0;
};

// The .PKGINFO of a built package file, read with no signature check.
struct BuiltPackageInfo {
  std::string name;
  std::string base;
  std::string version;
  std::string arch;

  bool operator==(const BuiltPackageInfo&) const = default;
};

class BuiltPackageReader {
 public:
  BuiltPackageReader() = default;
  BuiltPackageReader(const BuiltPackageReader&) = default;
  BuiltPackageReader(BuiltPackageReader&&) = default;
  BuiltPackageReader& operator=(const BuiltPackageReader&) = default;
  BuiltPackageReader& operator=(BuiltPackageReader&&) = default;
  virtual ~BuiltPackageReader();

  // The error is a short journal text, never shown to the user.
  [[nodiscard]] virtual std::expected<BuiltPackageInfo, std::string> read(const std::filesystem::path& file) const = 0;
};

// Exact-name AUR info lookups, implemented by the Phase 4a AUR service (its thread and rate limiter).
class AurInfoPort {
 public:
  AurInfoPort() = default;
  AurInfoPort(const AurInfoPort&) = default;
  AurInfoPort(AurInfoPort&&) = default;
  AurInfoPort& operator=(const AurInfoPort&) = default;
  AurInfoPort& operator=(AurInfoPort&&) = default;
  virtual ~AurInfoPort();

  struct Record {
    std::string name;
    std::string package_base;
    std::string version;

    bool operator==(const Record&) const = default;
  };
  // The error is the Phase 4a failure text.
  using Done = std::function<void(std::expected<std::vector<Record>, std::string>)>;
  // `done` runs on the caller's event loop, never inline.
  virtual void lookup(std::vector<std::string> names, Done done) = 0;
};

// The persisted build and approval records and the kept logs (DESIGN 4.5, 4.6). Every write is atomic: a failed write
// leaves the previous file byte-identical (REQ-F-017, REQ-NF-006).
class BuildStore {
 public:
  BuildStore() = default;
  BuildStore(const BuildStore&) = default;
  BuildStore(BuildStore&&) = default;
  BuildStore& operator=(const BuildStore&) = default;
  BuildStore& operator=(BuildStore&&) = default;
  virtual ~BuildStore();

  // Writes the record of `record.id`; the error is a text for the journal.
  [[nodiscard]] virtual std::expected<void, std::string> saveBuild(const BuildRecord& record) = 0;
  [[nodiscard]] virtual std::optional<BuildRecord> loadBuild(std::string_view build) const = 0;
  // Every valid record, oldest start first; an invalid file is skipped.
  [[nodiscard]] virtual std::vector<BuildRecord> loadBuilds() const = 0;

  // Writes one approval record (REQ-F-021) and drops the oldest of that pkgbase beyond the kept count.
  [[nodiscard]] virtual std::expected<void, std::string> saveApproval(const ApprovalRecord& approval) = 0;
  // The newest approval of `pkgbase` (largest approved_at): the baseline of the next review.
  [[nodiscard]] virtual std::optional<ApprovalRecord> latestApproval(std::string_view pkgbase) const = 0;

  // Creates the empty kept log of `id` (owner-only) and returns its path.
  [[nodiscard]] virtual std::expected<std::filesystem::path, std::string> createLog(std::string_view build) = 0;
  [[nodiscard]] virtual std::filesystem::path logPath(std::string_view build) const = 0;

  // Retention (REQ-F-036, REQ-NF-004): logs and records of ended builds beyond the kept counts and sizes. An active
  // build, a ready build and an installing build are never touched.
  virtual void prune() = 0;
};

// The systemd user manager, for the build and probe units (DESIGN 5.4). Production: D-Bus StopUnit, GetUnit and
// KillUnit on the session bus; tests: a fake that records every call.
class UserUnitManager {
 public:
  UserUnitManager() = default;
  UserUnitManager(const UserUnitManager&) = default;
  UserUnitManager(UserUnitManager&&) = default;
  UserUnitManager& operator=(const UserUnitManager&) = default;
  UserUnitManager& operator=(UserUnitManager&&) = default;
  virtual ~UserUnitManager();

  // Stops `unit` (a name without ".service"): StopUnit and a wait of at most 40 s, then SIGKILL to every process of
  // the unit if it still exists. True when the unit is gone afterwards.
  virtual bool stop(std::string_view unit) = 0;
  [[nodiscard]] virtual bool exists(std::string_view unit) const = 0;
};

// One journal line (DESIGN 5.5, REQ-F-064): ids, names and codes only, never recipe text.
struct BuildJournalEntry {
  BuildRef build;       // empty for a refusal before a record exists
  std::string pkgbase;  // the validated pkgbase, or the validated requested name before the lookup; may be empty
  std::optional<BuildState> state;
  std::string outcome;  // "ok", "refused" or "failed"
  BuildReason reason = BuildReason::None;
  std::string batch;  // the batch of a member build (aur-bulk-update REQ-NF-003), empty otherwise

  bool operator==(const BuildJournalEntry&) const = default;
};

// "build <id|-> pkgbase=<p|-> state=<s|-> outcome=<o> reason=<code|->", then " batch=<id>" for a member build
[[nodiscard]] std::string buildJournalLine(const BuildJournalEntry& entry);

class BuildJournal {
 public:
  BuildJournal() = default;
  BuildJournal(const BuildJournal&) = default;
  BuildJournal(BuildJournal&&) = default;
  BuildJournal& operator=(const BuildJournal&) = default;
  BuildJournal& operator=(BuildJournal&&) = default;
  virtual ~BuildJournal();

  virtual void write(const BuildJournalEntry& entry) = 0;
};

}  // namespace holonight_packages_domain
