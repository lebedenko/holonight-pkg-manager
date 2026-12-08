#pragma once

#include "holonight_packages_domain/build_ports.h"

#include <QDBusConnection>

#include <chrono>
#include <optional>
#include <string_view>

// aur-build-workflow DESIGN 5.4 (stopping the unit), F-8: the user manager over its D-Bus API on the session bus, so
// holonight-packaged spawns no systemctl (REQ-F-001). Called on the build thread; the calls block it, never the main
// thread. Unit names come only from validated ids.
class DBusUserUnitManager final : public holonight_packages_domain::UserUnitManager {
 public:
  struct Timeouts {
    std::chrono::milliseconds stop{40'000};  // StopUnit, then KillUnit(all, SIGKILL) when the unit is still there
    std::chrono::milliseconds kill{5'000};
    std::chrono::milliseconds poll{100};
  };

  explicit DBusUserUnitManager(QDBusConnection connection);
  DBusUserUnitManager(QDBusConnection connection, Timeouts timeouts);

  // StopUnit("<unit>.service", "replace"), wait until the unit is gone; KillUnit with SIGKILL after the stop time.
  // Under PrivatePIDs the unit's main process is PID 1 and ignores SIGTERM without a handler, so the kill is the
  // normal end of such a unit. True when the unit is gone.
  bool stop(std::string_view unit) override;
  // An unknown status is treated as potentially active.
  [[nodiscard]] bool exists(std::string_view unit) const override;

 private:
  [[nodiscard]] bool waitGone(std::string_view unit, std::chrono::milliseconds limit) const;

  [[nodiscard]] std::optional<bool> active(std::string_view unit) const;

  QDBusConnection connection_;
  Timeouts timeouts_;
};
