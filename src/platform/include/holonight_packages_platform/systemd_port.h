#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace holonight_packages_platform {

enum class SystemdScope : std::uint8_t { System, User };

struct SystemdUnit {
  std::string name;
  std::string active_state;
  std::string sub_state;
};

struct SystemdError {
  enum class Kind : std::uint8_t { NoBus, NotRunning, Failed };
  Kind kind = Kind::Failed;
  std::string detail;
};

// Read-only questions to the system and user managers (DESIGN 5.4). The implementation lives in the application
// (QtDBus, org.freedesktop.systemd1); collectors only see this interface, so they send no D-Bus request themselves.
class SystemdPort {
 public:
  SystemdPort() = default;
  SystemdPort(const SystemdPort&) = default;
  SystemdPort(SystemdPort&&) = default;
  SystemdPort& operator=(const SystemdPort&) = default;
  SystemdPort& operator=(SystemdPort&&) = default;
  virtual ~SystemdPort();

  // Blocking; called from one worker thread at a time. units: ListUnitsByPatterns([], patterns).
  [[nodiscard]] virtual std::expected<std::vector<SystemdUnit>, SystemdError> units(
      SystemdScope scope, std::span<const std::string> patterns) = 0;
  // ListUnitsByPatterns(["failed"], []).
  [[nodiscard]] virtual std::expected<std::vector<SystemdUnit>, SystemdError> failedUnits(SystemdScope scope) = 0;
};

}  // namespace holonight_packages_platform
