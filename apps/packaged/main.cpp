#include "ArchNewsService.h"
#include "AurService.h"
#include "BuildIdentity.h"
#include "BuildWiring.h"
#include "PackagedConfig.h"
#include "SignalHandler.h"
#include "SourceRegistry.h"
#include "SourceSettings.h"
#include "SourcesAdaptor.h"
#include "SourcesService.h"
#include "UpdateStatusService.h"
#include "holonight_packages_application/request_limiter.h"
#include "holonight_packages_application/update_check_runtime.h"
#include "holonight_packages_application/update_check_scheduler.h"
#include "holonight_packages_application/update_check_service.h"
#include "holonight_packages_application/update_monitor.h"
#include "holonight_packages_backends/alpm_built_package_reader.h"
#include "holonight_packages_backends/alpm_dependency_oracle.h"
#include "holonight_packages_backends/alpm_foreign_package_source.h"
#include "holonight_packages_backends/alpm_install_state_source.h"
#include "holonight_packages_backends/alpm_update_checker.h"
#include "holonight_packages_backends/alpm_update_source.h"
#include "holonight_packages_backends/alpm_version_compare.h"
#include "holonight_packages_backends/aur_client.h"
#include "holonight_packages_backends/backend_capabilities_alpm.h"
#include "holonight_packages_backends/pacman_defaults.h"
#include "holonight_packages_persistence/cache_locations.h"
#include "holonight_packages_persistence/json_aur_status_store.h"
#include "holonight_packages_persistence/json_news_cache_store.h"
#include "holonight_packages_persistence/json_update_snapshot_store.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDir>
#include <QTextStream>
#include <QtLogging>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <sys/utsname.h>

namespace {

constexpr int kExitNameTaken = 0;
constexpr int kExitFailure = 1;

// The machine architecture (uname -m), for the build dependency plan; empty when unknown.
std::string machineName() {
  utsname info{};
  return ::uname(&info) == 0 ? std::string(static_cast<const char*>(info.machine)) : std::string();
}

// external-sources-aur (DESIGN 5.6): the AUR lookup and search service, with its files next to the snapshot.
std::unique_ptr<AurService> makeAurService(const SourceSettings& settings, const std::filesystem::path& cache_dir,
                                           const std::string& root, const std::string& dbpath) {
  const auto aur_base = holonight_packages_aur::resolveAurBase(packaged_config::processEnvironment());
  if (!aur_base.url.isEmpty() && aur_base.url.scheme() != QStringLiteral("https")) {
    qWarning().noquote() << "holonight-packaged: AUR URL overridden for testing:" << aur_base.url.toString();
  }
  const auto clock = std::make_shared<holonight_packages_application::SystemClock>();
  return std::make_unique<AurService>(AurServiceOptions{
      .engine =
          {
              .client =
                  {
                      .base = aur_base,
                      .limiter = std::make_shared<holonight_packages_application::RequestLimiter>(clock),
                  },
              .lookup =
                  {
                      .foreign = std::make_shared<holonight_packages_backends::AlpmForeignPackageSource>(root, dbpath),
                      .store = std::make_shared<holonight_packages_persistence::JsonAurStatusStore>(
                          cache_dir / std::string(holonight_packages_persistence::kAurStatusFileName),
                          holonight_packages_persistence::JsonAurStatusStoreHooks{
                              .before_rename = {},
                              .enabled = settings.aurEnabledProbe(),
                          }),
                      .compare = holonight_packages_backends::alpmVersionCompare,
                      .enabled = settings.aurEnabledProbe(),
                      .now =
                          [clock] {
                            return std::chrono::duration_cast<std::chrono::seconds>(clock->now().time_since_epoch())
                                .count();
                          },
                  },
          },
      .enabled = settings.aurEnabledSnapshot(),
  });
}

}  // namespace

