#pragma once

#include "native_water_source.hpp"

#include <array>
#include <variant>

namespace pywel {

using WaterUpdateEvent = std::variant<std::monostate, NativeWaterSchedulerBoundary,
                                     NativeWaterMovementCall, NativeWaterMovementGuardReturn,
                                     NativeWaterPhysicsBoundary, NativeWaterContactCall, NativeWaterSelectedHit,
                                     NativeWaterPublisherEntry,
                                     NativeWaterSupportStoreResult,
                                     NativeWaterPrimaryKeyLoad, NativeWaterPrimaryKeyRead,
                                     NativeWaterSupportPresenceEntry, NativeWaterSupportPresenceRow,
                                     NativeWaterSupportPresenceReturn, NativeWaterGuardedBodyReturn,
                                     NativeWaterActivePredicateEntry, NativeWaterActivePredicateResult,
                                     NativeWaterActiveShapeReturn>;

// The provider owns these copies for the duration of the callback. A missing
// copy is counted separately from a native rejection.
struct WaterDiagnosticPublication {
    const NativePlayerWaterSupportCopy& player;
    const NativeWaterMembershipCopy& active;
    const NativePhysicsWorldCopy& world;
};

struct WaterDiagnosticCompletion {
    CopiedNativeBytes physics;
    CopiedNativeBytes record;
    NativeWaterMovementPhysicsCopy movement;
    const NativeSelectedPlayerCopy& player;
    const NativeWaterMembershipCopy& active;
    const NativePhysicsWorldCopy& world;
};

struct WaterDiagnosticCopies {
    std::optional<BoundNativeWaterToken> current;
    const WaterDiagnosticPublication* publication = nullptr;
    const WaterDiagnosticCompletion* completion = nullptr;
    // The callback owner protects the raw physics and record ranges only.
    bool copy_completed_record = false;
    // Supplied only while the guarded body callback owns the world and row.
    const NativePhysicsWorldCopy* guarded_body_world = nullptr;
};

// Only the qualified body callback can request the protected copy. At
// scheduler return the lookup rechecks the scalar candidate without a read.
struct WaterDiagnosticBodySource {
    void* context = nullptr;
    std::optional<BoundNativeWaterToken> (*find)(void*, std::uint64_t) noexcept = nullptr;
    std::optional<NativePhysicsWorldCopy> (*copy_world)(
        void*, const BoundNativeWaterToken&, NativeWaterGuardedBodyReturn,
        NativeWaterGuardedBodyWorldStorage&) noexcept = nullptr;
};

// Identifiers and observed values for one finished scheduler call. The
// record and row addresses identify the evidence and confer no borrow.
struct ObservedNativePlayerWaterBody {
    ObservedNativeSelectedActor selected;
    BoundNativeWaterToken token;
    ObservedNativeWaterRow row;
    ObservedNativeWaterSupportPublication publication;
};

using WaterDiagnosticBodySink = void (*)(void*, const ObservedNativePlayerWaterBody&) noexcept;

struct WaterDiagnosticCounts {
    std::uint64_t scheduled = 0;
    std::uint64_t completed_calls = 0;
    std::uint64_t guarded_actors = 0;
    std::uint64_t native_store_pairs = 0;
    std::uint64_t selected_worker_hits = 0;
    std::uint64_t selected_hits_published = 0;
    std::uint64_t missing_publication = 0;
    std::uint64_t publications = 0;
    std::uint64_t missing_completion = 0;
    std::uint64_t completed_support = 0;
    std::uint64_t native_completed_records = 0;
    std::uint64_t primary_key_dispatches = 0;
    std::uint64_t native_present_rows = 0;
    std::uint64_t native_absent_results = 0;
    std::uint64_t matching_presence = 0;
    std::uint64_t selected_actors = 0;
    std::uint64_t selected_in_scheduler = 0;
    std::uint64_t active_positive_in_scheduler = 0;
    std::uint64_t active_rows = 0;
    std::uint64_t native_active_rows = 0;
    std::uint64_t guarded_body_checks = 0;
    std::uint64_t active_row_overflow = 0;
    std::uint64_t same_call_native_selection = 0;
    std::uint64_t same_call_native_row = 0;
    std::uint64_t same_call_native_overlap = 0;
    std::uint64_t same_call_completed_record_overlap = 0;
    std::uint64_t same_call_bound_body_overlap = 0;
    std::uint64_t same_call_bound_record_overlap = 0;
    std::uint64_t same_call_selection = 0;
    std::uint64_t same_call_active_row = 0;
    std::uint64_t same_call_overlap = 0;
    std::uint64_t lost = 0;
};

// One serialized observing thread. The result counts matching observations
// during one native scheduler call. It provides no permission to write water
// state or retain pointers past the callbacks that own them.
class WaterDiagnostic {
public:
    WaterDiagnostic(std::uint64_t image, NativeRangeReader read, void* context,
                    WaterDiagnosticBodySource body_source = {}) noexcept
        : image_(image), read_(read), context_(context), body_source_(body_source) {}

    // True only on a matched scheduler return.
    bool observe(const WaterUpdateEvent& event, const WaterDiagnosticCopies& copies) noexcept;
    void selected(ObservedNativeSelectedActor actor) noexcept;
    void report_loss() noexcept;
    WaterDiagnosticCounts counts() const noexcept { return counts_; }
    // One-shot result from the last event. A subsequent observation or loss
    // expires it. A mutation adapter still needs its own native ownership.
    std::optional<ObservedNativePlayerWaterBody> take_bound_water_body() noexcept;

private:
    struct SchedulerCall {
        NativeWaterSchedulerBoundary begin;
        std::uint64_t actor;
        std::optional<ObservedNativeSelectedActor> selected;
        // The shape caller can check several keys inside one scheduler call.
        std::array<std::optional<ObservedNativeWaterActiveCheck>, 8> active;
        std::optional<ObservedNativeWaterSupportPresence> presence;
        std::optional<BoundNativeWaterToken> guarded_body_token;
        bool selection_changed = false;
    };
    void reset_call() noexcept;
    void record_active_check(const ObservedNativeWaterActiveCheck& check) noexcept;

    void on(std::monostate, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterSchedulerBoundary, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterMovementCall, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterMovementGuardReturn, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterPhysicsBoundary, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterContactCall, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterSelectedHit, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterPublisherEntry, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterSupportStoreResult, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterPrimaryKeyLoad, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterPrimaryKeyRead, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterSupportPresenceEntry, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterSupportPresenceRow, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterSupportPresenceReturn, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterGuardedBodyReturn, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterActivePredicateEntry, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterActivePredicateResult, const WaterDiagnosticCopies&) noexcept;
    void on(NativeWaterActiveShapeReturn, const WaterDiagnosticCopies&) noexcept;

    const std::uint64_t image_;
    const NativeRangeReader read_;
    void* const context_;
    const WaterDiagnosticBodySource body_source_;
    NativeWaterSupportTrace support_;
    NativeWaterActiveBodyTrace active_;
    std::optional<SchedulerCall> call_;
    std::optional<WaterSupportPublicationStamp> publication_;
    WaterDiagnosticCounts counts_{};
    std::optional<ObservedNativePlayerWaterBody> bound_water_body_;
};

}  // namespace pywel
