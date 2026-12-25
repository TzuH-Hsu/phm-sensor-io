// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "phm/sensor_io/quality.hpp"

namespace phm::sensor_io {

enum class IdentificationStatus : std::uint8_t {
  not_configured,  // the point has no identification object
  decoded,         // identification holds the decoded string, which may be empty
  read_failed,     // no valid register data (see fault)
  not_decodable,   // valid register data that cannot be decoded in the configured format
};

// The result of one probe of one point.
struct ProbeResult {
  std::string point;  // PointConfig::name
  // A valid register reply or exception response from the addressed slave.
  // CRC mismatch, malformed reply, silence and I/O error report false.
  bool responding = false;
  Fault fault = Fault::none;                   // outcome of the last attempt
  std::optional<std::uint8_t> exception_code;  // set only for exception_response
  std::uint8_t attempts = 0;                   // request frames sent
  IdentificationStatus identification_status = IdentificationStatus::not_configured;
  std::optional<std::string> identification;  // set only when identification_status is decoded
};

}  // namespace phm::sensor_io
