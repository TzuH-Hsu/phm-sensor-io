// SPDX-License-Identifier: Apache-2.0
#include "port_resolution.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "phm/sensor_io/port_resolution.hpp"

namespace phm::sensor_io::detail {

std::optional<DeviceIdentity> device_identity(const std::filesystem::path& path) noexcept {
  struct stat status{};
  if (stat(path.c_str(), &status) != 0) {
    return std::nullopt;
  }
  return DeviceIdentity{status};
}

std::optional<DeviceIdentity> device_identity(int fd) noexcept {
  struct stat status{};
  if (fstat(fd, &status) != 0) {
    return std::nullopt;
  }
  return DeviceIdentity{status};
}

std::optional<std::filesystem::path> resolve_device(const PortConfig& port) {
  // Filesystem operations would otherwise stop at the first NUL byte.
  if (port.device.native().find('\0') != std::string::npos) {
    return std::nullopt;
  }
  std::error_code error;
  auto node = std::filesystem::canonical(port.device, error);
  if (error) {
    return std::nullopt;
  }
  return node;
}

bool is_enumeration_order_path(const std::filesystem::path& device) {
  auto normalized = device.lexically_normal();
  if (!normalized.has_filename()) {
    normalized = normalized.parent_path();  // "/dev/ttyUSB0/" names the same node
  }
  if (normalized.parent_path() != "/dev") {
    return false;
  }
  const auto filename = normalized.filename();
  const std::string_view name = filename.native();
  for (const std::string_view prefix : {"ttyUSB", "ttyACM"}) {
    if (name.starts_with(prefix)) {
      const auto suffix = name.substr(prefix.size());
      return !suffix.empty() &&
             std::ranges::all_of(suffix, [](char c) { return c >= '0' && c <= '9'; });
    }
  }
  return false;
}

}  // namespace phm::sensor_io::detail

namespace phm::sensor_io {

std::vector<PortResolution> resolve_ports(const BusConfig& config) {
  std::vector<PortResolution> resolutions;
  resolutions.reserve(config.ports.size());
  for (const PortConfig& port : config.ports) {
    resolutions.push_back(
        {.port = port.name, .device = port.device, .node = detail::resolve_device(port)});
  }
  return resolutions;
}

}  // namespace phm::sensor_io
