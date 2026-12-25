// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <sys/stat.h>
#include <sys/types.h>

#include <compare>
#include <filesystem>
#include <optional>

#include "phm/sensor_io/config.hpp"

namespace phm::sensor_io::detail {

// The serial line behind a node, the same for every node that leads to it: the
// device number of a character device, otherwise the node itself.
class LineIdentity {
 public:
  explicit LineIdentity(const struct stat& status) noexcept
      : is_character_device_(S_ISCHR(status.st_mode)),
        device_(is_character_device_ ? status.st_rdev : status.st_dev),
        inode_(is_character_device_ ? 0 : status.st_ino) {}
  auto operator<=>(const LineIdentity&) const = default;

 private:
  bool is_character_device_;
  dev_t device_;
  ino_t inode_;
};

// One filesystem node, shared by all its hard links, and the line it leads to.
// A node made again under the same name differs, although its device number may
// be the same.
class DeviceIdentity {
 public:
  explicit DeviceIdentity(const struct stat& status) noexcept
      : filesystem_(status.st_dev), inode_(status.st_ino), line_(status) {}
  bool operator==(const DeviceIdentity&) const = default;
  [[nodiscard]] const LineIdentity& line() const noexcept { return line_; }

 private:
  dev_t filesystem_;
  ino_t inode_;
  LineIdentity line_;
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
