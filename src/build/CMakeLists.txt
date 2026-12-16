# The pure logic of the AUR build workflow (aur-build-workflow DESIGN 3.1): Qt-free and libalpm-free, it links the
# domain only. Processes, D-Bus and files belong to holonight_packages_build_runner and the stores.
add_library(holonight_packages_build STATIC
  src/batch_rules.cpp
  src/batch_state_machine.cpp
  src/build_reasons.cpp
  src/build_state_machine.cpp
  src/dependency_planning.cpp
  src/git_commands.cpp
  src/log_buffer.cpp
  src/process_runner.cpp
  src/review_listing.cpp
  src/sandbox_command.cpp
  src/srcinfo.cpp
  src/toolchain.cpp
)
target_include_directories(holonight_packages_build
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(holonight_packages_build PUBLIC holonight_packages_domain)
target_compile_features(holonight_packages_build PUBLIC cxx_std_23)
