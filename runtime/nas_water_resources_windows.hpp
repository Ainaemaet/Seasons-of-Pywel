#pragma once

#include "nas_water_assets.hpp"
#include "nas_ice_shader_paths.hpp"
#include "nas_curtain_assets.hpp"
#include "nas_river_cover.hpp"
#include "nas_shipyard_schedule.hpp"
#include "native_water_pami_reference.hpp"
#include "native_bytes.hpp"
#include "wardrobe_learning.hpp"
#include "regional_water_policy.hpp"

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
    bool wardrobe_file = false;
    std::uint32_t regional_body = 0; // One-based immutable catalog identity.
    unsigned regional_mode = 0;
    std::uint64_t wardrobe_key = 0;
    unsigned regional_asset = 0; // PAMI, MeshInfo, PAM, PAMLOD, HKX.
};

struct NasWaterResourceEntry {
    std::string logical;
    NasWaterResolvedResource resource;
};

// The ordinary shipyard placement returns a transform and three selection
// outputs in its caller's frame. The limits belong to that same thread.
struct NasAnglerPlacementFrame {
    std::uint64_t low, high, transform, selected, placed, activity;
    struct Outputs {
        AnglerPlacementSelection selection;
        std::array<float, 3> world;
    };
    bool valid() const noexcept;
    std::optional<Outputs> read_outputs(NativeRangeReader read, void* context) const noexcept;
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
    static constexpr std::size_t capacity = entry_count + 2 + 1;

    static std::unique_ptr<const NasWaterResources> prepare(
        const std::filesystem::path& cache_directory,
        std::span<const std::uint8_t> pami, std::span<const std::uint8_t> meshinfo,
        std::span<const std::uint8_t> prefab, std::span<const std::uint8_t> climate = {},
        bool (*winter_for_texture)() noexcept = nullptr, NasWaterStartupIce ice = IceCover::open,
        const NasWaterResourcePayload* waterfall = nullptr, NasShipyardArchive shipyard = NasShipyardArchive::unavailable,
        std::span<const std::uint8_t> wardrobe = {}, WardrobeSeason wardrobe_season = {}, const WardrobeExclusions& exclusions = {}, std::vector<std::uint16_t> elevations = {},
        NasRiverSelection selection = nullptr, std::span<const NasWaterResourcePayload> resident_curtains = {},
        std::span<const std::uint8_t> regional_water = {}, std::span<const std::uint8_t> regional_bounds = {},
        std::span<const std::uint8_t> regional_companions = {});

    NasWaterResources(const NasWaterResources&) = delete;
    NasWaterResources& operator=(const NasWaterResources&) = delete;

