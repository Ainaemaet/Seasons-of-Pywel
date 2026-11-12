#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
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

struct NasWaterResourcePair {
    NasWaterResourceFamily liquid;
    NasWaterResourceFamily solid;
};

// Stages both named families from the same admitted inputs. Both refer to the
// unchanged native PAM, PAMLOD and HKX. No files or live resources are registered.
std::optional<NasWaterResourcePair> prepare_nas_water_resource_pair(
    std::span<const std::uint8_t> pami, std::span<const std::uint8_t> meshinfo,
    std::span<const std::uint8_t> prefab);

}  // namespace pywel
