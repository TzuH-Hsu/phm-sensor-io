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
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "fake_device_tree.hpp"
#include "fixtures.hpp"
#include "phm/sensor_io/sensor_bus.hpp"
#include "simulated_slave.hpp"

namespace sio = phm::sensor_io;
using phm::sensor_io::testing::FakeDeviceTree;
using phm::sensor_io::testing::SimulatedSlave;
using AddressApply = SimulatedSlave::AddressApply;
using Frames = std::vector<std::vector<std::uint8_t>>;

namespace {

constexpr std::uint8_t kCurrent = 10;
constexpr std::uint8_t kNew = 20;
constexpr std::uint16_t kAddressRegister = 256;
constexpr auto kLinkA = "serial/by-path/platform-example-usb-0:1.1:1.0-port0";
constexpr auto kLinkB = "serial/by-path/platform-example-usb-0:1.2:1.0-port0";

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

std::optional<sio::AddressChangeError> error_of(sio::SensorBus& bus,
                                                const sio::AddressChange& change) {
  const auto outcome = bus.write_address(change);
  return outcome ? std::nullopt : std::optional{outcome.error()};
}

// `address` is refused as either address; the current one is reported first.
void expect_out_of_range(sio::SensorBus& bus, std::uint8_t address) {
  using Error = sio::AddressChangeError;
  EXPECT_EQ(error_of(bus, change_of(address, kNew)), Error::current_address_out_of_range);
  EXPECT_EQ(error_of(bus, change_of(kCurrent, address)), Error::new_address_out_of_range);
  EXPECT_EQ(error_of(bus, change_of(address, address)), Error::current_address_out_of_range);
}

struct WriteCount {
  int total = 0;
  int followed_by_read_back = 0;  // the next request is Read Holding Registers
};

WriteCount count_writes(const Frames& frames) {
  constexpr std::uint8_t kWriteSingleRegister = 0x06;
  constexpr std::uint8_t kReadHoldingRegisters = 0x03;
  WriteCount count;
  for (std::size_t i = 0; i < frames.size(); ++i) {
    if (frames.at(i).at(1) != kWriteSingleRegister) {
      continue;
    }
    ++count.total;
    if (i + 1 < frames.size() && frames.at(i + 1).at(1) == kReadHoldingRegisters) {
      ++count.followed_by_read_back;
    }
  }
  return count;
}

// Waits until `slave` has received a request after the first `count`: the
// readers get their turn whatever the scheduler does.
void wait_for_request_after(const SimulatedSlave& slave, std::size_t count) {
  const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds{10};
  while (slave.requests_received() <= count) {
    if (std::chrono::steady_clock::now() > give_up) {
      throw std::runtime_error("no reader sent a request");
    }
    std::this_thread::sleep_for(std::chrono::microseconds{100});
  }
}

// Threads that read "at-current" again and again until they are destroyed.
std::vector<std::jthread> keep_reading(sio::SensorBus& bus, std::size_t count,
                                       std::atomic<int>& failed_reads) {
  std::vector<std::jthread> readers;
  readers.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    readers.emplace_back([&bus, &failed_reads](const std::stop_token& stop) {
      while (!stop.stop_requested()) {
        if (quality_of(bus, "at-current") != sio::Quality::ok) {
          ++failed_reads;
        }
      }
    });
  }
  return readers;
}

// A slave at the current address whose address register takes effect at once.
std::unique_ptr<SimulatedSlave> make_slave() {
  auto slave = std::make_unique<SimulatedSlave>(kCurrent);
  slave->set_address_register(kAddressRegister, AddressApply::immediately);
  return slave;
}

