# SPDX-License-Identifier: Apache-2.0
#
# Third-party dependencies.
#
# Library: libmodbus (LGPL-2.1-or-later, used under LGPL-3.0) is found with
# pkg-config and linked dynamically as libmodbus.so; it is never linked
# statically and its source is never copied into this repository. nlohmann/json
# (MIT) is header-only and used only by src/config_json.cpp. An installed
# nlohmann/json of the pinned version is used when present; otherwise the
# release archive is downloaded and verified against the pinned hash.
#
# Tests: GoogleTest is a test-only dependency: it is not linked into the
# library and is not delivered with it. It is pinned and fetched the same way.
#
# A sanitized build always builds the fetched dependencies from source, so the
# test framework is instrumented like the code under test.
#
# The versions and archive sha256 digests of nlohmann/json and GoogleTest are
# read from scripts/tool-pins.extra, the one place they are written; the weekly
# scripts/check-tool-versions.sh reports a newer upstream release of either.
include(FetchContent)

if(PHM_SENSOR_IO_SANITIZE)
  set(FETCHCONTENT_TRY_FIND_PACKAGE_MODE NEVER)
endif()

# Sets <version_var> and <sha256_var> from the row
# `<tool> <version> <source> # sha256 <digest>` of scripts/tool-pins.extra.
function(phm_sensor_io_pin tool version_var sha256_var)
  set(pins "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../scripts/tool-pins.extra")
  file(STRINGS "${pins}" row REGEX "^${tool}[ \t]")
  if(NOT row MATCHES "^${tool}[ \t]+([0-9][0-9.]*)[ \t]+[^ \t]+[ \t]+#[ \t]*sha256[ \t]+([0-9a-f]+)[ \t]*$")
    message(FATAL_ERROR "${pins}: expected one row '${tool} <version> <source> # sha256 <digest>'")
  endif()
  set(version "${CMAKE_MATCH_1}")
  set(sha256 "${CMAKE_MATCH_2}")
  string(LENGTH "${sha256}" length)
  if(NOT length EQUAL 64)
    message(FATAL_ERROR "${pins}: the ${tool} sha256 must be 64 hex digits")
  endif()
  set(${version_var} "${version}" PARENT_SCOPE)
  set(${sha256_var} "${sha256}" PARENT_SCOPE)
endfunction()

# --- libmodbus ----------------------------------------------------------------
# The imported target is PkgConfig::PHM_SENSOR_IO_LIBMODBUS. The installed
# package configuration file (cmake/phm_sensor_ioConfig.cmake.in) creates the
# same target for a project that links a static build of this library.
find_package(PkgConfig REQUIRED)
pkg_check_modules(PHM_SENSOR_IO_LIBMODBUS REQUIRED IMPORTED_TARGET libmodbus)

# The LGPL condition: refuse a static archive, so the library can only be
# linked against the shared libmodbus.
foreach(library IN LISTS PHM_SENSOR_IO_LIBMODBUS_LINK_LIBRARIES)
  if(library MATCHES "\\.a$")
    message(FATAL_ERROR
      "libmodbus resolved to the static archive ${library}. libmodbus must be "
      "linked dynamically (libmodbus.so); install the shared library.")
  endif()
endforeach()

# --- nlohmann/json ------------------------------------------------------------
phm_sensor_io_pin(nlohmann-json PHM_SENSOR_IO_JSON_VERSION _phm_sensor_io_json_sha256)

FetchContent_Declare(
  nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v${PHM_SENSOR_IO_JSON_VERSION}/json.tar.xz
  URL_HASH SHA256=${_phm_sensor_io_json_sha256}
  DOWNLOAD_EXTRACT_TIMESTAMP ON
  FIND_PACKAGE_ARGS ${PHM_SENSOR_IO_JSON_VERSION} EXACT
)

set(JSON_Install OFF CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(nlohmann_json)

# --- GoogleTest ---------------------------------------------------------------
if(PHM_SENSOR_IO_BUILD_TESTS)
  phm_sensor_io_pin(googletest PHM_SENSOR_IO_GTEST_VERSION _phm_sensor_io_gtest_sha256)

  FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/releases/download/v${PHM_SENSOR_IO_GTEST_VERSION}/googletest-${PHM_SENSOR_IO_GTEST_VERSION}.tar.gz
    URL_HASH SHA256=${_phm_sensor_io_gtest_sha256}
    DOWNLOAD_EXTRACT_TIMESTAMP ON
    FIND_PACKAGE_ARGS ${PHM_SENSOR_IO_GTEST_VERSION} EXACT NAMES GTest
  )

  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  set(BUILD_GMOCK ON CACHE BOOL "" FORCE)

  FetchContent_MakeAvailable(googletest)

  include(GoogleTest)
endif()
