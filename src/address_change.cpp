// SPDX-License-Identifier: Apache-2.0
#include "address_change.hpp"

#include <cstdint>
#include <optional>

#include "config_rules.hpp"
#include "modbus_rtu_port.hpp"
#include "phm/sensor_io/address_change.hpp"
#include "phm/sensor_io/config.hpp"
#include "phm/sensor_io/quality.hpp"

namespace phm::sensor_io::detail {

namespace {

bool is_slave_address(std::uint8_t address) noexcept {
  return address >= kSlaveAddressMin && address <= kSlaveAddressMax;
}

}  // namespace

std::optional<AddressChangeError> check_addresses(const AddressChange& change) noexcept {
  if (!is_slave_address(change.current_address)) {
    return AddressChangeError::current_address_out_of_range;
  }
  if (!is_slave_address(change.new_address)) {
    return AddressChangeError::new_address_out_of_range;
  }
  return std::nullopt;
}

AddressWriteOutcome write_address(ModbusRtuPort& line, const AddressChange& change) {
  const Exchange write =
      line.write_register(change.current_address, change.address_register, change.new_address);
  if (write.fault != Fault::none) {
    return {.result = AddressWriteResult::write_failed,
            .fault = write.fault,
            .exception_code = write.exception_code,
            .read_back = {}};
  }

  const Exchange read = line.read_registers(
      change.new_address, ReadFunction::read_holding_registers, change.address_register, 1);
  AddressWriteOutcome outcome{.result = AddressWriteResult::no_response_at_new_address,
                              .fault = read.fault,
                              .exception_code = read.exception_code,
                              .read_back = {}};
  if (read.fault == Fault::none) {
    outcome.read_back = read.words.front();
    outcome.result = outcome.read_back == change.new_address
                         ? AddressWriteResult::confirmed
                         : AddressWriteResult::read_back_mismatch;
  } else if (read.fault == Fault::exception_response) {
    outcome.result = AddressWriteResult::read_back_mismatch;  // a device answered there
  }
  return outcome;
}

}  // namespace phm::sensor_io::detail
