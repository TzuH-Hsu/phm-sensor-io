// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <filesystem>

namespace phm::sensor_io::testing {

// A device tree of files (nodes) and symlinks in a new temporary directory,
// built from a JSON document: "nodes" maps a path to the node's content, and
// "links" maps a path to its target. Paths are relative to root().
class FakeDeviceTree {
 public:
  explicit FakeDeviceTree(const std::filesystem::path& tree_json);
  ~FakeDeviceTree();  // removes the directory

  FakeDeviceTree(const FakeDeviceTree&) = delete;
  FakeDeviceTree& operator=(const FakeDeviceTree&) = delete;
  FakeDeviceTree(FakeDeviceTree&&) = delete;
  FakeDeviceTree& operator=(FakeDeviceTree&&) = delete;

  [[nodiscard]] const std::filesystem::path& root() const;
  // Replaces the tree in place (same root) with the one in `tree_json`.
  void rebuild(const std::filesystem::path& tree_json);
  // Makes `link` point at `target`, replacing it if it exists.
  void link(const std::filesystem::path& link, const std::filesystem::path& target);
  // Removes `link`, or a node.
  void unlink(const std::filesystem::path& link);

 private:
  std::filesystem::path root_;
};

}  // namespace phm::sensor_io::testing
