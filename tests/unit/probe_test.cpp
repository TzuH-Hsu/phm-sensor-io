// SPDX-License-Identifier: Apache-2.0
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include "fixtures.hpp"
#include "phm/sensor_io/sensor_io.hpp"
#include "simulated_slave.hpp"

namespace sio = phm::sensor_io;

namespace {

class ProbeTest : public ::testing::Test {
 protected:
  sio::SensorBus make_bus() {
    auto bus = sio::SensorBus::create(config_);
    if (!bus) {
      throw std::runtime_error(bus.error().pointer + ": " + bus.error().message);
    }
    return std::move(bus).value();
  }

  static sio::ProbeResult probe(sio::SensorBus& bus) {
    auto result = bus.probe("point-1");
    if (!result) {
      throw std::runtime_error("probe() returned a ReadError");
    }
    return std::move(result).value();
  }

  // NOLINTBEGIN(*-non-private-member-variables-in-classes)
  sio::testing::SimulatedSlave slave_{10};
  sio::BusConfig config_ = [this] {
    auto config = sio::load_config(sio::testing::fixture_path("config/identification.json"));
    if (!config) {
      throw std::runtime_error(config.error().pointer + ": " + config.error().message);
    }
    config->ports.at(0).device = slave_.device();
    config->ports.at(0).transaction.response_timeout = std::chrono::milliseconds{50};
    return std::move(config).value();
  }();
  // NOLINTEND(*-non-private-member-variables-in-classes)
};

}  // namespace

TEST_F(ProbeTest, ReadsConfiguredIdentificationAndDoesNotCacheIt) {
  slave_.set_holding_registers(512, {0x0102, 0x0304});
  auto bus = make_bus();
  const auto result = probe(bus);
  EXPECT_EQ(result.point, "point-1");
  EXPECT_TRUE(result.responding);
  EXPECT_EQ(result.fault, sio::Fault::none);
  EXPECT_EQ(result.attempts, 1);
  EXPECT_EQ(result.exception_code, std::nullopt);
  EXPECT_EQ(result.identification_status, sio::IdentificationStatus::decoded);
  EXPECT_EQ(result.identification, "1.2.3.4");

  slave_.set_holding_registers(512, {0x0506, 0x0708});
  EXPECT_EQ(probe(bus).identification, "5.6.7.8");
  const std::vector<std::uint8_t> request{0x0A, 0x03, 0x02, 0, 0, 2, 0xC4, 0xC8};
  EXPECT_EQ(slave_.request_frames(), (std::vector{request, request}));
}

TEST_F(ProbeTest, WithoutIdentificationUsesOnlyTheLowestValueRegister) {
  auto& point = config_.points.at(0);
  point.identification.reset();
  auto higher = point.values.at(0);
  higher.name = "value_b";
  higher.register_address = 17;
  point.values.insert(point.values.begin(), higher);
  slave_.set_input_registers(16, {0x00FA, 0xFF38});
  auto bus = make_bus();
  const auto result = probe(bus);
  EXPECT_TRUE(result.responding);
  EXPECT_EQ(result.fault, sio::Fault::none);
  EXPECT_EQ(result.attempts, 1);
  EXPECT_EQ(result.identification_status, sio::IdentificationStatus::not_configured);
  EXPECT_EQ(result.identification, std::nullopt);
  const std::vector<std::uint8_t> request{0x0A, 0x04, 0, 0x10, 0, 1, 0x31, 0x74};
  EXPECT_EQ(slave_.request_frames(), (std::vector<std::vector<std::uint8_t>>{request}));

  const auto reading = bus.read("point-1");
  ASSERT_TRUE(reading);
  EXPECT_EQ(reading->quality, sio::Quality::ok);
  EXPECT_EQ(reading->values.at(0).value, 65336.0);
  EXPECT_EQ(reading->values.at(1).value, 250.0);

  slave_.stay_silent(2);
  const auto silent = probe(bus);
  EXPECT_FALSE(silent.responding);
  EXPECT_EQ(silent.fault, sio::Fault::no_reply);
  EXPECT_EQ(silent.attempts, 2);
  EXPECT_EQ(silent.identification_status, sio::IdentificationStatus::not_configured);
  EXPECT_EQ(silent.identification, std::nullopt);
}

TEST_F(ProbeTest, InheritsFunctionAndReportsUndecodableAscii) {
  config_.points.at(0).identification = sio::IdentificationConfig{
      .function = {}, .register_address = 512, .format = sio::IdentificationFormat::ascii};
  slave_.set_input_registers(512, {0x4101});
  auto bus = make_bus();
  const auto result = probe(bus);
  EXPECT_TRUE(result.responding);
  EXPECT_EQ(result.fault, sio::Fault::none);
  EXPECT_EQ(result.attempts, 1);
  EXPECT_EQ(result.identification_status, sio::IdentificationStatus::not_decodable);
  EXPECT_EQ(result.identification, std::nullopt);

  slave_.set_input_registers(512, {0x0000});
  const auto empty = probe(bus);
  EXPECT_EQ(empty.identification_status, sio::IdentificationStatus::decoded);
  EXPECT_EQ(empty.identification, "");
}

