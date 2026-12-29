// SPDX-License-Identifier: Apache-2.0
#include "identification.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <vector>

#include "fixtures.hpp"

namespace sio = phm::sensor_io;

TEST(Identification, DecodesFixtureWords) {
  const auto cases =
      nlohmann::json::parse(sio::testing::read_fixture("identification/formats.json"));
  const std::map<std::string, sio::IdentificationFormat> formats{
      {"decimal", sio::IdentificationFormat::decimal},
      {"hex", sio::IdentificationFormat::hex},
      {"dotted_bytes", sio::IdentificationFormat::dotted_bytes},
      {"ascii", sio::IdentificationFormat::ascii},
  };
  for (const auto& row : cases) {
    SCOPED_TRACE(row.dump());
    const auto name = row.at("format").get<std::string>();
    const auto format = formats.at(name);
    std::vector<std::uint16_t> words;
    for (const auto& word : row.at("words")) {
      words.push_back(static_cast<std::uint16_t>(std::stoul(word.get<std::string>(), nullptr, 16)));
    }
    const auto& value = row.at("expected");
    const std::optional<std::string> expected =
        value.is_null() ? std::nullopt : std::optional{value.get<std::string>()};
    EXPECT_EQ(sio::detail::decode_identification(format, words), expected);
  }
}
