#include "rules.h"

#include <algorithm>
#include <array>

namespace holonight_packages_advisor {
namespace {

// KNOWN FRAGILITY (deterministic-advisor SPEC REQ-F-016, REQ-C-006): this irreducible list names the system message
// bus implementations. systemd marks no unit as unsafe to restart, so nothing observable replaces it. It is the only
// definition and is not revised in Phase 5a (SPEC R-4).
inline constexpr std::array<std::string_view, 2> kMessageBusPackages{"dbus", "dbus-broker"};

}  // namespace

// NoSafeRestart (REQ-F-016): the system message bus cannot be restarted without ending the session.
void ruleNoSafeRestart(const RuleContext& context, RuleOutput& out) {
  for (const Change& change : context.changes) {
    if (std::ranges::find(kMessageBusPackages, change.name) == kMessageBusPackages.end()) {
      continue;
    }
    out.finding({
        .rule_id = "NoSafeRestart",
        .severity = Severity::Action,
        .level = Level::RebootRecommended,
        .title = "the message bus changes: " + change.name,
        .explanation = "The system message bus cannot be restarted safely while a session runs; the new version is "
                       "used after a restart.",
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
