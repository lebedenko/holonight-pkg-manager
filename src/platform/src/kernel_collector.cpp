#include "holonight_packages_platform/host_facts_collector.h"
#include "text_files.h"

#include <system_error>

namespace holonight_packages_platform {
namespace {

// The running release (injected uname -r), whether its module directory exists, and the pkgbase it names
// (REQ-F-009, REQ-F-026).
class KernelCollector final : public FactCollector {
 public:
  KernelCollector(std::filesystem::path modules_root, std::string release)
      : modules_root_(std::move(modules_root)), release_(std::move(release)) {}

  [[nodiscard]] std::string_view id() const noexcept override { return "kernel"; }
  [[nodiscard]] bool wanted(CollectPurpose purpose) const noexcept override {
    return purpose != CollectPurpose::Baseline;
  }

  [[nodiscard]] std::expected<void, CollectorError> collect(CollectContext& context) override {
    if (release_.empty() || release_.contains('/') || release_.starts_with('.')) {
      return std::unexpected(CollectorError{.message = "The running kernel release is not known."});
    }
    auto& kernel = context.host->kernel;
    kernel.release = release_;
    std::error_code error;
    const auto directory = modules_root_ / release_;
    using holonight_packages_advisor::ModuleDirectoryState;
    const auto status = std::filesystem::status(directory, error);
    if (status.type() == std::filesystem::file_type::not_found && error == std::errc::no_such_file_or_directory) {
      kernel.module_directory = ModuleDirectoryState::Missing;
      return {};
    }
    if (error || !std::filesystem::is_directory(status)) {
      return std::unexpected(CollectorError{.message = "Cannot inspect the running kernel's module directory: " +
                                                       (error ? error.message() : "not a directory")});
    }
    kernel.module_directory = ModuleDirectoryState::Present;
    if (const auto pkgbase = readText(directory / "pkgbase"); pkgbase && !trimmed(*pkgbase).empty()) {
      kernel.running_pkgbase = std::string(trimmed(*pkgbase));
      return {};
    }
    return std::unexpected(CollectorError{.message = "Cannot read pkgbase for the running kernel."});
  }

 private:
  std::filesystem::path modules_root_;
  std::string release_;
};

}  // namespace

std::unique_ptr<FactCollector> makeKernelCollector(std::filesystem::path modules_root, std::string release) {
  return std::make_unique<KernelCollector>(std::move(modules_root), std::move(release));
}

}  // namespace holonight_packages_platform
