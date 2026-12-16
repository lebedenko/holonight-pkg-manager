#pragma once

#include "holonight_packages_domain/build_ports.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>

namespace holonight_packages_persistence {

// aur-build-workflow DESIGN 4.6: the retention numbers of the state directory. The defaults are the production values.
struct BuildStoreLimits {
  std::size_t logs_kept = 10;
  std::uint64_t logs_total_max = std::uint64_t{50} * 1024 * 1024;
  std::size_t records_kept = 10;
  std::size_t approvals_per_pkgbase = 5;
  std::uint64_t record_file_max = std::uint64_t{256} * 1024;
};

// The build and approval records and the kept logs in the state directory (DESIGN 4.5):
//   <state>/builds/<id>.json, <state>/logs/<id>.log, <state>/approvals/<pkgbase>/<commit>.json
// Directories are 0700 and files 0600 (REQ-NF-006). Every JSON file is written atomically. Not thread-safe: the build
// engine thread owns it.
class JsonBuildStore final : public holonight_packages_domain::BuildStore {
 public:
  explicit JsonBuildStore(std::filesystem::path state_dir, BuildStoreLimits limits = {});

  [[nodiscard]] std::expected<void, std::string> saveBuild(
      const holonight_packages_domain::BuildRecord& record) override;
  [[nodiscard]] std::optional<holonight_packages_domain::BuildRecord> loadBuild(std::string_view build) const override;
  [[nodiscard]] std::vector<holonight_packages_domain::BuildRecord> loadBuilds() const override;

  [[nodiscard]] std::expected<void, std::string> saveApproval(
      const holonight_packages_domain::ApprovalRecord& approval) override;
  [[nodiscard]] std::optional<holonight_packages_domain::ApprovalRecord> latestApproval(
      std::string_view pkgbase) const override;

  [[nodiscard]] std::expected<std::filesystem::path, std::string> createLog(std::string_view build) override;
  [[nodiscard]] std::filesystem::path logPath(std::string_view build) const override;

  void prune() override;

  // aur-bulk-update DESIGN 4.3 (D-C8): the record and the log of a member of a batch for which `retained` answers
  // true are never pruned (an open batch, or one whose cleanup offer is still open). Unset: no batch is retained.
  void setRetainedBatch(std::function<bool(std::string_view batch)> retained) { retained_batch_ = std::move(retained); }

  // Fault injection for tests: runs before each rename; false fails that write.
  void setBeforeRename(std::function<bool()> hook) { before_rename_ = std::move(hook); }

 private:
  [[nodiscard]] std::filesystem::path buildsDir() const { return state_dir_ / "builds"; }
  [[nodiscard]] std::filesystem::path logsDir() const { return state_dir_ / "logs"; }
  [[nodiscard]] std::filesystem::path approvalsDir() const { return state_dir_ / "approvals"; }
  [[nodiscard]] std::vector<holonight_packages_domain::ApprovalRecord> approvalsOf(std::string_view pkgbase) const;
  [[nodiscard]] std::expected<void, std::string> write(const std::filesystem::path& file, std::string_view prefix,
                                                       const std::string& bytes);
  void pruneRecords(const std::vector<holonight_packages_domain::BuildRecord>& records) const;
  void pruneLogs(const std::vector<holonight_packages_domain::BuildRecord>& records) const;
  [[nodiscard]] bool retainedByBatch(const holonight_packages_domain::BuildRecord& record) const;

  std::filesystem::path state_dir_;
  BuildStoreLimits limits_;
  std::function<bool()> before_rename_;
  std::function<bool(std::string_view)> retained_batch_;
};

}  // namespace holonight_packages_persistence
