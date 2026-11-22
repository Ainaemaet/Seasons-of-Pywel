#pragma once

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
};

// Reads only the two base archive indexes and three admitted asset windows.
std::optional<NasWaterArchiveInputs> load_nas_water_inputs(const std::filesystem::path& game_root);

// Called by the ASI startup owner on the qualified deferred route. This
// admits resource reads only. The water transaction has its own owner.
std::string_view start_nas_water_reader(const std::filesystem::path& game_root, bool has_donor_queue = false) noexcept;

}  // namespace pywel
