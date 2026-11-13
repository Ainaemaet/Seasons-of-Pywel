#pragma once

#include "nas_water_assets.hpp"
#include "native_water_pami_reference.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace pywel {

struct NasWaterResolvedResource {
    std::string path;
    std::uint64_t bytes = 0;
    bool native_alias = false;
};

struct NasWaterResourceEntry {
    std::string logical;
    NasWaterResolvedResource resource;
};

// Prepared off the game callback. A complete immutable catalog may be shared
// by native reader callbacks. Keep it alive for as long as a reader owns it.
class NasWaterResources {
public:
    static constexpr std::size_t mode_count = std::tuple_size_v<NasWaterResourceFamilies>;
    static constexpr std::size_t entry_count = 6 * mode_count;

    static std::unique_ptr<const NasWaterResources> prepare(
        const std::filesystem::path& cache_directory,
        std::span<const std::uint8_t> pami, std::span<const std::uint8_t> meshinfo,
        std::span<const std::uint8_t> prefab);

    NasWaterResources(const NasWaterResources&) = delete;
    NasWaterResources& operator=(const NasWaterResources&) = delete;

    // No allocation, file reads or wait on the lookup path.
    const NasWaterResolvedResource* resolve(std::string_view path) const noexcept;
    std::span<const NasWaterResourceEntry> entries() const noexcept { return entries_; }
    const water_pami::Family* pami_family(int mode) const noexcept;
    bool contains(const water_pami::Family& family) const noexcept;
    std::string_view prefab_path(int mode) const noexcept;

private:
    NasWaterResources() = default;

    std::array<NasWaterResourceEntry, entry_count> entries_;
    std::array<water_pami::Family, mode_count> families_{};
    std::array<std::string, mode_count> prefabs_;
};

}  // namespace pywel
