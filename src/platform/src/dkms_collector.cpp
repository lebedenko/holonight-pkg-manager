#include "holonight_packages_platform/host_facts_collector.h"
#include "text_files.h"

#include <map>
#include <regex>
#include <sstream>

namespace holonight_packages_platform {
namespace {

constexpr std::string_view kSrcDir = "usr/src/";
constexpr std::string_view kDkmsConf = "/dkms.conf";

std::string unquoted(std::string_view value) {
  value = trimmed(value);
  if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front()) {
    value = value.substr(1, value.size() - 2);
  }
  return std::string(value);
}

std::string expanded(std::string text, const std::map<std::string, std::string>& variables) {
  for (const auto& [name, value] : variables) {
    for (const std::string& form : {"${" + name + "}", "$" + name}) {
      for (auto at = text.find(form); at != std::string::npos; at = text.find(form, at + value.size())) {
        text.replace(at, form.size(), value);
      }
    }
  }
  return text;
}

// Reads the dkms.conf of every DKMS tree the collected packages ship (REQ-F-012, DESIGN D-15).
class DkmsCollector final : public FactCollector {
 public:
  explicit DkmsCollector(std::filesystem::path src_root) : src_root_(std::move(src_root)) {}

  [[nodiscard]] std::string_view id() const noexcept override { return "dkms"; }
  [[nodiscard]] bool wanted(CollectPurpose purpose) const noexcept override {
    return purpose == CollectPurpose::PreReport;
  }

  [[nodiscard]] std::expected<void, CollectorError> collect(CollectContext& context) override {
    for (auto& package : context.host->packages) {
      for (const std::string& file : package.files) {
        if (!file.starts_with(kSrcDir) || !file.ends_with(kDkmsConf)) {
          continue;
        }
        const std::string tree = file.substr(kSrcDir.size(), file.size() - kSrcDir.size() - kDkmsConf.size());
        if (tree.empty() || tree.contains('/') || tree.starts_with('.')) {
          continue;  // only usr/src/<name>-<version>/dkms.conf
        }
        const auto text = readText(src_root_ / tree / "dkms.conf");
        if (!text) {
          context.host->coverage.push_back(
              {.source = "dkms", .text = "The DKMS configuration of " + package.name + " could not be read."});
          continue;
        }
        package.dkms_trees.push_back(
            {.directory = file.substr(0, file.size() - kDkmsConf.size()), .modules = dkmsModuleNames(*text)});
      }
    }
    return {};
  }

 private:
  std::filesystem::path src_root_;
};

}  // namespace

std::vector<std::string> dkmsModuleNames(std::string_view text) {
  static const std::regex assignment(R"(^\s*([A-Z_]+)(?:\[(\d+)\])?\s*=\s*(.*)$)");
  std::map<std::string, std::string> variables;
  std::map<int, std::string> built;
  std::map<int, std::string> dest;
  std::istringstream lines{std::string(text)};
  for (std::string line; std::getline(lines, line);) {
    std::smatch match;
    if (!std::regex_match(line, match, assignment)) {
      continue;
    }
    const std::string key = match[1].str();
    const int index = match[2].matched ? std::stoi(match[2].str()) : 0;
    std::string value = unquoted(match[3].str());
    if (key == "PACKAGE_NAME" || key == "PACKAGE_VERSION") {
      variables[key] = std::move(value);
    } else if (key == "BUILT_MODULE_NAME") {
      built[index] = std::move(value);
    } else if (key == "DEST_MODULE_NAME") {
      dest[index] = std::move(value);
    }
  }
  std::vector<std::string> names;
  for (const auto& [index, name] : built) {
    const auto renamed = dest.find(index);
    names.push_back(expanded(renamed != dest.end() ? renamed->second : name, variables));
  }
  if (names.empty() && variables.contains("PACKAGE_NAME")) {
    names.push_back(variables["PACKAGE_NAME"]);
  }
  return names;
}

std::unique_ptr<FactCollector> makeDkmsCollector(std::filesystem::path src_root) {
  return std::make_unique<DkmsCollector>(std::move(src_root));
}

}  // namespace holonight_packages_platform
