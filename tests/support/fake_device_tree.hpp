// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <filesystem>

namespace phm::sensor_io::testing {

class FakeDeviceTree {
 public:
  explicit FakeDeviceTree(const std::filesystem::path& tree_json);
  ~FakeDeviceTree();

  FakeDeviceTree(const FakeDeviceTree&) = delete;
  FakeDeviceTree& operator=(const FakeDeviceTree&) = delete;
  FakeDeviceTree(FakeDeviceTree&&) = delete;
  FakeDeviceTree& operator=(FakeDeviceTree&&) = delete;

  [[nodiscard]] const std::filesystem::path& root() const;
  void rebuild(const std::filesystem::path& tree_json);
  void link(const std::filesystem::path& link, const std::filesystem::path& target);
  void unlink(const std::filesystem::path& link);

 private:
  std::filesystem::path root_;
};

}  // namespace phm::sensor_io::testing
