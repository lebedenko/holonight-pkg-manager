add_library(holonight_packages_application STATIC
  src/advisor_inputs.cpp
  src/advisor_service.cpp
  src/arch_news_input.cpp
  src/batch_flow.cpp
  src/build_flow.cpp
  src/explore_search.cpp
  src/history_presentation.cpp
  src/package_list_use_case.cpp
  src/idle_monitor.cpp
  src/local_package_stager.cpp
  src/orphan_package_filter.cpp
  src/plan_service.cpp
  src/plan_store.cpp
  src/remote_package_source.cpp
  src/request_limiter.cpp
  src/source_call_scheduler.cpp
  src/package_size_formatter.cpp
  include/holonight_packages_application/update_monitor.h
  src/snapshot_selection.cpp
  src/transaction_flow.cpp
  src/transaction_ports.cpp
  src/update_age_format.cpp
  src/update_check_policy.cpp
  src/update_check_ports.cpp
  src/update_check_runtime.cpp
  include/holonight_packages_application/update_check_scheduler.h
  src/update_check_scheduler.cpp
  include/holonight_packages_application/update_check_service.h
  src/update_check_service.cpp
  src/update_monitor.cpp
  include/holonight_packages_application/update_path_watcher.h
  src/update_path_watcher.cpp
  src/update_status.cpp
  src/update_summary.cpp
)
target_include_directories(holonight_packages_application PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
find_package(ICU REQUIRED COMPONENTS uc)
target_link_libraries(holonight_packages_application
  PUBLIC holonight_packages_domain holonight_packages_advisor holonight_packages_platform Qt6::Core Qt6::Concurrent
  PRIVATE ICU::uc)
target_compile_features(holonight_packages_application PUBLIC cxx_std_23)
