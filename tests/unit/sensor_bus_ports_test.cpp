// SPDX-License-Identifier: Apache-2.0
#include <gtest/gtest.h>

#include <atomic>
#include <barrier>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

#include "fake_device_tree.hpp"
#include "fixtures.hpp"
#include "modbus_rtu_port.hpp"
#include "phm/sensor_io/sensor_io.hpp"
#include "port_resolution.hpp"
#include "simulated_slave.hpp"

namespace sio = phm::sensor_io;
using sio::testing::FakeDeviceTree;
using sio::testing::fixture_path;
using sio::testing::SimulatedSlave;

namespace {

constexpr auto kPathA = "serial/by-path/platform-example-usb-0:1.1:1.0-port0";
constexpr auto kPathB = "serial/by-path/platform-example-usb-0:1.2:1.0-port0";
constexpr auto kPathC = "serial/by-path/platform-example-usb-0:1.3:1.0-port0";
constexpr auto kIdB = "serial/by-id/usb-example_adapter_SN0002-if00-port0";
constexpr std::uint8_t kSlave = 10;

void add_port(sio::BusConfig& config, const std::string& name,
              const std::filesystem::path& device) {
  sio::PortConfig port;
  port.name = name;
  port.device = device;
  port.transaction.response_timeout = std::chrono::milliseconds{50};
  config.ports.push_back(std::move(port));

  sio::PointConfig point;
  point.name = "point-" + name;
  point.port = name;
  point.slave_address = kSlave;
  point.function = sio::ReadFunction::read_input_registers;
  sio::ValueConfig a;
  a.name = "value_a";
  a.register_address = 16;
  a.scale = 0.5;
  sio::ValueConfig b;
  b.name = "value_b";
  b.register_address = 17;
  b.type = sio::ValueType::int16;
  b.scale = 0.25;
  point.values = {a, b};
  config.points.push_back(std::move(point));
}

void expect_io_error(const sio::Result<sio::PointReading, sio::ReadError>& reading) {
  ASSERT_TRUE(reading);
  EXPECT_EQ(reading->quality, sio::Quality::timeout);
  EXPECT_EQ(reading->fault, sio::Fault::io_error);
}

void expect_values(const sio::Result<sio::PointReading, sio::ReadError>& reading, double a,
                   double b) {
  ASSERT_TRUE(reading);
  EXPECT_EQ(reading->quality, sio::Quality::ok);
  EXPECT_EQ(reading->fault, sio::Fault::none);
  ASSERT_EQ(reading->values.size(), 2U);
  EXPECT_EQ(reading->values.at(0).value, a);
  EXPECT_EQ(reading->values.at(1).value, b);
}

struct OpenRace {
  int ok = 0;
  int refused = 0;  // io_error without a request
  std::size_t requests = 0;
};

// Two ports whose links come to lead to one node after create() read at the
// same time.
OpenRace race_to_open_one_node() {
  FakeDeviceTree tree(fixture_path("port_resolution/tree.json"));
  SimulatedSlave slave(kSlave);
  slave.set_input_registers(16, {0x00FA, 0xFF38});
  sio::BusConfig config;
  add_port(config, "1", tree.root() / kPathA);
  add_port(config, "2", tree.root() / kPathB);
  auto bus = sio::SensorBus::create(std::move(config));
  if (!bus) {
    throw std::runtime_error(bus.error().pointer + ": " + bus.error().message);
  }
  tree.link(kPathA, slave.device());
  tree.link(kPathB, slave.device());

  std::atomic<int> ok{0};
  std::atomic<int> refused{0};
  std::barrier start(2);
  const auto read = [&](const char* point) {
    start.arrive_and_wait();
    const auto reading = bus->read(point);
    ok += reading && reading->quality == sio::Quality::ok ? 1 : 0;
    refused += reading && reading->fault == sio::Fault::io_error && reading->attempts == 0 ? 1 : 0;
  };
  std::jthread first(read, "point-1");
  std::jthread second(read, "point-2");
  first.join();
  second.join();
  return {.ok = ok, .refused = refused, .requests = slave.requests_received()};
}

}  // namespace