TEST_F(ProbeTest, SilenceRetriesAndLeavesIdentificationEmpty) {
  slave_.stay_silent(2);
  auto bus = make_bus();
  const auto result = probe(bus);
  EXPECT_FALSE(result.responding);
  EXPECT_EQ(result.fault, sio::Fault::no_reply);
  EXPECT_EQ(result.attempts, 2);
  EXPECT_EQ(result.identification_status, sio::IdentificationStatus::read_failed);
  EXPECT_EQ(result.identification, std::nullopt);
  EXPECT_EQ(slave_.requests_received(), 2U);
}

TEST_F(ProbeTest, ExceptionCountsAsAResponseWithNoDecodedValue) {
  slave_.reply_exception(2, 1);
  auto bus = make_bus();
  const auto result = probe(bus);
  EXPECT_TRUE(result.responding);
  EXPECT_EQ(result.fault, sio::Fault::exception_response);
  EXPECT_EQ(result.exception_code, 2);
  EXPECT_EQ(result.attempts, 1);
  EXPECT_EQ(result.identification_status, sio::IdentificationStatus::read_failed);
  EXPECT_EQ(result.identification, std::nullopt);
}

TEST_F(ProbeTest, InvalidRepliesDoNotCountAsResponses) {
  slave_.set_holding_registers(512, {0x0102, 0x0304});
  auto bus = make_bus();
  slave_.corrupt_crc(2);
  const auto crc = probe(bus);
  EXPECT_FALSE(crc.responding);
  EXPECT_EQ(crc.fault, sio::Fault::crc_mismatch);
  EXPECT_EQ(crc.attempts, 2);
  EXPECT_EQ(crc.identification_status, sio::IdentificationStatus::read_failed);
  EXPECT_EQ(crc.identification, std::nullopt);
  slave_.reply_from_address(11, 2);
  const auto malformed = probe(bus);
  EXPECT_FALSE(malformed.responding);
  EXPECT_EQ(malformed.fault, sio::Fault::malformed_reply);
  EXPECT_EQ(malformed.attempts, 2);
  EXPECT_EQ(malformed.identification_status, sio::IdentificationStatus::read_failed);
  EXPECT_EQ(malformed.identification, std::nullopt);
}

TEST_F(ProbeTest, UnknownPointSendsNoRequest) {
  auto bus = make_bus();
  const auto result = bus.probe("no-such-point");
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error(), sio::ReadError::unknown_point);
  EXPECT_EQ(slave_.requests_received(), 0U);
}

TEST_F(ProbeTest, UnresolvedPortReportsIoErrorWithoutSendingARequest) {
  config_.ports.at(0).device = slave_.device() / "missing";
  auto bus = make_bus();
  const auto result = probe(bus);
  EXPECT_FALSE(result.responding);
  EXPECT_EQ(result.fault, sio::Fault::io_error);
  EXPECT_EQ(result.attempts, 0);
  EXPECT_EQ(result.identification_status, sio::IdentificationStatus::read_failed);
  EXPECT_EQ(result.identification, std::nullopt);
}

TEST_F(ProbeTest, ReadsTheConfiguredFunctionAddressAndCount) {
  struct Example {
    std::optional<sio::ReadFunction> function;
    sio::IdentificationFormat format;
    std::vector<std::uint16_t> words;
    const char* expected;
    std::vector<std::uint8_t> request;
  };
  using enum sio::IdentificationFormat;
  const std::vector<Example> examples{
      {.function = {},
       .format = dotted_bytes,
       .words = {0x0102, 0x0304},
       .expected = "1.2.3.4",
       .request = {0x0A, 0x04, 0x02, 0, 0, 2, 0x71, 0x08}},
      {.function = sio::ReadFunction::read_holding_registers,
       .format = hex,
       .words = {0x0102},
       .expected = "0102",
       .request = {0x0A, 0x03, 0x02, 0, 0, 1, 0x84, 0xC9}},
      {.function = {},
       .format = ascii,
       .words = {0x4142, 0x2D31, 0x0000, 0x2020},
       .expected = "AB-1",
       .request = {0x0A, 0x04, 0x02, 0, 0, 4, 0xF1, 0x0A}},
  };
  for (const auto& example : examples) {
    SCOPED_TRACE(example.expected);
    config_.points.at(0).identification = sio::IdentificationConfig{
        .function = example.function,
        .register_address = 512,
        .count = static_cast<std::uint8_t>(example.words.size()),
        .format = example.format,
    };
    slave_.set_input_registers(512, example.words);
    slave_.set_holding_registers(512, example.words);
    const auto before = slave_.requests_received();
    auto bus = make_bus();
    const auto result = probe(bus);
    EXPECT_EQ(result.identification, example.expected);
    const auto requests = slave_.request_frames();
    ASSERT_EQ(requests.size(), before + 1);
    EXPECT_EQ(requests.back(), example.request);
  }
}
