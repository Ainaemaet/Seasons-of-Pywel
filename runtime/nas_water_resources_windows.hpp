#pragma once

#include "nas_water_assets.hpp"
#include "nas_shipyard_schedule.hpp"
#include "native_water_pami_reference.hpp"
#include "native_bytes.hpp"
#include "wardrobe_learning.hpp"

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

// The ordinary shipyard placement returns a transform and three selection
// outputs in its caller's frame. The limits belong to that same thread.
struct NasAnglerPlacementFrame {
    std::uint64_t low, high, transform, selected, placed, activity;
    bool valid() const noexcept;
    std::uint64_t result(std::uint64_t original, const NasShipyardAssignment& assignment,
                         NasFishingConditions current, NativeRangeReader read, void* context) const noexcept;
};

struct NasResidentAngler {
    NasShipyardAssignment assignment;
    std::array<float, 3> world;
};

// Prepared off the game callback. A complete immutable catalog may be shared
// by native reader callbacks. Keep it alive for as long as a reader owns it.
class NasWaterResources {
public:
    static constexpr std::size_t mode_count = std::tuple_size_v<NasWaterResourceFamilies>;
    static constexpr std::size_t entry_count = 6 * mode_count;
    static constexpr std::size_t capacity = entry_count + 2 + nas_waterfall_paths.size() + snow_footprint_paths.size();

    static std::unique_ptr<const NasWaterResources> prepare(
        const std::filesystem::path& cache_directory,
        std::span<const std::uint8_t> pami, std::span<const std::uint8_t> meshinfo,
        std::span<const std::uint8_t> prefab, std::span<const std::uint8_t> climate = {},
        bool (*winter_for_texture)() noexcept = nullptr, NasWaterStartupIce ice = IceCover::open,
        const NasWaterfallAssets* waterfall = nullptr, NasShipyardArchive shipyard = NasShipyardArchive::unavailable,
        std::span<const std::uint8_t> wardrobe = {}, WardrobeSeason wardrobe_season = nullptr,
        NasWaterfallSelection waterfall_selection = nullptr, const WardrobeExclusions& exclusions = {},
        std::vector<std::uint16_t> elevations = {}, NasRiverSelection river_selection = nullptr,
        const SnowFootprintAssets* snow_footprints = nullptr);

    NasWaterResources(const NasWaterResources&) = delete;
    NasWaterResources& operator=(const NasWaterResources&) = delete;

