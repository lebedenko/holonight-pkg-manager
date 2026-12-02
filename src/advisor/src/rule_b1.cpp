#include "rules.h"

#include <algorithm>
#include <array>

namespace holonight_packages_advisor {
namespace {

// KNOWN FRAGILITY (deterministic-advisor SPEC REQ-F-015, REQ-C-006): this irreducible list of microcode and firmware
// packages is incomplete by nature; nothing the system exposes says "this loads at boot". It is the only definition
// and is not revised in Phase 5a (SPEC R-4).
inline constexpr std::array<std::string_view, 2> kMicrocodePackages{"intel-ucode", "amd-ucode"};
inline constexpr std::string_view kFirmwarePrefix = "linux-firmware";

}  // namespace

// B1 (REQ-F-015): microcode and firmware take effect at the next boot.
void ruleB1(const RuleContext& context, RuleOutput& out) {
  for (const Change& change : context.changes) {
    const bool microcode = std::ranges::find(kMicrocodePackages, change.name) != kMicrocodePackages.end();
    if (!microcode && !change.name.starts_with(kFirmwarePrefix)) {
      continue;
    }
    out.finding({
        .rule_id = "B1",
        .severity = Severity::Action,
        .level = Level::RebootRecommended,
        .title = (microcode ? "new processor microcode: " : "new device firmware: ") + change.name,
        .explanation = "Microcode and firmware are loaded when the system starts; the new version is used after a "
                       "restart.",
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
