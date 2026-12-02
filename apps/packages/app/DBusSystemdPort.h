#pragma once

#include "holonight_packages_platform/systemd_port.h"

#include <QDBusConnection>
#include <QString>

#include <functional>

// The QtDBus implementation of SystemdPort (deterministic-advisor DESIGN 5.4): read-only ListUnitsByPatterns calls to
// org.freedesktop.systemd1 on the system bus (system manager) and the session bus (user manager). Each call opens its
// own connection on the calling worker thread and closes it before returning. It never names the package helper.
class DBusSystemdPort final : public holonight_packages_platform::SystemdPort {
 public:
  using ConnectionFactory = std::function<QDBusConnection(holonight_packages_platform::SystemdScope, const QString&)>;

  // Production: the system and session buses. Tests inject a private bus.
  DBusSystemdPort();
  explicit DBusSystemdPort(ConnectionFactory connect, int timeout_ms = kTimeoutMs);

  static constexpr int kTimeoutMs = 1500;

  [[nodiscard]] std::expected<std::vector<holonight_packages_platform::SystemdUnit>,
                              holonight_packages_platform::SystemdError>
  units(holonight_packages_platform::SystemdScope scope, std::span<const std::string> patterns) override;
  [[nodiscard]] std::expected<std::vector<holonight_packages_platform::SystemdUnit>,
                              holonight_packages_platform::SystemdError>
  failedUnits(holonight_packages_platform::SystemdScope scope) override;

 private:
  [[nodiscard]] std::expected<std::vector<holonight_packages_platform::SystemdUnit>,
                              holonight_packages_platform::SystemdError>
  listUnits(holonight_packages_platform::SystemdScope scope, const QStringList& states, const QStringList& patterns);

  ConnectionFactory connect_;
  int timeout_ms_;
};
