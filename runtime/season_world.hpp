#pragma once

#include "calendar_profile.hpp"
#include "climate_grid.hpp"
#include "native_clock.hpp"
#include "seasonal_policy.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace pywel {

enum class WaterArchiveRoot { base, dlc_01 };

struct AuthoredWaterIdentity {
    WaterArchiveRoot root;
    std::string_view pami_path;
    std::array<std::uint8_t, 16> scene_uuid;

    bool operator==(const AuthoredWaterIdentity&) const = default;
};

struct WaterSourceBinding {
    // Paths are canonical group 0015 paths from their physical archive root.
    AuthoredWaterIdentity authored;
    AuthoredWaterIdentity registered;
    NativeFieldIdentity registered_field;
};

struct LocatedWaterSite {
    WaterKind kind;
    float world_x;
    float world_z;
    RegionClimate climate;
    float regional_adjustment_c = 0.0f;
    float cold_wave_c = 0.0f;
    float deep_snow_cooling_c = 0.0f;
    std::optional<float> depth_m;
    // Present when the authored placement and native instance can be compared.
    std::optional<WaterSourceBinding> source;
};

struct SeasonWorldSnapshot {
    // Before and after bracket the copies from this field's lifetime.
    NativeFieldCapture field;
    std::span<const std::uint32_t> baseline_climate;
    std::span<const LocatedWaterSite> water;
    std::span<const WaterContact> contacts;
    // A present index is a qualified upstream feed, never the receiving pool.
    std::span<const std::optional<std::size_t>> upstream_feeds;
};

enum class CurtainCover { flowing, frozen };

struct ThawOpening {
    double world_x;
    double world_z;
    double radius;

    bool operator==(const ThawOpening&) const = default;
};

struct WaterFootprintPoint {
    double world_x;
    double world_z;
};

struct WaterFootprint {
    AuthoredWaterIdentity body;
    double level_offset;
    // An ordered convex cell known to be entirely water at this level.
    // The last edge closes the cell, so omit a repeated first vertex.
    std::span<const WaterFootprintPoint> boundary;
};

struct RegisteredWaterFootprint {
    WaterFootprint cell;
    NativeFieldIdentity field;
};

class MarkedThawOpening {
public:
    static std::optional<MarkedThawOpening> qualify(
        const WaterFootprint& authored, const RegisteredWaterFootprint& registered, ThawOpening circle);

    AuthoredWaterIdentity body() const noexcept { return {root_, pami_path_, scene_uuid_}; }
    NativeFieldIdentity field() const noexcept { return field_; }
    double level_offset() const noexcept { return level_offset_; }
    ThawOpening circle() const noexcept { return circle_; }

private:
    MarkedThawOpening(const WaterFootprint& authored, NativeFieldIdentity field, ThawOpening circle)
        : root_(authored.body.root), pami_path_(authored.body.pami_path), scene_uuid_(authored.body.scene_uuid),
          field_(field), level_offset_(authored.level_offset), circle_(circle) {}

    WaterArchiveRoot root_;
    std::string pami_path_;
    std::array<std::uint8_t, 16> scene_uuid_;
    NativeFieldIdentity field_;
    double level_offset_;
    ThawOpening circle_;
};

struct WaterSettings {
    // Empty selects Auto. IceCover::open is the explicit Off setting.
    std::optional<IceCover> fixed_ice;
    // Delta from authored placement, in world units. Zero uses native height.
    double fixed_level_offset = 0.0;
    std::optional<MarkedThawOpening> thaw_opening{};
};

struct WaterTarget {
    IceCover ice;
    double level_offset;
    std::optional<ThawOpening> opening{};

    bool operator==(const WaterTarget&) const = default;
};

struct SeasonWorldPlan {
    std::optional<SeasonReading> calendar;
    std::vector<std::optional<WaterTarget>> water;
    std::vector<std::optional<CurtainCover>> curtains;
};

// Produces desired states only. The game adapter owns snapshot qualification
// and publication of paired graphics and physics changes.
std::optional<SeasonWorldPlan> evaluate_season_world(
    const CalendarSettings& settings, const SeasonWorldSnapshot& snapshot,
    const WaterSettings& water_settings = {});

struct SeasonalClimatePlan {
    NativeFieldIdentity field;
    SeasonReading calendar;
    ClimateTransfer transfer;
};

