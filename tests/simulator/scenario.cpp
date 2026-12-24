// SPDX-License-Identifier: Apache-2.0
#include "scenario.hpp"

#include <algorithm>
#include <initializer_list>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>

namespace phm::sensor_io::simulator {

namespace {

using Json = nlohmann::json;

constexpr std::int64_t kFormatVersion = 1;
constexpr std::int64_t kMaxSlaveAddress = 247;
constexpr std::int64_t kMaxWord = 65535;

[[noreturn]] void fail(const std::string& at, const std::string& message) {
  throw std::runtime_error(at.empty() ? message : at + ": " + message);
}

// `key` as a JSON Pointer reference token (RFC 6901).
std::string pointer_token(std::string_view key) {
  std::string token;
  for (const char c : key) {
    if (c == '~') {
      token += "~0";
    } else if (c == '/') {
      token += "~1";
    } else {
      token += c;
    }
  }
  return token;
}

// `node` must be an object with no key outside `allowed`.
void check_object(const Json& node, const std::string& at,
                  std::initializer_list<std::string_view> allowed) {
  if (!node.is_object()) {
    fail(at, "must be an object");
  }
  for (const auto& [key, value] : node.items()) {
    if (std::ranges::find(allowed, key) == allowed.end()) {
      fail(at + "/" + pointer_token(key), "unknown key");
    }
  }
}

const Json& required(const Json& object, const std::string& at, const char* key) {
  const auto found = object.find(key);
  if (found == object.end()) {
    fail(at + "/" + key, "is missing");
  }
  return *found;
}

std::int64_t integer(const Json& node, const std::string& at, std::int64_t min, std::int64_t max) {
  // An unsigned value too large for int64 is not converted before the check.
  const bool in_range = node.is_number_unsigned()
                            ? node.get<std::uint64_t>() <= static_cast<std::uint64_t>(max) &&
                                  node.get<std::int64_t>() >= min
                            : node.is_number_integer() && node.get<std::int64_t>() >= min &&
                                  node.get<std::int64_t>() <= max;
  if (!in_range) {
    fail(at, "must be an integer from " + std::to_string(min) + " to " + std::to_string(max));
  }
  return node.get<std::int64_t>();
}

void check_array(const Json& node, const std::string& at) {
  if (!node.is_array() || node.empty()) {
    fail(at, "must be a non-empty array");
  }
}

// The optional register table `key` of the slave at `at`.
std::vector<Block> blocks(const Json& slave, const std::string& at, const char* key) {
  std::vector<Block> result;
  const auto found = slave.find(key);
  if (found == slave.end()) {
    return result;
  }
  const std::string table = at + "/" + key;
  std::set<std::int64_t> used;
  check_array(*found, table);
  for (const Json& node : *found) {
    const std::string block_at = table + "/" + std::to_string(result.size());
    check_object(node, block_at, {"register", "words"});
    Block block;
    block.first = static_cast<std::uint16_t>(
        integer(required(node, block_at, "register"), block_at + "/register", 0, kMaxWord));
    const std::string words_at = block_at + "/words";
    const Json& words = required(node, block_at, "words");
    check_array(words, words_at);
    for (const Json& word : words) {
      const std::int64_t address =
          std::int64_t{block.first} + static_cast<std::int64_t>(block.words.size());
      if (address > kMaxWord) {
        fail(words_at, "runs past register 65535");
      }
      if (!used.insert(address).second) {
        fail(block_at, "register " + std::to_string(address) + " is set twice");
      }
      block.words.push_back(static_cast<std::uint16_t>(
          integer(word, words_at + "/" + std::to_string(block.words.size()), 0, kMaxWord)));
    }
    result.push_back(std::move(block));
  }
  return result;
}

}  // namespace

Scenario parse_scenario(std::string_view json_text) {
  const Json document = Json::parse(json_text, nullptr, /*allow_exceptions=*/false);
  if (document.is_discarded()) {
    fail("", "not valid JSON");
  }
  check_object(document, "", {"format_version", "slaves"});
  // First, so that a later format is reported as such and not by its new keys.
  integer(required(document, "", "format_version"), "/format_version", kFormatVersion,
          kFormatVersion);

  Scenario scenario;
  std::set<std::uint8_t> addresses;
  // Named, not temporaries, or GCC takes the returned references for dangling.
  const std::string root;
  const std::string list_at = "/slaves";
  const Json& list = required(document, root, "slaves");
  check_array(list, list_at);
  for (const Json& node : list) {
    const std::string at = "/slaves/" + std::to_string(scenario.slaves.size());
    check_object(node, at, {"address", "holding_registers", "input_registers"});
    Slave slave;
    slave.address = static_cast<std::uint8_t>(
        integer(required(node, at, "address"), at + "/address", 1, kMaxSlaveAddress));
    if (!addresses.insert(slave.address).second) {
      fail(at + "/address", "another slave has this address");
    }
    slave.holding = blocks(node, at, "holding_registers");
    slave.input = blocks(node, at, "input_registers");
    scenario.slaves.push_back(std::move(slave));
  }
  return scenario;
}

}  // namespace phm::sensor_io::simulator
