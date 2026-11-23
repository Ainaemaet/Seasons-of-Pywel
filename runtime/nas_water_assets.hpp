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
using NasRiverSelection = std::optional<NasWaterStartupIce> (*)() noexcept;
using WardrobeSeason = std::optional<Season> (*)() noexcept;
using NasWaterfallSelection = bool (*)(bool frozen_in_local_climate) noexcept;

struct NasWaterResourcePayload {
    std::string path;
    std::vector<std::uint8_t> bytes;
};

// Steam 26776744, UID 43. The upper stream meets the curtain at this XZ,
// above the separately placed Nas ice surface.
inline constexpr std::array<float, 2> nas_waterfall_lip_xz{-10201.4228515625f, -4413.2626953125f};
inline constexpr std::array<std::string_view, 3> nas_waterfall_paths{
    "leveldata/bin__/rootlevel/aka_waterfall_fx_01.palevel",
    "pywel/bin__/waterfalls/8378a0591e0e89dce3cbefdb9f0b18ca6408a831d8d7bb040c5226d37c632a2b/nas_20m.prefab",
    "effect/binary__/releasebin/pywel/waterfalls/8e2a09fffa3819b075f9320581b9ab7eae4624fc53ede8028515228a7c99dc85/fx_waterfall_20m_a__waterfall1.pae",
};
using NasWaterfallAssets = std::array<NasWaterResourcePayload, nas_waterfall_paths.size()>;

inline constexpr std::array<std::string_view, 4> snow_footprint_paths{
    "effect/binary__/releasebin/fx_action_footprint_snow_a.pae",
    "effect/binary__/releasebin/fx_action_footprint_snow_a__animal.pae",
    "effect/binary__/releasebin/fx_action_footprint_snow_a__human_left.pae",
    "effect/binary__/releasebin/fx_action_footprint_snow_a__human_right.pae",
};
using SnowFootprintAssets = std::array<NasWaterResourcePayload, snow_footprint_paths.size()>;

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
