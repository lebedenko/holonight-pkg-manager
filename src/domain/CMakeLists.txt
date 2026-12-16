add_library(holonight_packages_domain STATIC
  src/arch_news.cpp
  src/aur_status.cpp
  src/batch_pipeline.cpp
  src/batch_ports.cpp
  src/batch_types.cpp
  src/build_pipeline.cpp
  src/build_ports.cpp
  src/build_types.cpp
  src/file_descriptor.cpp
  src/external_source.cpp
  src/explore_source.cpp
  src/history_source.cpp
  src/local_package_facts.cpp
  src/news_cache_store.cpp
  src/package_source.cpp
  src/update_checker.cpp
  src/update_snapshot_store.cpp
  src/transaction_error.cpp
  src/transaction_plan.cpp
  src/transaction_progress.cpp
  src/transaction_request.cpp
  src/transaction_result.cpp
  src/transaction_service.cpp
  src/update_source.cpp
)
target_include_directories(holonight_packages_domain PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(holonight_packages_domain PRIVATE Qt6::Core)
target_compile_features(holonight_packages_domain PUBLIC cxx_std_23)
