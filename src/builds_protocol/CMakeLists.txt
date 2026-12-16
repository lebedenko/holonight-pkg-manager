# aur-build-workflow (DESIGN 3.2, 5.1) and aur-bulk-update (DESIGN 5.1): the wire of the Builds and Batches
# interfaces, linked by holonight-packaged and the GUI. Domain types, Qt Core and Qt DBus only.
add_library(holonight_packages_builds_protocol STATIC BuildsProtocol.cpp BuildsProtocol.h BatchesProtocol.cpp
  BatchesProtocol.h)
target_include_directories(holonight_packages_builds_protocol PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(holonight_packages_builds_protocol PUBLIC holonight_packages_domain Qt6::Core Qt6::DBus)
target_compile_features(holonight_packages_builds_protocol PUBLIC cxx_std_23)
