#include "PackagesApplication.h"

#include "AdvisorController.h"
#include "AurStatusReader.h"
#include "BatchController.h"
#include "BuildsController.h"
#include "DBusBatchesClient.h"
#include "DBusBuildsClient.h"
#include "DBusOwnerTracker.h"
#include "DBusSourcesClient.h"
#include "DBusSystemdPort.h"
#include "DBusTransactionService.h"
#include "DBusUpdateCheckClient.h"
#include "ExploreModel.h"
#include "ExploreSourcesController.h"
#include "ExternalUpdatesModel.h"
#include "ForeignStatusPresenter.h"
#include "HistoryModel.h"
#include "InstalledPackagesModel.h"
#include "LinkOpener.h"
#include "ModelListRefresh.h"
#include "PackageIconResolver.h"
#include "PackageSettings.h"
#include "QtConcurrentWorkRunner.h"
#include "SnapshotFileReader.h"
#include "TransactionController.h"
#include "UpdateCheckModel.h"
#include "UpdateStatusClient.h"
#include "UpdatesModel.h"
#include "WindowCloseGuard.h"
#include "holonight_packages_application/advisor_service.h"
#include "holonight_packages_application/package_list_use_case.h"
#include "holonight_packages_application/update_check_runtime.h"
#include "holonight_packages_backends/alpm_explore_source.h"
#include "holonight_packages_backends/alpm_local_package_facts_source.h"
#include "holonight_packages_backends/alpm_package_source.h"
#include "holonight_packages_backends/alpm_update_source.h"
#include "holonight_packages_backends/pacman_defaults.h"
#include "holonight_packages_backends/pacman_log_history_source.h"
#include "holonight_packages_persistence/cache_locations.h"
#include "holonight_packages_persistence/json_aur_status_store.h"
#include "holonight_packages_persistence/json_news_cache_store.h"
#include "holonight_packages_persistence/json_update_snapshot_store.h"

#include <QDBusConnection>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickView>
#include <QScreen>
#include <QStandardPaths>
#include <QVariant>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iterator>
#include <string>
#include <sys/utsname.h>
#include <unistd.h>

