# The advisor's fact collectors (deterministic-advisor DESIGN D-9): plain C++23, no Qt target and no D-Bus. Every
# path comes from FactRoots, which has no defaults (REQ-C-004).
add_library(holonight_packages_platform STATIC
  src/dkms_collector.cpp
  src/hook_classifier.cpp
  src/host_facts_collector.cpp
  src/kernel_collector.cpp
  src/local_packages_collector.cpp
  src/modules_collector.cpp
  src/process_collector.cpp
  src/systemd_collector.cpp
  src/text_files.h
  src/text_files.cpp
)
target_include_directories(holonight_packages_platform
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(holonight_packages_platform PUBLIC holonight_packages_advisor holonight_packages_domain)
target_compile_features(holonight_packages_platform PUBLIC cxx_std_23)
