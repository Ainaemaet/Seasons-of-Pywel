#pragma once

#include "seasonal_policy.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace pywel {

inline constexpr char nas_water_original_path[] = "leveldata/hda/hda_55a3878b7a6f005440.pami";
inline constexpr std::array<float, 2> nas_water_authored_xz{-10175.39453125f, -4408.37255859375f};
using NasWaterStartupIce = std::variant<IceCover, SeasonReading>;

struct NasWaterResourcePayload {
    std::string path;
    std::vector<std::uint8_t> bytes;
};

struct NasWaterResourceAlias {
    std::string path;
    std::string_view source;
};

struct NasWaterResourceFamily {
    // Logical name passed to the native loader. The serialized prefab is in group 0000.
    std::string prefab_path;
    NasWaterResourcePayload prefab_binary;
    // The surface, collision metadata and geometry all use the base group 0015.
    NasWaterResourcePayload pami;
    NasWaterResourcePayload meshinfo;
    std::array<NasWaterResourceAlias, 3> geometry;
};

// Ordered by the retained water modes: Off, Thin, Thick, Solid.
using NasWaterResourceFamilies = std::array<NasWaterResourceFamily, 4>;

constexpr bool nas_water_ice_mode(int mode) noexcept
{
    return mode >= 1 && mode <= 3;
}

// All families share the admitted native PAM, PAMLOD, HKX and placement.
// Thin retains fluid physics. Thick and Solid use the same Firm meshinfo.
std::optional<NasWaterResourceFamilies> prepare_nas_water_resource_families(
    std::span<const std::uint8_t> pami, std::span<const std::uint8_t> meshinfo,
    std::span<const std::uint8_t> prefab);

}  // namespace pywel
