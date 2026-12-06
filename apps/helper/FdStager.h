#pragma once

#include "holonight_packages_application/local_package_stager.h"
#include "holonight_packages_application/scratch_roots.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>

namespace holonight_helper {

// The caps of one PrepareLocalPlan (local-package design DESIGN 5.6). Tests make them small.
struct StagingLimits {
  std::uint64_t max_file_bytes = std::uint64_t{2} << 30U;   // 2 GiB
  std::uint64_t max_total_bytes = std::uint64_t{4} << 30U;  // 4 GiB
  std::uint64_t reserve_bytes = std::uint64_t{256} << 20U;  // free space kept on the state directory
  std::size_t max_files = 16;
};

// Copies each received descriptor into `<staging root>/<n>.pkg` (mode 0600, O_EXCL, O_NOFOLLOW) with pread at explicit
// offsets, so the shared file offset of a D-Bus descriptor is never used, and hashes the copy while it is written. The
// source must be a regular file whose size is the same before and after the copy. No caller string becomes part of a
// path. `free_bytes` reports the free space of the state directory (statvfs in production).
class FdStager final : public holonight_packages_application::LocalPackageStager {
 public:
  using FreeBytes = std::function<std::optional<std::uint64_t>(const std::filesystem::path&)>;

  explicit FdStager(holonight_packages_application::ScratchRoots& roots, StagingLimits limits = {},
                    FreeBytes free_bytes = {});

  [[nodiscard]] std::expected<holonight_packages_application::StagedPackages,
                              holonight_packages_domain::TransactionFailure>
  stage(std::vector<holonight_packages_application::StageInput> inputs) override;
  void discard(const std::filesystem::path& root) noexcept override;

 private:
  holonight_packages_application::ScratchRoots* roots_;
  StagingLimits limits_;
  FreeBytes free_bytes_;
};

}  // namespace holonight_helper
