// SPDX-License-Identifier: Apache-2.0
//
// The scenario file of the standalone simulator: a JSON document naming the
// slaves on the simulated line and their registers (docs/simulator.md).
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace phm::sensor_io::simulator {

// Consecutive registers from `first` on.
struct Block {
  std::uint16_t first = 0;
  std::vector<std::uint16_t> words;
};

struct Slave {
  std::uint8_t address = 0;  // 1-247, unique in the scenario
  std::vector<Block> holding;
  std::vector<Block> input;
};

struct Scenario {
  std::vector<Slave> slaves;  // at least 1
};

// Throws std::runtime_error whose message starts with the JSON Pointer of the
// offending element, unless the whole document is at fault.
[[nodiscard]] Scenario parse_scenario(std::string_view json_text);

}  // namespace phm::sensor_io::simulator
