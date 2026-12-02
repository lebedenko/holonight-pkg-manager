#pragma once

#include <cstdint>
#include <string_view>

namespace holonight_packages_advisor {

// The action levels in increasing order (deterministic-advisor REQ-F-003). The numeric order is the level order.
enum class Level : std::uint8_t {
  None,
  RestartApplication,
  RestartServices,
  LogOut,
  RebootRecommended,
  RebootStronglyRecommended,
  ManualIntervention,
};

// "None", "Restart application", ..., "Manual intervention required".
[[nodiscard]] std::string_view levelName(Level level) noexcept;

// An info finding is shown but never raises the overall level (REQ-F-004).
enum class Severity : std::uint8_t { Info, Action };

// Before the transaction (a prediction, "Expected:") or after it (an observation, "Detected:").
enum class Phase : std::uint8_t { Pre, Post };

}  // namespace holonight_packages_advisor