// Use a qualified field and the original same-lifetime graphics observation.
// The returned CPU and render bytes are a plan for an adapter to publish.
std::optional<SeasonalClimatePlan> prepare_seasonal_climate_plan(
    const CalendarSettings& settings, const NativeFieldCapture& field,
    std::span<const std::uint8_t> baseline, const ClimateUploadObservation& original_upload,
    ClimateTexelRect area);

struct SeasonalClimateRequest {
    NativeFieldIdentity field;
    ClimateTextureLifetime texture;
    ClimateTexelRect area;
    float shift_c;

    bool operator==(const SeasonalClimateRequest&) const = default;
};

class PreparedSeasonalClimate {
public:
    const SeasonalClimateRequest& request() const noexcept { return request_; }
    const ClimateTransfer& transfer() const noexcept { return transfer_; }

private:
    friend class SeasonSession;
    PreparedSeasonalClimate(SeasonalClimateRequest request, ClimateTransfer transfer)
        : request_(request), transfer_(std::move(transfer)) {}

    SeasonalClimateRequest request_;
    ClimateTransfer transfer_;
};

struct SeasonalFieldPlan {
    NativeFieldIdentity field;
    SeasonWorldPlan world;
    std::optional<SeasonalClimateRequest> climate;
    std::optional<FieldClockInstant> time;
};

// Both decisions use the same calendar. This entry replaces the snapshot's
// sample input with the admitted original map, even after climate changes.
std::optional<SeasonalFieldPlan> plan_seasonal_field(
    const CalendarSettings& settings, SeasonWorldSnapshot snapshot,
    const WaterSettings& water_settings, const OriginalClimateMap& original, ClimateTexelRect area);

// Prepare only a still-current request. A matching available request means
// the adapter still has its successful prepared or published payload. Failed
// work must not be reported as available. Recheck before native publication.
std::optional<ClimateTransfer> prepare_pending_field_climate(
    const SeasonalClimateRequest& requested, const std::optional<SeasonalClimateRequest>& current,
    const OriginalClimateMap& original, const std::optional<SeasonalClimateRequest>& available = {});

struct CopiedSeasonFrame {
    ClientFieldFrame before;
    ClientFieldFrame after;
    RoutedClientFieldSelection selection;
    // Increasing within the selection, assigned when the frame is copied.
    std::uint64_t sequence;
    std::optional<CopiedSeasonClock> clock;
    std::span<const LocatedWaterSite> water;
    std::span<const WaterContact> contacts;
    std::span<const std::optional<std::size_t>> upstream_feeds;
};

// One session consumes the startup parser's settings and ordered copied events.
// An absent profile result holds planning. The adapter retains the current original
// map and only reports a successful prepared or published request as available.
class SeasonSession {
public:
    explicit SeasonSession(std::optional<CalendarSettings> settings,
                           NativeFieldClockBuild build = NativeFieldClockBuild::retained) noexcept;
    NativeFieldClockBuild field_clock_build() const noexcept { return fields_.build(); }

    // Apply a confirmed edit on the same thread that plans field frames.
    bool update_calendar_settings(const CalendarSettings& settings) noexcept;

    std::optional<RoutedClientFieldSelection> select_field(
        const ClientFieldFrame& frame, const NativeFieldSite& site) noexcept;
    void clear_field(const ClientFieldFrame& frame, const NativeFieldSite& site,
                     const RoutedClientFieldSelection& selected) noexcept;
    bool complete_field(const ClientFieldFrame& frame, const NativeFieldSite& site,
                        const RoutedClientFieldSelection& selected, std::uint8_t previous_phase) noexcept;
    // Use only the authoritative current route in native order. An absent or
    // changed route retires the selection. A queued frame belongs in plan().
    void observe_current_field(const std::optional<ClientFieldFrame>& frame) noexcept;

    std::optional<SeasonalFieldPlan> plan(
        const CopiedSeasonFrame& frame, const WaterSettings& water_settings,
        const OriginalClimateMap& original, ClimateTexelRect area);

    std::optional<PreparedSeasonalClimate> prepare_climate(
        const SeasonalClimateRequest& request, const OriginalClimateMap& original,
        const std::optional<SeasonalClimateRequest>& available = {}) const;

