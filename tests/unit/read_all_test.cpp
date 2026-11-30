// SPDX-License-Identifier: Apache-2.0
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "fixtures.hpp"
#include "phm/sensor_io/sensor_bus.hpp"
#include "simulated_slave.hpp"

namespace sio = phm::sensor_io;
namespace support = phm::sensor_io::testing;

namespace {

using namespace std::chrono_literals;
using Frame = std::vector<std::uint8_t>;

constexpr std::uint8_t kAddressA = 10;
constexpr std::uint8_t kAddressB = 11;
constexpr std::uint8_t kAddressC = 12;
constexpr std::uint8_t kAddressD = 13;
constexpr std::uint16_t kFirstRegister = 16;
constexpr std::uint16_t kSecondRegister = 32;
constexpr std::uint16_t kWordA1 = 250;
constexpr std::uint16_t kWordA2 = 300;
constexpr std::uint16_t kWordB1 = 20;
constexpr std::uint16_t kWordC1 = 100;
constexpr std::uint16_t kWordD1 = 10;

Frame poll_frame(std::string_view name) { return support::frame(name, "poll/frames.json"); }

sio::SensorBus make_bus(sio::BusConfig config) {
  auto bus = sio::SensorBus::create(std::move(config));
  if (!bus) {
    throw std::runtime_error(bus.error().pointer + ": " + bus.error().message);
  }
  return std::move(bus).value();
}

void expect_success(const sio::PointReading& reading, std::string_view point, std::uint16_t word,
                    double decoded) {
  EXPECT_EQ(reading.point, point);
  EXPECT_EQ(reading.quality, sio::Quality::ok);
  EXPECT_EQ(reading.fault, sio::Fault::none);
  EXPECT_EQ(reading.exception_code, std::nullopt);
  EXPECT_EQ(reading.attempts, 1);
  ASSERT_EQ(reading.values.size(), 1U);
  EXPECT_EQ(reading.values.front().name, "v");
  EXPECT_EQ(reading.values.front().raw, std::vector<std::uint16_t>{word});
  EXPECT_EQ(reading.values.front().value, decoded);
}

void expect_failure(const sio::PointReading& reading, std::string_view point, sio::Quality quality,
                    sio::Fault fault, int attempts) {
  EXPECT_EQ(reading.point, point);
  EXPECT_EQ(reading.quality, quality);
  EXPECT_EQ(reading.fault, fault);
  EXPECT_EQ(reading.exception_code, std::nullopt);
  EXPECT_EQ(reading.attempts, attempts);
  ASSERT_EQ(reading.values.size(), 1U);
  EXPECT_EQ(reading.values.front().name, "v");
  EXPECT_TRUE(reading.values.front().raw.empty());
  EXPECT_EQ(reading.values.front().value, std::nullopt);
}

class ReadAllTest : public ::testing::Test {
 protected:
  ReadAllTest() {
    auto parsed = sio::parse_config(support::read_fixture("poll/three_ports.json"));
    if (!parsed) {
      throw std::runtime_error(parsed.error().pointer + ": " + parsed.error().message);
    }
    config_ = std::move(parsed).value();
    config_.ports.at(0).device = a_.device();
    config_.ports.at(1).device = b_.device();
    config_.ports.at(2).device = c_.device();
    a_.set_input_registers(kFirstRegister, {kWordA1});
    a_.set_input_registers(kSecondRegister, {kWordA2});
    b_.set_input_registers(kFirstRegister, {kWordB1});
    c_.set_input_registers(kFirstRegister, {kWordC1});
  }

  void only_line_a() {
    std::erase_if(config_.points, [](const auto& point) { return point.port != "line-a"; });
  }

  // NOLINTBEGIN(*-non-private-member-variables-in-classes)
  support::SimulatedSlave a_{kAddressA};
  support::SimulatedSlave b_{kAddressB};
  support::SimulatedSlave c_{kAddressC};
  sio::BusConfig config_;
  // NOLINTEND(*-non-private-member-variables-in-classes)
};

}  // namespace

