#pragma once

#include "local_profile_windows.hpp"
#include "water_profile.hpp"

namespace pywel {

struct WaterProfileFileResult {
    LocalProfileFileStatus status;
    std::optional<WaterPreferences> preferences{};
};

inline WaterProfileFileResult read_water_profile_file(const std::filesystem::path& directory)
{
    using Status = LocalProfileFileStatus;
    const auto bytes = read_local_profile_bytes<water_profile_limit>(directory / water_profile_filename);
    if (bytes.status != Status::loaded) {
        return {bytes.status};
    }
    const auto preferences = read_water_profile(bytes.view());
    return {preferences ? Status::loaded : Status::invalid, preferences};
}

}  // namespace pywel
