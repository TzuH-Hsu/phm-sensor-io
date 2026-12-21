// SPDX-License-Identifier: Apache-2.0
//
// The inputs and the result of SensorBus::write_address(), which writes a
// device's address register and reads it back at the new address.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "phm/sensor_io/quality.hpp"

namespace phm::sensor_io {

// The inputs of one address write. The caller fills every field from its own
// configuration; the library holds no address or register number. A wider integer
// is checked before it is assigned: 257 would become address 1.
struct AddressChange {
  std::string port;                    // a PortConfig::name
  std::uint8_t current_address = 0;    // 1-247
  std::uint16_t address_register = 0;  // holding register, zero-based protocol address
  std::uint8_t new_address = 0;        // 1-247
};

enum class AddressWriteResult : std::uint8_t {
  // The read-back at the new address returned the new address.
  confirmed,
  // The write got an exception response or no valid reply (see fault). This does
  // not prove that the address is unchanged: the device may have applied it and
  // the reply was lost, or the exception code may say that it is still working
  // on the request (0x05, acknowledge). no_reply is also the fault when the
  // line did not go quiet within the response timeout and nothing was sent.
  write_failed,
  // The device answered at the new address, but not with the new address:
  // another register value (read_back) or an exception response.
  read_back_mismatch,
  // The write succeeded and nothing valid answered at the new address, for
  // example because the device applies it only after a power cycle.
  no_response_at_new_address,
};

struct AddressWriteOutcome {
  AddressWriteResult result = AddressWriteResult::write_failed;
  Fault fault = Fault::none;  // of the write when write_failed, otherwise of the read-back
  std::optional<std::uint8_t> exception_code;  // set only when fault == Fault::exception_response
  // The register value read at the new address, when one was read.
  std::optional<std::uint16_t> read_back;
};

// Caller errors of SensorBus::write_address: nothing is sent. When several
// apply, the first one in this order is reported.
enum class AddressChangeError : std::uint8_t {
  unknown_port,
  current_address_out_of_range,  // not 1-247
  new_address_out_of_range,      // not 1-247
};

}  // namespace phm::sensor_io