TEST_F(ReadAllTest, ReportsEveryPointInConfigurationOrder) {
  b_.stay_silent(2);
  c_.corrupt_crc(2);
  auto bus = make_bus(config_);
  const auto readings = bus.read_all();
  ASSERT_EQ(readings.size(), 4U);
  expect_success(readings.at(0), "a-1", kWordA1, 125.0);
  expect_failure(readings.at(1), "b-1", sio::Quality::timeout, sio::Fault::no_reply, 2);
  expect_success(readings.at(2), "a-2", kWordA2, 300.0);
  expect_failure(readings.at(3), "c-1", sio::Quality::crc_error, sio::Fault::crc_mismatch, 2);

  EXPECT_EQ(a_.request_frames(), (std::vector{poll_frame("request_a1"), poll_frame("request_a2")}));
  EXPECT_EQ(b_.request_frames(), std::vector<Frame>(2, poll_frame("request_b1")));
  EXPECT_EQ(c_.request_frames(), std::vector<Frame>(2, poll_frame("request_c1")));
}

TEST_F(ReadAllTest, OnePortMatchesSinglePointRead) {
  config_.points.resize(1);
  config_.ports.resize(1);
  auto bus = make_bus(config_);
  const auto readings = bus.read_all();
  ASSERT_EQ(readings.size(), 1U);
  const auto single = bus.read("a-1");
  ASSERT_TRUE(single);
  expect_success(readings.front(), "a-1", kWordA1, 125.0);
  expect_success(*single, "a-1", kWordA1, 125.0);
  EXPECT_EQ(a_.request_frames(), std::vector<Frame>(2, poll_frame("request_a1")));
}

TEST_F(ReadAllTest, EveryPortReceivesItsRequestBeforeAnyReplies) {
  support::SimulatedSlave d{kAddressD};
  d.set_input_registers(kFirstRegister, {kWordD1});

  auto port = config_.ports.front();
  port.name = "line-d";
  port.device = d.device();
  config_.ports.push_back(std::move(port));
  auto point = config_.points.front();
  point.name = "d-1";
  point.port = "line-d";
  point.slave_address = kAddressD;
  point.values.front().scale = 1.0;
  std::erase_if(config_.points, [](const auto& entry) { return entry.name == "a-2"; });
  config_.points.push_back(std::move(point));
  for (auto& configured_port : config_.ports) {
    configured_port.transaction = {.response_timeout = 500ms, .retries = 0};
  }

  const std::array slaves{&a_, &b_, &c_, &d};
  const auto arrived = std::make_shared<std::array<std::atomic<bool>, slaves.size()>>();
  for (std::size_t i = 0; i < slaves.size(); ++i) {
    slaves.at(i)->hold_replies_until([arrived, i] {
      // The simulator calls this only after receiving a complete request.
      arrived->at(i).store(true);
      return std::ranges::all_of(*arrived, [](const auto& received) { return received.load(); });
    });
  }

  auto bus = make_bus(config_);
  const auto readings = bus.read_all();
  for (auto* slave : slaves) {
    slave->hold_replies_until({});
  }
  ASSERT_EQ(readings.size(), slaves.size());
  for (const auto& reading : readings) {
    EXPECT_EQ(reading.quality, sio::Quality::ok) << reading.point;
    EXPECT_EQ(reading.attempts, 1) << reading.point;
  }
  const std::array names{"request_a1", "request_b1", "request_c1", "request_d1"};
  for (std::size_t i = 0; i < slaves.size(); ++i) {
    EXPECT_EQ(slaves.at(i)->request_frames(), std::vector<Frame>{poll_frame(names.at(i))});
  }
}

TEST_F(ReadAllTest, SerializesPointsOnTheSamePort) {
  only_line_a();
  a_.delay_replies(20ms);
  auto bus = make_bus(config_);
  const auto readings = bus.read_all();
  ASSERT_EQ(readings.size(), 2U);
  expect_success(readings.at(0), "a-1", kWordA1, 125.0);
  expect_success(readings.at(1), "a-2", kWordA2, 300.0);
  EXPECT_EQ(a_.requests_while_busy(), 0U);
  EXPECT_EQ(a_.request_frames(), (std::vector{poll_frame("request_a1"), poll_frame("request_a2")}));
  EXPECT_EQ(b_.requests_received(), 0U);
  EXPECT_EQ(c_.requests_received(), 0U);
}

