#pragma once

// The RuntimeControls fixture of the compiled acceptance module: the real WorkspaceWindow with MockPackageSource and
// the real models. Shared by the runtime suites (test_runtime_controls.cpp and the external-sources suites).
#include "ExploreModel.h"
#include "InstalledPackagesFilterModel.h"
#include "InstalledPackagesModel.h"
#include "PackageIconResolver.h"
#include "SnapshotFileReader.h"
#include "UpdateCheckModel.h"
#include "UpdateStatusPresentation.h"
#include "UpdatesModel.h"
#include "fake_clock.h"
#include "fake_explore_source.h"
#include "fake_snapshot_store.h"
#include "fake_update_check_client.h"
#include "fake_update_source.h"
#include "mock_package_source.h"

#include <QColor>
#include <QFile>
#include <QImage>
#include <QQmlEngine>
#include <QQmlError>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickView>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QtQml/private/qqmlcontextdata_p.h>
#include <QtQml/private/qqmldata_p.h>

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <memory>
#include <vector>

namespace holonight_runtime_testing {
using holonight_packages_application::MockPackageSource;
using holonight_packages_application::PackageListUseCase;
using holonight_packages_domain::InstallReason;
using holonight_packages_domain::Package;
using holonight_packages_domain::SourceType;
using testing::Return;

inline std::vector<Package> manyPackages() {
  std::vector<Package> packages;
  for (int index = 0; index < 80; ++index) {
    Package package;
    package.name = QStringLiteral("package-%1").arg(index, 3, 10, QLatin1Char('0')).toStdString();
    package.installedVersion = std::string(100, '9');
    package.repository = QStringLiteral("repository-%1").arg(index % 40, 2, 10, QLatin1Char('0')).toStdString();
    package.sourceType = SourceType::Official;
    package.sizeBytes = static_cast<std::uint64_t>(index + 1) * 1024;
    package.description = std::string(300, 'd');
    package.requiredBy = {std::string(100, 'r')};
    package.optionalDependencies = {"one", "two", "three", "four", "five", "six", "seven", "eight"};
    packages.push_back(std::move(package));
  }
  Package orphan;
  orphan.name = "orphan";
  orphan.installReason = InstallReason::Dependency;
  orphan.sizeBytes = 4096;
  packages.push_back(orphan);
  return packages;
}

inline QQuickItem* labelForText(QQuickItem& item, const QString& text) {
  if (item.property("rawText").toString() == text) {
    return &item;
  }
  for (auto* child : item.childItems()) {
    if (auto* found = labelForText(*child, text)) {
      return found;
    }
  }
  return nullptr;
}

inline QQuickItem* visualObject(QQuickItem& item, const QString& name) {
  if (item.objectName() == name) {
    return &item;
  }
  for (auto* child : item.childItems()) {
    if (auto* found = visualObject(*child, name)) {
      return found;
    }
  }
  return nullptr;
}

inline QObject* buttonForText(QQuickItem& item, const QString& text) {
  for (auto* label = labelForText(item, text); label != nullptr; label = label->parentItem()) {
    if (label->metaObject()->indexOfSignal("clicked()") >= 0) {
      return label;
    }
  }
  return nullptr;
}

inline bool hasOrigin(QObject* object, const QString& suffix) {
  if (object == nullptr) {
    return false;
  }
  auto* data = QQmlData::get(object);
  for (auto* context = data != nullptr ? data->context : nullptr; context != nullptr;
       context = context->parent().data()) {
    if (context->url().toString().endsWith(suffix)) {
      qInfo().noquote() << "CONTROL_IMPLEMENTATION" << context->url().toString();
      return true;
    }
  }
  return false;
}

class FakeUpdateStatus : public UpdateStatusPresentation {
 public:
  using UpdateStatusPresentation::setExternalUpdates;
  using UpdateStatusPresentation::setValues;
};

class RuntimeControls : public testing::Test {
 protected:
  void SetUp() override { loadWorkspace({}); }

