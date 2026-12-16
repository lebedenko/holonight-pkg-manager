#include "BatchChecklistModel.h"
#include "BatchController.h"
#include "BatchMemberModel.h"
#include "BuildLogModel.h"
#include "BuildOutputModel.h"
#include "BuildsController.h"
#include "ExploreSourcesController.h"
#include "ExternalUpdatesModel.h"
#include "LinkOpener.h"
#include "RemoteResultsModel.h"
#include "ReviewFileModel.h"
#include "SourceListModel.h"
#include "UpdateCheckModel.h"
#include "UpdateStatusPresentation.h"
#include "register_transaction_qml.h"

#include <QByteArray>
#include <QGuiApplication>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

int main(int argc, char* argv[]) {
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  qputenv("QML_IMPORT_PATH", QByteArray(HOLONIGHT_QML_IMPORT_PATH));
  QGuiApplication app(argc, argv);
  registerTransactionQml();
  qmlRegisterUncreatableType<UpdateCheckModel>("HolonightPackages", 1, 0, "UpdateCheckModel",
                                               QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<UpdateStatusPresentation>("HolonightPackages", 1, 0, "UpdateStatusPresentation",
                                                       QStringLiteral("Provided by the test"));
  // external-sources-aur: the types the Explore, Updates and Installed pages reference.
  qmlRegisterUncreatableType<ExploreSourcesController>("HolonightPackages", 1, 0, "ExploreSourcesController",
                                                       QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<SourceListModel>("HolonightPackages", 1, 0, "SourceListModel",
                                              QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<RemoteResultsModel>("HolonightPackages", 1, 0, "RemoteResultsModel",
                                                 QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<ExternalUpdatesModel>("HolonightPackages", 1, 0, "ExternalUpdatesModel",
                                                   QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<LinkOpener>("HolonightPackages", 1, 0, "LinkOpener",
                                         QStringLiteral("Provided by the test"));
  // aur-build-workflow: the build dialog and the build actions of the pages.
  qmlRegisterUncreatableType<BuildsController>("HolonightPackages", 1, 0, "BuildsController",
                                               QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<ReviewFileModel>("HolonightPackages", 1, 0, "ReviewFileModel",
                                              QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<BuildLogModel>("HolonightPackages", 1, 0, "BuildLogModel",
                                            QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<BuildOutputModel>("HolonightPackages", 1, 0, "BuildOutputModel",
                                               QStringLiteral("Provided by the test"));
  // aur-bulk-update: the batch update of AUR packages.
  qmlRegisterUncreatableType<BatchController>("HolonightPackages", 1, 0, "BatchController",
                                              QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<BatchChecklistModel>("HolonightPackages", 1, 0, "BatchChecklistModel",
                                                  QStringLiteral("Provided by the test"));
  qmlRegisterUncreatableType<BatchMemberModel>("HolonightPackages", 1, 0, "BatchMemberModel",
                                               QStringLiteral("Provided by the test"));
  testing::InitGoogleMock(&argc, argv);
  return RUN_ALL_TESTS();
}
