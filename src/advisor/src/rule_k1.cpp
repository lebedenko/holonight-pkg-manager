#include "change_index.h"
#include "rules.h"

namespace holonight_packages_advisor {

// K1 (REQ-F-009): the package that owns the running kernel is upgraded, replaced or removed.
void ruleK1(const RuleContext& context, RuleOutput& out) {
  const KernelFacts& kernel = context.host->kernel;
  if (kernel.release.empty() || kernel.module_directory != ModuleDirectoryState::Present) {
    return;
  }
  const PackageFacts* running = runningKernelPackage(context);
  const Change* change = running != nullptr ? context.index->change(running->name) : nullptr;
  if (change == nullptr || !changesInstalledPackage(change->kind)) {
    return;
  }
  out.finding({
      .rule_id = "K1",
      .severity = Severity::Action,
      .level = Level::RebootRecommended,
      .title = change->kind == ChangeKind::Remove ? "the running kernel will be removed"
                                                  : "the running kernel will be replaced",
      .explanation = "The module directory of the running kernel will disappear: loading a kernel module and "
                     "hot-plugging devices stop working until the system is restarted.",
      .evidence =
          {
              {.label = "Running kernel", .value = kernel.release},
              {.label = "Package", .value = change->name},
              {.label = "Installed version", .value = change->old_version},
              {.label = "New version", .value = versionOrRemoved(*change)},
              {.label = "Module directory", .value = "/usr/lib/modules/" + kernel.release},
          },
  });
}

}  // namespace holonight_packages_advisor
