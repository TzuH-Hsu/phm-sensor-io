# SPDX-License-Identifier: Apache-2.0
#
# The standalone Modbus RTU simulator (docs/simulator.md): the simulated slave
# of tests/support/ as a process of its own, driven by a scenario file. It
# needs neither GoogleTest nor the library, and it is not installed.
find_package(Threads REQUIRED)

add_executable(phm_sensor_io_simulator
  main.cpp
  scenario.cpp
  ../support/simulated_slave.cpp
)
add_executable(phm_sensor_io::simulator ALIAS phm_sensor_io_simulator)
# include/ is not needed to build it: clang-tidy (make lint-cpp) borrows the
# flags of a nearby file for tests/consumer/main.cpp (tests/CMakeLists.txt).
target_include_directories(phm_sensor_io_simulator
  PRIVATE ../support "${PROJECT_SOURCE_DIR}/include")
target_compile_features(phm_sensor_io_simulator PRIVATE cxx_std_20)
target_link_libraries(phm_sensor_io_simulator
  PRIVATE Threads::Threads nlohmann_json::nlohmann_json)
phm_sensor_io_set_warnings(phm_sensor_io_simulator)
