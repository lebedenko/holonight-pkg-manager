#pragma once

#include <QGuiApplication>

#include <memory>

class QQuickView;
class PackageIconResolver;
class ExploreModel;
class HistoryModel;
class InstalledPackagesModel;
class UpdatesModel;
class UpdateStatusClient;
class UpdateCheckClient;
class SnapshotFileReader;
class UpdateCheckModel;
class DBusTransactionService;
class ModelListRefresh;
class TransactionController;
class WindowCloseGuard;
class AdvisorController;
class AurStatusReader;
class BatchController;
class BuildsController;
class DBusBatchesClient;
class DBusBuildsClient;
class DBusSourcesClient;
class ExploreSourcesController;
class ExternalUpdatesModel;
class ForeignStatusPresenter;
class LinkOpener;
class QtConcurrentWorkRunner;
namespace holonight_packages_application {
class AdvisorService;
}  // namespace holonight_packages_application

class PackagesApplication : public QGuiApplication {
  Q_OBJECT

 public:
  PackagesApplication(int& argc, char** argv);
  ~PackagesApplication() override;

  PackagesApplication(const PackagesApplication&) = delete;
  PackagesApplication& operator=(const PackagesApplication&) = delete;
  PackagesApplication(PackagesApplication&&) = delete;
  PackagesApplication& operator=(PackagesApplication&&) = delete;

  [[nodiscard]] bool isReady() const;

 private:
  // view_ holds QML-facing references to all models (see setInitialProperties in the
  // constructor), so it must be destroyed first; the destructor enforces this explicitly
  // rather than relying on reverse declaration order.
  std::unique_ptr<PackageIconResolver> icon_resolver_;
  std::unique_ptr<InstalledPackagesModel> installed_packages_model_;
  std::unique_ptr<UpdatesModel> updates_model_;
  std::unique_ptr<ExploreModel> explore_model_;
  std::unique_ptr<UpdateStatusClient> update_status_client_;
  std::unique_ptr<UpdateCheckClient> update_check_client_;
  std::unique_ptr<SnapshotFileReader> snapshot_reader_;
  std::unique_ptr<UpdateCheckModel> update_check_model_;
  // external-sources-aur (DESIGN 5.7): remote sources, read through holonight-packaged; the QML receives them in
  // T-A11.
  std::unique_ptr<DBusSourcesClient> sources_client_;
  std::unique_ptr<LinkOpener> link_opener_;
  std::unique_ptr<ExploreSourcesController> explore_sources_;
  std::unique_ptr<AurStatusReader> aur_status_reader_;
  std::unique_ptr<ForeignStatusPresenter> foreign_status_;
  std::unique_ptr<ExternalUpdatesModel> external_updates_model_;
  std::unique_ptr<DBusTransactionService> transaction_service_;
  std::unique_ptr<HistoryModel> history_model_;
  std::unique_ptr<ModelListRefresh> list_refresh_;
  std::unique_ptr<QtConcurrentWorkRunner> advisor_runner_;
  std::unique_ptr<holonight_packages_application::AdvisorService> advisor_service_;
  std::unique_ptr<AdvisorController> advisor_controller_;
  std::unique_ptr<TransactionController> transaction_controller_;
  // aur-build-workflow (DESIGN 5.7): builds run in holonight-packaged; the GUI calls its Builds interface only.
  std::unique_ptr<DBusBuildsClient> builds_client_;
  std::unique_ptr<BuildsController> builds_controller_;
  // aur-bulk-update (DESIGN 5.4): a batch also runs in holonight-packaged; the GUI calls its Batches interface only.
  std::unique_ptr<DBusBatchesClient> batches_client_;
  std::unique_ptr<BatchController> batch_controller_;
  std::unique_ptr<QQuickView> view_;
  std::unique_ptr<WindowCloseGuard> close_guard_;
  bool ready_ = false;
};
