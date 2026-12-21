// SPDX-License-Identifier: Apache-2.0
//
// SensorBus::write_address() against the simulated slave: slave 10 on port
// line-a, address register 256, new address 20, with the frames of
// tests/fixtures/address_change/frames.json.
#include "phm/sensor_io/address_change.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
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
using phm::sensor_io::testing::SimulatedSlave;
using AddressApply = SimulatedSlave::AddressApply;
using Frames = std::vector<std::vector<std::uint8_t>>;

namespace {

constexpr std::uint8_t kCurrent = 10;
constexpr std::uint8_t kNew = 20;
constexpr std::uint16_t kAddressRegister = 256;

std::vector<std::uint8_t> frame(std::string_view name) {
  return sio::testing::frame(name, "address_change/frames.json");
}

// One port, line-a, with a 50 ms timeout and 1 retry, and two points that read
// input register 16: "at-current" at the current address, "at-new" at the new.
sio::BusConfig config_for(const std::filesystem::path& device, std::uint8_t current,
                          std::uint8_t changed) {
  sio::BusConfig config;
  sio::PortConfig port;
  port.name = "line-a";
  port.device = device;
  port.transaction.response_timeout = std::chrono::milliseconds{50};
  port.transaction.retries = 1;
  config.ports.push_back(port);
  sio::PointConfig point;
  point.port = "line-a";
  point.function = sio::ReadFunction::read_input_registers;
  sio::ValueConfig value;
  value.name = "v";
  value.register_address = 16;
  point.values = {value};
  point.name = "at-current";
  point.slave_address = current;
  config.points.push_back(point);
  point.name = "at-new";
  point.slave_address = changed;
  config.points.push_back(point);
  return config;
}

sio::SensorBus make_bus(sio::BusConfig config) {
  auto bus = sio::SensorBus::create(std::move(config));
  if (!bus) {
    throw std::runtime_error(bus.error().pointer + ": " + bus.error().message);
  }
  return std::move(bus).value();
}

sio::AddressChange change_of(std::uint8_t current, std::uint8_t changed) {
  return {.port = "line-a",
          .current_address = current,
          .address_register = kAddressRegister,
          .new_address = changed};
}

sio::AddressWriteOutcome write_address(sio::SensorBus& bus,
                                       const sio::AddressChange& change = change_of(kCurrent,
                                                                                    kNew)) {
  const auto outcome = bus.write_address(change);
  if (!outcome) {
    throw std::runtime_error("write_address() returned an AddressChangeError");
  }
  return *outcome;
}

sio::Quality quality_of(sio::SensorBus& bus, std::string_view point) {
  const auto reading = bus.read(point);
  if (!reading) {
    throw std::runtime_error("read() returned a ReadError");
  }
  return reading->quality;
}

class AddressChangeTest : public ::testing::Test {
 protected:
  AddressChangeTest() {
    slave_.set_input_registers(16, {0x00FA});
    slave_.set_address_register(kAddressRegister, AddressApply::immediately);
  }

  // Runs `action` once, after the slave has carried out the first request and
  // before it sends the reply.
  void before_the_read_back(std::function<void()> action) {
    slave_.hold_replies_until([action = std::move(action)]() mutable {
      if (const auto run = std::exchange(action, nullptr)) {
        run();
      }
      return true;
    });
  }

  // NOLINTBEGIN(*-non-private-member-variables-in-classes)
  SimulatedSlave slave_{kCurrent};
  sio::BusConfig config_ = config_for(slave_.device(), kCurrent, kNew);
  // NOLINTEND(*-non-private-member-variables-in-classes)
};

}  // namespace