PackagesApplication::PackagesApplication(int& argc, char** argv) : QGuiApplication(argc, argv) {
  setApplicationName(QStringLiteral("holonight-packages"));
  setDesktopFileName(QStringLiteral("org.holonight.Packages"));
  setApplicationDisplayName(tr("HoloNight Packages"));
  setApplicationVersion(QStringLiteral(HOLONIGHT_PACKAGES_VERSION));
  setWindowIcon(QIcon(QStringLiteral(":/HolonightPackages/assets/holonight-pkg-manager.svg")));

  auto package_source = std::make_shared<holonight_packages_backends::AlpmPackageSource>(
      holonight_packages_backends::kDefaultPacmanRoot, holonight_packages_backends::kDefaultPacmanDatabasePath);
  auto use_case = std::make_shared<holonight_packages_application::PackageListUseCase>(std::move(package_source));
  installed_packages_model_ = std::make_unique<InstalledPackagesModel>(std::move(use_case));

  const auto cache_dir =
      holonight_packages_persistence::appCacheDir(holonight_packages_persistence::processEnvironment());
  auto update_source = std::make_shared<holonight_packages_backends::AlpmUpdateSource>(
      holonight_packages_backends::AlpmUpdateSourceOptions{
          .databaseRoot = holonight_packages_backends::kDefaultPacmanRoot,
          .databasePath = holonight_packages_backends::kDefaultPacmanDatabasePath,
          .pacmanConfPath = holonight_packages_backends::kDefaultPacmanConfPath,
          .snapshotFile = cache_dir.value_or(std::filesystem::path()) /
                          std::string(holonight_packages_persistence::kSnapshotFileName),
      });
  updates_model_ = std::make_unique<UpdatesModel>(std::move(update_source));

  auto explore_source = std::make_shared<holonight_packages_backends::AlpmExploreSource>(
      holonight_packages_backends::AlpmExploreSourceOptions{
          .databaseRoot = holonight_packages_backends::kDefaultPacmanRoot,
          .databasePath = holonight_packages_backends::kDefaultPacmanDatabasePath,
      });
  explore_model_ = std::make_unique<ExploreModel>(std::move(explore_source));

  // Transaction history from the pacman log, read-only and only once the History page is first opened
  // (transaction-history REQ-F-017, REQ-F-036).
  holonight_packages_backends::PacmanLogHistorySourceOptions history_options;
  history_options.pacman_conf_path = holonight_packages_backends::kDefaultPacmanConfPath;
  history_model_ = std::make_unique<HistoryModel>(
      std::make_shared<holonight_packages_backends::PacmanLogHistorySource>(std::move(history_options)));

  icon_resolver_ = std::make_unique<PackageIconResolver>();
  installed_packages_model_->setIconResolver(icon_resolver_.get());
  updates_model_->setIconResolver(icon_resolver_.get());
  explore_model_->setIconResolver(icon_resolver_.get());

  const auto owner = std::make_shared<DBusOwnerTracker>(QDBusConnection::sessionBus(),
                                                        QLatin1String(UpdateStatusClient::kServiceName));
  update_status_client_ = std::make_unique<UpdateStatusClient>(owner);

  // Online update check: the GUI neither checks nor writes anything. "Check now" asks holonight-packaged over D-Bus,
  // and the resulting list is read back from the snapshot file it writes.
  update_check_client_ = std::make_unique<DBusUpdateCheckClient>(owner);

  snapshot_reader_ = std::make_unique<SnapshotFileReader>(
      std::make_shared<holonight_packages_persistence::JsonUpdateSnapshotStore>(
          cache_dir.value_or(std::filesystem::path()) / std::string(holonight_packages_persistence::kSnapshotFileName)),
      cache_dir.value_or(std::filesystem::path()) / std::string(holonight_packages_persistence::kSnapshotFileName));
  update_check_model_ = std::make_unique<UpdateCheckModel>(
      update_check_client_.get(), snapshot_reader_.get(), updates_model_.get(), &std::chrono::system_clock::now,
      std::make_unique<holonight_packages_application::QtOneShotTimer>());
  if (cache_dir.has_value()) {
    snapshot_reader_->start();
  }

  // External sources (external-sources-aur DESIGN 5.7): every remote record comes from holonight-packaged over D-Bus,
  // and aur-status.json is only read. The GUI owns no network manager (REQ-F-001).
  sources_client_ = std::make_unique<DBusSourcesClient>(owner);
  link_opener_ = std::make_unique<LinkOpener>();
  explore_sources_ = std::make_unique<ExploreSourcesController>(sources_client_.get(), link_opener_.get());
  foreign_status_ = std::make_unique<ForeignStatusPresenter>(explore_sources_->sources());
  foreign_status_->watchSettings(packaged_config::configPath(packaged_config::processEnvironment()));
  installed_packages_model_->setForeignStatus(foreign_status_.get());
  QObject::connect(
      installed_packages_model_.get(), &InstalledPackagesModel::statusChanged, explore_sources_.get(),
      [this] { explore_sources_->results()->setLocalForeignNames(installed_packages_model_->foreignNames()); });
  external_updates_model_ =
      std::make_unique<ExternalUpdatesModel>(update_status_client_.get(), explore_sources_->sources());
  const auto aur_status_file =
      cache_dir.value_or(std::filesystem::path()) / std::string(holonight_packages_persistence::kAurStatusFileName);
  aur_status_reader_ = std::make_unique<AurStatusReader>(
      std::make_shared<const holonight_packages_persistence::JsonAurStatusStore>(aur_status_file), aur_status_file);
  QObject::connect(aur_status_reader_.get(), &AurStatusReader::statusChanged, foreign_status_.get(),
                   [this] { foreign_status_->setStatus(aur_status_reader_->latest()); });
  QObject::connect(aur_status_reader_.get(), &AurStatusReader::statusChanged, external_updates_model_.get(),
                   [this] { external_updates_model_->setStatus(aur_status_reader_->latest()); });
  if (cache_dir.has_value()) {
    aur_status_reader_->start();
  }

  // Install and Remove go through the privileged helper on the system bus. The connection is made lazily on the first
  // request, so starting the application sends nothing to the system bus; a missing helper or bus reads as
  // "helper unavailable" in the dialog.
  transaction_service_ = std::make_unique<DBusTransactionService>([] {
    return QDBusConnection::connectToBus(QDBusConnection::SystemBus, QStringLiteral("holonight-package-helper-client"));
  });
  list_refresh_ = std::make_unique<ModelListRefresh>(*installed_packages_model_, *explore_model_);
  list_refresh_->setUpgradeTargets(updates_model_.get(), update_check_client_.get());
  list_refresh_->setHistoryTarget(history_model_.get());
  transaction_controller_ = std::make_unique<TransactionController>(*transaction_service_, *list_refresh_);

  // AUR builds (aur-build-workflow DESIGN 5.7): the GUI runs no build tools and no network code (REQ-F-006). It calls
  // holonight-packaged's Builds interface and installs the built files through the helper (plan (b)). The trust
  // notice is the AUR descriptor's text from ListSources; it is shown before the review and again at installation.
  const auto aur_notice = [sources = explore_sources_->sources()] {
    const auto aur = sources->find("aur");
    return aur ? aur->trust_notice : std::string();
  };
  transaction_controller_->setLocalInstallNotice([aur_notice] { return QString::fromStdString(aur_notice()); });
  // install-provider-choice REQ-F-015: the choice page shows the repository, version and description it already has.
  transaction_controller_->setCandidateLookup(
      [explore = explore_model_.get()](std::string_view name) { return explore->findPackage(name); });
  builds_client_ = std::make_unique<DBusBuildsClient>(owner);
  builds_controller_ = std::make_unique<BuildsController>(*builds_client_, *transaction_controller_, aur_notice);
  QObject::connect(aur_status_reader_.get(), &AurStatusReader::statusChanged, builds_controller_.get(),
                   [this] { builds_controller_->setAurStatus(aur_status_reader_->latest()); });
  builds_controller_->setAurStatus(aur_status_reader_->latest());
  // Bulk AUR updates (aur-bulk-update DESIGN 5.4): the same boundaries; a member's review and log use the Builds
  // client.
  batches_client_ = std::make_unique<DBusBatchesClient>(owner);
  batch_controller_ =
      std::make_unique<BatchController>(*batches_client_, *builds_client_, *transaction_controller_, aur_notice);
  QObject::connect(aur_status_reader_.get(), &AurStatusReader::statusChanged, batch_controller_.get(),
                   [this] { batch_controller_->setAurStatus(aur_status_reader_->latest()); });
  batch_controller_->setAurStatus(aur_status_reader_->latest());

  // The deterministic advisor (deterministic-advisor DESIGN 3, 7): unprivileged and read-only, it reads the host only
  // when a preview opens, never at startup. This is the only place that names the host's roots.
  advisor_runner_ = std::make_unique<QtConcurrentWorkRunner>();
  utsname host{};
  const std::string release = ::uname(&host) == 0
                                  ? std::string(std::begin(host.release), std::ranges::find(host.release, '\0'))
                                  : std::string();
  const auto advisor_systemd = std::make_shared<DBusSystemdPort>();
  advisor_service_ = std::make_unique<holonight_packages_application::AdvisorService>(
      *advisor_runner_,
      holonight_packages_platform::makeSystemCollector({
          .roots = {.proc = "/proc", .sys = "/sys", .modules = "/usr/lib/modules", .src = "/usr/src"},
          .kernel_release = release,
          .uid = static_cast<std::uint32_t>(::getuid()),
          .packages = std::make_shared<holonight_packages_backends::AlpmLocalPackageFactsSource>(
              holonight_packages_backends::kDefaultPacmanRoot, holonight_packages_backends::kDefaultPacmanDatabasePath),
          .systemd = advisor_systemd,
      }),
      &holonight_packages_platform::readHookFile,
      // arch-news-matching (DESIGN 5.8): the GUI only reads arch-news.json, which holonight-packaged writes. Without
      // a cache directory the store points nowhere and reports say "Arch News has not been checked yet".
      holonight_packages_application::AdvisorNewsSource{
          .store = std::make_shared<const holonight_packages_persistence::JsonNewsCacheStore>(
              cache_dir.has_value() ? *cache_dir / std::string(holonight_packages_persistence::kNewsCacheFileName)
                                    : std::filesystem::path()),
          .clock = std::make_shared<holonight_packages_application::SystemClock>(),
      },
      [advisor_systemd, uid = static_cast<std::uint32_t>(::getuid())](auto& report, const auto& stop) {
        advisor_systemd->resolvePostTargets(report, "/proc", uid, stop,
                                            QStandardPaths::standardLocations(QStandardPaths::ApplicationsLocation));
      });
  advisor_controller_ = std::make_unique<AdvisorController>(*advisor_service_);
  transaction_controller_->setAdvisor(advisor_controller_.get());

  view_ = std::make_unique<QQuickView>();
  if (QFileInfo{applicationFilePath()}.canonicalFilePath() ==
      QFileInfo{QStringLiteral(HOLONIGHT_BUILD_EXECUTABLE)}.canonicalFilePath()) {
    view_->engine()->addImportPath(QStringLiteral(HOLONIGHT_QML_IMPORT_PATH));
  } else {
    view_->engine()->addImportPath(
        QDir{applicationDirPath()}.absoluteFilePath(QStringLiteral(HOLONIGHT_INSTALL_QML_PATH)));
  }
  view_->setMinimumSize(QSize(720, 480));
  QSize initial_size(1360, 890);
  if (const auto* screen = view_->screen()) {
    initial_size.scale(initial_size.boundedTo(screen->availableGeometry().size()), Qt::KeepAspectRatio);
  }
  view_->resize(initial_size.expandedTo(view_->minimumSize()));
  view_->setResizeMode(QQuickView::SizeRootObjectToView);
  QVariantMap initial_properties{
      {QStringLiteral("installedPackagesModel"), QVariant::fromValue(installed_packages_model_.get())},
      {QStringLiteral("updatesModel"), QVariant::fromValue(updates_model_.get())},
      {QStringLiteral("exploreModel"), QVariant::fromValue(explore_model_.get())},
      {QStringLiteral("historyModel"), QVariant::fromValue(history_model_.get())},
      {QStringLiteral("updateStatusClient"), QVariant::fromValue(update_status_client_.get())},
      {QStringLiteral("updateCheckModel"), QVariant::fromValue(update_check_model_.get())},
      {QStringLiteral("transactionController"), QVariant::fromValue(transaction_controller_.get())},
      {QStringLiteral("exploreSources"), QVariant::fromValue(explore_sources_.get())},
      {QStringLiteral("externalUpdates"), QVariant::fromValue(external_updates_model_.get())},
      {QStringLiteral("buildsController"), QVariant::fromValue(builds_controller_.get())},
      {QStringLiteral("batchController"), QVariant::fromValue(batch_controller_.get())},
      {QStringLiteral("linkOpener"), QVariant::fromValue(link_opener_.get())},
  };
  if (arguments().contains(QStringLiteral("--updates"))) {
    initial_properties.insert(QStringLiteral("currentPage"), QStringLiteral("updates"));
  }
  view_->setInitialProperties(initial_properties);
  view_->setSource(QUrl(QStringLiteral("qrc:/HolonightPackages/workspace/WorkspaceWindow.qml")));
  if (view_->status() == QQuickView::Error) {
    for (const QQmlError& error : view_->errors()) {
      qCritical() << error;
    }
    return;
  }
  close_guard_ = std::make_unique<WindowCloseGuard>(*transaction_controller_, *view_);
  view_->setTitle(applicationDisplayName());
  view_->show();
  ready_ = true;
}

PackagesApplication::~PackagesApplication() {
  // The view holds QML references to the controller; the guard is a child of the view. Destroy them first.
  close_guard_.reset();
  view_.reset();
  batch_controller_.reset();  // its flow refers to both clients and the transaction controller
  batches_client_.reset();
  builds_controller_.reset();  // its flow refers to the transaction controller and the client
  builds_client_.reset();
  transaction_controller_.reset();
  advisor_controller_.reset();
  advisor_service_.reset();
  advisor_runner_.reset();
  list_refresh_.reset();
  history_model_.reset();
  transaction_service_.reset();
  external_updates_model_.reset();
  installed_packages_model_->setForeignStatus(nullptr);
  foreign_status_.reset();
  aur_status_reader_.reset();
  explore_sources_.reset();
  link_opener_.reset();
  sources_client_.reset();
  update_check_model_.reset();
  snapshot_reader_.reset();
  update_check_client_.reset();
  update_status_client_.reset();
  explore_model_.reset();
  updates_model_.reset();
  installed_packages_model_.reset();
}

bool PackagesApplication::isReady() const { return ready_; }
