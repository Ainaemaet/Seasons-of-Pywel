#pragma once

#include <cstdint>

namespace pywel {

enum class AlmanacGameBuild { steam_26480954, steam_26636972 };

// The retained render and input logic uses the original build's call labels.
constexpr std::uint32_t almanac_render_shift(AlmanacGameBuild build) noexcept
{
    return build == AlmanacGameBuild::steam_26636972 ? 0x7d3c0 : 0;
}

constexpr std::uint32_t almanac_input_import_shift(AlmanacGameBuild build) noexcept
{
    return build == AlmanacGameBuild::steam_26636972 ? 0x7c000 : 0;
}

}  // namespace pywel
