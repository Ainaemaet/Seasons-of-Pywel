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
inline constexpr char nas_water_original_mesh_path[] = "leveldata/hda/hda_55a3878b7a6f005440.pam";
inline constexpr std::array<float, 2> nas_water_authored_xz{-10175.39453125f, -4408.37255859375f};
using NasWaterStartupIce = std::variant<IceCover, SeasonReading>;
using NasRiverSelection = std::optional<NasWaterStartupIce> (*)() noexcept;
struct WardrobeSeason {
    std::optional<Season> (*sample)() noexcept = nullptr;
    std::uint64_t (*revision)() noexcept = nullptr;

    explicit operator bool() const noexcept { return sample && revision; }
};

struct NasWaterResourcePayload {
    std::string path;
    std::vector<std::uint8_t> bytes;
};

// Steam 26776744, UID 43. The upper stream meets the curtain at this XZ,
// above the separately placed Nas ice surface.
inline constexpr std::array<float, 2> nas_waterfall_lip_xz{-10201.4228515625f, -4413.2626953125f};
inline constexpr std::string_view nas_waterfall_effect_path =
    "effect/binary__/releasebin/fx_waterfall_20m_a__waterfall1.pae";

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

// Regional visual variants retain the original StaticMesh geometry reference
// and every non-surface material. Collision/trigger metadata is not rewritten.
std::optional<std::array<NasWaterResourcePayload,4>> prepare_regional_water_visuals(
    std::string_view original_path,WaterKind kind,std::span<const std::uint8_t> pami);

struct RegionalWaterNativeAlias {std::string path,source;unsigned kind=0;};
struct RegionalWaterResourceFamily {
    NasWaterResourcePayload pami,meshinfo;
    std::vector<RegionalWaterNativeAlias> geometry;
};
// The working local switch gives each mode a complete native family. Merely
// replacing PAMI material data while retaining the old PAM identity does not
// establish that the resident render instance has consumed that material data.
// These aliases preserve original geometry/HKX I/O and stock MeshInfo bytes.
std::optional<std::array<RegionalWaterResourceFamily,4>> prepare_regional_water_families(
    std::string_view original_path,WaterKind kind,std::span<const std::uint8_t> pami,
    std::span<const std::uint8_t> meshinfo,unsigned companion_flags);

}  // namespace pywel
