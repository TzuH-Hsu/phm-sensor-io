// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "phm/sensor_io/config.hpp"

namespace phm::sensor_io {

// Where one configured port name points at this moment.
struct PortResolution {
  std::string port;                           // PortConfig::name
  std::filesystem::path device;               // PortConfig::device as configured
  std::optional<std::filesystem::path> node;  // canonical node, empty when unresolved
};

// Resolves every port in configuration order by following filesystem links.
// Opens no device. Safe to call from any thread.
[[nodiscard]] std::vector<PortResolution> resolve_ports(const BusConfig& config);

}  // namespace phm::sensor_io
