add_library(holonight_package_icons STATIC app/PackageIconResolver.cpp app/PackageIconResolver.h)
target_include_directories(holonight_package_icons PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/app")
target_link_libraries(holonight_package_icons PUBLIC holonight_packages_domain Qt6::Gui Qt6::Concurrent PRIVATE AppStreamQt HolonightImages::Images)

qt_add_executable(holonight-packages
  main.cpp
  app/PackagesApplication.h
  app/PackagesApplication.cpp
  app/InstalledPackagesModel.h
  app/InstalledPackagesModel.cpp
  app/InstalledPackagesFilterModel.h
  app/InstalledPackagesFilterModel.cpp
  app/HistoryModel.h
  app/HistoryModel.cpp
  app/HistoryFilterModel.h
  app/HistoryFilterModel.cpp
  app/DataFreshness.h
  app/DataFreshness.cpp
  app/UpdatesModel.h
  app/UpdatesModel.cpp
  app/ExploreModel.h
  app/ExploreModel.cpp
  app/UpdateStatusPresentation.h
  app/UpdateStatusClient.h
  app/UpdateStatusClient.cpp
  app/DBusUpdateSubscription.cpp
  app/DBusUpdateSubscription.h
  app/DBusOwnerTracker.cpp
  app/DBusOwnerTracker.h
  app/UpdateCheckClient.h
  app/UpdateCheckClient.cpp
  app/DBusUpdateCheckClient.h
  app/DBusUpdateCheckClient.cpp
  app/SnapshotFileReader.h
  app/SnapshotFileReader.cpp
  app/UpdateCheckModel.h
  app/UpdateCheckModel.cpp
  app/DBusTransactionService.h
  app/DBusTransactionService.cpp
  app/HelperWire.h
  app/HelperWire.cpp
  app/ModelListRefresh.h
  app/ModelListRefresh.cpp
  app/TransactionController.h
  app/TransactionController.cpp
  app/TransactionMessages.h
  app/TransactionMessages.cpp
  app/TransactionRowModel.h
  app/TransactionRowModel.cpp
  app/WindowCloseGuard.h
  app/WindowCloseGuard.cpp
  app/AdvisorController.h
  app/AdvisorController.cpp
  app/AdvisorReportView.h
  app/AdvisorReportView.cpp
  app/DBusSystemdPort.h
  app/DBusSystemdPort.cpp
  app/QtConcurrentWorkRunner.h
  app/QtConcurrentWorkRunner.cpp
  app/SourcesClient.h
  app/DBusSourcesClient.h
  app/DBusSourcesClient.cpp
  app/BuildsController.h
  app/BuildsController.cpp
  app/DBusBuildsClient.h
  app/DBusBuildsClient.cpp
  app/BatchChecklistModel.h
  app/BatchChecklistModel.cpp
  app/BatchMemberModel.h
  app/BatchMemberModel.cpp
  app/BatchController.h
  app/BatchController.cpp
  app/DBusBatchesClient.h
  app/DBusBatchesClient.cpp
  app/DBusPipelineReplies.h
  app/DBusPipelineReplies.cpp
  app/ReviewFileModel.h
  app/ReviewFileModel.cpp
  app/BuildLogModel.h
  app/BuildLogModel.cpp
  app/BuildOutputModel.h
  app/BuildOutputModel.cpp
  app/SourceListModel.h
  app/SourceListModel.cpp
  app/RemoteResultsModel.h
  app/RemoteResultsModel.cpp
  app/ExploreSourcesController.h
  app/ExploreSourcesController.cpp
  app/AurStatusReader.h
  app/AurStatusReader.cpp
  app/ForeignStatusPresenter.h
  app/ForeignStatusPresenter.cpp
  app/ExternalUpdatesModel.h
  app/ExternalUpdatesModel.cpp
  app/LinkOpener.h
  app/LinkOpener.cpp
)

set_target_properties(holonight-packages PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")

file(GLOB_RECURSE HOLONIGHT_PACKAGES_QML_FILES
  LIST_DIRECTORIES false CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/qml/*.qml")
list(SORT HOLONIGHT_PACKAGES_QML_FILES)
set(HOLONIGHT_PACKAGES_QML_FILES ${HOLONIGHT_PACKAGES_QML_FILES} PARENT_SCOPE)

foreach(qml_file IN LISTS HOLONIGHT_PACKAGES_QML_FILES)
  cmake_path(RELATIVE_PATH qml_file BASE_DIRECTORY "${PROJECT_SOURCE_DIR}/qml" OUTPUT_VARIABLE qml_alias)
  set_source_files_properties("${qml_file}" PROPERTIES QT_RESOURCE_ALIAS "${qml_alias}")
endforeach()

set(HOLONIGHT_PACKAGES_RESOURCES "${PROJECT_SOURCE_DIR}/assets/holonight-pkg-manager.svg")
set(HOLONIGHT_PACKAGES_RESOURCES ${HOLONIGHT_PACKAGES_RESOURCES} PARENT_SCOPE)
set_source_files_properties("${PROJECT_SOURCE_DIR}/assets/holonight-pkg-manager.svg"
  PROPERTIES QT_RESOURCE_ALIAS "assets/holonight-pkg-manager.svg")

qt_add_qml_module(holonight-packages
  URI HolonightPackages
  VERSION 1.0
  RESOURCE_PREFIX "/"
  NO_IMPORT_SCAN
  QML_FILES ${HOLONIGHT_PACKAGES_QML_FILES}
  SOURCES app/InstalledPackagesModel.h app/InstalledPackagesFilterModel.h app/UpdatesModel.h app/ExploreModel.h
          app/HistoryModel.h app/HistoryFilterModel.h
          app/UpdateStatusPresentation.h app/UpdateCheckModel.h app/TransactionController.h app/TransactionRowModel.h
          app/AdvisorController.h app/AdvisorReportView.h
          app/BuildsController.h app/ReviewFileModel.h app/BuildLogModel.h app/BuildOutputModel.h
          app/BatchController.h app/BatchChecklistModel.h app/BatchMemberModel.h
  RESOURCES ${HOLONIGHT_PACKAGES_RESOURCES}
)

target_link_libraries(holonight-packages PRIVATE
  holonight_packages_settings
  holonight_packages_helper_protocol
  holonight_packages_builds_protocol
  holonight_package_icons
  HolonightQt::Controls
  holonight_packages_domain
  holonight_packages_application
  holonight_packages_backends
  holonight_packages_advisor
  holonight_packages_persistence
  holonight_packages_snapshot_store
  holonight_packages_news_cache
  holonight_packages_aur_status_store
  holonight_packages_sources_protocol
  holonight_packages_platform
  Qt6::Core Qt6::Gui Qt6::Quick Qt6::Qml Qt6::Concurrent Qt6::DBus
)

target_compile_definitions(holonight-packages PRIVATE
  HOLONIGHT_PACKAGES_VERSION="${PROJECT_VERSION}"
  HOLONIGHT_QML_IMPORT_PATH="${HOLONIGHT_QML_IMPORT_PATH}"
  HOLONIGHT_BUILD_EXECUTABLE="$<TARGET_FILE:holonight-packages>"
  HOLONIGHT_INSTALL_QML_PATH="../${CMAKE_INSTALL_LIBDIR}/qt6/qml")
qt_add_resources(holonight-packages controls_style_config
  PREFIX "/" FILES qtquickcontrols2.conf)
target_include_directories(holonight-packages PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/app)
target_compile_features(holonight-packages PRIVATE cxx_std_23)

install(TARGETS holonight-packages DESTINATION ${CMAKE_INSTALL_BINDIR})

install(FILES "${PROJECT_SOURCE_DIR}/data/applications/org.holonight.Packages.desktop"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES "${PROJECT_SOURCE_DIR}/assets/holonight-pkg-manager.svg"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")

# Private staged-consumer seam, excluded from the delivered application payload.
install(TARGETS holonight_package_icons ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  COMPONENT icon-probe EXCLUDE_FROM_ALL)
install(FILES app/PackageIconResolver.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
  COMPONENT icon-probe EXCLUDE_FROM_ALL)
install(FILES "${PROJECT_SOURCE_DIR}/src/domain/include/holonight_packages_domain/package.h"
  DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/holonight_packages_domain COMPONENT icon-probe EXCLUDE_FROM_ALL)

target_link_libraries(holonight-packages PRIVATE holonight_build_info)
