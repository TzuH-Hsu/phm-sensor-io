// SPDX-License-Identifier: Apache-2.0
//
// One Modbus RTU serial line: open, read registers with retries, write one
// register, close.
// Private. Only modbus_rtu_port.cpp includes <modbus.h>; this header names no
// libmodbus type.
#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "phm/sensor_io/config.hpp"
#include "phm/sensor_io/quality.hpp"

namespace phm::sensor_io::detail {

class DeviceIdentity;

// The outcome of one read or write: the last attempt's fault and, for a read
// when it is Fault::none, the registers read.
struct Exchange {
  Fault fault = Fault::none;
  std::optional<std::uint8_t> exception_code;  // set only for Fault::exception_response
  std::uint8_t attempts = 0;                   // request frames sent
  std::vector<std::uint16_t> words;            // a read's `count` registers from `first`
};

// One serial line. Not thread-safe: SensorBus holds the port's lock around
// every call.
class ModbusRtuPort {
 public:
  // Opens nothing yet.
  explicit ModbusRtuPort(PortConfig config);
  ~ModbusRtuPort();  // closes the device if open
  ModbusRtuPort(const ModbusRtuPort&) = delete;
  ModbusRtuPort& operator=(const ModbusRtuPort&) = delete;
  ModbusRtuPort(ModbusRtuPort&&) = delete;
  ModbusRtuPort& operator=(ModbusRtuPort&&) = delete;

  // Opens PortConfig::device. False, with nothing left open, when it cannot be
  // opened or the path no longer leads to `expected`. The device must be closed.
  [[nodiscard]] bool open(const DeviceIdentity& expected) noexcept;
  // Closes the device if it is open.
  void close() noexcept;

  // Reads `count` registers from `first` of `slave` on an open device.
  // Before every request frame, the first
  // and each retry, it waits until the line has been silent for the
  // inter-frame silence since the last frame sent or received, discarding the
  // receive buffer. no_reply, crc_mismatch and
  // malformed_reply are retried up to the port's retries; exception_response
  // and io_error are not retried. The caller closes the device on io_error.
  [[nodiscard]] Exchange read_registers(std::uint8_t slave, ReadFunction function,
                                        std::uint16_t first, std::uint16_t count);

  // Writes `value` into the holding register `register_address` of `slave`
  // with Write Single Register (0x06) on an open device, waiting for the line
  // as read_registers() does. Sends one request whatever the port's retries
  // are: a write whose reply was lost may have been carried out. Sends nothing,
  // and reports no_reply with 0 attempts, when the line does not go silent
  // within the response timeout; a read is sent all the same. A valid reply
  // repeats the request; anything else with a valid CRC, except an exception
  // response, is malformed_reply. The caller closes the device on io_error.
  [[nodiscard]] Exchange write_register(std::uint8_t slave, std::uint16_t register_address,
                                        std::uint16_t value);

 private:
  struct State;
  std::unique_ptr<State> state_;
};

// The RTU inter-frame silence at `baud`: 3.5 characters of 11 bits, rounded up
// to whole microseconds, or 1.75 ms above 19200 baud. About 4.0 ms at 9600 baud
// and 2.0 ms at 19200.
[[nodiscard]] std::chrono::microseconds inter_frame_silence(std::uint32_t baud) noexcept;

// The longest time from the first byte of a reply of `length` bytes to its
// last: every character followed by the longest gap RTU allows inside a frame
// (1.5 characters, or 0.75 ms above 19200 baud), rounded up to whole
// microseconds, plus a margin of 100 ms for the adapter and the system. About
// 113 ms for two registers at the default serial settings and 5.9 s for the
// longest reply (255 bytes) at 1200 baud.
[[nodiscard]] std::chrono::microseconds reply_limit(const SerialSettings& serial,
                                                    std::size_t length) noexcept;

}  // namespace phm::sensor_io::detail
