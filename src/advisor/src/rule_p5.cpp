#include "rules.h"

namespace holonight_packages_advisor {

// P5 (REQ-F-026): the running kernel's module directory is gone, which confirms K1.
void ruleP5(const RuleContext& context, RuleOutput& out) {
  const KernelFacts& kernel = context.host->kernel;
  if (kernel.release.empty() || kernel.module_directory != ModuleDirectoryState::Missing) {
    return;
  }
  out.finding({
      .rule_id = "P5",
      .severity = Severity::Action,
      .level = Level::RebootRecommended,
      .title = "the running kernel's modules are gone",
      .explanation = "The modules of the running kernel were removed: loading a kernel module and hot-plugging "
                     "devices fail until the system is restarted.",
      .evidence =
          {
              {.label = "Running kernel", .value = kernel.release},
              {.label = "Missing directory", .value = "/usr/lib/modules/" + kernel.release},
          },
  });
}

}  // namespace holonight_packages_advisor
