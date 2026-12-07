#pragma once

#include "wardrobe_learning.hpp"

#include "nas_water_assets.hpp"
#include "nas_shipyard_schedule.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

namespace pywel {

struct NasWaterArchiveInputs {
    std::vector<std::uint8_t> pami;
    std::vector<std::uint8_t> meshinfo;
    std::vector<std::uint8_t> prefab;
    std::vector<std::uint8_t> climate;
    std::optional<NasWaterResourcePayload> waterfall;
    NasShipyardArchive shipyard = NasShipyardArchive::unavailable;
    std::vector<std::uint8_t> wardrobe;
    std::vector<std::uint16_t> elevations;
    std::vector<NasWaterResourcePayload> resident_curtains;
    std::vector<std::uint8_t> regional_water;
    std::vector<std::uint8_t> regional_bounds;
    std::vector<std::uint8_t> regional_companions;
};

// Reads the admitted water assets and the current build's base climate texture.
std::optional<NasWaterArchiveInputs> load_nas_water_inputs(const std::filesystem::path& game_root);
WardrobeExclusions load_wardrobe_exclusions(const std::filesystem::path& plugin_directory);

// Called by the ASI startup owner on the qualified deferred route. This
// admits resource reads only. The water transaction has its own owner.
enum class NasWaterStartupPublication { immediate, after_world_hooks };
std::string_view start_nas_water_reader(const std::filesystem::path& game_root, bool has_donor_queue = false,
                                        bool (*winter_for_texture)() noexcept = nullptr,
                                        NasWaterStartupIce ice = IceCover::open,
                                        WardrobeSeason wardrobe_season = {},
                                        NasRiverSelection selection = nullptr,
                                        NasWaterStartupPublication publication = NasWaterStartupPublication::immediate) noexcept;

}  // namespace pywel