TEST_F(AddressChangeTest, WritesTheRegisterAndConfirmsItAtTheNewAddress) {
  sio::SensorBus bus = make_bus(config_);
  const sio::AddressWriteOutcome outcome = write_address(bus);
  EXPECT_EQ(outcome.result, sio::AddressWriteResult::confirmed);
  EXPECT_EQ(outcome.fault, sio::Fault::none);
  EXPECT_EQ(outcome.exception_code, std::nullopt);
  EXPECT_EQ(outcome.read_back, kNew);
  EXPECT_EQ(slave_.request_frames(), (Frames{frame("write_10_to_20"), frame("read_back_at_20")}));

  EXPECT_EQ(quality_of(bus, "at-new"), sio::Quality::ok);
  EXPECT_EQ(quality_of(bus, "at-current"), sio::Quality::timeout);
}

TEST_F(AddressChangeTest, LowestAndHighestAddressesAreAccepted) {
  for (const auto& [current, changed] :
       std::vector<std::pair<std::uint8_t, std::uint8_t>>{{1, 247}, {247, 1}}) {
    SimulatedSlave slave(current);
    slave.set_address_register(kAddressRegister, AddressApply::immediately);
    sio::SensorBus bus = make_bus(config_for(slave.device(), current, changed));
    const sio::AddressWriteOutcome outcome = write_address(bus, change_of(current, changed));
    EXPECT_EQ(outcome.result, sio::AddressWriteResult::confirmed) << int{current};
    EXPECT_EQ(outcome.read_back, changed);
    EXPECT_EQ(slave.requests_received(), 2U);
  }
}

TEST_F(AddressChangeTest, UnchangedAddressIsWrittenAndConfirmed) {
  sio::SensorBus bus = make_bus(config_);
  const sio::AddressWriteOutcome outcome = write_address(bus, change_of(kCurrent, kCurrent));
  EXPECT_EQ(outcome.result, sio::AddressWriteResult::confirmed);
  EXPECT_EQ(outcome.read_back, kCurrent);
  EXPECT_EQ(slave_.requests_received(), 2U);
}

TEST_F(AddressChangeTest, CallerErrorsSendNothing) {
  sio::SensorBus bus = make_bus(config_);
  const auto error_of = [&bus](const sio::AddressChange& change) {
    const auto outcome = bus.write_address(change);
    return outcome ? std::nullopt : std::optional{outcome.error()};
  };
  for (const std::uint8_t address : {std::uint8_t{0}, std::uint8_t{248}, std::uint8_t{255}}) {
    EXPECT_EQ(error_of(change_of(address, kNew)),
              sio::AddressChangeError::current_address_out_of_range);
    EXPECT_EQ(error_of(change_of(kCurrent, address)),
              sio::AddressChangeError::new_address_out_of_range);
    EXPECT_EQ(error_of(change_of(address, address)),
              sio::AddressChangeError::current_address_out_of_range);
  }
  sio::AddressChange other_port = change_of(0, 0);
  other_port.port = "no-such-port";
  EXPECT_EQ(error_of(other_port), sio::AddressChangeError::unknown_port);

  // A frame that was sent would have arrived before this read's request.
  EXPECT_EQ(quality_of(bus, "at-current"), sio::Quality::ok);
  EXPECT_EQ(slave_.requests_received(), 1U);
}

TEST_F(AddressChangeTest, ExceptionResponseToTheWriteIsAFailedWrite) {
  slave_.reply_exception(0x02, 1);
  sio::SensorBus bus = make_bus(config_);
  const sio::AddressWriteOutcome outcome = write_address(bus);
  EXPECT_EQ(outcome.result, sio::AddressWriteResult::write_failed);
  EXPECT_EQ(outcome.fault, sio::Fault::exception_response);
  EXPECT_EQ(outcome.exception_code, 0x02);
  EXPECT_EQ(outcome.read_back, std::nullopt);
  EXPECT_EQ(slave_.request_frames(), Frames{frame("write_10_to_20")});  // no read-back
}