TEST(SensorBusPorts, RejectsDifferentLinksToTheSameNodeAtCreation) {
  const FakeDeviceTree tree(fixture_path("port_resolution/tree.json"));
  sio::BusConfig config;
  add_port(config, "1", tree.root() / kPathB);
  add_port(config, "2", tree.root() / kIdB);
  EXPECT_FALSE(sio::validate(config));

  const auto bus = sio::SensorBus::create(config);
  ASSERT_FALSE(bus);
  EXPECT_EQ(bus.error().pointer, "/ports/1/device");
  EXPECT_EQ(bus.error().message, "resolves to the same device node as /ports/0/device: " +
                                     std::filesystem::canonical(tree.root() / "ttyUSB1").string());
}

TEST(SensorBusPorts, RejectsHardLinksToTheSameNodeAtCreation) {
  const FakeDeviceTree tree(fixture_path("port_resolution/tree.json"));
  const auto alias = tree.root() / "alias";
  std::filesystem::create_hard_link(tree.root() / "ttyUSB1", alias);
  sio::BusConfig config;
  add_port(config, "1", tree.root() / kPathB);
  add_port(config, "2", alias);

  const auto bus = sio::SensorBus::create(config);
  ASSERT_FALSE(bus);
  EXPECT_EQ(bus.error().pointer, "/ports/1/device");
  EXPECT_EQ(bus.error().message, "resolves to the same device node as /ports/0/device: " +
                                     std::filesystem::canonical(alias).string());
}

TEST(SensorBusPorts, RejectsAnOpenWhenTheLinkChangedAfterResolution) {
  FakeDeviceTree tree(fixture_path("port_resolution/tree.json"));
  const SimulatedSlave first(kSlave);
  SimulatedSlave second(kSlave);
  second.set_input_registers(16, {80, 16});
  tree.link(kPathA, first.device());
  sio::BusConfig config;
  add_port(config, "1", tree.root() / kPathA);
  const auto expected = sio::detail::device_identity(tree.root() / kPathA);
  if (!expected) {
    FAIL() << "could not resolve the original node";
  }
  sio::detail::ModbusRtuPort line(config.ports.at(0));

  tree.link(kPathA, second.device());
  ASSERT_FALSE(line.open(*expected));
  const auto current = sio::detail::device_identity(tree.root() / kPathA);
  if (!current) {
    FAIL() << "could not resolve the replacement node";
  }
  ASSERT_TRUE(line.open(*current));
  const auto exchange = line.read_registers(kSlave, sio::ReadFunction::read_input_registers, 16, 2);
  EXPECT_EQ(exchange.fault, sio::Fault::none);
  EXPECT_EQ(first.requests_received(), 0U);
  EXPECT_EQ(second.requests_received(), 1U);
}

TEST(SensorBusPorts, AnUnresolvedPortDoesNotPreventAnotherPortFromReading) {
  FakeDeviceTree tree(fixture_path("port_resolution/tree.json"));
  SimulatedSlave slave(kSlave);
  slave.set_input_registers(16, {0x00FA, 0xFF38});
  tree.link(kPathA, slave.device());

  sio::BusConfig config;
  add_port(config, "1", tree.root() / kPathA);
  add_port(config, "3", tree.root() / kPathC);
  auto bus = sio::SensorBus::create(config);
  ASSERT_TRUE(bus);
  EXPECT_FALSE(sio::resolve_ports(bus->config()).at(1).node);

  const auto missing = bus->read("point-3");
  expect_io_error(missing);
  ASSERT_TRUE(missing);
  EXPECT_EQ(missing->attempts, 0);
  expect_values(bus->read("point-1"), 125.0, -50.0);
}

