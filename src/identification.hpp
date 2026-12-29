// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "phm/sensor_io/config.hpp"

namespace phm::sensor_io::detail {

// Decodes register words in the configured format. Empty optional on failure.
[[nodiscard]] std::optional<std::string> decode_identification(
    IdentificationFormat format, std::span<const std::uint16_t> words);

}  // namespace phm::sensor_io::detail
