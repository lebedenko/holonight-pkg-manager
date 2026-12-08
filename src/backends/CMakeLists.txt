find_package(PkgConfig REQUIRED)
pkg_check_modules(Alpm REQUIRED IMPORTED_TARGET libalpm)

# The libalpm-free pacman.conf parsers, shared by the update check and the privileged transaction library.
add_library(holonight_packages_pacman_config STATIC
  src/pacman_config.h
  src/pacman_config.cpp
  src/pacman_repositories.h
  src/pacman_repositories.cpp
  src/pacman_settings.h
  src/pacman_settings.cpp
)
target_include_directories(holonight_packages_pacman_config PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(holonight_packages_pacman_config PUBLIC cxx_std_23)

add_library(holonight_packages_backends STATIC
  src/pacman_log_history_source.cpp
  src/pacman_log_parser.h
  src/pacman_log_parser.cpp
  src/pacman_log_timestamp.h
  src/pacman_log_timestamp.cpp
  src/alpm_package_conversion.h
  src/alpm_error_mapping.h
  src/alpm_error_mapping.cpp
  src/alpm_explore_source.cpp
  src/alpm_built_package_reader.cpp
  src/alpm_dependency_oracle.cpp
  src/alpm_foreign_package_source.cpp
  src/alpm_install_state_source.cpp
  src/alpm_update_checker.cpp
  src/alpm_package_source.cpp
  src/alpm_local_package_facts_source.cpp
  src/alpm_update_source.cpp
  src/alpm_version_compare.cpp
  src/repository_catalog.h
  src/pending_update_computation.h
  src/pending_update_computation.cpp
  src/scratch_dir.h
  src/scratch_dir.cpp
  src/sync_database_files.h
  src/sync_database_files.cpp
  src/update_matching.h
  src/update_matching.cpp
)
target_include_directories(holonight_packages_backends PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(holonight_packages_backends
  PUBLIC holonight_packages_domain holonight_packages_pacman_config Qt6::Core Qt6::Network
  PRIVATE PkgConfig::Alpm holonight_packages_persistence holonight_packages_snapshot_store
)
target_compile_features(holonight_packages_backends PUBLIC cxx_std_23)

# external-sources-aur (DESIGN D-2): the hardened HTTP GET shared by the Arch News fetcher and the AUR client. Qt Core
# and Qt Network only: no libalpm, no domain. Only holonight-packaged and tests link it, never the GUI.
add_library(holonight_packages_http_fetch STATIC
  include/holonight_packages_backends/hardened_http_get.h
  include/holonight_packages_backends/url_override.h
  src/hardened_http_get.cpp
  src/http_reply.h
  src/url_override.cpp
)
set_target_properties(holonight_packages_http_fetch PROPERTIES AUTOMOC ON)
target_include_directories(holonight_packages_http_fetch PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(holonight_packages_http_fetch PUBLIC Qt6::Core Qt6::Network)
target_compile_features(holonight_packages_http_fetch PUBLIC cxx_std_23)

# arch-news-matching (DESIGN D-2): the libalpm-free Arch News parser and fetcher. Only holonight-packaged and tests
# link it, so the GUI binary carries no news network code (policy N-001, CTest news_fetcher_not_in_gui).
add_library(holonight_packages_news_fetcher STATIC
  include/holonight_packages_backends/arch_news_fetcher.h
  src/arch_news_fetcher.cpp
  src/arch_news_parser.cpp
)
set_target_properties(holonight_packages_news_fetcher PROPERTIES AUTOMOC ON)
target_include_directories(holonight_packages_news_fetcher PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(holonight_packages_news_fetcher
  PUBLIC holonight_packages_domain Qt6::Core Qt6::Network
  PRIVATE holonight_packages_http_fetch)
target_compile_features(holonight_packages_news_fetcher PUBLIC cxx_std_23)

# external-sources-aur (DESIGN D-3): the AUR RPC client, parser, lookup runner and source. Libalpm-free; only
# holonight-packaged and tests link it, never the GUI (policy S-001, CTest aur_not_in_gui).
add_library(holonight_packages_aur STATIC
  include/holonight_packages_backends/aur_client.h
  include/holonight_packages_backends/aur_lookup.h
  include/holonight_packages_backends/aur_rpc_parser.h
  include/holonight_packages_backends/aur_source.h
  src/aur_client.cpp
  src/aur_lookup.cpp
  src/aur_rpc_parser.cpp
  src/aur_source.cpp
)
set_target_properties(holonight_packages_aur PROPERTIES AUTOMOC ON)
target_include_directories(holonight_packages_aur PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(holonight_packages_aur
  PUBLIC holonight_packages_application holonight_packages_domain holonight_packages_http_fetch Qt6::Core Qt6::Network)
target_compile_features(holonight_packages_aur PUBLIC cxx_std_23)