TEST_F(AddressChangeTest, UnansweredWriteIsAFailedWriteAndIsNotRetried) {
  config_.ports.at(0).transaction.retries = 5;
  slave_.stay_silent(1);
  sio::SensorBus bus = make_bus(config_);
  const sio::AddressWriteOutcome outcome = write_address(bus);
  EXPECT_EQ(outcome.result, sio::AddressWriteResult::write_failed);
  EXPECT_EQ(outcome.fault, sio::Fault::no_reply);
  EXPECT_EQ(outcome.exception_code, std::nullopt);
  EXPECT_EQ(outcome.read_back, std::nullopt);
  // The next request on the line is the read below: nothing was sent again.
  EXPECT_EQ(quality_of(bus, "at-current"), sio::Quality::ok);
  ASSERT_EQ(slave_.requests_received(), 2U);
  EXPECT_EQ(slave_.request_frames().at(0), frame("write_10_to_20"));
}

TEST_F(AddressChangeTest, InvalidReplyToTheWriteIsAFailedWriteAndIsNotRetried) {
  sio::SensorBus bus = make_bus(config_);
  slave_.corrupt_crc(1);
  const sio::AddressWriteOutcome corrupted = write_address(bus);
  EXPECT_EQ(corrupted.result, sio::AddressWriteResult::write_failed);
  EXPECT_EQ(corrupted.fault, sio::Fault::crc_mismatch);
  EXPECT_EQ(slave_.requests_received(), 1U);
  // Only the reply was lost: the device already has the new address.
  EXPECT_EQ(quality_of(bus, "at-new"), sio::Quality::ok);

  // Back to the current address, answered from a third one.
  slave_.reply_from_address(30, 1);
  const sio::AddressWriteOutcome elsewhere = write_address(bus, change_of(kNew, kCurrent));
  EXPECT_EQ(elsewhere.result, sio::AddressWriteResult::write_failed);
  EXPECT_EQ(elsewhere.fault, sio::Fault::malformed_reply);
  EXPECT_EQ(slave_.requests_received(), 3U);
}

TEST_F(AddressChangeTest, AnotherValueReadBackIsAMismatch) {
  slave_.report_address_register_as(21);
  sio::SensorBus bus = make_bus(config_);
  const sio::AddressWriteOutcome outcome = write_address(bus);
  EXPECT_EQ(outcome.result, sio::AddressWriteResult::read_back_mismatch);
  EXPECT_EQ(outcome.fault, sio::Fault::none);
  EXPECT_EQ(outcome.read_back, 21);
}

TEST_F(AddressChangeTest, WholeRegisterIsComparedNotItsLowByte) {
  slave_.report_address_register_as(0x0114);  // low byte 20
  sio::SensorBus bus = make_bus(config_);
  const sio::AddressWriteOutcome outcome = write_address(bus);
  EXPECT_EQ(outcome.result, sio::AddressWriteResult::read_back_mismatch);
  EXPECT_EQ(outcome.read_back, 0x0114);
}

TEST_F(AddressChangeTest, DeviceThatNeedsAPowerCycleDoesNotRespondAtTheNewAddress) {
  slave_.set_address_register(kAddressRegister, AddressApply::after_power_cycle);
  sio::SensorBus bus = make_bus(config_);
  const sio::AddressWriteOutcome outcome = write_address(bus);
  EXPECT_EQ(outcome.result, sio::AddressWriteResult::no_response_at_new_address);
  EXPECT_EQ(outcome.fault, sio::Fault::no_reply);
  EXPECT_EQ(outcome.exception_code, std::nullopt);
  EXPECT_EQ(outcome.read_back, std::nullopt);
  // The write once, the read-back with the port's 1 retry.
  EXPECT_EQ(slave_.request_frames(),
            (Frames{frame("write_10_to_20"), frame("read_back_at_20"), frame("read_back_at_20")}));

  slave_.power_cycle();
  EXPECT_EQ(quality_of(bus, "at-new"), sio::Quality::ok);
}

TEST_F(AddressChangeTest, DeviceThatNeedsAMomentAnswersTheRetriedReadBack) {
  before_the_read_back([this] { slave_.stay_silent(1); });
  sio::SensorBus bus = make_bus(config_);
  const sio::AddressWriteOutcome outcome = write_address(bus);
  EXPECT_EQ(outcome.result, sio::AddressWriteResult::confirmed);
  EXPECT_EQ(outcome.fault, sio::Fault::none);
  EXPECT_EQ(slave_.requests_received(), 3U);
}