  void loadWorkspace(QVariantMap initial_properties, holonight_packages_domain::ExploreSnapshot explore_snapshot = {}) {
    source_ = std::make_shared<MockPackageSource>();
    EXPECT_CALL(*source_, enumerateInstalledPackages()).WillOnce(Return(installedPackages()));
    model_ = std::make_unique<InstalledPackagesModel>(std::make_shared<PackageListUseCase>(source_));
    prepareInstalled(*model_);
    QSignalSpy loaded(model_.get(), &InstalledPackagesModel::statusChanged);
    ASSERT_TRUE(loaded.wait(2000));
    view_.engine()->addImportPath(QStringLiteral(HOLONIGHT_QML_IMPORT_PATH));
    QObject::connect(view_.engine(), &QQmlEngine::warnings, view_.engine(), [this](const QList<QQmlError>& errors) {
      for (const auto& error : errors) {
        diagnostics_.append(error.toString());
      }
    });
    view_.setMinimumSize(QSize(720, 480));
    view_.resize(1360, 890);
    view_.setResizeMode(QQuickView::SizeRootObjectToView);
    updates_model_ = std::make_unique<UpdatesModel>(std::make_shared<holonight_packages_testing::FakeUpdateSource>());
    ASSERT_TRUE(QTest::qWaitFor([this] { return !updates_model_->loading(); }, 2000));
    auto explore_source = std::make_shared<holonight_packages_testing::FakeExploreSource>();
    explore_source->enqueue(std::move(explore_snapshot));
    explore_model_ = std::make_unique<ExploreModel>(explore_source);
    ASSERT_TRUE(QTest::qWaitFor([this] { return !explore_model_->loading(); }, 2000));
    check_reader_ =
        std::make_unique<SnapshotFileReader>(check_store_, std::filesystem::path("/nonexistent/snapshot.json"));
    update_check_model_ = std::make_unique<UpdateCheckModel>(
        &check_client_, check_reader_.get(), updates_model_.get(), [this] { return check_clock_.now(); },
        check_clock_.makeTimer());
    initial_properties.insert(QVariantMap{
        {QStringLiteral("installedPackagesModel"), QVariant::fromValue(model_.get())},
        {QStringLiteral("updatesModel"), QVariant::fromValue(updates_model_.get())},
        {QStringLiteral("exploreModel"), QVariant::fromValue(explore_model_.get())},
        {QStringLiteral("updateCheckModel"), QVariant::fromValue(update_check_model_.get())},
        {QStringLiteral("updateStatusClient"), QVariant::fromValue(static_cast<UpdateStatusPresentation*>(&status_))},
    });
    view_.setInitialProperties(initial_properties);
    view_.setSource(QUrl(QStringLiteral("qrc:/HolonightPackages/workspace/WorkspaceWindow.qml")));
    ASSERT_EQ(view_.status(), QQuickView::Ready);
    view_.show();
    QCoreApplication::processEvents();
    ASSERT_NE(view_.rootObject(), nullptr);
    filter_ = view_.rootObject()->findChild<InstalledPackagesFilterModel*>();
    ASSERT_NE(filter_, nullptr);
  }

  // Hooks of the derived suites: the installed list, and the model before the first load.
  virtual std::vector<Package> installedPackages() { return manyPackages(); }
  virtual void prepareInstalled(InstalledPackagesModel& /*model*/) {}

  void TearDown() override { EXPECT_TRUE(diagnostics_.isEmpty()) << qPrintable(diagnostics_.join('\n')); }

  QObject* object(const char* name) {
    auto* result = view_.rootObject()->findChild<QObject*>(QString::fromLatin1(name));
    if (result == nullptr) {
      result = visualObject(*view_.rootObject(), QString::fromLatin1(name));
    }
    EXPECT_NE(result, nullptr) << name;
    return result;
  }

  void activate(const char* name, int index) {
    auto* combo = object(name);
    ASSERT_NE(combo, nullptr);
    ASSERT_TRUE(QMetaObject::invokeMethod(combo, "activated", Q_ARG(int, index)));
    QCoreApplication::processEvents();
  }

  FakeUpdateStatus& updateStatus() { return status_; }
  QQuickView* view() { return &view_; }
  holonight_packages_testing::FakeUpdateCheckClient& checkClient() { return check_client_; }
  auto& checkStore() { return *check_store_; }
  ExploreModel& exploreModel() { return *explore_model_; }
  auto& updatesModel() { return *updates_model_; }
  holonight_packages_testing::FakeClock& checkClock() { return check_clock_; }
  UpdateCheckModel* updateCheckModel() { return update_check_model_.get(); }
  InstalledPackagesModel* model() { return model_.get(); }
  InstalledPackagesFilterModel* filter() { return filter_; }

 private:
  // The view must be destroyed before its model and diagnostics callback storage.
  std::shared_ptr<MockPackageSource> source_;
  std::unique_ptr<InstalledPackagesModel> model_;
  std::unique_ptr<UpdatesModel> updates_model_;
  std::unique_ptr<ExploreModel> explore_model_;
  // Online-check control: a fake client, no snapshot file, and a fake clock. Declared before the view so the view is
  // destroyed first.
  holonight_packages_testing::FakeClock check_clock_;
  holonight_packages_testing::FakeUpdateCheckClient check_client_;
  std::shared_ptr<holonight_packages_testing::FakeSnapshotStore> check_store_ =
      std::make_shared<holonight_packages_testing::FakeSnapshotStore>();
  std::unique_ptr<SnapshotFileReader> check_reader_;
  std::unique_ptr<UpdateCheckModel> update_check_model_;
  FakeUpdateStatus status_;
  QStringList diagnostics_;
  QQuickView view_;
  InstalledPackagesFilterModel* filter_ = nullptr;
};

}  // namespace holonight_runtime_testing
