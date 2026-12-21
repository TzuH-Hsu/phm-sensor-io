// SPDX-License-Identifier: Apache-2.0
#include "fake_device_tree.hpp"

#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ios>
#include <nlohmann/json.hpp>
#include <string>
#include <system_error>

namespace phm::sensor_io::testing {

namespace {

std::filesystem::path temporary_root() {
  auto pattern = (std::filesystem::temp_directory_path() / "sensor-io-tree-XXXXXX").string();
  if (mkdtemp(pattern.data()) == nullptr) {
    throw std::system_error(errno, std::generic_category(), "create temporary device tree");
  }
  return pattern;
}

}  // namespace

FakeDeviceTree::FakeDeviceTree(const std::filesystem::path& tree_json) : root_(temporary_root()) {
  try {
    rebuild(tree_json);
  } catch (...) {
    std::error_code ignored;
    std::filesystem::remove_all(root_, ignored);
    throw;
  }
}

FakeDeviceTree::~FakeDeviceTree() {
  std::error_code ignored;
  std::filesystem::remove_all(root_, ignored);
}

const std::filesystem::path& FakeDeviceTree::root() const { return root_; }

void FakeDeviceTree::rebuild(const std::filesystem::path& tree_json) {
  const auto tree = nlohmann::json::parse(std::ifstream(tree_json));
  for (const auto& entry : std::filesystem::directory_iterator(root_)) {
    std::filesystem::remove_all(entry.path());
  }
  for (const auto& [name, content] : tree.at("nodes").items()) {
    const auto path = root_ / name;
    std::filesystem::create_directories(path.parent_path());
    std::ofstream node;
    node.exceptions(std::ios::failbit | std::ios::badbit);
    node.open(path);
    node << content.get<std::string>();
    node.close();
  }
  for (const auto& [name, target] : tree.at("links").items()) {
    link(name, target.get<std::string>());
  }
}

void FakeDeviceTree::link(const std::filesystem::path& link, const std::filesystem::path& target) {
  const auto path = root_ / link;
  std::filesystem::create_directories(path.parent_path());
  std::filesystem::remove(path);
  std::filesystem::create_symlink(target, path);
}

void FakeDeviceTree::unlink(const std::filesystem::path& link) {
  std::filesystem::remove(root_ / link);
}

}  // namespace phm::sensor_io::testing