TEST_F(ReadAllTest, ContinuesOnTheSamePortAfterTimeout) {
  only_line_a();
  a_.stay_silent(2);
  auto bus = make_bus(config_);
  const auto readings = bus.read_all();
  ASSERT_EQ(readings.size(), 2U);
  expect_failure(readings.at(0), "a-1", sio::Quality::timeout, sio::Fault::no_reply, 2);
  expect_success(readings.at(1), "a-2", kWordA2, 300.0);
  EXPECT_EQ(a_.requests_while_busy(), 0U);
  EXPECT_EQ(a_.request_frames(), (std::vector{poll_frame("request_a1"), poll_frame("request_a1"),
                                              poll_frame("request_a2")}));
}

TEST_F(ReadAllTest, AllowsOverlappingPollsAndSinglePointReads) {
  for (auto& port : config_.ports) {
    port.transaction = {.response_timeout = 500ms, .retries = 0};
  }
  a_.delay_replies(20ms);
  auto bus = make_bus(config_);
  std::barrier ready(3);
  std::vector<sio::PointReading> first;
  std::vector<sio::PointReading> second;
  const auto poll = [&](auto& result) {
    ready.arrive_and_wait();
    result = bus.read_all();
  };
  std::jthread caller([&] { poll(first); });
  std::jthread other([&] { poll(second); });
  ready.arrive_and_wait();
  const auto single = bus.read("a-1");
  caller.join();
  other.join();

  ASSERT_TRUE(single);
  expect_success(*single, "a-1", kWordA1, 125.0);
  for (const auto* readings : {&first, &second}) {
    ASSERT_EQ(readings->size(), 4U);
    expect_success(readings->at(0), "a-1", kWordA1, 125.0);
    expect_success(readings->at(1), "b-1", kWordB1, 20.0);
    expect_success(readings->at(2), "a-2", kWordA2, 300.0);
    expect_success(readings->at(3), "c-1", kWordC1, 100.0);
  }
  EXPECT_EQ(a_.requests_received(), 5U);
  EXPECT_EQ(a_.requests_while_busy(), 0U);
}

TEST_F(ReadAllTest, IsolatesADeviceThatCannotBeOpened) {
  config_.ports.at(1).device = "/nonexistent/ttyTEST1";
  c_.corrupt_crc(2);
  auto bus = make_bus(config_);
  const auto readings = bus.read_all();
  ASSERT_EQ(readings.size(), 4U);
  expect_success(readings.at(0), "a-1", kWordA1, 125.0);
  expect_failure(readings.at(1), "b-1", sio::Quality::timeout, sio::Fault::io_error, 0);
  expect_success(readings.at(2), "a-2", kWordA2, 300.0);
  expect_failure(readings.at(3), "c-1", sio::Quality::crc_error, sio::Fault::crc_mismatch, 2);
  EXPECT_EQ(b_.requests_received(), 0U);
}

TEST_F(ReadAllTest, DoesNotReuseReadingsWhenAllPortsAreSilent) {
  auto bus = make_bus(config_);
  const auto first = bus.read_all();
  ASSERT_EQ(first.size(), 4U);
  for (const auto& reading : first) {
    ASSERT_EQ(reading.quality, sio::Quality::ok) << reading.point;
  }

  a_.stay_silent(4);
  b_.stay_silent(2);
  c_.stay_silent(2);
  const auto readings = bus.read_all();
  ASSERT_EQ(readings.size(), 4U);
  for (std::size_t i = 0; i < readings.size(); ++i) {
    expect_failure(readings.at(i), config_.points.at(i).name, sio::Quality::timeout,
                   sio::Fault::no_reply, 2);
  }
}
