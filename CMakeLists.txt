cmake_minimum_required(VERSION 3.25)
project(holonight-pkg-manager VERSION 0.1.0 LANGUAGES CXX)

# Installed QML providers follow the standard CMake prefix search path.
set(_qml_prefixes ${CMAKE_PREFIX_PATH})
if(DEFINED ENV{CMAKE_PREFIX_PATH})
  string(REPLACE ":" ";" _prefix_environment "$ENV{CMAKE_PREFIX_PATH}")
  list(APPEND _qml_prefixes ${_prefix_environment})
endif()
foreach(_prefix IN LISTS _qml_prefixes)
  if(IS_DIRECTORY "${_prefix}/lib/qt6/qml")
    list(APPEND QML_IMPORT_PATH "${_prefix}/lib/qt6/qml")
  endif()
endforeach()
if(DEFINED ENV{QML_IMPORT_PATH})
  string(REPLACE ":" ";" _qml_environment "$ENV{QML_IMPORT_PATH}")
  list(APPEND QML_IMPORT_PATH ${_qml_environment})
endif()
list(REMOVE_DUPLICATES QML_IMPORT_PATH)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_target(holonight_build_identity
  COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/build-identity.py"
    "${PROJECT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}/generated/BuildIdentity.h" "${PROJECT_VERSION}"
  BYPRODUCTS "${PROJECT_BINARY_DIR}/generated/BuildIdentity.h"
  VERBATIM)
add_library(holonight_build_info INTERFACE)
add_dependencies(holonight_build_info holonight_build_identity)
target_include_directories(holonight_build_info INTERFACE "${PROJECT_BINARY_DIR}/generated")

include(GNUInstallDirs)
install(FILES LICENSE LICENSES/GPL-3.0-or-later.txt
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/${PROJECT_NAME}")

find_package(Qt6 6.11 REQUIRED COMPONENTS Core Gui Quick Qml Network Sql DBus Concurrent)
find_package(HoloNightConfig REQUIRED)
find_package(HolonightImages REQUIRED)
find_package(AppStreamQt 1.0 REQUIRED)
find_package(HolonightQt REQUIRED COMPONENTS Controls)
unset(HOLONIGHT_QML_IMPORT_PATH CACHE)
find_path(HOLONIGHT_QML_IMPORT_PATH
  NAMES Holonight/qmldir
  HINTS "${HolonightQt_DIR}/../../.."
  PATH_SUFFIXES lib/qt6/qml lib64/qt6/qml
  NO_DEFAULT_PATH REQUIRED)

qt_policy(SET QTP0004 NEW)

add_subdirectory(src/domain)
add_subdirectory(src/application)
add_subdirectory(src/persistence)
add_subdirectory(src/backends)
add_subdirectory(src/transaction)
add_subdirectory(src/advisor)
add_subdirectory(src/build)
add_subdirectory(src/build_runner)
add_subdirectory(src/platform)
add_subdirectory(src/helper_protocol)
add_subdirectory(src/sources_protocol)
add_subdirectory(src/builds_protocol)
add_subdirectory(src/settings)
add_subdirectory(apps/packages)
add_subdirectory(apps/packaged)
add_subdirectory(apps/helper)

option(BUILD_TESTS "Build unit tests" OFF)
option(ENABLE_COVERAGE "Instrument for gcov/gcovr coverage reporting" OFF)

if(BUILD_TESTS)
  enable_testing()
  find_package(Qt6 REQUIRED COMPONENTS Test)
  find_package(GTest 1.14 CONFIG REQUIRED)
  foreach(target IN ITEMS GTest::gtest GTest::gmock)
    if(NOT TARGET ${target})
      message(FATAL_ERROR "Installed GTest must export ${target}; install GTest/GMock >=1.14.")
    endif()
  endforeach()
  if(ENABLE_COVERAGE)
    find_program(GCOVR gcovr REQUIRED)
    target_compile_options(holonight-packages PRIVATE --coverage)
    target_link_options(holonight-packages PRIVATE --coverage)
  endif()
  add_subdirectory(tests)
endif()

find_program(CLANG_FORMAT clang-format)
if(NOT QMLLINT)
  get_target_property(QMLLINT Qt6::qmllint IMPORTED_LOCATION)
endif()

file(GLOB_RECURSE ALL_SOURCE_FILES LIST_DIRECTORIES false CONFIGURE_DEPENDS
  apps/*.cpp apps/*.h src/*.cpp src/*.h tests/*.cpp tests/*.h)
file(GLOB_RECURSE ALL_QML_FILES LIST_DIRECTORIES false CONFIGURE_DEPENDS qml/*.qml)

if(CLANG_FORMAT)
  add_custom_target(format COMMAND ${CLANG_FORMAT} -i ${ALL_SOURCE_FILES} VERBATIM)
  add_custom_target(format-check COMMAND ${CLANG_FORMAT} --dry-run --Werror ${ALL_SOURCE_FILES} VERBATIM)
endif()

# Use the same direct compilation-database check as task tidy.
add_custom_target(tidy
  COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/scripts/quality.py" tidy --build "${CMAKE_BINARY_DIR}"
  WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
  VERBATIM
)

if(QMLLINT)
  cmake_path(ABSOLUTE_PATH QT6_INSTALL_QML BASE_DIRECTORY "${QT6_INSTALL_PREFIX}"
             OUTPUT_VARIABLE HOLONIGHT_QT_QML_DIR)
  add_custom_target(qml-lint
    COMMAND ${CMAKE_COMMAND} -E env "LD_LIBRARY_PATH=$<TARGET_FILE_DIR:HoloNight::Config>"
      ${QMLLINT} --bare --unused-imports disable
      -I "${CMAKE_CURRENT_BINARY_DIR}/apps/packages"
      -I "${CMAKE_BINARY_DIR}"
      -I "${HOLONIGHT_QML_IMPORT_PATH}"
      -I "${HOLONIGHT_QT_QML_DIR}"
      ${ALL_QML_FILES}
    DEPENDS holonight-packages_qmltyperegistration
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    VERBATIM)
else()
  add_custom_target(qml-lint
    COMMAND ${CMAKE_COMMAND} -E echo "qmllint was not found. Install qt6-declarative-dev-tools."
    COMMAND ${CMAKE_COMMAND} -E false)
endif()
