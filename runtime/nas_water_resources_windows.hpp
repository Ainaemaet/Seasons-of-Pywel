#pragma once

#include "nas_water_assets.hpp"
#include "nas_shipyard_schedule.hpp"
#include "native_water_pami_reference.hpp"
#include "native_bytes.hpp"

#include <array>
#include <atomic>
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
    static constexpr std::size_t capacity = entry_count + 2 + nas_waterfall_paths.size();

    static std::unique_ptr<const NasWaterResources> prepare(
        const std::filesystem::path& cache_directory,
        std::span<const std::uint8_t> pami, std::span<const std::uint8_t> meshinfo,
        std::span<const std::uint8_t> prefab, std::span<const std::uint8_t> climate = {},
        bool (*winter_for_texture)() noexcept = nullptr, NasWaterStartupIce ice = IceCover::open,
        const NasWaterfallAssets* waterfall = nullptr, NasShipyardArchive shipyard = NasShipyardArchive::unavailable);

    NasWaterResources(const NasWaterResources&) = delete;
    NasWaterResources& operator=(const NasWaterResources&) = delete;

    // No allocation, file reads or wait on the lookup path.
    const NasWaterResolvedResource* resolve(std::string_view path) const noexcept;
    std::span<const NasWaterResourceEntry> entries() const noexcept {
        return std::span(entries_).first(populated_);
    }
    // -1 until a package lookup, 0 for the stock map and 1 for the Nas Winter map.
    int last_climate_request() const noexcept { return last_climate_.load(std::memory_order_relaxed); }
    int startup_ice_mode() const noexcept { return startup_ice_mode_; }
    std::optional<IceCover> authored_fishing_cover() const noexcept {
        if (startup_ice_from_climate_ || startup_surface_) return static_cast<IceCover>(startup_ice_mode_);
        return {};
    }
    std::span<const AnglerSchedulePoint> angler_points(NasShipyardRow row) const noexcept {
        return nas_shipyard_fishing_points(shipyard_, row);
    }
    NasShipyardAssignment capture_angler_assignment(NasShipyardRow row,
                                                     const AnglerSchedulePoint& first) const noexcept {
        return NasShipyardAssignment(shipyard_, row, first);
    }
    NasShipyardAssignment capture_loaded_angler_assignment(std::uint64_t image, std::uint64_t row,
                                                          NativeRangeReader read, void* context) const noexcept;
    std::wstring_view waterfall_status() const noexcept;
    bool startup_ice_from_climate() const noexcept { return startup_ice_from_climate_; }
    enum Request : unsigned { authored_surface = 1, geometry = 2, collision = 4,
                              surface_file = 8, stock_collision = 16 };
    void filename_requested(const NasWaterResolvedResource* resource) const noexcept;
    unsigned startup_requests() const noexcept { return startup_requests_.load(std::memory_order_relaxed); }
    float remove_loaded_cooling(float high, float x, float z, std::uintptr_t grid,
                                NativeRangeReader read, void* context) const noexcept;
    const water_pami::Family* pami_family(int mode) const noexcept;
    bool contains(const water_pami::Family& family) const noexcept;
    std::string_view prefab_path(int mode) const noexcept;

private:
    NasWaterResources() = default;

    std::array<NasWaterResourceEntry, capacity> entries_;
    std::size_t populated_ = entry_count;
    NasShipyardArchive shipyard_ = NasShipyardArchive::unavailable;
    std::size_t waterfall_begin_ = entry_count;
    bool waterfall_flowing_ = false;
    mutable std::atomic<unsigned> waterfall_requests_{0};
    std::array<std::vector<std::uint32_t>, 2> climate_grids_;
    bool (*winter_for_texture_)() noexcept = nullptr;
    mutable std::atomic<int> last_climate_{-1};
    int startup_ice_mode_ = 0;
    bool startup_ice_from_climate_ = false;
    const NasWaterResourceEntry* startup_surface_ = nullptr;
    const NasWaterResourceEntry* startup_geometry_ = nullptr;
    const NasWaterResourceEntry* startup_collision_ = nullptr;
    mutable std::atomic<unsigned> startup_requests_{0};
    std::array<water_pami::Family, mode_count> families_{};
    std::array<std::string, mode_count> prefabs_;
};

}  // namespace pywel
