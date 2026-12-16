# aur-build-workflow (DESIGN 3.1): the process-spawning part of the build workflow. Only holonight-packaged links it
# (rule B-004); QtProcessRunner is the one production file that starts processes (rule B-002).
add_library(holonight_packages_build_runner STATIC
  src/batch_engine.cpp
  src/build_engine.cpp
  src/git_runner.cpp
  src/qt_process_runner.cpp
  src/sandbox_probe.cpp
  src/sandbox_runner.cpp
)
target_include_directories(holonight_packages_build_runner
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(holonight_packages_build_runner
  PUBLIC holonight_packages_build holonight_packages_build_store holonight_packages_application holonight_packages_domain
         Qt6::Core)
target_compile_features(holonight_packages_build_runner PUBLIC cxx_std_23)
