#pragma once

// external-sources-aur (DESIGN 11): holonight-packaged's Updates, UpdateCheck and Sources interfaces on a private
// dbus-daemon, with the real AurService against a loopback AUR (REQ-C-007: never aur.archlinux.org).
#include "AurService.h"
#include "SourceRegistry.h"
#include "SourceSettings.h"
#include "SourcesAdaptor.h"
#include "SourcesService.h"
#include "UpdateStatusService.h"
#include "aur_fixtures.h"
#include "fake_clock.h"
#include "fake_remote_source.h"
#include "fake_snapshot_store.h"
#include "fake_update_checker.h"
#include "fake_update_source.h"
#include "holonight_packages_application/request_limiter.h"
#include "holonight_packages_application/update_check_runtime.h"
#include "holonight_packages_application/update_check_service.h"
#include "holonight_packages_application/update_monitor.h"
#include "holonight_packages_backends/alpm_version_compare.h"
#include "holonight_packages_persistence/cache_locations.h"
#include "holonight_packages_persistence/json_aur_status_store.h"
#include "loopback_feed_server.h"
#include "private_bus.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QElapsedTimer>
#include <QSet>
#include <QTemporaryDir>
#include <QTest>
#include <QXmlStreamReader>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <gtest/gtest.h>
#include <memory>
#include <optional>
#include <string>

