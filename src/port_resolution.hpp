// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <filesystem>
#include <optional>

#include "phm/sensor_io/config.hpp"

namespace phm::sensor_io::detail {

// The absolute canonical path of PortConfig::device, empty if unresolved.
[[nodiscard]] std::optional<std::filesystem::path> resolve_device(const PortConfig& port);

// True when the lexically normalized path is /dev/ttyUSB<n> or /dev/ttyACM<n>.
[[nodiscard]] bool is_enumeration_order_path(const std::filesystem::path& device);

}  // namespace phm::sensor_io::detail
