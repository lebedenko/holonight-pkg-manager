#include "change_index.h"
#include "rules.h"

namespace holonight_packages_advisor {

// K2 (REQ-F-010): another kernel package changes. Shown for information; it raises no level.
void ruleK2(const RuleContext& context, RuleOutput& out) {
  const PackageFacts* running = runningKernelPackage(context);
  for (const Change& change : context.changes) {
    const PackageFacts* package = context.index->installed(change.name);
    if (package == nullptr || package == running || !isKernelPackage(*package)) {
      continue;
    }
    out.finding({
        .rule_id = "K2",
        .severity = Severity::Info,
        .level = Level::None,
        .title = "another kernel package changes: " + change.name,
        .explanation = "This kernel is not the one running now; it takes effect when it is chosen at boot.",
        .evidence =
            {
                {.label = "Package", .value = change.name},
                {.label = "Installed version", .value = change.old_version},
                {.label = "New version", .value = versionOrRemoved(change)},
            },
    });
  }
}

}  // namespace holonight_packages_advisor
