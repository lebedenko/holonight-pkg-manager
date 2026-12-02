#include "rules.h"

namespace holonight_packages_advisor {
namespace {

std::string withoutSuffix(const std::string& path) {
  const auto dot = path.rfind('.');
  return dot == std::string::npos ? path : path.substr(0, dot);
}

}  // namespace

// P1 (REQ-F-021): created .pacnew and .pacsave files are tasks; they never raise the level.
void ruleP1(const RuleContext& context, RuleOutput& out) {
  if (context.execution == nullptr) {
    return;
  }
  for (const std::string& path : context.execution->pacnew) {
    out.task(
        {.kind = "pacnew", .text = "Review " + path + " and merge it into " + withoutSuffix(path), .copy_text = path});
  }
  for (const std::string& path : context.execution->pacsave) {
    out.task({.kind = "pacsave", .text = "Your edited configuration was kept as " + path, .copy_text = path});
  }
}

}  // namespace holonight_packages_advisor
