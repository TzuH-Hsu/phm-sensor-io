# SPDX-License-Identifier: Apache-2.0
#
# Test code. Configured with
#   -DCMAKE_PROJECT_phm_sensor_io_INCLUDE=<this file>
#   -DPHM_SENSOR_IO_TEST_VERSION=<major>.<minor>.<patch>
# CMake includes this file at the end of project(), and the library is built as
# if it were that release. tests/check_shared_library.sh uses it to build
# versions other than the current one.
if(NOT PHM_SENSOR_IO_TEST_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
  message(FATAL_ERROR "PHM_SENSOR_IO_TEST_VERSION must be <major>.<minor>.<patch>")
endif()
set(PROJECT_VERSION "${PHM_SENSOR_IO_TEST_VERSION}")
set(PROJECT_VERSION_MAJOR "${CMAKE_MATCH_1}")
set(PROJECT_VERSION_MINOR "${CMAKE_MATCH_2}")
set(PROJECT_VERSION_PATCH "${CMAKE_MATCH_3}")
