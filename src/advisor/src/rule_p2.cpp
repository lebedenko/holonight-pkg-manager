#include "rules.h"

namespace holonight_packages_advisor {

// P2 (REQ-F-022, REQ-F-023): a hook or a package operation logged an error. An initramfs or bootloader hook adds the
// warning not to reboot; a hook whose file could not be read is reported without it, plus a coverage note.
void ruleP2(const RuleContext& context, RuleOutput& out) {
  if (context.execution == nullptr) {
    return;
  }
  for (const FailedHook& hook : context.execution->failed_hooks) {
    std::string explanation =
        "libalpm reported an error while the hook ran. Check the output in the pacman log and "
        "run the hook's command again.";
    if (hook.classified && hook.kind == HookKind::InitramfsOrBootloader) {
      explanation += " This hook builds the boot image or the boot entries: do not reboot until fixed.";
    }
    if (!hook.classified) {
      out.coverage(
          {.source = "hooks", .text = "The hook " + hook.name + " could not be read, so its kind is unknown."});
    }
    out.finding({
        .rule_id = "P2",
        .severity = Severity::Action,
        .level = Level::ManualIntervention,
        .title = "the hook " + hook.name + " failed",
        .explanation = std::move(explanation),
        .evidence = {{.label = "Hook", .value = hook.name}, {.label = "Hook file", .value = hook.file_path}},
    });
  }
  for (const FailedScriptlet& scriptlet : context.execution->failed_scriptlets) {
    out.finding({
        .rule_id = "P2",
        .severity = Severity::Action,
        .level = Level::ManualIntervention,
        .title = "the install script of " + scriptlet.package + " failed",
        .explanation = "libalpm reported an error during the " + scriptlet.operation + " of " + scriptlet.package +
                       "; the package's install script usually failed. Check the pacman log.",
        .evidence =
            {
                {.label = "Package", .value = scriptlet.package},
                {.label = "Operation", .value = scriptlet.operation},
            },
    });
  }
}

}  // namespace holonight_packages_advisor
