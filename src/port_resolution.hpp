// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <sys/types.h>

#include <compare>
#include <filesystem>
#include <optional>

#include "phm/sensor_io/config.hpp"

namespace phm::sensor_io::detail {

// A filesystem node's identity, shared by all its hard links.
class DeviceIdentity {
 public:
  DeviceIdentity(dev_t filesystem, ino_t inode) : filesystem_(filesystem), inode_(inode) {}
  auto operator<=>(const DeviceIdentity&) const = default;

 private:
  dev_t filesystem_;
  ino_t inode_;
};

// Follows links for a path, or identifies the node held by an open descriptor.
[[nodiscard]] std::optional<DeviceIdentity> device_identity(
    const std::filesystem::path& path) noexcept;
[[nodiscard]] std::optional<DeviceIdentity> device_identity(int fd) noexcept;

// The absolute canonical path of PortConfig::device, empty if unresolved.
[[nodiscard]] std::optional<std::filesystem::path> resolve_device(const PortConfig& port);

// True when the lexically normalized path is /dev/ttyUSB<n> or /dev/ttyACM<n>.
[[nodiscard]] bool is_enumeration_order_path(const std::filesystem::path& device);

}  // namespace phm::sensor_io::detail
