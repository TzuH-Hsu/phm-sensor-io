// SPDX-License-Identifier: Apache-2.0
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

#include "fake_device_tree.hpp"
#include "fixtures.hpp"
#include "phm/sensor_io/sensor_io.hpp"

namespace sio = phm::sensor_io;
using sio::testing::FakeDeviceTree;
using sio::testing::fixture_path;

namespace {

constexpr auto kPathA = "serial/by-path/platform-example-usb-0:1.1:1.0-port0";
constexpr auto kPathB = "serial/by-path/platform-example-usb-0:1.2:1.0-port0";
constexpr auto kIdB = "serial/by-id/usb-example_adapter_SN0002-if00-port0";

std::string connector_at(const std::optional<std::filesystem::path>& node) {
  std::string connector;
  if (node) {
    std::ifstream(*node) >> connector;
  }
  return connector;
}

}  // namespace

TEST(PortResolution, StableLinksFollowTheirConnectorsAfterEnumerationChanges) {
  FakeDeviceTree tree(fixture_path("port_resolution/tree.json"));
  sio::BusConfig config;
  config.ports = {{.name = "p1", .device = tree.root() / kPathA, .serial = {}, .transaction = {}},
                  {.name = "p2", .device = tree.root() / kPathB, .serial = {}, .transaction = {}},
                  {.name = "p3", .device = tree.root() / kIdB, .serial = {}, .transaction = {}}};

  const auto initial = sio::resolve_ports(config);
  ASSERT_EQ(initial.size(), 3U);
  EXPECT_EQ(initial.at(0).port, "p1");
  EXPECT_EQ(initial.at(0).device, config.ports.at(0).device);
  EXPECT_EQ(initial.at(1).port, "p2");
  EXPECT_EQ(initial.at(1).device, config.ports.at(1).device);
  EXPECT_EQ(initial.at(2).port, "p3");
  EXPECT_EQ(initial.at(2).device, config.ports.at(2).device);
  const auto root = std::filesystem::canonical(tree.root());
  EXPECT_EQ(initial.at(0).node, root / "ttyUSB0");
  EXPECT_EQ(initial.at(1).node, root / "ttyUSB1");
  EXPECT_EQ(initial.at(2).node, initial.at(1).node);
  EXPECT_EQ(connector_at(initial.at(0).node), "connector-1.1");
  EXPECT_EQ(connector_at(initial.at(1).node), "connector-1.2");

  tree.rebuild(fixture_path("port_resolution/tree_swapped.json"));
  const auto swapped = sio::resolve_ports(config);
  ASSERT_EQ(swapped.size(), 3U);
  EXPECT_EQ(swapped.at(0).node, initial.at(1).node);
  EXPECT_EQ(swapped.at(1).node, initial.at(0).node);
  EXPECT_EQ(swapped.at(2).node, swapped.at(1).node);
  EXPECT_EQ(connector_at(swapped.at(0).node), "connector-1.1");
  EXPECT_EQ(connector_at(swapped.at(1).node), "connector-1.2");
}

TEST(PortResolution, FollowsLinkChainsAndReportsDanglingLinks) {
  FakeDeviceTree tree(fixture_path("port_resolution/tree.json"));
  tree.link("line-a", kPathA);
  sio::BusConfig config;
  config.ports = {
      {.name = "p1", .device = tree.root() / "line-a", .serial = {}, .transaction = {}}};
  EXPECT_EQ(sio::resolve_ports(config).at(0).node,
            std::filesystem::canonical(tree.root() / "ttyUSB0"));
  tree.unlink("ttyUSB0");
  EXPECT_FALSE(sio::resolve_ports(config).at(0).node);
}

TEST(PortResolution, DoesNotTruncateConfiguredPathAtAnEmbeddedNul) {
  FakeDeviceTree tree(fixture_path("port_resolution/tree.json"));
  auto device = (tree.root() / "ttyUSB0").string();
  device += '\0';
  device += "ignored";
  sio::BusConfig config;
  config.ports = {{.name = "p1", .device = device, .serial = {}, .transaction = {}}};
  EXPECT_FALSE(sio::resolve_ports(config).at(0).node);
}
