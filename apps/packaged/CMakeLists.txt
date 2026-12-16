find_package(Qt6 REQUIRED COMPONENTS DBus)

# external-sources-aur (DESIGN 5.1): the Sources <interface> element becomes one C string literal, so SourcesAdaptor
# answers Introspect() with the installed file's text (the pattern of apps/helper).
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/dbus/org.holonight.Packages1.Sources.xml" HOLONIGHT_SOURCES_XML)
string(REGEX MATCH "<interface.*</interface>" HOLONIGHT_SOURCES_INTERFACE "${HOLONIGHT_SOURCES_XML}")
string(REPLACE "\\" "\\\\" HOLONIGHT_SOURCES_INTERFACE "${HOLONIGHT_SOURCES_INTERFACE}")
string(REPLACE "\"" "\\\"" HOLONIGHT_SOURCES_INTERFACE "${HOLONIGHT_SOURCES_INTERFACE}")
string(REPLACE "\n" "\\n\" \\\n  \"" HOLONIGHT_SOURCES_INTERFACE "${HOLONIGHT_SOURCES_INTERFACE}")
set(HOLONIGHT_SOURCES_INTERFACE_LITERAL "\"${HOLONIGHT_SOURCES_INTERFACE}\"")
configure_file(SourcesIntrospection.h.in "${CMAKE_CURRENT_BINARY_DIR}/SourcesIntrospection.h" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/dbus/org.holonight.Packages1.Sources.xml")

# aur-build-workflow (DESIGN 5.1): the same for the Builds interface.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/dbus/org.holonight.Packages1.Builds.xml" HOLONIGHT_BUILDS_XML)
string(REGEX MATCH "<interface.*</interface>" HOLONIGHT_BUILDS_INTERFACE "${HOLONIGHT_BUILDS_XML}")
string(REPLACE "\\" "\\\\" HOLONIGHT_BUILDS_INTERFACE "${HOLONIGHT_BUILDS_INTERFACE}")
string(REPLACE "\"" "\\\"" HOLONIGHT_BUILDS_INTERFACE "${HOLONIGHT_BUILDS_INTERFACE}")
string(REPLACE "\n" "\\n\" \\\n  \"" HOLONIGHT_BUILDS_INTERFACE "${HOLONIGHT_BUILDS_INTERFACE}")
set(HOLONIGHT_BUILDS_INTERFACE_LITERAL "\"${HOLONIGHT_BUILDS_INTERFACE}\"")
configure_file(BuildsIntrospection.h.in "${CMAKE_CURRENT_BINARY_DIR}/BuildsIntrospection.h" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/dbus/org.holonight.Packages1.Builds.xml")

# aur-bulk-update (DESIGN 5.1): the same for the Batches interface.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/dbus/org.holonight.Packages1.Batches.xml" HOLONIGHT_BATCHES_XML)
string(REGEX MATCH "<interface.*</interface>" HOLONIGHT_BATCHES_INTERFACE "${HOLONIGHT_BATCHES_XML}")
string(REPLACE "\\" "\\\\" HOLONIGHT_BATCHES_INTERFACE "${HOLONIGHT_BATCHES_INTERFACE}")
string(REPLACE "\"" "\\\"" HOLONIGHT_BATCHES_INTERFACE "${HOLONIGHT_BATCHES_INTERFACE}")
string(REPLACE "\n" "\\n\" \\\n  \"" HOLONIGHT_BATCHES_INTERFACE "${HOLONIGHT_BATCHES_INTERFACE}")
set(HOLONIGHT_BATCHES_INTERFACE_LITERAL "\"${HOLONIGHT_BATCHES_INTERFACE}\"")
configure_file(BatchesIntrospection.h.in "${CMAKE_CURRENT_BINARY_DIR}/BatchesIntrospection.h" @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/dbus/org.holonight.Packages1.Batches.xml")

add_library(holonight_packaged_service STATIC
  AurStatusCandidates.h
  AurStatusCandidates.cpp
  BatchesAdaptor.h
  BatchesAdaptor.cpp
  BatchesService.h
  BatchesService.cpp
  BuildHost.h
  BuildHost.cpp
  BuildJournal.h
  BuildWiring.h
  BuildWiring.cpp
  BuildJournal.cpp
  BuildsAdaptor.h
  BuildsAdaptor.cpp
  BuildsService.h
  BuildsService.cpp
  DBusUserUnitManager.h
  DBusUserUnitManager.cpp
  ArchNewsService.h
  ArchNewsService.cpp
  AurService.h
  AurService.cpp
  PackagedConfig.h
  PackagedConfig.cpp
  SourceRegistry.h
  SourceRegistry.cpp
  SourceSettings.h
  SourceSettings.cpp
  SourcesAdaptor.h
  SourcesAdaptor.cpp
  SourcesService.h
  SourcesService.cpp
  UpdateCheckAdaptor.h
  UpdateCheckAdaptor.cpp
  UpdateStatusService.h
  UpdateStatusService.cpp
  UpdatesAdaptor.h
  UpdatesAdaptor.cpp
)
target_include_directories(holonight_packaged_service PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(holonight_packaged_service PUBLIC
  holonight_packages_application holonight_packages_settings HoloNight::Config Qt6::Core Qt6::DBus
  holonight_packages_news_fetcher holonight_packages_news_cache
  holonight_packages_aur holonight_packages_aur_status_store holonight_packages_sources_protocol
  holonight_packages_builds_protocol holonight_packages_build_runner)
target_compile_features(holonight_packaged_service PUBLIC cxx_std_23)
target_compile_definitions(holonight_packaged_service PUBLIC
  HOLONIGHT_PACKAGED_DBUS_XML="${CMAKE_CURRENT_SOURCE_DIR}/dbus/org.holonight.Packages1.Updates.xml"
  HOLONIGHT_PACKAGED_SOURCES_DBUS_XML="${CMAKE_CURRENT_SOURCE_DIR}/dbus/org.holonight.Packages1.Sources.xml"
  HOLONIGHT_PACKAGED_BUILDS_DBUS_XML="${CMAKE_CURRENT_SOURCE_DIR}/dbus/org.holonight.Packages1.Builds.xml"
  HOLONIGHT_PACKAGED_BATCHES_DBUS_XML="${CMAKE_CURRENT_SOURCE_DIR}/dbus/org.holonight.Packages1.Batches.xml")

add_executable(holonight-packaged
  main.cpp
  SignalHandler.h
  SignalHandler.cpp
)
set_target_properties(holonight-packaged PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
target_link_libraries(holonight-packaged PRIVATE
  holonight_packaged_service
  holonight_packages_backends
  holonight_packages_snapshot_store
  HoloNight::Config
  Qt6::Core Qt6::DBus)
target_compile_definitions(holonight-packaged PRIVATE HOLONIGHT_PACKAGED_VERSION="${PROJECT_VERSION}")
target_compile_features(holonight-packaged PRIVATE cxx_std_23)

set(HOLONIGHT_PACKAGED_EXECUTABLE "${CMAKE_INSTALL_FULL_BINDIR}/holonight-packaged")
configure_file(data/org.holonight.Packages1.service.in
  "${CMAKE_CURRENT_BINARY_DIR}/org.holonight.Packages1.service" @ONLY)
configure_file(data/holonight-packaged.service.in
  "${CMAKE_CURRENT_BINARY_DIR}/holonight-packaged.service" @ONLY)

install(TARGETS holonight-packaged DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/org.holonight.Packages1.service"
  DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/services)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/holonight-packaged.service"
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/systemd/user)
install(FILES dbus/org.holonight.Packages1.Updates.xml dbus/org.holonight.Packages1.Sources.xml
  dbus/org.holonight.Packages1.Builds.xml dbus/org.holonight.Packages1.Batches.xml
  DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/interfaces)

target_link_libraries(holonight-packaged PRIVATE holonight_build_info)
