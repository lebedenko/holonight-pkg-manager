#pragma once

#include "holonight_packages_advisor/advisor.h"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace holonight_packages_advisor {

void ruleK1(const RuleContext& context, RuleOutput& out);
void ruleK2(const RuleContext& context, RuleOutput& out);
void ruleG1(const RuleContext& context, RuleOutput& out);
void ruleB1(const RuleContext& context, RuleOutput& out);
void ruleNoSafeRestart(const RuleContext& context, RuleOutput& out);
void ruleL1(const RuleContext& context, RuleOutput& out);
void ruleU1(const RuleContext& context, RuleOutput& out);
void ruleP1(const RuleContext& context, RuleOutput& out);
void ruleP2(const RuleContext& context, RuleOutput& out);
void ruleP3(const RuleContext& context, RuleOutput& out);
void ruleP4(const RuleContext& context, RuleOutput& out);
void ruleP5(const RuleContext& context, RuleOutput& out);

enum class PhaseMask : std::uint8_t { Pre = 1, Post = 2, Both = 3 };

using RuleFunction = void (*)(const RuleContext&, RuleOutput&);

struct RuleSpec {
  std::string_view id;
  PhaseMask phases;
  RuleFunction run;
};

// The rule table (DESIGN 5.2, D-19): one function per rule, run in this order.
inline constexpr std::array<RuleSpec, 12> kRules{
    {
        {.id = "K1", .phases = PhaseMask::Pre, .run = &ruleK1},
        {.id = "K2", .phases = PhaseMask::Pre, .run = &ruleK2},
        {.id = "G1", .phases = PhaseMask::Pre, .run = &ruleG1},
        {.id = "B1", .phases = PhaseMask::Pre, .run = &ruleB1},
        {.id = "NoSafeRestart", .phases = PhaseMask::Pre, .run = &ruleNoSafeRestart},
        {.id = "L1", .phases = PhaseMask::Pre, .run = &ruleL1},
        {.id = "U1", .phases = PhaseMask::Both, .run = &ruleU1},
        {.id = "P1", .phases = PhaseMask::Post, .run = &ruleP1},
        {.id = "P2", .phases = PhaseMask::Post, .run = &ruleP2},
        {.id = "P3", .phases = PhaseMask::Post, .run = &ruleP3},
        {.id = "P4", .phases = PhaseMask::Post, .run = &ruleP4},
        {.id = "P5", .phases = PhaseMask::Post, .run = &ruleP5},
    },
};

[[nodiscard]] constexpr bool runsIn(PhaseMask mask, Phase phase) noexcept {
  const auto bit = phase == Phase::Pre ? PhaseMask::Pre : PhaseMask::Post;
  return (static_cast<std::uint8_t>(mask) & static_cast<std::uint8_t>(bit)) != 0;
}

// Shared helpers of the rule files.
[[nodiscard]] std::string versionOrRemoved(const Change& change);
// A kernel package ships usr/lib/modules/<release>/pkgbase or .../vmlinuz (DESIGN D-10).
[[nodiscard]] bool isKernelPackage(const PackageFacts& package);
// The installed package that owns the running kernel, or null.
[[nodiscard]] const PackageFacts* runningKernelPackage(const RuleContext& context);
[[nodiscard]] bool changesInstalledPackage(ChangeKind kind) noexcept;
[[nodiscard]] std::string_view scopeName(Scope scope);

}  // namespace holonight_packages_advisor
