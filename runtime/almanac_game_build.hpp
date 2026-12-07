#pragma once

#include <cstdint>

namespace pywel {

enum class AlmanacGameBuild { steam_26480954, steam_26636972, steam_26776744, steam_27031466 };

// The retained render and input logic uses the original build's call labels.
constexpr std::uint32_t almanac_render_shift(AlmanacGameBuild build) noexcept
{
    switch (build) {
    case AlmanacGameBuild::steam_26480954: return 0;
    case AlmanacGameBuild::steam_26636972: return 0x7d3c0;
    case AlmanacGameBuild::steam_26776744: return 0x81960;
    case AlmanacGameBuild::steam_27031466: return 0x1efd00;
    }
    return 0;
}

constexpr std::uint32_t almanac_input_import_shift(AlmanacGameBuild build) noexcept
{
    switch (build) {
    case AlmanacGameBuild::steam_26480954: return 0;
    case AlmanacGameBuild::steam_26636972: return 0x7c000;
    case AlmanacGameBuild::steam_26776744: return 0x81000;
    case AlmanacGameBuild::steam_27031466: return 0x20e000;
    }
    return 0;
}

constexpr std::uint32_t almanac_controller_call(AlmanacGameBuild build) noexcept
{
    switch (build) {
    case AlmanacGameBuild::steam_26480954: return 0x30d6c87;
    case AlmanacGameBuild::steam_26636972: return 0x3140137;
    case AlmanacGameBuild::steam_26776744: return 0x3144667;
    case AlmanacGameBuild::steam_27031466: return 0x3296357;
    }
    return 0;
}

}  // namespace pywel