namespace holonight_packages_testing {

inline constexpr int kRigWaitMs = 5000;
inline const QString kRigService = QStringLiteral("org.holonight.Packages1");
inline const QString kRigPath = QStringLiteral("/org/holonight/Packages1");
inline const QString kRigUpdates = QStringLiteral("org.holonight.Packages1.Updates");
inline const QString kRigCheck = QStringLiteral("org.holonight.Packages1.UpdateCheck");
inline const QString kRigSources = QStringLiteral("org.holonight.Packages1.Sources");

inline holonight_packages_domain::UpdateSnapshot rigSnapshot(int count, long long data_as_of = 1'700'000'000) {
  holonight_packages_domain::UpdateSnapshot result;
  for (int index = 0; index < count; ++index) {
    result.updates.push_back({.name = "n" + std::to_string(index), .downloadSizeBytes = 100});
  }
  result.dataAsOf = std::chrono::system_clock::time_point{std::chrono::seconds{data_as_of}};
  return result;
}

// Members of one interface as "kind name" and "kind name arg type direction" lines, independent of order and comments.
inline QSet<QString> typedMembersOf(const QByteArray& xml, const QString& interface_name) {
  QSet<QString> members;
  QXmlStreamReader reader(xml);
  bool in_interface = false;
  QString current;
  while (!reader.atEnd()) {
    reader.readNext();
    if (reader.isStartElement()) {
      const QString element = reader.name().toString();
      const auto attrs = reader.attributes();
      if (element == u"interface") {
        in_interface = attrs.value(u"name") == interface_name;
      } else if (in_interface && element == u"property") {
        members.insert(QStringLiteral("property %1 %2 %3")
                           .arg(attrs.value(u"name"), attrs.value(u"type"), attrs.value(u"access")));
      } else if (in_interface && (element == u"method" || element == u"signal")) {
        current = element + u' ' + attrs.value(u"name").toString();
        members.insert(current);
      } else if (in_interface && element == u"arg") {
        members.insert(QStringLiteral("%1 arg %2 %3 %4")
                           .arg(current, attrs.value(u"name").toString(), attrs.value(u"type").toString(),
                                attrs.value(u"direction").toString()));
      }
    } else if (reader.isEndElement() && reader.name() == u"interface") {
      in_interface = false;
    }
  }
  EXPECT_FALSE(reader.hasError()) << reader.errorString().toStdString();
  return members;
}

struct RigOptions {
  bool with_aur = true;               // false: the AUR entry without a cache directory (no AurService)
  std::optional<std::string> config;  // packages.toml; nullopt: no file
  std::shared_ptr<FakeRemoteSource> fake;
  std::chrono::milliseconds aur_timeout{5000};
  bool with_sources_interface = true;  // false: an older service that owns the name without Sources
  // Runs after the interfaces are created and before the name is owned, as main.cpp exports every interface first.
  std::function<void()> before_register;
};

class PackagedSourcesRig : public ::testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(dir_.isValid());
    ASSERT_TRUE(server_.listening());
    ASSERT_TRUE(bus_.start()) << bus_.error().toStdString();
    service_connection_ = QDBusConnection::connectToBus(bus_.address(), QStringLiteral("sources-service"));
    client_ = QDBusConnection::connectToBus(bus_.address(), QStringLiteral("sources-client"));
    ASSERT_TRUE(service_connection_.isConnected());
    ASSERT_TRUE(client_.isConnected());
    std::filesystem::create_directories(cacheDir());
  }

  void TearDown() override {
    sources_.reset();
    registry_.reset();
    aur_.reset();
    settings_.reset();
    service_.reset();
    check_.reset();
    monitor_.reset();
    QDBusConnection::disconnectFromBus(QStringLiteral("sources-service"));
    QDBusConnection::disconnectFromBus(QStringLiteral("sources-client"));
  }

  void build(RigOptions options = {}) {
    if (options.config) {
      writeConfig(*options.config);
    }
    source_->enqueue(rigSnapshot(7));
    monitor_ = std::make_unique<holonight_packages_application::UpdateMonitor>(
        source_, holonight_packages_application::UpdateMonitorOptions{.debounce = std::chrono::milliseconds{10}});
    check_ = std::make_unique<holonight_packages_application::UpdateCheckService>(
        holonight_packages_application::UpdateCheckService::Dependencies{
            .checker = checker_,
            .store = store_,
            .clock = check_clock_,
            .capabilities = {.canCheckForUpdates = true},
        },
        holonight_packages_application::UpdateCheckPolicy{});
    QObject::connect(check_.get(), &holonight_packages_application::UpdateCheckService::snapshotAdopted, monitor_.get(),
                     &holonight_packages_application::UpdateMonitor::adoptOnline);
    service_ = std::make_unique<UpdateStatusService>(monitor_.get(), check_.get());

    settings_ = std::make_unique<SourceSettings>(configPath(), std::chrono::milliseconds{20});
    registry_ = std::make_unique<SourceRegistry>();
    if (options.with_aur) {
      auto limiter_clock = std::make_shared<holonight_packages_application::SystemClock>();
      aur_ = std::make_unique<AurService>(AurServiceOptions{
          .engine =
              {
                  .client =
                      {
                          .base = {.url = server_.url(QStringLiteral("/rpc/v5/")), .rejection = {}},
                          .info_timeout = options.aur_timeout,
                          .search_timeout = options.aur_timeout,
                          .limiter = std::make_shared<holonight_packages_application::RequestLimiter>(limiter_clock),
                      },
                  .lookup =
                      {
                          .foreign = foreign_,
                          .store = std::make_shared<holonight_packages_persistence::JsonAurStatusStore>(statusFile()),
                          .compare = holonight_packages_backends::alpmVersionCompare,
                          .enabled = settings_->aurEnabledProbe(),
                          .now = [] { return std::int64_t{1'764'400'000}; },
                      },
              },
          .enabled = settings_->aurEnabledSnapshot(),
      });
      registry_->add(aur_->source());
      QObject::connect(check_.get(), &holonight_packages_application::UpdateCheckService::checkStarted, aur_.get(),
                       &AurService::onCheckStarted);
      QObject::connect(aur_.get(), &AurService::externalUpdatesChanged, service_.get(),
                       &UpdateStatusService::setExternalUpdates);
      QObject::connect(settings_.get(), &SourceSettings::changed, aur_.get(), &AurService::publishStored);
      QObject::connect(monitor_.get(), &holonight_packages_application::UpdateMonitor::evaluationFinished, aur_.get(),
                       &AurService::onLocalPackagesChanged);
      QObject::connect(aur_.get(), &AurService::lookupFinished, aur_.get(), [this] { ++lookups_; });
    } else {
      registry_->add(
          std::make_shared<holonight_packages_aur::AurSource>(nullptr, settings_->aurEnabledSnapshot(), nullptr));
    }
    if (options.fake) {
      registry_->add(options.fake);
    }
    QObject::connect(settings_.get(), &SourceSettings::changed, registry_.get(), &SourceRegistry::refresh);
    sources_ = std::make_unique<SourcesService>(
        registry_.get(), [] { return std::make_unique<holonight_packages_application::QtOneShotTimer>(); });
    if (options.with_sources_interface) {
      new SourcesAdaptor(service_.get(), sources_.get(), registry_.get(),
                         [service = service_.get()] { return service->connection(); });
    }
    if (options.before_register) {
      options.before_register();
    }
    ASSERT_TRUE(service_->registerOn(service_connection_)) << service_->error().toStdString();
    monitor_->start();
    settings_->start();
    ASSERT_TRUE(QTest::qWaitFor([&] { return monitor_->status().updateCount == 7; }, kRigWaitMs));
  }

  [[nodiscard]] std::filesystem::path cacheDir() const {
    return std::filesystem::path(dir_.path().toStdString()) / "cache";
  }
  [[nodiscard]] std::filesystem::path statusFile() const {
    return cacheDir() / std::string(holonight_packages_persistence::kAurStatusFileName);
  }
  [[nodiscard]] std::filesystem::path configPath() const {
    return std::filesystem::path(dir_.path().toStdString()) / "packages.toml";
  }
  void writeConfig(const std::string& contents) const { std::ofstream(configPath(), std::ios::trunc) << contents; }

  // An asynchronous call whose reply is awaited while this thread's event loop (the service's) keeps running.
  QDBusMessage call(const QString& interface_name, const QString& method, const QVariantList& args = {},
                    int* elapsed_ms = nullptr) {
    QElapsedTimer timer;
    timer.start();
    QDBusPendingCall pending = callAsync(interface_name, method, args);
    QDBusPendingCallWatcher watcher(pending);
    while (!watcher.isFinished() && timer.elapsed() < 25'000) {
      QTest::qWait(1);
    }
    if (elapsed_ms != nullptr) {
      *elapsed_ms = static_cast<int>(timer.elapsed());
    }
    EXPECT_TRUE(watcher.isFinished()) << method.toStdString();
    return pending.reply();
  }

  QDBusPendingCall callAsync(const QString& interface_name, const QString& method, const QVariantList& args = {}) {
    QDBusMessage message = QDBusMessage::createMethodCall(kRigService, kRigPath, interface_name, method);
    message.setArguments(args);
    return client_.asyncCall(message, 25'000);
  }

  QVariant property(const QString& interface_name, const QString& name, int* elapsed_ms = nullptr) {
    const QDBusMessage reply = call(QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"),
                                    {interface_name, name}, elapsed_ms);
    EXPECT_EQ(reply.type(), QDBusMessage::ReplyMessage) << reply.errorMessage().toStdString();
    return reply.arguments().isEmpty() ? QVariant{} : reply.arguments().first().value<QDBusVariant>().variant();
  }

  // Finishes one repository check started by `start` and waits for the check service to settle.
  void finishCheck() {
    ASSERT_TRUE(QTest::qWaitFor([&] { return !check_->status().checking; }, kRigWaitMs));
  }

  QTemporaryDir dir_;
  PrivateBus bus_;
  QDBusConnection service_connection_{QStringLiteral("")};
  QDBusConnection client_{QStringLiteral("")};
  holonight_news_testing::LoopbackFeedServer server_;
  std::shared_ptr<FakeUpdateSource> source_ = std::make_shared<FakeUpdateSource>();
  std::shared_ptr<FakeUpdateChecker> checker_ = std::make_shared<FakeUpdateChecker>();
  std::shared_ptr<FakeSnapshotStore> store_ = std::make_shared<FakeSnapshotStore>();
  std::shared_ptr<FakeClock> check_clock_ = std::make_shared<FakeClock>();
  std::shared_ptr<holonight_aur_testing::FakeForeignSource> foreign_ =
      std::make_shared<holonight_aur_testing::FakeForeignSource>();
  std::unique_ptr<holonight_packages_application::UpdateMonitor> monitor_;
  std::unique_ptr<holonight_packages_application::UpdateCheckService> check_;
  std::unique_ptr<UpdateStatusService> service_;
  std::unique_ptr<SourceSettings> settings_;
  std::unique_ptr<SourceRegistry> registry_;
  std::unique_ptr<AurService> aur_;
  std::unique_ptr<SourcesService> sources_;
  int lookups_ = 0;
};

}  // namespace holonight_packages_testing