void expect_io_error(const sio::AddressWriteOutcome& outcome, sio::AddressWriteResult result) {
  EXPECT_EQ(outcome.result, result);
  EXPECT_EQ(outcome.fault, sio::Fault::io_error);
  EXPECT_EQ(outcome.exception_code, std::nullopt);
  EXPECT_EQ(outcome.read_back, std::nullopt);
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
    // The slave calls a copy of this for every reply, so the copies share `done`.
    slave_.hold_replies_until(
        [action = std::move(action), done = std::make_shared<std::atomic<bool>>(false)] {
          if (!done->exchange(true)) {
            action();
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
  expect_out_of_range(bus, 0);
  expect_out_of_range(bus, 248);
  expect_out_of_range(bus, 255);
  sio::AddressChange other_port = change_of(0, 0);
  other_port.port = "no-such-port";
  EXPECT_EQ(error_of(bus, other_port), sio::AddressChangeError::unknown_port);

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

TEST_F(AddressChangeTest, IncompleteReplyToTheWriteIsAFailedWriteAndIsNotRetried) {
  config_.ports.at(0).transaction.retries = 5;
  sio::SensorBus bus = make_bus(config_);
  slave_.truncate_reply(1, 1);
  const sio::AddressWriteOutcome truncated = write_address(bus);
  EXPECT_EQ(truncated.result, sio::AddressWriteResult::write_failed);
  EXPECT_EQ(truncated.fault, sio::Fault::no_reply);
  // Only the reply was lost: the device already has the new address, and the
  // next request on the line is this read.
  EXPECT_EQ(quality_of(bus, "at-new"), sio::Quality::ok);
  EXPECT_EQ(slave_.requests_received(), 2U);

  // Every gap is shorter than the limit of 112 ms, the whole reply takes 700 ms.
  slave_.send_in_pieces(1, std::chrono::milliseconds{100}, 1);
  sio::AddressChange back = change_of(kNew, kNew);
  back.new_address = kCurrent;
  const sio::AddressWriteOutcome slow = write_address(bus, back);
  EXPECT_EQ(slow.result, sio::AddressWriteResult::write_failed);
  EXPECT_EQ(slow.fault, sio::Fault::no_reply);
  EXPECT_FALSE(slave_.request_times().at(2).reply_sent.has_value());
  EXPECT_EQ(slave_.requests_received(), 3U);
}

TEST_F(AddressChangeTest, NothingIsWrittenWhileTheLineIsNotQuiet) {
  config_.ports.at(0).serial.baud = 1200;  // 32 ms of silence before a request
  config_.ports.at(0).transaction = {.response_timeout = std::chrono::milliseconds{10},
                                     .retries = 0};
  {
    sio::SensorBus bus = make_bus(config_);
    std::atomic<bool> quiet{false};
    const std::jthread noise(
        [this, &quiet] { slave_.send_noise_until([&quiet] { return quiet.load(); }); });
    const sio::AddressWriteOutcome outcome = write_address(bus);
    quiet = true;
    EXPECT_EQ(outcome.result, sio::AddressWriteResult::write_failed);
    EXPECT_EQ(outcome.fault, sio::Fault::no_reply);
  }
  // The first request the slave gets is this read, at the unchanged address. It
  // has the default timeout, so a busy machine does not fail it.
  config_.ports.at(0).transaction = {};
  sio::SensorBus bus = make_bus(config_);
  EXPECT_EQ(quality_of(bus, "at-current"), sio::Quality::ok);
  EXPECT_EQ(slave_.requests_received(), 1U);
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
  sio::AddressChange back = change_of(kNew, kNew);
  back.new_address = kCurrent;
  const sio::AddressWriteOutcome elsewhere = write_address(bus, back);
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
  // The device did change its address; only the two replies were damaged.
  EXPECT_EQ(quality_of(bus, "at-new"), sio::Quality::ok);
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

TEST_F(AddressChangeTest, IoErrorOnTheWriteClosesThePortAndTheNextWriteFollowsTheLink) {
  FakeDeviceTree tree(sio::testing::fixture_path("port_resolution/tree.json"));
  auto original = make_slave();
  tree.link(kLinkA, original->device());
  config_.ports.at(0).device = tree.root() / kLinkA;
  sio::SensorBus bus = make_bus(config_);
  EXPECT_EQ(write_address(bus, change_of(kCurrent, kCurrent)).result,
            sio::AddressWriteResult::confirmed);

  tree.link(kLinkA, slave_.device());
  original.reset();
  expect_io_error(write_address(bus), sio::AddressWriteResult::write_failed);
  EXPECT_EQ(slave_.requests_received(), 0U);

  EXPECT_EQ(write_address(bus).result, sio::AddressWriteResult::confirmed);
  EXPECT_EQ(slave_.request_frames(), (Frames{frame("write_10_to_20"), frame("read_back_at_20")}));
}

TEST_F(AddressChangeTest, IoErrorOnTheReadBackClosesThePortAndTheNextWriteFollowsTheLink) {
  FakeDeviceTree tree(sio::testing::fixture_path("port_resolution/tree.json"));
  auto original = make_slave();
  // Answers the write, but not the read-back.
  original->hold_replies_until([&slave = *original] {
    slave.stay_silent(1);
    return true;
  });
  tree.link(kLinkA, original->device());
  config_.ports.at(0).device = tree.root() / kLinkA;
  config_.ports.at(0).transaction.response_timeout = std::chrono::seconds{5};
  sio::SensorBus bus = make_bus(config_);

  auto disconnected = std::async(std::launch::async, [&bus] { return write_address(bus); });
  wait_for_request_after(*original, 1);  // the read-back is now waiting for its reply
  tree.link(kLinkA, slave_.device());
  original.reset();
  expect_io_error(disconnected.get(), sio::AddressWriteResult::no_response_at_new_address);

  EXPECT_EQ(write_address(bus).result, sio::AddressWriteResult::confirmed);
  EXPECT_EQ(slave_.requests_received(), 2U);
}

TEST_F(AddressChangeTest, LineOpenUnderAnotherPortIsNotWrittenTo) {
  FakeDeviceTree tree(sio::testing::fixture_path("port_resolution/tree.json"));
  config_.ports.push_back(config_.ports.at(0));
  config_.ports.at(1).name = "line-b";
  config_.ports.at(1).device = tree.root() / kLinkB;
  sio::SensorBus bus = make_bus(config_);
  EXPECT_EQ(quality_of(bus, "at-current"), sio::Quality::ok);

  sio::AddressChange change = change_of(kCurrent, kNew);
  change.port = "line-b";
  tree.link(kLinkB, slave_.device());
  expect_io_error(write_address(bus, change), sio::AddressWriteResult::write_failed);
  EXPECT_EQ(slave_.requests_received(), 1U);

  const auto other = make_slave();
  tree.link(kLinkB, other->device());
  EXPECT_EQ(write_address(bus, change).result, sio::AddressWriteResult::confirmed);
  EXPECT_EQ(other->requests_received(), 2U);
}

TEST_F(AddressChangeTest, NoOtherRequestIsSentBetweenTheWriteAndTheReadBack) {
  config_.ports.at(0).transaction.response_timeout = std::chrono::milliseconds{500};
  sio::SensorBus bus = make_bus(config_);
  constexpr int kWrites = 20;
  constexpr std::size_t kReaders = 3;
  std::atomic<int> failed_reads{0};
  int confirmed = 0;
  {
    const auto readers = keep_reading(bus, kReaders, failed_reads);
    // The address stays the same, so the readers are answered throughout.
    for (int i = 0; i < kWrites; ++i) {
      wait_for_request_after(slave_, slave_.requests_received());
      const auto outcome = write_address(bus, change_of(kCurrent, kCurrent));
      confirmed += outcome.result == sio::AddressWriteResult::confirmed ? 1 : 0;
    }
  }  // stops and joins the readers
  EXPECT_EQ(confirmed, kWrites);
  EXPECT_EQ(failed_reads, 0);

  const Frames frames = slave_.request_frames();
  // A write and its read-back each time, and at least one read before each.
  EXPECT_GE(frames.size(), std::size_t{3} * kWrites);
  const WriteCount writes = count_writes(frames);
  EXPECT_EQ(writes.total, kWrites);
  EXPECT_EQ(writes.followed_by_read_back, kWrites);
}