    // Compare with authoritative current copies immediately before an adapter
    // publishes both representations. The adapter must keep the copies valid
    // through that operation and plan any newer qualified frame first.
    bool revalidate_climate(const PreparedSeasonalClimate& prepared,
                            const std::optional<ClientFieldFrame>& current_field,
                            const std::optional<ClimateTextureLifetime>& current_texture) noexcept;

private:
    friend class SeasonFieldStream;
    friend class FieldObserverCallbacks;

    void discard_retired_field() noexcept;
    std::optional<NativeFieldCapture> qualify_frame(const CopiedSeasonFrame& frame) const noexcept;
    std::optional<SeasonalFieldPlan> plan_qualified(
        const CopiedSeasonFrame& frame, const NativeFieldCapture& field, const WaterSettings& water_settings,
        const OriginalClimateMap& original, ClimateTexelRect area);

    std::optional<CalendarSettings> settings_;
    ClientFieldCollector fields_;
    std::optional<RoutedClientFieldSelection> selected_;
    std::uint64_t last_frame_ = 0;
    std::optional<SeasonalClimateRequest> requested_climate_;
};

struct FieldEventOrder {
    std::uint64_t thread;
    std::uint64_t ordinal;
};

// Feed one stream per session, synchronously from the qualified frame thread.
// Assign consecutive ordinals at capture, starting at one. Dispatch a gap on
// known loss, including a lost write from outside the frame thread.
class SeasonFieldStream {
public:
    SeasonFieldStream(SeasonSession& session, std::uint64_t image_base, std::uint64_t frame_thread) noexcept;
    SeasonFieldStream(const SeasonFieldStream&) = delete;
    SeasonFieldStream& operator=(const SeasonFieldStream&) = delete;

    bool begin_transition(FieldEventOrder order, const NativeClientFrameCall& call, std::uint64_t stack,
                          NativeRangeReader read, void* context) noexcept;
    bool begin_store(FieldEventOrder order, const NativeFieldStoreRegisters& store,
                     NativeRangeReader read, void* context) noexcept;
    std::optional<RoutedClientFieldSelection> finish_store(
        FieldEventOrder order, std::uint32_t next_rva, std::uint64_t stack,
        NativeRangeReader read, void* context) noexcept;
    bool finish_transition(FieldEventOrder order, std::uint32_t return_rva, std::uint64_t stack,
                           NativeRangeReader read, void* context) noexcept;
    void alternate_store(FieldEventOrder order, const NativeFieldStoreRegisters& store,
                         NativeRangeReader read, void* context) noexcept;
    void gap(FieldEventOrder order) noexcept;
    bool begin_update(FieldEventOrder order, const NativeClientFrameCall& call, std::uint64_t stack,
                      NativeRangeReader read, void* context) noexcept;
    bool registered_clock(FieldEventOrder order, const NativeRegisteredClockStore& store,
                          NativeRangeReader read, void* context) noexcept;
    // The field and clock copies are owned. The caller can supply water
    // observations for this same selection before handing the frame to plan().
    std::optional<CopiedSeasonFrame> finish_update(FieldEventOrder order, std::uint32_t return_rva,
                                                   std::uint64_t stack, NativeRangeReader read, void* context) noexcept;

private:
    struct Transition {
        NativeClientFrameCall call;
        std::uint64_t stack;
        ClientFieldFrame frame;
        std::optional<TransitionStoreObservation> store;
        bool returned = false;
    };
    struct Update {
        NativeClientFrameCall call;
        std::uint64_t stack;
        ClientFieldFrame before;
        RoutedClientFieldSelection selection;
        std::optional<CopiedSeasonClock> clock;
    };

    bool accept(FieldEventOrder order) noexcept;
    void retire() noexcept;

    SeasonSession& session_;
    const std::uint64_t image_base_;
    const std::uint64_t frame_thread_;
    const NativeFieldClockSites sites_;
    std::uint64_t last_event_ = 0;
    std::optional<Transition> transition_;
    std::optional<Update> update_;
};

// Values copied at the exact instruction, before any transport changes the
// execution context. Missing AVX state means that a frame has no native day.
struct CopiedFieldContext {
    std::uint64_t rip = 0, rsp = 0, rax = 0, rbx = 0, rcx = 0, rbp = 0, rdi = 0, r13 = 0, r14 = 0;
    std::optional<std::array<std::uint8_t, native_field_time_bytes>> ymm0;
};

