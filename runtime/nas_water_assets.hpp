#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace pywel {

struct NasSolidWaterAssets {
    std::vector<std::uint8_t> pami;
    std::vector<std::uint8_t> meshinfo;
};

// Produces the Solid resource pair for the pinned base-game Nas River asset.
// Keep the input pair for liquid restoration. The PAM, HKX and placement are shared.
std::optional<NasSolidWaterAssets> prepare_nas_solid_water_assets(
    std::span<const std::uint8_t> pami, std::span<const std::uint8_t> meshinfo);

}  // namespace pywel