TEST(SensorBusPorts, HoldsTheOpenNodeUntilIoErrorThenResolvesOnEachRead) {
  FakeDeviceTree tree(fixture_path("port_resolution/tree.json"));
  auto original = std::make_unique<SimulatedSlave>(kSlave);
  original->set_input_registers(16, {0x00FA, 0xFF38});
  SimulatedSlave replacement(kSlave);
  replacement.set_input_registers(16, {80, 16});
  tree.link(kPathA, original->device());

  sio::BusConfig config;
  add_port(config, "1", tree.root() / kPathA);
  auto bus = sio::SensorBus::create(config);
  ASSERT_TRUE(bus);
  expect_values(bus->read("point-1"), 125.0, -50.0);

  tree.link(kPathA, replacement.device());
  expect_values(bus->read("point-1"), 125.0, -50.0);
  EXPECT_EQ(replacement.requests_received(), 0U);

  tree.unlink(kPathA);
  original.reset();
  const auto disconnected = bus->read("point-1");
  expect_io_error(disconnected);
  ASSERT_TRUE(disconnected);
  EXPECT_LE(disconnected->attempts, 1);
  const auto missing = bus->read("point-1");
  expect_io_error(missing);
  ASSERT_TRUE(missing);
  EXPECT_EQ(missing->attempts, 0);

  tree.link(kPathA, replacement.device());
  expect_values(bus->read("point-1"), 40.0, 4.0);
}

TEST(SensorBusPorts, ReopensTheSameLineAfterIoError) {
  FakeDeviceTree tree(fixture_path("port_resolution/tree.json"));
  auto original = std::make_unique<SimulatedSlave>(kSlave);
  original->set_input_registers(16, {0x00FA, 0xFF38});
  tree.link(kPathA, original->device());
  const auto before = sio::detail::device_identity(original->device());

  sio::BusConfig config;
  add_port(config, "1", tree.root() / kPathA);
  auto bus = sio::SensorBus::create(config);
  ASSERT_TRUE(bus);
  expect_values(bus->read("point-1"), 125.0, -50.0);

  original.reset();
  expect_io_error(bus->read("point-1"));

  // A pseudo-terminal made now gets the freed number back, as a re-plugged
  // adapter gets its device number back.
  SimulatedSlave again(kSlave);
  again.set_input_registers(16, {80, 16});
  const auto after = sio::detail::device_identity(again.device());
  if (!before || !after || before->line() != after->line()) {
    GTEST_SKIP() << "the pseudo-terminal number was not reused";
  }
  tree.link(kPathA, again.device());
  expect_values(bus->read("point-1"), 40.0, 4.0);
}

TEST(SensorBusPorts, RejectsRuntimeAliasesAndOpensTheCurrentNodeOnALaterRead) {
  FakeDeviceTree tree(fixture_path("port_resolution/tree.json"));
  SimulatedSlave first(kSlave);
  first.set_input_registers(16, {0x00FA, 0xFF38});
  SimulatedSlave second(kSlave);
  second.set_input_registers(16, {80, 16});
  tree.link(kPathA, first.device());

  sio::BusConfig config;
  add_port(config, "1", tree.root() / kPathA);
  add_port(config, "2", tree.root() / kPathB);
  auto bus = sio::SensorBus::create(config);
  ASSERT_TRUE(bus);
  expect_values(bus->read("point-1"), 125.0, -50.0);

  tree.link(kPathB, first.device());
  const auto blocked = bus->read("point-2");
  expect_io_error(blocked);
  ASSERT_TRUE(blocked);
  EXPECT_EQ(blocked->attempts, 0);
  EXPECT_EQ(first.requests_received(), 1U);

  tree.link(kPathB, second.device());
  expect_values(bus->read("point-2"), 40.0, 4.0);
  expect_values(bus->read("point-1"), 125.0, -50.0);
}

TEST(SensorBusPorts, OnlyOneOfTwoPortsOpeningTheSameNodeAtOnceSucceeds) {
  constexpr int kRounds = 20;
  for (int round = 0; round < kRounds; ++round) {
    const OpenRace race = race_to_open_one_node();
    EXPECT_EQ(race.ok, 1) << "round " << round;
    EXPECT_EQ(race.refused, 1) << "round " << round;
    EXPECT_EQ(race.requests, 1U) << "round " << round;
  }
}
