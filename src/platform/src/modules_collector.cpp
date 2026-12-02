#include "holonight_packages_platform/host_facts_collector.h"
#include "text_files.h"

#include <algorithm>
#include <sstream>
#include <system_error>

namespace holonight_packages_platform {
namespace {

// Loaded modules from <proc>/modules and their versions from <sys>/module/<m>/version (REQ-F-011, REQ-F-038,
// REQ-F-039). A missing version file is normal (in-tree modules have none) and only omits the version.
class ModulesCollector final : public FactCollector {
 public:
  ModulesCollector(std::filesystem::path proc_root, std::filesystem::path sys_root)
      : proc_root_(std::move(proc_root)), sys_root_(std::move(sys_root)) {}

  [[nodiscard]] std::string_view id() const noexcept override { return "modules"; }
  [[nodiscard]] bool wanted(CollectPurpose purpose) const noexcept override {
    return purpose == CollectPurpose::PreReport;
  }

  [[nodiscard]] std::expected<void, CollectorError> collect(CollectContext& context) override {
    const auto modules = readText(proc_root_ / "modules");
    if (!modules) {
      return std::unexpected(CollectorError{.message = "The loaded kernel modules could not be read."});
    }
    std::istringstream lines(*modules);
    for (std::string line; std::getline(lines, line);) {
      std::string name = line.substr(0, line.find(' '));
      if (!name.empty()) {
        std::ranges::replace(name, '-', '_');
        context.host->loaded_modules.insert(std::move(name));
      }
    }
    std::error_code error;
    const auto module_dir = sys_root_ / "module";
    const std::filesystem::directory_iterator probe(module_dir, error);
    if (error) {
      context.host->coverage.push_back(
          {.source = "modules", .text = "The module versions were not inspected: /sys/module could not be read."});
      return {};
    }
    for (const std::string& name : context.host->loaded_modules) {
      if (const auto version = readText(module_dir / name / "version")) {
        context.host->module_versions.emplace(name, std::string(trimmed(*version)));
      }
    }
    return {};
  }

 private:
  std::filesystem::path proc_root_;
  std::filesystem::path sys_root_;
};

}  // namespace

std::unique_ptr<FactCollector> makeModulesCollector(std::filesystem::path proc_root, std::filesystem::path sys_root) {
  return std::make_unique<ModulesCollector>(std::move(proc_root), std::move(sys_root));
}

}  // namespace holonight_packages_platform
