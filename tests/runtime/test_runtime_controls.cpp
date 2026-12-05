#include "runtime_workspace.h"

namespace {
using holonight_packages_domain::Package;
using holonight_runtime_testing::buttonForText;
using holonight_runtime_testing::hasOrigin;
using holonight_runtime_testing::labelForText;
using holonight_runtime_testing::RuntimeControls;
using holonight_runtime_testing::visualObject;
using testing::Return;

class ExploreStartup : public RuntimeControls {
 protected:
  void SetUp() override {
    holonight_packages_domain::ExploreSnapshot snapshot;
    snapshot.packages = {
        {.name = "fixture-app", .repository = "extra"},
        {.name = "tool", .repository = "extra", .description = "fixture"},
    };
    loadWorkspace({{QStringLiteral("currentPage"), QStringLiteral("explore")}}, std::move(snapshot));
  }
};

TEST_F(ExploreStartup, SelectedDetailShowsPublishedIconAndRestoresInitialForUnresolvedResult) {
  QTemporaryDir directory;
  ASSERT_TRUE(directory.isValid());
  const QString icon_path = directory.filePath("icon.png");
  QImage image(24, 24, QImage::Format_RGB32);
  image.fill(Qt::green);
  ASSERT_TRUE(image.save(icon_path));
  const QString desktop_path = directory.filePath("fixture-app.desktop");
  QFile desktop(desktop_path);
  ASSERT_TRUE(desktop.open(QIODevice::WriteOnly));
  ASSERT_GT(desktop.write("[Desktop Entry]\nType=Application\nName=Fixture\nIcon=" + icon_path.toUtf8() + '\n'), 0);
  desktop.close();

  auto& model = exploreModel();
  model.setSearchText(QStringLiteral("fixture"));
  QTRY_COMPARE(model.rowCount(), 2);
  model.setCurrentRow(0);
  auto* page = qobject_cast<QQuickItem*>(object("explorePage"));
  ASSERT_NE(page, nullptr);
  auto* icon = visualObject(*page, QStringLiteral("packageDetailIcon"));
  ASSERT_NE(icon, nullptr);
  EXPECT_EQ(icon->property("packageName").toString(), QStringLiteral("fixture-app"));
  auto* initial = labelForText(*icon, QStringLiteral("F"));
  ASSERT_NE(initial, nullptr);
  EXPECT_TRUE(initial->isVisible());
  EXPECT_TRUE(icon->property("iconSource").toUrl().isEmpty());

  PackageIconResolver resolver(nullptr, directory.path());
  model.setIconResolver(&resolver);
  resolver.setInstalledPackages({Package{.name = "fixture-app", .desktopEntryPaths = {desktop_path.toStdString()}}});
  QTRY_VERIFY(!initial->isVisible());
  EXPECT_EQ(model.currentRow(), 0);
  EXPECT_EQ(icon->property("iconSource").toUrl(), resolver.icon(QStringLiteral("fixture-app")).source);

  model.setCurrentRow(1);
  EXPECT_EQ(icon->property("packageName").toString(), QStringLiteral("tool"));
  EXPECT_TRUE(icon->property("iconSource").toUrl().isEmpty());
  auto* unresolved_initial = labelForText(*icon, QStringLiteral("T"));
  ASSERT_NE(unresolved_initial, nullptr);
  EXPECT_TRUE(unresolved_initial->isVisible());
}

class UpdatesStartup : public RuntimeControls {
 protected:
  void SetUp() override { loadWorkspace({{QStringLiteral("currentPage"), QStringLiteral("updates")}}); }
};

TEST_F(UpdatesStartup, StartsOnUpdatesAndNavigatesToInstalled) {
  auto* updates = object("sidebarUpdatesNav");
  auto* installed = object("sidebarInstalledNav");
  auto* updates_page = object("updatesPage");
  auto* installed_page = object("installedPage");
  ASSERT_NE(updates, nullptr);
  ASSERT_NE(installed, nullptr);
  ASSERT_NE(updates_page, nullptr);
  ASSERT_NE(installed_page, nullptr);

  EXPECT_TRUE(updates->property("checked").toBool());
  EXPECT_FALSE(installed->property("checked").toBool());
  EXPECT_TRUE(updates_page->property("active").toBool());
  EXPECT_TRUE(updates_page->property("visible").toBool());

  ASSERT_TRUE(QMetaObject::invokeMethod(installed, "clicked"));
  QTRY_VERIFY(installed_page->property("visible").toBool());
  EXPECT_TRUE(installed->property("checked").toBool());
  EXPECT_FALSE(updates->property("checked").toBool());
  EXPECT_FALSE(updates_page->property("active").toBool());
}

TEST_F(RuntimeControls, ControlsUseSelectedImplementationsAndPreserveCoreComposites) {
  EXPECT_TRUE(object("sidebarInstalledNav")->property("checked").toBool());
  EXPECT_TRUE(object("installedPage")->property("visible").toBool());
  const auto style = qEnvironmentVariable("QT_QUICK_CONTROLS_STYLE");
  const auto prefix =
      style == QStringLiteral("Fusion") ? QStringLiteral("/QtQuick/Controls/Fusion/") : QStringLiteral("/Holonight/");
  for (const auto& control : {
           std::pair{"installedSortComboBox", "ComboBox"},
           std::pair{"orphanFooterReviewButton", "Button"},
           std::pair{"packageRowCheckBox", "CheckBox"},
           std::pair{"installedPackageTable", "ScrollView"},
       }) {
    EXPECT_TRUE(hasOrigin(object(control.first), prefix + QString::fromLatin1(control.second) + ".qml"));
  }
  EXPECT_TRUE(hasOrigin(object("installedSearchField"), QStringLiteral("/Holonight/Controls/HnSearchField.qml")));
  EXPECT_TRUE(hasOrigin(object("orphanFooterSummaryLabel"), QStringLiteral("/Holonight/Core/HnLabel.qml")));
  QQmlExpression palette(qmlContext(view()->rootObject()), view()->rootObject(),
                         QStringLiteral("HoloniightPalette.background"));
  EXPECT_EQ(view()->rootObject()->property("color").value<QColor>(), palette.evaluate().value<QColor>());
  EXPECT_FALSE(palette.hasError());
  EXPECT_TRUE(hasOrigin(object("installedSearchField"), prefix + "TextField.qml"));
  int scroll_bars = 0;
  for (auto* child : object("installedPackageTable")->findChildren<QObject*>()) {
    if (child->property("orientation").isValid() && child->property("policy").isValid() &&
        child->property("size").isValid()) {
      EXPECT_TRUE(hasOrigin(child, prefix + "ScrollBar.qml"));
      ++scroll_bars;
    }
  }
  EXPECT_GT(scroll_bars, 0);
  QFile maps(QStringLiteral("/proc/self/maps"));
  ASSERT_TRUE(maps.open(QIODevice::ReadOnly));
  const auto libraries = maps.readAll();
  const auto qml = QByteArray(HOLONIGHT_QML_IMPORT_PATH) + "/Holonight/";
  for (const auto* module : {"Core/libholonight_core_qml.so", "Controls/libholonight_controls_qml.so"}) {
    EXPECT_TRUE(libraries.contains(qml + module));
  }
  EXPECT_EQ(libraries.contains(qml + "libholonight_qml.so"), style == QStringLiteral("Holonight"));
  qInfo() << "PLUGIN_ROOT" << HOLONIGHT_QML_IMPORT_PATH;
}

TEST_F(RuntimeControls, FiltersSortingSelectionAndOrphanSummaryFollowUiSignals) {
  ASSERT_EQ(filter()->rowCount(), 80);
  auto* search = object("installedSearchField");
  ASSERT_NE(search, nullptr);
  search->setProperty("text", "package-003");
  QTRY_COMPARE(filter()->rowCount(), 1);
  EXPECT_EQ(filter()->currentPackage().value("name").toString(), QStringLiteral("package-003"));
  search->setProperty("text", "");
  QTRY_COMPARE(filter()->rowCount(), 80);
  activate("installedSortComboBox", 2);
  EXPECT_EQ(filter()->sortField(), InstalledPackagesFilterModel::SortField::Size);
  EXPECT_TRUE(filter()->sortDescending());
  EXPECT_EQ(filter()->get(0).value("name").toString(), QStringLiteral("package-079"));
  EXPECT_EQ(filter()->currentPackage().value("name").toString(), QStringLiteral("package-003"));
  activate("installedRepositoryComboBox", 1);
  EXPECT_EQ(filter()->repositoryFilter(), QStringLiteral("repository-00"));
  EXPECT_EQ(filter()->rowCount(), 2);
  EXPECT_EQ(filter()->currentPackage().value("name").toString(), QStringLiteral("package-040"));
  activate("installedRepositoryComboBox", 0);
  for (const auto& category :
       {QStringLiteral("Dependencies"), QStringLiteral("AUR / Foreign"), QStringLiteral("Orphans")}) {
    auto* button = buttonForText(*view()->rootObject(), category);
    ASSERT_NE(button, nullptr);
    ASSERT_TRUE(QMetaObject::invokeMethod(button, "clicked"));
    QTRY_COMPARE(filter()->rowCount(), 1);
    EXPECT_EQ(filter()->currentPackage().value("name").toString(), QStringLiteral("orphan"));
  }
  EXPECT_EQ(model()->orphanPackageCount(), 1);
  EXPECT_EQ(model()->reclaimableSizeBytes(), 4096);
  EXPECT_TRUE(object("orphanFooterSummaryLabel")->property("rawText").toString().contains("1 orphaned packages"));
  search->setProperty("text", "missing");
  QTRY_COMPARE(filter()->currentRow(), -1);
  EXPECT_TRUE(object("packageDetailEmptyState")->property("visible").toBool());
}

TEST_F(RuntimeControls, RepositoryPopupOverflowsAndSelectionRemainsReachable) {
  view()->resize(720, 480);
  auto* combo = object("installedRepositoryComboBox");
  ASSERT_NE(combo, nullptr);
  auto* popup = combo->property("popup").value<QObject*>();
  ASSERT_NE(popup, nullptr);
  ASSERT_TRUE(QMetaObject::invokeMethod(popup, "open"));
  QTRY_VERIFY(popup->property("visible").toBool());
  auto* list = popup->property("contentItem").value<QQuickItem*>();
  ASSERT_NE(list, nullptr);
  QTRY_VERIFY(list->property("contentHeight").toReal() > list->height());
  EXPECT_GT(list->height(), 0);
  EXPECT_LE(popup->property("height").toReal(), view()->height());
  activate("installedRepositoryComboBox", 40);
  QTRY_COMPARE(combo->property("currentIndex").toInt(), 40);
  EXPECT_EQ(filter()->repositoryFilter(), QStringLiteral("repository-39"));
  ASSERT_TRUE(QMetaObject::invokeMethod(popup, "close"));
  ASSERT_TRUE(QMetaObject::invokeMethod(popup, "open"));
  QTRY_VERIFY(list->property("contentY").toReal() > 0);
  ASSERT_TRUE(QMetaObject::invokeMethod(popup, "close"));
}

TEST_F(RuntimeControls, ResponsiveBreakpointsKeepToolbarAndDetailComposition) {
  QObject* toolbar = object("installedSortComboBox");
  while (toolbar != nullptr && !toolbar->property("sortOptions").isValid()) {
    toolbar = toolbar->parent();
  }
  ASSERT_NE(toolbar, nullptr);
  for (const int width : {851, 852, 1251, 1252, 1343, 1344}) {
    view()->resize(width, 890);
    QCoreApplication::processEvents();
    QTRY_COMPARE(toolbar->property("narrow").toBool(), width < 852);
    QTRY_COMPARE(toolbar->property("compact").toBool(), width < 1252);
    QTRY_COMPARE(object("installedPackageLayout")->property("columns").toInt(), width < 1344 ? 1 : 2);
  }
}

TEST_F(RuntimeControls, TableListDetailAndPageScrollIndependentlyToTheirEnds) {
  EXPECT_EQ(view()->size(), QSize(1360, 890));
  EXPECT_EQ(view()->minimumSize(), QSize(720, 480));
  view()->resize(720, 480);
  QCoreApplication::processEvents();
  auto* table = object("installedPackageTable");
  auto* list = object("packageList");
  auto* detail = object("packageDetailScrollView");
  auto* page = object("installedPageScrollView");
  ASSERT_NE(table, nullptr);
  ASSERT_NE(list, nullptr);
  ASSERT_NE(detail, nullptr);
  ASSERT_NE(page, nullptr);
  auto* table_flick = table->property("contentItem").value<QQuickItem*>();
  auto* detail_flick = detail->property("contentItem").value<QQuickItem*>();
  auto* page_flick = page->property("contentItem").value<QQuickItem*>();
  ASSERT_NE(table_flick, nullptr);
  ASSERT_NE(detail_flick, nullptr);
  ASSERT_NE(page_flick, nullptr);
  QTRY_VERIFY(table->property("contentWidth").toReal() > table->property("availableWidth").toReal());
  const qreal maximum_x = table->property("contentWidth").toReal() - table->property("availableWidth").toReal();
  table_flick->setProperty("contentX", maximum_x);
  EXPECT_DOUBLE_EQ(table_flick->property("contentX").toReal(), maximum_x);
  EXPECT_EQ(list->property("contentY").toReal(), 0);
  EXPECT_EQ(detail_flick->property("contentY").toReal(), 0);
  EXPECT_EQ(page_flick->property("contentY").toReal(), 0);
  ASSERT_TRUE(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
  QTRY_VERIFY(list->property("contentY").toReal() > 0);
  QTRY_VERIFY(list->property("atYEnd").toBool());
  QTRY_VERIFY(labelForText(*view()->rootObject(), QStringLiteral("package-079")) != nullptr);
  const qreal list_y = list->property("contentY").toReal();
  EXPECT_DOUBLE_EQ(table_flick->property("contentX").toReal(), maximum_x);
  EXPECT_EQ(detail_flick->property("contentY").toReal(), 0);
  auto* more = buttonForText(*view()->rootObject(), QStringLiteral("+3 more"));
  ASSERT_NE(more, nullptr);
  ASSERT_TRUE(QMetaObject::invokeMethod(more, "clicked"));
  QTRY_VERIFY(labelForText(*view()->rootObject(), QStringLiteral("eight")) != nullptr);
  QTRY_VERIFY(detail->property("contentHeight").toReal() > detail->property("availableHeight").toReal());
  detail_flick->setProperty("contentY",
                            detail->property("contentHeight").toReal() - detail->property("availableHeight").toReal());
  EXPECT_DOUBLE_EQ(list->property("contentY").toReal(), list_y);
  EXPECT_EQ(page_flick->property("contentY").toReal(), 0);
  const qreal detail_y = detail_flick->property("contentY").toReal();
  EXPECT_TRUE(detail_flick->property("atYEnd").toBool());
  QTRY_VERIFY(page->property("contentHeight").toReal() > page->property("availableHeight").toReal());
  page_flick->setProperty("contentY",
                          page->property("contentHeight").toReal() - page->property("availableHeight").toReal());
  EXPECT_DOUBLE_EQ(list->property("contentY").toReal(), list_y);
  EXPECT_DOUBLE_EQ(table_flick->property("contentX").toReal(), maximum_x);
  EXPECT_DOUBLE_EQ(detail_flick->property("contentY").toReal(), detail_y);
  EXPECT_TRUE(page_flick->property("atYEnd").toBool());
  auto* footer = qobject_cast<QQuickItem*>(object("orphanFooterReviewButton"));
  ASSERT_NE(footer, nullptr);
  const auto bounds = footer->mapRectToItem(page_flick, QRectF(QPointF(), footer->size()));
  EXPECT_LE(bounds.bottom(), page_flick->height() + 1);
  EXPECT_GE(bounds.top(), 0);
}
// ---- Online update check control (Updates page) --------------------------------------------------------------------

bool isPopupLike(const QObject& object) {
  for (const QMetaObject* meta = object.metaObject(); meta != nullptr; meta = meta->superClass()) {
    const QByteArray name = meta->className();
    // An attached ToolTip (the Reload button's) is only the attachment; it instantiates no popup item until shown.
    if (name.endsWith("Attached")) {
      return false;
    }
    if (name.contains("Popup") || name.contains("Dialog") || name.contains("ToolTip")) {
      return true;
    }
  }
  return false;
}

void collectPopupLike(QObject& root, QList<QObject*>& found) {
  for (auto* child : root.children()) {
    if (isPopupLike(*child)) {
      found.append(child);
    }
    collectPopupLike(*child, found);
  }
  if (auto* item = qobject_cast<QQuickItem*>(&root)) {
    for (auto* child : item->childItems()) {
      if (isPopupLike(*child)) {
        found.append(child);
      }
      collectPopupLike(*child, found);
    }
  }
}

UpdateCheckClientStatus failedStatus(const char* code) {
  UpdateCheckClientStatus status;
  status.serviceReachable = true;
  status.lastCheckTime = 1'760'000'000;
  status.lastCheckSucceeded = false;
  status.lastCheckError = QString::fromLatin1(code);
  return status;
}

TEST_F(RuntimeControls, UpdateCheckFailureShowsInTheControlRowWithoutAnyPopupOrDialog) {
  view()->rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  checkClient().setStatus(failedStatus("network-unavailable"));
  QCoreApplication::processEvents();

  auto* failure = qobject_cast<QQuickItem*>(object("updatesCheckFailure"));
  ASSERT_NE(failure, nullptr);
  EXPECT_TRUE(failure->isVisible());
  EXPECT_EQ(failure->property("rawText").toString(),
            QStringLiteral("Last check failed: No network connection to the package servers."));
  // The failure is in the same row as the Check now button.
  auto* button = qobject_cast<QQuickItem*>(object("updatesCheckNowButton"));
  ASSERT_NE(button, nullptr);
  EXPECT_EQ(failure->parentItem(), button->parentItem());

  // Nothing popup-like exists inside the check bar, and no popup or dialog is open anywhere.
  QList<QObject*> popups;
  collectPopupLike(*button->parentItem(), popups);
  for (auto* popup : popups) {
    ADD_FAILURE() << "popup-like object in the check bar: " << popup->metaObject()->className();
  }
  for (auto* candidate : view()->rootObject()->findChildren<QObject*>()) {
    if (isPopupLike(*candidate) && candidate->property("visible").isValid()) {
      EXPECT_FALSE(candidate->property("visible").toBool()) << candidate->metaObject()->className();
    }
  }
}

TEST_F(RuntimeControls, UpdatesBadgeFollowsReadyCount) {
  auto* badge = object("sidebarUpdatesNav");
  EXPECT_TRUE(badge->property("badgeText").toString().isEmpty());
  updateStatus().setValues(true, 5, QStringLiteral("ready"));
  EXPECT_EQ(badge->property("badgeText").toString(), QStringLiteral("5"));
  updateStatus().setValues(true, 5, QStringLiteral("error"));
  EXPECT_TRUE(badge->property("badgeText").toString().isEmpty());
}

TEST_F(RuntimeControls, UpdateCheckNotCheckedYetShowsNoAgeLine) {
  view()->rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  QCoreApplication::processEvents();

  EXPECT_EQ(object("updatesCheckStatusLine")->property("rawText").toString(), QStringLiteral("Not checked yet"));
  EXPECT_FALSE(object("updatesCheckFailure")->property("visible").toBool());
  EXPECT_TRUE(object("updatesCheckNowButton")->property("enabled").toBool());
}

TEST_F(RuntimeControls, UpdateCheckSnapshotAgeIsShownInTheStatusLine) {
  view()->rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  UpdateCheckClientStatus status;
  status.serviceReachable = true;
  status.snapshotFetchedAt =
      std::chrono::duration_cast<std::chrono::seconds>((checkClock().now() - std::chrono::hours{3}).time_since_epoch())
          .count();
  checkStore().setStored(holonight_packages_domain::CheckedSnapshot{
      .snapshot = {.dataAsOf = checkClock().now()},
      .fetchedAt = checkClock().now() - std::chrono::hours{3},
  });
  checkClient().setStatus(status);
  EXPECT_TRUE(QTest::qWaitFor(
      [this] {
        return object("updatesCheckStatusLine")->property("rawText").toString().contains(QStringLiteral("3 h"));
      },
      2000));
}

TEST_F(RuntimeControls, UpdateCheckWhileCheckingDisablesTheButtonAndShowsTheBusyIndicator) {
  view()->rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  UpdateCheckClientStatus status;
  status.serviceReachable = true;
  status.checking = true;
  checkClient().setStatus(status);
  QCoreApplication::processEvents();

  EXPECT_FALSE(object("updatesCheckNowButton")->property("enabled").toBool());
  EXPECT_TRUE(object("updatesCheckBusy")->property("visible").toBool());
  EXPECT_EQ(object("updatesCheckNowButton")->property("text").toString(), QStringLiteral("Checking…"));
}

TEST_F(RuntimeControls, UpdateCheckServiceUnavailableShowsInlineAndReEnablesTheButton) {
  view()->rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  checkClient().failCheckNow();
  QCoreApplication::processEvents();

  EXPECT_EQ(object("updatesCheckFailure")->property("rawText").toString(),
            QStringLiteral("Update service unavailable"));
  EXPECT_TRUE(object("updatesCheckFailure")->property("visible").toBool());
  EXPECT_TRUE(object("updatesCheckNowButton")->property("enabled").toBool());
  EXPECT_FALSE(object("updatesCheckBusy")->property("visible").toBool());
}

TEST_F(RuntimeControls, UpdateCheckActivatingTheButtonMakesExactlyOneClientCall) {
  view()->rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  QCoreApplication::processEvents();
  auto* button = object("updatesCheckNowButton");
  ASSERT_NE(button, nullptr);
  ASSERT_TRUE(QMetaObject::invokeMethod(button, "clicked"));
  EXPECT_EQ(checkClient().checkNowCalls(), 1);
}

TEST_F(RuntimeControls, UpdateCheckIsHiddenWhenTheBackendCannotCheck) {
  view()->rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  UpdateCheckClientStatus status;
  status.serviceReachable = true;
  status.canCheck = false;
  checkClient().setStatus(status);
  QCoreApplication::processEvents();

  EXPECT_FALSE(object("updatesCheckNowButton")->property("visible").toBool());
  EXPECT_FALSE(object("updatesCheckStatusLine")->property("visible").toBool());
}

}  // namespace

TEST_F(RuntimeControls, UpdateCheckLocalDataHasAnExplicitStatus) {
  view()->rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  holonight_packages_domain::CheckedSnapshot online{};
  online.fetchedAt = checkClock().now() - std::chrono::hours{3};
  online.snapshot.dataAsOf = std::chrono::system_clock::time_point{};
  checkStore().setStored(online);
  UpdateCheckClientStatus status{};
  status.serviceReachable = true;
  checkClient().setStatus(status);
  checkClient().completeCheck();
  EXPECT_TRUE(QTest::qWaitFor(
      [this] {
        return object("updatesCheckStatusLine")->property("rawText").toString() ==
               QStringLiteral("Showing local package data");
      },
      2000));
}

TEST_F(RuntimeControls, PageAndSidebarCheckHistoryRemainIndependentOfLocalRowsAndBusyState) {
  view()->rootObject()->setProperty("currentPage", QStringLiteral("updates"));
  UpdateCheckClientStatus status{};
  status.serviceReachable = true;
  status.lastCheckTime =
      std::chrono::duration_cast<std::chrono::seconds>(checkClock().now().time_since_epoch()).count();
  status.lastCheckSucceeded = true;
  checkClient().setStatus(status);
  QCoreApplication::processEvents();
  const auto history = object("updatesCheckHistory")->property("rawText").toString();
  EXPECT_TRUE(history.contains(QStringLiteral("succeeded")));
  EXPECT_EQ(object("sidebarLastSyncedLabel")->property("rawText").toString(), history);
  EXPECT_EQ(object("updatesDataSource")->property("rawText").toString(), QStringLiteral("Local package data"));
  status.checking = true;
  checkClient().setStatus(status);
  QCoreApplication::processEvents();
  EXPECT_EQ(object("updatesCheckHistory")->property("rawText").toString(), history);
  status.checking = false;
  status.lastCheckSucceeded = false;
  status.lastCheckError = QStringLiteral("network-unavailable");
  ++status.lastCheckTime;
  checkClient().setStatus(status);
  QCoreApplication::processEvents();
  EXPECT_TRUE(object("updatesCheckHistory")->property("rawText").toString().contains(QStringLiteral("failed")));
  EXPECT_EQ(object("sidebarLastSyncedLabel")->property("rawText").toString(),
            object("updatesCheckHistory")->property("rawText").toString());
}