    // No allocation, file reads or wait on the lookup path.
    const NasWaterResolvedResource* resolve(std::string_view path) const noexcept;
    std::optional<std::size_t> resolve_index(std::string_view path) const noexcept;
    std::size_t reader_count() const noexcept { return populated_ + wardrobe_.size(); }
    const NasWaterResolvedResource& reader_resource(std::size_t index) const noexcept {
        return index < populated_ ? entries_[index].resource : wardrobe_[index - populated_].file.resource;
    }
    std::span<const NasWaterResourceEntry> entries() const noexcept {
        return std::span(entries_).first(populated_);
    }
    // -1 until a package lookup, 0 for the stock map and 1 for the Nas Winter map.
    int last_climate_request() const noexcept { return last_climate_.load(std::memory_order_relaxed); }
    int startup_ice_mode() const noexcept { return startup_ice_mode_; }
    // Decoded once from the verified archive, before preparing the Winter variant.
    std::span<const std::uint32_t> stock_climate_grid() const noexcept { return climate_grids_[0]; }
    std::span<const std::uint16_t> terrain_elevations() const noexcept { return elevations_; }
    std::optional<IceCover> authored_fishing_cover() const noexcept {
        if (river_selection_) {
            const int mode = last_river_root_.load(std::memory_order_acquire);
            if (mode < 0) return {};
            return static_cast<IceCover>(mode);
        }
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
    NasShipyardAssignment capture_angler_placement(std::uint64_t image, std::uint64_t record,
                                                  NativeRangeReader read, void* context) const noexcept;
    std::optional<NasResidentAngler> capture_resident_angler(std::uint64_t image, std::uint64_t row,
        std::uint64_t actor, std::uint64_t selected, NativeRangeReader read, void* context) const noexcept;

    enum FishingEvent : unsigned {
        resident_rod = 1, resident_veto = 2, placement_rod = 4, placement_veto = 8,
        resident_route_veto = 16, resident_rod_only_veto = 32
    };
    unsigned fishing_events() const noexcept { return fishing_events_.load(std::memory_order_relaxed); }

    template<class Consider, class Conditions>
    std::uint64_t evaluate_resident_angler(std::uint64_t image, std::uint64_t row,
        std::uint64_t actor, std::uint64_t selected, NativeRangeReader read, void* context,
        Consider original, Conditions conditions) const noexcept
    {
        const auto before = conditions();
        const auto candidate = before.winter_ice()
            ? capture_resident_angler(image,row,actor,selected,read,context) : std::nullopt;
        const std::uint64_t result = original();
        if (!candidate) return result;
        bool route_veto = false;
        const auto decision = (result & 0xffu) == 0
            ? candidate->assignment.resident_result(result, 0, candidate->world, before, conditions(), &route_veto)
            : result;
        unsigned events = resident_rod;
        if (decision != result) {
            events |= resident_veto;
            if (route_veto) events |= resident_route_veto;
            if (candidate->assignment.has_only_rod_point()) events |= resident_rod_only_veto;
        }
        record_fishing(events);
        return decision;
    }

    template<class Place, class Conditions>
    std::uint64_t evaluate_angler_placement(std::uint64_t image, std::uint64_t record,
        const NasAnglerPlacementFrame& frame, NativeRangeReader read, void* context,
        Place original, Conditions conditions) const noexcept
    {
        NasShipyardAssignment assignment;
        if (frame.valid() && conditions().winter_ice()) {
            assignment = capture_angler_placement(image, record, read, context);
        }
        const std::uint64_t result = original();
        if (!assignment.has_fishing_point()) return result;
        const auto decision = (result & 0xffu) == 1
            ? frame.result(result, assignment, conditions(), read, context) : result;
        record_fishing(placement_rod | (decision != result ? placement_veto : 0u));
        return decision;
    }
    std::wstring_view waterfall_status() const noexcept;
    bool selects_river_on_request() const noexcept { return river_selection_ != nullptr; }
    const char* river_status() const noexcept;
    void observe_waterfall_season(const SeasonReading& season) const noexcept;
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

    void record_fishing(unsigned bits) const noexcept {
        if ((fishing_events() & bits) != bits) fishing_events_.fetch_or(bits, std::memory_order_relaxed);
    }
    mutable std::atomic<unsigned> fishing_events_{0};

    struct Garment {
        NasWaterResourceEntry file;
        unsigned seasons;
    };
    void prepare_wardrobe(const std::filesystem::path& directory, std::span<const std::uint8_t> data,
                         WardrobeSeason season, const WardrobeExclusions& exclusions);
    std::vector<Garment> wardrobe_;
    WardrobeSeason wardrobe_season_ = nullptr;

    std::array<NasWaterResourceEntry, capacity> entries_;
    std::size_t populated_ = entry_count;
    NasShipyardArchive shipyard_ = NasShipyardArchive::unavailable;
    std::size_t waterfall_begin_ = entry_count;
    std::size_t footprints_begin_ = entry_count;
    bool waterfall_frozen() const noexcept;
    NasWaterfallSelection waterfall_selection_ = nullptr;
    std::optional<float> waterfall_authored_high_;
    bool waterfall_startup_frozen_ = false;
    mutable std::atomic<bool> waterfall_auto_frozen_{false};
    mutable std::atomic<int> last_waterfall_root_{-1}; // -1 before the first level request
    mutable std::atomic<unsigned> waterfall_dependencies_{0};
    std::array<std::vector<std::uint32_t>, 2> climate_grids_;
    std::vector<std::uint16_t> elevations_;
    bool (*winter_for_texture_)() noexcept = nullptr;
    mutable std::atomic<int> last_climate_{-1};
    int startup_ice_mode_ = 0;
    NasRiverSelection river_selection_ = nullptr;
    std::optional<float> river_authored_high_;
    std::array<std::size_t, mode_count> river_roots_{};
    mutable std::atomic<int> last_river_root_{-1};
    bool startup_ice_from_climate_ = false;
    const NasWaterResourceEntry* startup_surface_ = nullptr;
    const NasWaterResourceEntry* startup_geometry_ = nullptr;
    const NasWaterResourceEntry* startup_collision_ = nullptr;
    mutable std::atomic<unsigned> startup_requests_{0};
    std::array<water_pami::Family, mode_count> families_{};
    std::array<std::string, mode_count> prefabs_;
};

}  // namespace pywel
