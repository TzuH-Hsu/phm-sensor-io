// SPDX-License-Identifier: Apache-2.0
//
// The RTU inter-frame silence the port keeps before every request frame, and
// the limit for a reply that has begun.
#include "modbus_rtu_port.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstddef>

#include "phm/sensor_io/config.hpp"

using phm::sensor_io::Parity;
using phm::sensor_io::detail::inter_frame_silence;
using phm::sensor_io::detail::reply_limit;
using std::chrono::microseconds;

TEST(InterFrameSilence, IsThreeAndAHalfCharactersUpTo19200Baud) {
  // 38.5 bit times, rounded up to whole microseconds.
  EXPECT_EQ(inter_frame_silence(1200), microseconds{32084});
  EXPECT_EQ(inter_frame_silence(9600), microseconds{4011});
  EXPECT_EQ(inter_frame_silence(19200), microseconds{2006});
}

TEST(InterFrameSilence, IsFixedAbove19200Baud) {
  EXPECT_EQ(inter_frame_silence(38400), microseconds{1750});
  EXPECT_EQ(inter_frame_silence(115200), microseconds{1750});
}

// Up to 19200 baud 2.5 character times for each byte, above it one character
// time and 750 us, rounded up to whole microseconds, plus 100 ms.
TEST(ReplyLimit, FollowsTheBaudRateAndTheReplyLength) {
  constexpr std::size_t kTwoRegisters = 9;
  constexpr std::size_t kLongest = 255;
  // 11 bits in each character: start, 8 data, parity, 1 stop.
  EXPECT_EQ(reply_limit({.baud = 19200, .parity = Parity::even, .stop_bits = 1}, kTwoRegisters),
            microseconds{112'891});
  EXPECT_EQ(reply_limit({.baud = 1200, .parity = Parity::even, .stop_bits = 1}, kLongest),
            microseconds{5'943'750});
  EXPECT_EQ(reply_limit({.baud = 115200, .parity = Parity::even, .stop_bits = 1}, kLongest),
            microseconds{315'599});
}

TEST(ReplyLimit, CountsTheParityAndStopBits) {
  // 10 and 12 bits in each character.
  EXPECT_EQ(reply_limit({.baud = 1200, .parity = Parity::none, .stop_bits = 1}, 255),
            microseconds{5'412'500});
  EXPECT_EQ(reply_limit({.baud = 1200, .parity = Parity::odd, .stop_bits = 2}, 255),
            microseconds{6'475'000});
}