    enum class Lookup { request, metadata };
    using LookupAdmission = bool (*)() noexcept;
    // No allocation, file reads or wait on the lookup path.
    const NasWaterResolvedResource* resolve(std::string_view path) const noexcept;
    std::optional<std::size_t> resolve_index(std::string_view path, Lookup lookup = Lookup::request,
                                              LookupAdmission admitted = nullptr) const noexcept;
    std::size_t reader_count() const noexcept { return populated_ + wardrobe_.size() + regional_files_.size(); }
    const NasWaterResolvedResource& reader_resource(std::size_t index) const noexcept {
        return index < populated_ ? entries_[index].resource : index < populated_+wardrobe_.size()
            ? wardrobe_[index-populated_].file.resource : regional_files_[index-populated_-wardrobe_.size()].resource;
    }
    std::span<const NasWaterResourceEntry> entries() const noexcept {
        return std::span(entries_).first(populated_);
    }
    struct RegionalBinding {unsigned body,mode;WaterKind kind;};
    std::optional<RegionalBinding> regional_binding(std::string_view name) const noexcept;
    std::size_t regional_water_count() const noexcept { return regional_bodies_.size(); }
    struct RegionalSurface {std::string_view path,geometry;unsigned body,mode;WaterKind kind;};
    std::optional<RegionalSurface> regional_surface(unsigned body,unsigned mode) const noexcept;
    const RegionalWaterBounds* regional_bounds(unsigned body) const noexcept;
    struct RegionalDecision {
        std::optional<IceCover> cover;
        std::optional<float> authored_high,effective_high;
        WaterKind kind=WaterKind::unknown;
        Season season=Season::summer;
        bool automatic=false,available=false;
    };
    RegionalDecision regional_decision(unsigned body,const std::optional<RegionalWaterSite>& site) const noexcept;
    std::optional<IceCover> regional_cover(unsigned body,const std::optional<RegionalWaterSite>& site) const noexcept;
    std::optional<NasWaterStartupIce> regional_selection() const noexcept {
        return river_selection_ ? river_selection_():std::optional{regional_startup_ice_};
    }
    // -1 until a package lookup, 0 for the stock map and 1 for the Nas Winter map.
    int last_climate_request() const noexcept { return last_climate_.load(std::memory_order_relaxed); }
    int startup_ice_mode() const noexcept { return startup_ice_mode_; }
    // Decoded once from the verified archive, before preparing the Winter variant.
    std::span<const std::uint32_t> stock_climate_grid() const noexcept { return climate_grids_[0]; }
    std::span<const std::uint16_t> terrain_elevations() const noexcept { return elevations_; }
    bool selects_river_on_request() const noexcept { return river_selection_ != nullptr; }
    bool has_resident_curtains() const noexcept { return resident_curtains_begin_ != 0; }
    std::optional<IceCover> requested_river_cover() const noexcept;
    std::optional<bool> requested_curtain_frozen() const noexcept;
    void observe_curtain_state(int state) const noexcept { curtain_state_.store(state, std::memory_order_release); }
    int observed_curtain_state() const noexcept { return curtain_state_.load(std::memory_order_acquire); }
    const char* river_status() const noexcept;
    NasRiverCoverObservation authored_fishing_cover() const noexcept {
        if (river_selection_) {
            const auto observation = river_requests_.observation();
            if (observation.selection) {
                return {static_cast<IceCover>(observation.selection - 1u), observation.revision};
            }
            if (observation.revision) return {std::nullopt, observation.revision};
        }
        if (startup_ice_from_climate_ || startup_surface_) return {static_cast<IceCover>(startup_ice_mode_)};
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

    template<class Consider, class Conditions>
    std::uint64_t evaluate_resident_angler(std::uint64_t image, std::uint64_t row,
        std::uint64_t actor, std::uint64_t selected, NativeRangeReader read, void* context,
        Consider original, Conditions conditions) const noexcept
    {
        const auto before = conditions();
        const auto candidate = before.winter_ice()
            ? capture_resident_angler(image,row,actor,selected,read,context) : std::nullopt;
        const std::uint64_t result = original();
        if (!candidate || (result & 0xffu) != 0) return result;
        // The native continuation keeps the caller's pair. The actor and
        // schedule themselves were borrowed before the call.
        if (!resident_selection_matches(selected, read, context)) return result;
        bool inland_veto = false;
        const auto verdict = candidate->assignment.resident_result(result, 0, candidate->world, before, conditions(),
                                                                   &inland_veto);
        if (verdict != result) observe_scene(inland_veto ? angler_route_veto : angler_bank_veto);
        return verdict;
    }

    template<class Place, class Conditions>
    std::uint64_t evaluate_angler_placement(std::uint64_t image, std::uint64_t record,
        const NasAnglerPlacementFrame& frame, NativeRangeReader read, void* context,
        Place original, Conditions conditions) const noexcept
    {
        NasShipyardAssignment assignment;
        const auto before = frame.valid() ? conditions() : NasFishingConditions{};
        if (before.winter_ice()) {
            assignment = capture_angler_placement(image, record, read, context);
        }
        const std::uint64_t result = original();
        if ((result & 0xffu) != 1 || !assignment.has_fishing_point()) return result;
        const auto outputs = frame.read_outputs(read, context);
        if (!outputs) return result;
        const auto after = conditions();
        if (!before.same_ice_and_revisions(after)) return result;
        const auto verdict = assignment.placement_result(result, outputs->selection, outputs->world, after);
        if (verdict != result) observe_scene(angler_placement_veto);
        return verdict;
    }
    std::wstring_view waterfall_status() const noexcept;
    bool startup_ice_from_climate() const noexcept { return startup_ice_from_climate_; }
    enum Request : unsigned { authored_surface = 1, geometry = 2, collision = 4,
                              surface_file = 8, stock_collision = 16, waterfall_effect = 32, waterfall_file = 64,
                              scene_init = 128, curtain_placement = 256, curtain_original = 512,
                              curtain_owned = 1024, curtain_flowing_ready = 2048, curtain_frozen_ready = 4096,
                              curtain_ripples_owned = 8192,
                              wardrobe_winter_request = 16384, wardrobe_summer_stock = 32768,
                              wardrobe_filename = 65536, curtain_ripples_inactive = 131072,
                              curtain_ripple_412_resumed = 262144, curtain_ripple_465_resumed = 524288,
                              angler_bank_veto = 1u << 20, angler_route_veto = 1u << 21,
                              angler_placement_veto = 1u << 22, curtain_spray_meshes_observed = 1u << 23,
                              curtain_west_contact_observed = 1u << 24, winter_climate_filename = 1u << 25 };
    bool winter_climate_file_requested() const noexcept
    {
        return (startup_requests_.load(std::memory_order_acquire) & winter_climate_filename) != 0;
    }
    void observe_scene(unsigned flags) const noexcept { startup_requests_.fetch_or(flags, std::memory_order_relaxed); }
    void filename_requested(const NasWaterResolvedResource* resource) const noexcept;
    unsigned startup_requests() const noexcept { return startup_requests_.load(std::memory_order_relaxed); }
    std::uint64_t ice_shader_opens() const noexcept
    {
        return ice_shader_opens_.load(std::memory_order_relaxed);
    }
    float remove_loaded_cooling(float high, float x, float z, std::uintptr_t grid,
                                NativeRangeReader read, void* context) const noexcept;
    const water_pami::Family* pami_family(int mode) const noexcept;
    bool contains(const water_pami::Family& family) const noexcept;
    std::string_view prefab_path(int mode) const noexcept;

private:
    NasWaterResources() = default;
    struct RegionalBody {std::string original,geometry;WaterKind kind;std::array<std::size_t,4> files;RegionalWaterBounds bounds;std::array<std::string,4> children;};
    struct RegionalName {std::string name;RegionalBinding binding;std::size_t file;};
    std::vector<RegionalBody> regional_bodies_;
    std::vector<NasWaterResourceEntry> regional_files_;
    std::vector<RegionalName> regional_names_;
    NasWaterStartupIce regional_startup_ice_=IceCover::open;
    bool prepare_regional_water(const std::filesystem::path& directory,std::span<const std::uint8_t> pack,
        std::span<const std::uint8_t> bounds,std::span<const std::uint8_t> companions);
    std::optional<std::size_t> resolve_regional_index(std::string_view path,Lookup lookup,LookupAdmission admitted) const noexcept;
    static bool resident_selection_matches(std::uint64_t selected, NativeRangeReader read, void* context) noexcept;

    struct Garment {
        NasWaterResourceEntry file;
        unsigned seasons;
    };
    void prepare_wardrobe(const std::filesystem::path& directory, std::span<const std::uint8_t> data,
                         WardrobeSeason season, const WardrobeExclusions& exclusions);
    std::vector<Garment> wardrobe_;
    WardrobeSeason wardrobe_season_;

    std::array<NasWaterResourceEntry, capacity + nas_curtain_assets.size()> entries_;
    std::size_t resident_curtains_begin_ = 0;
    std::size_t populated_ = entry_count;
    NasShipyardArchive shipyard_ = NasShipyardArchive::unavailable;
    const NasWaterResourceEntry* startup_waterfall_ = nullptr;
    struct OrderedWaterRequest {
        struct Observation {
            unsigned selection;
            std::uint32_t revision;
        };
        std::uint32_t start() const noexcept;
        void publish(std::uint32_t ticket, unsigned selection) const noexcept;
        Observation observation() const noexcept;

    private:
        static constexpr std::uint32_t selection_mask = 7;
        mutable std::atomic<std::uint32_t> ticket_{0};
        // The upper word orders requests. The lower word holds the selection
        // and its revision, which advances only when the selection changes.
        mutable std::atomic<std::uint64_t> latest_{0};
    };
    OrderedWaterRequest river_requests_, waterfall_requests_;
    NasRiverSelection river_selection_ = nullptr;
    std::optional<float> river_authored_high_, waterfall_authored_high_;
    std::array<std::size_t, mode_count> river_roots_{};
    bool waterfall_flowing_ = false;
    std::array<std::vector<std::uint32_t>, 2> climate_grids_;
    std::vector<std::uint16_t> elevations_;
    bool (*winter_for_texture_)() noexcept = nullptr;
    mutable std::atomic<int> last_climate_{-1};
    int startup_ice_mode_ = 0;
    bool startup_ice_from_climate_ = false;
    const NasWaterResourceEntry* startup_surface_ = nullptr;
    const NasWaterResourceEntry* startup_geometry_ = nullptr;
    const NasWaterResourceEntry* startup_collision_ = nullptr;
    mutable std::atomic<unsigned> startup_requests_{0};
    mutable std::atomic<std::uint64_t> ice_shader_opens_{0};
    // -1: no live Scene, 0: transition pending, 1: flowing, 2: frozen.
    mutable std::atomic<int> curtain_state_{-1};
    std::array<water_pami::Family, mode_count> families_{};
    std::array<std::string, mode_count> prefabs_;
};

}  // namespace pywel