// The transport verifies the loaded image and supplies the actual thread ID.
// The owner handles copied packets synchronously. Other threads may only latch
// loss. A foreign lifecycle write makes this capture lifetime unusable.
class FieldCaptureIngress {
public:
    FieldCaptureIngress(SeasonSession& session, std::uint64_t image_base, std::uint64_t frame_thread) noexcept;
    void report_loss() noexcept;
    bool accepting() const noexcept;
    bool allow_planning(std::uint64_t thread) noexcept;
    // A callback copy expires when any later event reaches the owner.
    bool allow_planning(std::uint64_t thread, std::uint64_t sequence) noexcept;
    std::optional<CopiedSeasonFrame> observe(std::uint64_t thread, const CopiedFieldContext& captured,
                                             NativeRangeReader read, void* context) noexcept;

private:
    std::optional<CopiedSeasonFrame> forward(std::uint32_t rva, const CopiedFieldContext& captured,
                                             NativeRangeReader read, void* context) noexcept;

    SeasonFieldStream stream_;
    const std::uint64_t image_base_;
    const std::uint64_t frame_thread_;
    const NativeFieldClockSites sites_;
    std::atomic<bool> lost_{false};
    std::uint64_t ordinal_ = 0;
    bool observing_ = false;
    bool retired_ = false;
};

class CallbackSeasonFrame {
public:
    const CopiedSeasonFrame& frame() const noexcept { return frame_; }

private:
    friend class FieldObserverCallbacks;
    CallbackSeasonFrame(CopiedSeasonFrame frame, std::uint64_t lifetime) noexcept
        : frame_(std::move(frame)), lifetime_(lifetime) {}

    CopiedSeasonFrame frame_;
    std::uint64_t lifetime_;
};

// Borrowed water copies from the owner of this exact frame. The adapter
// retains the storage for the synchronous plan call.
struct CopiedFieldWater {
    std::uint64_t observer_lifetime;
    RoutedClientFieldSelection selection;
    std::uint64_t sequence;
    std::span<const LocatedWaterSite> sites;
    std::span<const WaterContact> contacts;
    std::span<const std::optional<std::size_t>> upstream_feeds;
};

// A relay holds one stable callback object for its entire lifetime. Closing
// stops admissions permanently. The transport separately proves that old
// redirects are disabled and no native execution can enter or leave a relay.
class FieldObserverCallbacks {
public:
    FieldObserverCallbacks(std::optional<CalendarSettings> settings, std::uint64_t image_base,
                           std::uint64_t frame_thread, std::optional<WaterPreferences> startup_water = {},
                           NativeFieldClockBuild build = NativeFieldClockBuild::retained,
                           const CalendarProfileSaves& saved_profiles = calendar_profile_saves()) noexcept;
    std::optional<CallbackSeasonFrame> observe(std::uint64_t thread, const CopiedFieldContext& captured,
                                               NativeRangeReader read, void* context) noexcept;
    // Accept a confirmed menu edit from another thread. The newest valid edit
    // replaces the pending one. Only the owning frame thread applies it.
    bool queue_calendar_settings(const CalendarSettings& settings);
    bool queue_water_preferences(const WaterPreferences& preferences);
    std::optional<SeasonalFieldPlan> plan(std::uint64_t thread, const CallbackSeasonFrame& captured,
                                          const WaterSettings& water_settings, const OriginalClimateMap& original,
                                          ClimateTexelRect area,
                                          const std::optional<CopiedFieldWater>& water = {});
    void report_loss() noexcept;
    void close() noexcept;
    bool can_reclaim(bool relay_paths_drained) const noexcept;
    std::uint64_t lifetime() const noexcept { return lifetime_; }
    NativeFieldClockBuild field_clock_build() const noexcept { return session_.field_clock_build(); }

private:
    friend class FieldGatewayRegistrations;
    bool claim_relay_owner() noexcept;

    class Admission {
    public:
        explicit Admission(FieldObserverCallbacks* owner) noexcept : owner_(owner) {}
        Admission(const Admission&) = delete;
        Admission& operator=(const Admission&) = delete;
        ~Admission();
        explicit operator bool() const noexcept { return owner_ != nullptr; }

    private:
        FieldObserverCallbacks* owner_;
    };

    Admission admit() noexcept;
    bool open() const noexcept;