int main(int argc, char* argv[]) {
  QCoreApplication app(argc, argv);
  if (QCoreApplication::arguments().contains(QStringLiteral("--build-info"))) {
    QTextStream(stdout) << HOLONIGHT_BUILD_ID << "\n";
    return EXIT_SUCCESS;
  }
  QCoreApplication::setApplicationName(QStringLiteral("holonight-packaged"));
  QCoreApplication::setApplicationVersion(QStringLiteral(HOLONIGHT_PACKAGED_VERSION));

  const QString default_root = QString::fromUtf8(holonight_packages_backends::kDefaultPacmanRoot);
  const QString default_dbpath = QString::fromUtf8(holonight_packages_backends::kDefaultPacmanDatabasePath);
  const QString default_conf = QString::fromUtf8(holonight_packages_backends::kDefaultPacmanConfPath);

  QCommandLineParser parser;
  parser.setApplicationDescription(QStringLiteral("HoloNight Packages user service"));
  parser.addHelpOption();
  parser.addVersionOption();
  const QCommandLineOption root_option(QStringLiteral("root"), QStringLiteral("libalpm root directory."),
                                       QStringLiteral("dir"), default_root);
  const QCommandLineOption dbpath_option(QStringLiteral("dbpath"), QStringLiteral("libalpm database path."),
                                         QStringLiteral("dir"), default_dbpath);
  const QCommandLineOption conf_option(QStringLiteral("pacman-conf"), QStringLiteral("pacman.conf to read."),
                                       QStringLiteral("file"), default_conf);
  const QCommandLineOption debounce_option(QStringLiteral("debounce-ms"),
                                           QStringLiteral("Quiet period before re-evaluating."), QStringLiteral("ms"),
                                           QStringLiteral("2000"));
  const QCommandLineOption interval_option(
      QStringLiteral("check-interval-minutes"),
      QStringLiteral("Minutes between automatic online update checks (overrides packages.toml)."),
      QStringLiteral("minutes"));
  parser.addOptions({root_option, dbpath_option, conf_option, debounce_option, interval_option});
  parser.process(app);

  bool debounce_ok = false;
  const int debounce_ms = parser.value(debounce_option).toInt(&debounce_ok);
  if (!debounce_ok || debounce_ms < 0) {
    QTextStream(stderr) << "holonight-packaged: invalid --debounce-ms\n";
    return kExitFailure;
  }

  const QString dbpath = parser.value(dbpath_option);
  const auto cache_dir =
      holonight_packages_persistence::appCacheDir(holonight_packages_persistence::processEnvironment());
  auto source = std::make_shared<holonight_packages_backends::AlpmUpdateSource>(
      holonight_packages_backends::AlpmUpdateSourceOptions{
          .databaseRoot = parser.value(root_option).toStdString(),
          .databasePath = dbpath.toStdString(),
          .pacmanConfPath = parser.value(conf_option).toStdString(),
          .snapshotFile = cache_dir.value_or(std::filesystem::path()) /
                          std::string(holonight_packages_persistence::kSnapshotFileName),
      });
  holonight_packages_application::UpdateMonitor monitor(
      std::move(source),
      holonight_packages_application::UpdateMonitorOptions{
          .watchPaths =
              {
                  QDir(dbpath).filePath(QStringLiteral("local")),
                  QDir(dbpath).filePath(QStringLiteral("sync")),
                  parser.value(conf_option),
                  QString::fromStdString((cache_dir.value_or(std::filesystem::path()) /
                                          std::string(holonight_packages_persistence::kSnapshotFileName))
                                             .string()),
              },
          .debounce = std::chrono::milliseconds{debounce_ms},
      });

  // Online update check: only this process checks, schedules and writes the snapshot file.
  const holonight_packages_application::UpdateCheckPolicy policy_defaults;
  const auto settings = packaged_config::load(
      packaged_config::configPath(packaged_config::processEnvironment()),
      parser.isSet(interval_option) ? std::optional<std::string>(parser.value(interval_option).toStdString())
                                    : std::nullopt,
      policy_defaults);
  for (const std::string& warning : settings.warnings) {
    qWarning().noquote() << "holonight-packaged:" << QString::fromStdString(warning);
  }
  holonight_packages_application::UpdateCheckPolicy policy = policy_defaults;
  policy.interval = settings.checkInterval;

  if (!cache_dir.has_value()) {
    qWarning() << "holonight-packaged: neither XDG_CACHE_HOME nor HOME is set; online update checks are disabled";
  }
  const auto checker = std::make_shared<holonight_packages_backends::AlpmUpdateChecker>(
      holonight_packages_backends::AlpmUpdateCheckerOptions{
          .databaseRoot = parser.value(root_option).toStdString(),
          .databasePath = dbpath.toStdString(),
          .pacmanConfPath = parser.value(conf_option).toStdString(),
          .scratchRoot = cache_dir.value_or(std::filesystem::path()) /
                         std::string(holonight_packages_persistence::kScratchDirectoryName),
      });
  auto store = std::make_shared<holonight_packages_persistence::JsonUpdateSnapshotStore>(
      cache_dir.value_or(std::filesystem::path()) / std::string(holonight_packages_persistence::kSnapshotFileName));
  holonight_packages_application::UpdateCheckService check_service(
      {
          .checker = checker,
          .store = store,
          .clock = std::make_shared<holonight_packages_application::SystemClock>(),
          .capabilities = cache_dir.has_value() ? holonight_packages_backends::alpmBackendCapabilities()
                                                : holonight_packages_domain::BackendCapabilities{},
      },
      policy);
  holonight_packages_application::UpdateCheckScheduler scheduler(
      check_service, std::make_unique<holonight_packages_application::QtOneShotTimer>(),
      std::make_shared<holonight_packages_application::MtRandomSource>(), policy);
  QObject::connect(&check_service, &holonight_packages_application::UpdateCheckService::snapshotAdopted, &monitor,
                   &holonight_packages_application::UpdateMonitor::adoptOnline);
  UpdateStatusService service(&monitor, &check_service);

  // Arch News (arch-news-matching DESIGN 5.6): one fetch per started check, on its own thread, into arch-news.json
  // next to the snapshot. Without a cache directory there are no checks, so there is no news service either.
  std::unique_ptr<ArchNewsService> news;
  if (cache_dir.has_value()) {
    const auto config_path = packaged_config::configPath(packaged_config::processEnvironment());
    const auto feed = holonight_packages_backends::resolveFeedUrl(packaged_config::processEnvironment());
    if (!feed.url.isEmpty() && feed.url.scheme() != QStringLiteral("https")) {
      qWarning().noquote() << "holonight-packaged: Arch News feed overridden for testing:" << feed.url.toString();
    }
    auto last_warning = std::make_shared<std::string>();
    news = std::make_unique<ArchNewsService>(holonight_packages_backends::ArchNewsOptions{
        .url = feed.url,
        .url_rejection = feed.rejection,
        .timeout = holonight_packages_backends::kArchNewsTimeout,
        .now =
            [clock = std::make_shared<holonight_packages_application::SystemClock>()] {
              return std::chrono::floor<std::chrono::seconds>(clock->now());
            },
        .enabled =
            [config_path, last_warning] {
              std::string warning;
              const bool enabled = packaged_config::archNewsEnabled(config_path, &warning);
              if (!warning.empty() && warning != *last_warning) {  // once per distinct text, not per check
                qWarning().noquote() << "holonight-packaged:" << QString::fromStdString(warning);
              }
              *last_warning = warning;
              return enabled;
            },
        .store = std::make_shared<holonight_packages_persistence::JsonNewsCacheStore>(
            *cache_dir / std::string(holonight_packages_persistence::kNewsCacheFileName)),
    });
    QObject::connect(&check_service, &holonight_packages_application::UpdateCheckService::checkStarted, news.get(),
                     &ArchNewsService::onCheckStarted);
  }

  // External sources (external-sources-aur DESIGN 5.6): the Sources interface with the AUR. One lookup per started
  // check on the "aur" thread, into aur-status.json next to the snapshot. Without a cache directory there is no
  // AurService, and the AUR entry stays listed as unavailable.
  SourceSettings source_settings(packaged_config::configPath(packaged_config::processEnvironment()));
  SourceRegistry registry;
  std::unique_ptr<AurService> aur;
  if (cache_dir.has_value()) {
    aur = makeAurService(source_settings, *cache_dir, parser.value(root_option).toStdString(), dbpath.toStdString());
    registry.add(aur->source());
    QObject::connect(&check_service, &holonight_packages_application::UpdateCheckService::checkStarted, aur.get(),
                     &AurService::onCheckStarted);
    QObject::connect(aur.get(), &AurService::externalUpdatesChanged, &service,
                     &UpdateStatusService::setExternalUpdates);
    QObject::connect(&source_settings, &SourceSettings::changed, aur.get(), &AurService::publishStored);
    QObject::connect(&monitor, &holonight_packages_application::UpdateMonitor::evaluationFinished, aur.get(),
                     &AurService::onLocalPackagesChanged);
  } else {
    registry.add(
        std::make_shared<holonight_packages_aur::AurSource>(nullptr, source_settings.aurEnabledSnapshot(), nullptr));
  }
  QObject::connect(&source_settings, &SourceSettings::changed, &registry, &SourceRegistry::refresh);
  SourcesService sources(&registry, [] { return std::make_unique<holonight_packages_application::QtOneShotTimer>(); });
  new SourcesAdaptor(&service, &sources, &registry, [&service] { return service.connection(); });  // owned by service

  QDBusConnection bus = QDBusConnection::sessionBus();
  if (!bus.isConnected()) {
    QTextStream(stderr) << "holonight-packaged: no session bus\n";
    return kExitFailure;
  }

  // AUR builds (aur-build-workflow DESIGN 5.5): the Builds interface on the same object, with its own "build" thread.
  const std::string root = parser.value(root_option).toStdString();
  const auto builds = wireBuilds(
      service, aur.get(), source_settings,
      {
          .oracle = std::make_shared<holonight_packages_backends::AlpmDependencyOracle>(
              root, dbpath.toStdString(), machineName(), parser.value(conf_option).toStdString()),
          .installed =
              std::make_shared<holonight_packages_backends::AlpmInstallStateSource>(root, dbpath.toStdString()),
          .reader = std::make_shared<holonight_packages_backends::AlpmBuiltPackageReader>(root, dbpath.toStdString()),
          .compare = holonight_packages_backends::alpmVersionCompare,
      },
      bus);

  if (!service.registerOn(bus)) {
    QTextStream(stderr) << "holonight-packaged: " << service.error() << '\n';
    // Another instance already serves the name; that is the expected outcome of racing activations.
    return bus.interface() != nullptr && bus.interface()->isServiceRegistered(UpdateStatusService::kServiceName)
               ? kExitNameTaken
               : kExitFailure;
  }

  if (auto* host = builds->host(); host != nullptr) {
    host->recover();
  }

  SignalHandler termination;
  QObject::connect(&termination, &SignalHandler::terminationRequested, &app, &QCoreApplication::quit);
  monitor.start();
  source_settings.start();
  if (aur) {
    aur->publishStored();  // the stored counts reach ExternalUpdates before the first check
  }
  if (cache_dir.has_value()) {
    checker->sweepStale();  // a crash leftover is reduced to the newest run directory before anything runs
    check_service.start();  // adopts a valid stored snapshot; discards an invalid one (this is the single writer)
    scheduler.start();      // first automatic check after the startup delay
  }
  return QCoreApplication::exec();
}
