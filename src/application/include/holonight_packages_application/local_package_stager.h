#pragma once

#include "holonight_packages_domain/transaction_error.h"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <vector>

namespace holonight_packages_application {

// A file descriptor that the stager owns: move-only, closed on destruction. The helper's adaptor duplicates each
// descriptor that it receives over D-Bus into one of these, so no caller-side object can outlive the plan request.
class OwnedDescriptor {
 public:
  OwnedDescriptor() = default;
  explicit OwnedDescriptor(int descriptor) noexcept : descriptor_(descriptor) {}
  OwnedDescriptor(const OwnedDescriptor&) = delete;
  OwnedDescriptor& operator=(const OwnedDescriptor&) = delete;
  OwnedDescriptor(OwnedDescriptor&& other) noexcept;
  OwnedDescriptor& operator=(OwnedDescriptor&& other) noexcept;
  ~OwnedDescriptor();

  [[nodiscard]] int get() const noexcept { return descriptor_; }
  [[nodiscard]] bool valid() const noexcept { return descriptor_ >= 0; }
  void reset() noexcept;

 private:
  int descriptor_ = -1;
};

// One file to stage: the package name it is expected to hold (used only to name a failure) and its descriptor.
struct StageInput {
  std::string name;
  OwnedDescriptor descriptor;
};

struct StagedFile {
  std::filesystem::path path;  // inside the staging root; the file name is chosen by the stager
  std::string sha256;          // 64 lowercase hex characters of the staged copy
  std::uint64_t size = 0;
};

struct StagedPackages {
  std::filesystem::path root;
  std::vector<StagedFile> files;  // in the order of the inputs
};

// Copies locally built package files into a private staging root of the helper (aur-build-workflow REQ-F-049,
// DESIGN 5.6). Runs on the work runner thread. Every descriptor is closed when stage() returns. A failure is
// PackageFileInvalid (not a readable regular file within the caps, or it changed while being copied) or DiskSpace,
// naming the input; nothing staged is kept after a failure.
class LocalPackageStager {
 public:
  LocalPackageStager() = default;
  LocalPackageStager(const LocalPackageStager&) = delete;
  LocalPackageStager& operator=(const LocalPackageStager&) = delete;
  LocalPackageStager(LocalPackageStager&&) = delete;
  LocalPackageStager& operator=(LocalPackageStager&&) = delete;
  virtual ~LocalPackageStager();

  [[nodiscard]] virtual std::expected<StagedPackages, holonight_packages_domain::TransactionFailure> stage(
      std::vector<StageInput> inputs) = 0;
  // Removes a staging root that stage() returned. Idempotent.
  virtual void discard(const std::filesystem::path& root) noexcept = 0;
};

}  // namespace holonight_packages_application
