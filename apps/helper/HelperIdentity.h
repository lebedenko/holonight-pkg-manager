#pragma once

// The names that identify the helper on the system bus and in polkit. The introspection XML, the polkit policy, the bus
// policy, the activation file and the systemd unit all carry the same strings; scripts/check-helper-artifacts.py keeps
// them in agreement (REQ-C-005).
#include <string_view>

namespace holonight_helper {

inline constexpr std::string_view kBusName = "org.holonight.PackageHelper1";
inline constexpr std::string_view kObjectPath = "/org/holonight/PackageHelper1";
inline constexpr std::string_view kInterfaceName = "org.holonight.PackageHelper1.Transactions";
inline constexpr std::string_view kInstallActionId = "org.holonight.packages.install";
inline constexpr std::string_view kRemoveActionId = "org.holonight.packages.remove";
inline constexpr std::string_view kUpgradeActionId = "org.holonight.packages.upgrade";
// PrepareLocalPlan: installing a locally built package file asks for authentication every time (auth_admin).
inline constexpr std::string_view kInstallLocalActionId = "org.holonight.packages.install-local";
inline constexpr std::string_view kUnitName = "holonight-package-helper.service";
// 2 adds PrepareUpgrade, the upgrade progress phases and codes; nothing of version 1 changed (system-upgrade
// REQ-F-073). 3 adds the ExecutionFacts signal; 4 adds PrepareLocalPlan, the install_reason option and three codes
// (local-package design 5.2); 5 names the request packages of a refused local plan; 6 adds the PreparePlan option
// "providers" and the GetPlanTotals method (install-provider-choice REQ-F-011), and changes no existing member.
inline constexpr unsigned kProtocolVersion = 6;

}  // namespace holonight_helper
