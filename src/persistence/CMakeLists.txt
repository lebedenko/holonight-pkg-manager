find_package(PkgConfig REQUIRED)
pkg_check_modules(Alpm REQUIRED IMPORTED_TARGET libalpm)

add_library(holonight_packages_persistence STATIC
  src/alpm_connection_cache.cpp
)
target_include_directories(holonight_packages_persistence PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(holonight_packages_persistence
  PUBLIC holonight_packages_domain Qt6::Core Qt6::Sql PkgConfig::Alpm
)
target_compile_features(holonight_packages_persistence PUBLIC cxx_std_23)

# Libalpm-free store for the update snapshot: application-layer tests and the GUI link this, not the target above.
add_library(holonight_packages_snapshot_store STATIC
  src/cache_locations.cpp
  src/json_update_snapshot_store.cpp
)
target_include_directories(holonight_packages_snapshot_store PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(holonight_packages_snapshot_store PUBLIC holonight_packages_domain Qt6::Core)
target_compile_features(holonight_packages_snapshot_store PUBLIC cxx_std_23)

# external-sources-aur (DESIGN 3.2): the atomic write shared by the news cache and the AUR status store, one copy.
add_library(holonight_packages_atomic_file STATIC
  include/holonight_packages_persistence/atomic_file.h
  src/atomic_file.cpp
)
target_include_directories(holonight_packages_atomic_file PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(holonight_packages_atomic_file PUBLIC cxx_std_23)

# arch-news-matching (DESIGN 3.2): the libalpm-free Arch News cache store. holonight-packaged writes it; the GUI reads.
add_library(holonight_packages_news_cache STATIC
  src/json_news_cache_store.cpp
)
target_include_directories(holonight_packages_news_cache PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(holonight_packages_news_cache
  PUBLIC holonight_packages_domain holonight_packages_snapshot_store Qt6::Core
  PRIVATE holonight_packages_atomic_file)
target_compile_features(holonight_packages_news_cache PUBLIC cxx_std_23)

# external-sources-aur (DESIGN 3.2, 4.2): the libalpm-free store of aur-status.json. holonight-packaged writes it; the
# GUI holds it as a const store and only reads.
add_library(holonight_packages_aur_status_store STATIC
  include/holonight_packages_persistence/json_aur_status_store.h
  src/json_aur_status_store.cpp
)
target_include_directories(holonight_packages_aur_status_store PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(holonight_packages_aur_status_store
  PUBLIC holonight_packages_domain holonight_packages_snapshot_store Qt6::Core
  PRIVATE holonight_packages_atomic_file)
target_compile_features(holonight_packages_aur_status_store PUBLIC cxx_std_23)

# aur-build-workflow (DESIGN 3.1): the libalpm-free build and approval records, the kept logs and the artifact store.
# holonight-packaged owns them; Qt Core for JSON and SHA-256.
add_library(holonight_packages_build_store STATIC
  include/holonight_packages_persistence/artifact_store.h
  include/holonight_packages_persistence/json_batch_store.h
  include/holonight_packages_persistence/json_build_store.h
  include/holonight_packages_persistence/state_locations.h
  src/artifact_store.cpp
  src/json_batch_store.cpp
  src/json_build_store.cpp
  src/json_fields.h
  src/state_locations.cpp
)
target_include_directories(holonight_packages_build_store PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(holonight_packages_build_store
  PUBLIC holonight_packages_domain holonight_packages_snapshot_store Qt6::Core
  PRIVATE holonight_packages_atomic_file)
target_compile_features(holonight_packages_build_store PUBLIC cxx_std_23)
