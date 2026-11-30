// SPDX-License-Identifier: Apache-2.0
#include "identification.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "config_rules.hpp"

namespace phm::sensor_io::detail {
namespace {

std::string decimal(std::span<const std::uint16_t> words) {
  std::uint32_t value = 0;
  for (const std::uint16_t word : words) {
    value = (value << 16U) | word;
  }
  return std::to_string(value);
}

std::string hex(std::span<const std::uint16_t> words) {
  constexpr std::string_view digits = "0123456789abcdef";
  std::string text;
  text.reserve(words.size() * 4);
  for (const unsigned word : words) {
    for (const unsigned shift : {12U, 8U, 4U, 0U}) {
      text += digits.at((word >> shift) & 0x0FU);
    }
  }
  return text;
}

std::string dotted_bytes(std::span<const std::uint16_t> words) {
  std::string text;
  for (const unsigned word : words) {
    if (!text.empty()) {
      text += '.';
    }
    text += std::to_string(word >> 8U);
    text += '.';
    text += std::to_string(word & 0xFFU);
  }
  return text;
}

std::optional<std::string> ascii(std::span<const std::uint16_t> words) {
  std::string text;
  text.reserve(words.size() * 2);
  for (const unsigned word : words) {
    text += static_cast<char>(word >> 8U);
    text += static_cast<char>(word & 0xFFU);
  }
  while (!text.empty() && (text.back() == '\0' || text.back() == ' ')) {
    text.pop_back();
  }
  if (!std::ranges::all_of(text, [](unsigned char byte) { return byte >= 0x20 && byte <= 0x7E; })) {
    return std::nullopt;
  }
  return text;
}

}  // namespace

std::optional<std::string> decode_identification(IdentificationFormat format,
                                                 std::span<const std::uint16_t> words) {
  if (words.empty() || words.size() > kMaxRegisterSpan) {
    return std::nullopt;
  }
  switch (format) {
    case IdentificationFormat::decimal:
      if (words.size() > kMaxDecimalIdentificationCount) {
        return std::nullopt;
      }
      return decimal(words);
    case IdentificationFormat::hex:
      return hex(words);
    case IdentificationFormat::dotted_bytes:
      return dotted_bytes(words);
    case IdentificationFormat::ascii:
      return ascii(words);
  }
  return std::nullopt;
}

}  // namespace phm::sensor_io::detail
