// SPDX-License-Identifier: Apache-2.0
//
// SensorBus: read points from the ports of one configuration.
#pragma once

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "phm/sensor_io/config.hpp"
#include "phm/sensor_io/reading.hpp"
#include "phm/sensor_io/result.hpp"

namespace phm::sensor_io {

// Caller errors of SensorBus::read. Bus failures are never a ReadError.
enum class ReadError : std::uint8_t { unknown_point };

// The ports and points of one validated configuration.
//
// Lifecycle: build or load a BusConfig, create(), then read() or read_all().
// The library creates threads only within read_all(). The caller schedules
// polling cycles and assigns sample times.
//
// Threads: read() and read_all() may overlap on the same bus. The library
// holds one lock per port for each point transaction, including its retries.
// Overlapping calls can interleave between points on the same port. config()
// is safe from any thread. create, move, move-assignment and destruction must
// not overlap with any other call on the same object.
//
// Errors: the library throws nothing but std::bad_alloc. Using a moved-from
// SensorBus is undefined behaviour.
class SensorBus {
 public:
  // Validates and takes ownership of `config`. Resolves each port's device
  // path without opening it. Two paths resolving to the same device node
  // are a ConfigError on the later port's device. Unresolved paths are allowed.
  // Each port opens on the first read() of one of its points.
  [[nodiscard]] static Result<SensorBus, ConfigError> create(BusConfig config);

  SensorBus(SensorBus&& other) noexcept;
  SensorBus& operator=(SensorBus&& other) noexcept;
  SensorBus(const SensorBus&) = delete;
  SensorBus& operator=(const SensorBus&) = delete;
  ~SensorBus();  // closes every open port

  // Reads every value of `point` in one transaction, with the port's retries.
  // Before every request frame, the first and each retry, the line must have
  // been silent for the RTU inter-frame silence (3.5 characters of 11 bits,
  // 1.75 ms above 19200 baud) since the last frame sent or received on the
  // port, and the port's receive buffer is discarded; discarded bytes are not
  // reported and do not count as attempts. A reply that arrives before the
  // next request is never taken as that request's reply.
  // no_reply, crc_mismatch and malformed_reply are retried; exception_response
  // and io_error are not. At most 1 + retries request frames are sent, and the
  // result reports the last attempt. An open port keeps its node until an
  // io_error closes it. Each open resolves the current device path. If the
  // path is unresolved, its node changes during open, or another port of this
  // bus holds the node open, the read reports timeout with io_error and zero
  // attempts. A failed transaction is a PointReading with its quality and
  // fault, never a ReadError; an unknown point name is ReadError::unknown_point
  // and sends nothing.
  [[nodiscard]] Result<PointReading, ReadError> read(std::string_view point);

  // Reads every configured point once and returns one PointReading per point,
  // in the order of config().points, failed reads included. Points on
  // different ports are read concurrently; points on one port are read one
  // after another, in configuration order. Each reading follows read(): its
  // quality, fault, values, retries and timeout. Never stamps a time.
  [[nodiscard]] std::vector<PointReading> read_all();

  // The configuration as validated, with every default filled in.
  [[nodiscard]] const BusConfig& config() const noexcept;

 private:
  struct Impl;
  explicit SensorBus(std::unique_ptr<Impl> impl) noexcept;
  std::unique_ptr<Impl> impl_;
};

}  // namespace phm::sensor_io
