#include "rules.h"

#include "change_index.h"

#include <algorithm>

namespace holonight_packages_advisor {

std::string versionOrRemoved(const Change& change) {
  return change.kind == ChangeKind::Remove ? std::string("removed") : change.new_version;
}

bool isKernelPackage(const PackageFacts& package) {
  return std::ranges::any_of(package.files, [](const std::string& file) {
    if (!file.starts_with("usr/lib/modules/")) {
      return false;
    }
    const std::string_view rest = std::string_view(file).substr(std::string_view("usr/lib/modules/").size());
    const auto slash = rest.find('/');
    if (slash == std::string_view::npos) {
      return false;
    }
    const std::string_view leaf = rest.substr(slash + 1);
    return leaf == "pkgbase" || leaf == "vmlinuz";
  });
}

const PackageFacts* runningKernelPackage(const RuleContext& context) {
  const KernelFacts& kernel = context.host->kernel;
  if (kernel.release.empty()) {
    return nullptr;
  }
  const std::string marker = "usr/lib/modules/" + kernel.release + "/pkgbase";
  for (const PackageFacts& package : context.host->packages) {
    if (std::ranges::find(package.files, marker) != package.files.end()) {
      return &package;
    }
  }
  return kernel.running_pkgbase.empty() ? nullptr : context.index->installed(kernel.running_pkgbase);
}

bool changesInstalledPackage(ChangeKind kind) noexcept { return kind != ChangeKind::Install; }

std::string_view scopeName(Scope scope) { return scope == Scope::System ? "system" : "user"; }

}  // namespace holonight_packages_advisor