TEST_F(AddressChangeTest, ExceptionResponseToTheReadBackIsAMismatchWithoutAValue) {
  before_the_read_back([this] { slave_.reply_exception(0x02, 1); });
  sio::SensorBus bus = make_bus(config_);
  const sio::AddressWriteOutcome outcome = write_address(bus);
  EXPECT_EQ(outcome.result, sio::AddressWriteResult::read_back_mismatch);
  EXPECT_EQ(outcome.fault, sio::Fault::exception_response);
  EXPECT_EQ(outcome.exception_code, 0x02);
  EXPECT_EQ(outcome.read_back, std::nullopt);
  EXPECT_EQ(slave_.requests_received(), 2U);
}

TEST_F(AddressChangeTest, InvalidRepliesToTheReadBackAreNoResponse) {
  before_the_read_back([this] { slave_.corrupt_crc(2); });
  sio::SensorBus bus = make_bus(config_);
  const sio::AddressWriteOutcome outcome = write_address(bus);
  EXPECT_EQ(outcome.result, sio::AddressWriteResult::no_response_at_new_address);
  EXPECT_EQ(outcome.fault, sio::Fault::crc_mismatch);
  EXPECT_EQ(outcome.read_back, std::nullopt);
  EXPECT_EQ(slave_.requests_received(), 3U);
}

TEST_F(AddressChangeTest, DeviceThatCannotBeOpenedIsAFailedWrite) {
  config_.ports.at(0).device =
      std::filesystem::temp_directory_path() / "phm-sensor-io-test" / "no-such-device";
  sio::SensorBus bus = make_bus(config_);
  const sio::AddressWriteOutcome outcome = write_address(bus);
  EXPECT_EQ(outcome.result, sio::AddressWriteResult::write_failed);
  EXPECT_EQ(outcome.fault, sio::Fault::io_error);
  EXPECT_EQ(slave_.requests_received(), 0U);
}

TEST_F(AddressChangeTest, NoOtherRequestIsSentBetweenTheWriteAndTheReadBack) {
  config_.ports.at(0).transaction.response_timeout = std::chrono::milliseconds{500};
  sio::SensorBus bus = make_bus(config_);
  constexpr int kWrites = 20;
  constexpr std::size_t kReaders = 3;
  std::atomic<bool> stop{false};
  std::atomic<int> failed_reads{0};
  int confirmed = 0;
  {
    std::vector<std::jthread> readers;
    readers.reserve(kReaders);
    for (std::size_t i = 0; i < kReaders; ++i) {
      readers.emplace_back([&] {
        while (!stop) {
          if (quality_of(bus, "at-current") != sio::Quality::ok) {
            ++failed_reads;
          }
        }
      });
    }
    // The address stays the same, so the readers are answered throughout.
    for (int i = 0; i < kWrites; ++i) {
      if (write_address(bus, change_of(kCurrent, kCurrent)).result ==
          sio::AddressWriteResult::confirmed) {
        ++confirmed;
      }
    }
    stop = true;
  }
  EXPECT_EQ(confirmed, kWrites);
  EXPECT_EQ(failed_reads, 0);

  const Frames frames = slave_.request_frames();
  EXPECT_GT(frames.size(), std::size_t{2} * kWrites);  // the readers did run
  constexpr std::uint8_t kWriteFunction = 0x06;
  constexpr std::uint8_t kReadFunction = 0x03;
  int writes = 0;
  for (std::size_t i = 0; i + 1 < frames.size(); ++i) {
    if (frames.at(i).at(1) == kWriteFunction) {
      ++writes;
      EXPECT_EQ(frames.at(i + 1).at(1), kReadFunction) << "request " << i + 1;
    }
  }
  EXPECT_EQ(writes, kWrites);
}
