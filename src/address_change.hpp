// SPDX-License-Identifier: Apache-2.0
//
// The address write behind SensorBus::write_address(). Private.
#pragma once

#include <optional>

#include "modbus_rtu_port.hpp"
#include "phm/sensor_io/address_change.hpp"

namespace phm::sensor_io::detail {

// The address of `change` that is outside 1-247, the current one first; empty
// when both are valid.
[[nodiscard]] std::optional<AddressChangeError> check_addresses(
    const AddressChange& change) noexcept;

// Writes the new address at the current one, once, then reads the register
// back at the new address with the port's retries. The caller has checked
// `change` and holds the port's lock around the whole call, so nothing else
// is sent on the line between the two.
[[nodiscard]] AddressWriteOutcome write_address(ModbusRtuPort& line, const AddressChange& change);

}  // namespace phm::sensor_io::detail