    static constexpr std::uint64_t closed_bit = std::uint64_t{1} << 63;
    const std::uint64_t lifetime_;
    SeasonSession session_;
    FieldCaptureIngress ingress_;
    const CalendarProfileSaves& saved_profiles_;
    std::mutex preferences_mutex_;
    std::optional<CalendarSettings> pending_calendar_;
    std::uint64_t saved_calendar_revision_ = 0;
    std::optional<WaterPreferences> pending_water_;
    // Only the owning frame thread reads or updates the active preferences.
    std::optional<WaterPreferences> active_water_;
    std::atomic<std::uint64_t> admissions_{0};
    std::atomic_flag relay_claimed_ = ATOMIC_FLAG_INIT;
};

struct WaterChangeRequest {
    NativeFieldIdentity field;
    AuthoredWaterIdentity body;
    std::uint64_t revision;
    WaterTarget target;

    bool operator==(const WaterChangeRequest&) const = default;
};

struct ThawBoundaryOffset {
    double x;
    double z;
};

struct ThawPatchGeometry {
    // Both meshes use these XZ offsets from the opening center.
    std::vector<ThawBoundaryOffset> vertices;
    std::vector<std::array<std::size_t, 3>> open_water;
    std::vector<std::array<std::size_t, 3>> walkable_ice;
};

class ThawOpeningBoundary {
public:
    static std::optional<ThawOpeningBoundary> prepare(
        const MarkedThawOpening& mark, const WaterChangeRequest& request);

    bool matches(const WaterChangeRequest& request) const noexcept;
    // Partition a verified convex cell only. This describes planar geometry,
    // with no native render, physics or swimming publication.
    std::optional<ThawPatchGeometry> partition(const WaterFootprint& cell) const;
    ThawOpening circle() const noexcept { return mark_.circle(); }
    // Counterclockwise in XZ, with the last point joined to the first.
    // Offsets preserve the shape until the producer applies the world origin.
    std::span<const ThawBoundaryOffset> offsets() const noexcept { return offsets_; }

private:
    ThawOpeningBoundary(const MarkedThawOpening& mark, const WaterChangeRequest& request)
        : mark_(mark), revision_(request.revision), ice_(request.target.ice) {}

    MarkedThawOpening mark_;
    std::uint64_t revision_;
    IceCover ice_;
    // At radius 8, 64 chords keep the inset below 0.01 world units.
    std::array<ThawBoundaryOffset, 64> offsets_{};
};

struct PreparedWaterParts {
    std::optional<WaterChangeRequest> surface;
    std::optional<WaterChangeRequest> fluid;
    std::optional<WaterChangeRequest> collision;
    std::optional<WaterChangeRequest> queries;
    std::optional<WaterChangeRequest> navigation;
    std::optional<WaterChangeRequest> effects;
    // For an opening, both producers must report the same prepared contour.
    std::shared_ptr<const ThawOpeningBoundary> surface_boundary{};
    std::shared_ptr<const ThawOpeningBoundary> collision_boundary{};
};

// Preparation proof for one body. Network coverage and native commit must
// be qualified separately. IDs are copied from the preparation results.
bool all_water_parts_prepared(const WaterChangeRequest& request,
                              const PreparedWaterParts& parts) noexcept;

struct WaterLevelReach {
    NativeFieldCapture field;
    std::uint64_t revision;
    // Qualified complete membership of one continuous level reach. An empty
    // list means its boundaries or membership are still unconfirmed. Authored
    // drops separate reaches. Include any sea sharing a continuous seam.
    std::span<const AuthoredWaterIdentity> complete_members;
};

struct WaterLevelMember {
    WaterKind kind;
    WaterChangeRequest committed;
    WaterChangeRequest desired;
    PreparedWaterParts parts;
};

struct WaterLevelChange {
    WaterChangeRequest expected;
    WaterChangeRequest desired;

    bool operator==(const WaterLevelChange&) const = default;
};

// Preflight one entire reach. Empty means no height change and nullopt means
// refused. A nonempty batch includes unchanged members as commit guards and
// is ordered by archive root, asset path and placement UUID. Keep the input
// path storage alive while using the returned batch.
std::optional<std::vector<WaterLevelChange>> prepare_water_level_batch(
    const WaterLevelReach& reach, std::span<const WaterLevelMember> members);

// Compare a prepared batch with fresh reach, committed state and readiness
// copies at the publication boundary. The adapter must keep that observation
// stable until the atomic publish. This guard does not publish native state.
bool revalidate_water_level_batch(
    std::span<const WaterLevelChange> prepared, const WaterLevelReach& current_reach,
    std::span<const WaterLevelMember> current_members);

}  // namespace pywel
