#pragma once

#include "native_bytes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace pywel {

inline constexpr std::size_t native_field_time_bytes = 32;
inline constexpr std::uint32_t native_field_selection_store = 0xaaae2f;
inline constexpr std::uint32_t native_field_clear_store = 0x98308df;
inline constexpr std::uint32_t native_field_completion_store = 0x8565ed;
inline constexpr std::uint32_t native_field_alternate_store = 0x859754;
inline constexpr std::uint32_t native_field_clock_store = 0x22a9bf2;
inline constexpr std::uint32_t native_field_selection_next = native_field_selection_store + 8;
inline constexpr std::uint32_t native_field_clear_next = native_field_clear_store + 9;
inline constexpr std::uint32_t native_field_completion_next = native_field_completion_store + 8;
inline constexpr std::uint32_t native_field_transition_call = 0xbdffbd;
inline constexpr std::uint32_t native_field_transition_return = 0xbdffc2;
inline constexpr std::uint32_t native_field_owner_update_call = 0xbdffea;
inline constexpr std::uint32_t native_field_owner_update_return = 0xbdffef;

enum class NativeFieldClockBuild { retained, steam_26776744 };

struct NativeFieldClockSites {
    std::uint32_t selection_store, clear_store, completion_store, alternate_store, clock_store;
    std::uint32_t transition_call, owner_update_call, completion_continuation;

    constexpr std::uint32_t selection_next() const noexcept { return selection_store + 8; }
    constexpr std::uint32_t clear_next() const noexcept { return clear_store + 9; }
    constexpr std::uint32_t transition_return() const noexcept { return transition_call + 5; }
    constexpr std::uint32_t owner_update_return() const noexcept { return owner_update_call + 5; }
    constexpr bool shared_completion_continuation() const noexcept
    {
        return completion_continuation != completion_store + 8;
    }
};

constexpr NativeFieldClockSites native_field_clock_sites(NativeFieldClockBuild build) noexcept
{
    if (build == NativeFieldClockBuild::steam_26776744) {
        // Ordinary completion branches to a shared call before the next phase dispatch.
        return {0xae123f, 0x96beb9f, 0x883723, 0x886d04, 0x231be46, 0xc17ec1, 0xc17eee, 0x88380d};
    }
    return {native_field_selection_store, native_field_clear_store, native_field_completion_store,
            native_field_alternate_store, native_field_clock_store, native_field_transition_call,
            native_field_owner_update_call, native_field_completion_next};
}

struct NativeClockReading {
    std::uint32_t day;
    std::uint32_t millisecond_of_day;
};

struct NativeFieldIdentity {
    std::uint64_t generation;
    std::uint16_t index;

    bool operator==(const NativeFieldIdentity&) const = default;
};

struct NativeFieldState {
    NativeFieldIdentity identity;
    std::uint8_t transition_phase;
};

struct NativeFieldCapture {
    NativeFieldState before;
    NativeFieldState after;
    // Recorded on the client's ordinary terminal edge, for this selection.
    std::optional<NativeFieldIdentity> normal_completion;
    // Copied only from the registered record branch of getCurrentFieldTime.
    std::span<const std::uint8_t> registered_time{};
};

bool is_qualified_native_field(const NativeFieldCapture& capture) noexcept;

// An owned instant from the registered record of one completed field selection.
// A field generation is local to a session. It is not a persistent save ID.
struct RegisteredFieldDay;
class FieldClockInstant {
public:
    static std::optional<FieldClockInstant> capture(const NativeFieldCapture& field) noexcept;
    // The caller owns the generation and supplies the admitted current frame record.
    static std::optional<FieldClockInstant> from_registered(
        const RegisteredFieldDay& field, std::uint64_t generation) noexcept;
    NativeFieldIdentity field() const noexcept { return field_; }
    std::uint64_t milliseconds() const noexcept { return milliseconds_; }
    // Historical SNOWMAP1 uses displayed day * 24 + local time (day one starts at 24).
    double game_hour() const noexcept { return static_cast<double>(milliseconds_) / 3600000.0; }
    bool operator==(const FieldClockInstant&) const = default;

private:
    FieldClockInstant(NativeFieldIdentity field, NativeClockReading reading) noexcept
        : field_(field), milliseconds_(std::uint64_t{reading.day} * 86400000 + reading.millisecond_of_day) {}
    NativeFieldIdentity field_;
    std::uint64_t milliseconds_;
};

struct ClientFieldSelection {
    std::uint64_t owner;
    NativeFieldIdentity identity;

    bool operator==(const ClientFieldSelection&) const = default;
};

struct CopiedClientFieldPhase {
    ClientFieldSelection selection;
    std::uint8_t phase;
};

struct CopiedClientFieldTime {
    ClientFieldSelection selection;
    std::uint32_t write_rva;
    std::span<const std::uint8_t> record;
};

// One collector per session. The adapter serializes the pinned write events
// and binds callbacks to the selection when their native work starts.
class ClientFieldCollector {
public:
    explicit ClientFieldCollector(NativeFieldClockBuild build = NativeFieldClockBuild::retained) noexcept
        : build_(build) {}
    ClientFieldCollector(const ClientFieldCollector&) = delete;
    ClientFieldCollector& operator=(const ClientFieldCollector&) = delete;

    std::optional<ClientFieldSelection> observe_selection(
        std::uint32_t write_rva, std::uint64_t owner, std::uint16_t index) noexcept;
    void observe_clear(std::uint32_t write_rva, const ClientFieldSelection& selection) noexcept;
    bool observe_completion(std::uint32_t write_rva, const ClientFieldSelection& selection,
                            std::uint8_t before, std::uint8_t after) noexcept;
    // Observe a current phase in native order, not a queued snapshot. A field
    // leaving terminal phase needs a new selection before another admission.
    void observe_phase(const CopiedClientFieldPhase& current) noexcept;
    void retire(const ClientFieldSelection& selection) noexcept;
    bool tracks(const ClientFieldSelection& selection) const noexcept;
    bool is_current(const NativeFieldIdentity& field) const noexcept;
    NativeFieldClockBuild build() const noexcept { return build_; }

    // The returned time view borrows the caller-owned clock record.
    std::optional<NativeFieldCapture> capture(
        const CopiedClientFieldPhase& before, const CopiedClientFieldPhase& after,
        const std::optional<CopiedClientFieldTime>& clock = {}) const noexcept;

private:
    const NativeFieldClockBuild build_;
    std::optional<ClientFieldSelection> selection_;
    std::uint64_t generation_ = 0;
    bool complete_ = false;
};

struct NativeClientFieldCopy {
    std::uint64_t image_base;
    CopiedNativeBytes frame_owner;
    CopiedNativeBytes controller;
    CopiedNativeBytes time_producer;
    CopiedNativeBytes wrapper;
    CopiedNativeBytes field;
};

struct NativeFieldSite {
    std::uint32_t write_rva;
    std::uint32_t return_rva;
    std::uint64_t receiver;
};

struct NativeClientFrameCall {
    std::uint32_t call_rva;
    // R13 and RCX at the transition or owner update call.
    std::uint64_t frame_context;
    std::uint64_t receiver;
};

struct ClientFieldOwnerRoute {
    std::uint64_t frame_owner;
    std::uint64_t controller;
    std::uint64_t producer;
    std::uint64_t wrapper;
    std::uint64_t field;

    bool operator==(const ClientFieldOwnerRoute&) const = default;
};

struct RegisteredFieldDay {
    ClientFieldOwnerRoute route;
    std::uint64_t registration;
    std::uint16_t field_index;
    std::uint32_t day;
    std::uint32_t millisecond_of_day = 0;

    bool operator==(const RegisteredFieldDay&) const = default;
};

struct ActiveClientField {
    ClientFieldOwnerRoute route;
    std::uint16_t index;

    bool operator==(const ActiveClientField&) const = default;
};

inline constexpr std::uint32_t steam_26776744_field_clock_producer = 0xb783a0;
inline constexpr std::uint32_t steam_26776744_field_clock_producer_return = 0xa6030d;
// Native finalization advances0x18 to0x19 before steady gameplay on this image.
inline constexpr std::uint8_t steam_27031466_terminal_phase = 0x19;
inline constexpr std::uint32_t steam_27031466_field_clock_producer = 0xbc2150;
inline constexpr std::uint32_t steam_27031466_field_clock_producer_return = 0xa9fe60;
inline constexpr std::uint32_t steam_27031466_field_clock_owner_return = 0xc6af02;
bool matches_steam_26776744_registered_clock(std::uint64_t image, NativeRangeReader read, void* context) noexcept;

// Steam 2.06 uses a different registry and record layout. These readers
// require the caller to supply the index from an admitted field selection.
struct RegisteredClockRecord {
    std::uint64_t registration;
    NativeClockReading time;
};

// Diagnostic output only. A refused read still supplies no field or clock.
enum class NativeFieldClockGate {
    input, owner_route, terminal_phase, field_index, active_producer, registry,
    time_record, registered, time_confirmation, slot_confirmation, time_decode,
    owner_confirmation, producer_confirmation, ready
};

struct NativeFieldClockDetail {
    ClientFieldOwnerRoute route{};
    std::uint16_t previous_index = 0xffff, index = 0xffff;
    std::uint8_t phase = 255, registered = 255, accepts_other_threads = 255;
    std::uint32_t producer_flags = UINT32_MAX, registry_count = 0, service_thread = 0;
    std::uint32_t day = 0, millisecond_of_day = 0, read_mask = 0;
    std::uint64_t registry = 0, service = 0, slots = 0, entry = 0, fallback = 0;
};

bool matches_steam_27031466_registered_clock(std::uint64_t image, NativeRangeReader read, void* context) noexcept;
std::optional<RegisteredClockRecord> copy_steam_27031466_registered_clock(
    std::uint64_t image, std::uint16_t field_index, std::uint32_t frame_thread,
    NativeRangeReader read, void* context, NativeFieldClockGate* gate = nullptr,
    NativeFieldClockDetail* detail = nullptr) noexcept;
// Caller must qualify the frame owner and callback thread at the producer site.
std::optional<RegisteredFieldDay> copy_steam_27031466_registered_field_day(
    std::uint64_t image, std::uint64_t frame_owner, std::uint32_t frame_thread,
    NativeRangeReader read, void* context, NativeFieldClockGate* gate = nullptr,
    NativeFieldClockDetail* detail = nullptr) noexcept;
bool is_current_steam_27031466_field(
    std::uint64_t image, const RegisteredFieldDay& day, std::uint32_t frame_thread,
    NativeRangeReader read, void* context) noexcept;
// Supplies ownership for a manual presentation request, without a clock or
// elapsed-time reading. Only use after qualifying the natural frame callback.
std::optional<ActiveClientField> copy_steam_27031466_active_field(
    std::uint64_t image, std::uint64_t frame_owner, NativeRangeReader read, void* context) noexcept;

// Read the registered clock from the current ordinary-terminal field during
// the qualified client frame update. This reader never triggers lazy loading.
std::optional<RegisteredFieldDay> copy_steam_26776744_registered_field_day(
    std::uint64_t image, std::uint64_t frame_owner, NativeRangeReader read, void* context) noexcept;

// Revalidate the owner and selection before using a copy on another thread.
bool is_current_steam_26776744_field(
    std::uint64_t image, const RegisteredFieldDay& day, NativeRangeReader read, void* context) noexcept;

struct RoutedClientFieldSelection {
    ClientFieldSelection selection;
    ClientFieldOwnerRoute route;

    bool operator==(const RoutedClientFieldSelection&) const = default;
};

struct NativeFieldStoreRegisters {
    std::uint32_t write_rva;
    std::uint64_t stack, rax, rbp, rdi, r13, r14;
};

struct NativeRegisteredClockStore {
    std::uint32_t write_rva;
    // RSP, RBP, RAX, RBX, RDI and YMM0 before the registered store.
    std::uint64_t stack, producer_frame, entry, field, destination;
    std::array<std::uint8_t, native_field_time_bytes> record;
};

struct CopiedSeasonClock {
    NativeFieldSite site;
    std::uint64_t producer;
    RoutedClientFieldSelection selection;
    std::array<std::uint8_t, native_field_time_bytes> record;
};

// Decode only supplied copies. The adapter takes them in native order from the
// current frame owner and carries the original token with any deferred event.
class ClientFieldFrame {
public:
    static std::optional<ClientFieldFrame> admit(
        const NativeClientFieldCopy& copy, NativeFieldClockBuild build = NativeFieldClockBuild::retained) noexcept;
    // The caller supplies the pinned frame registers in native order and a
    // bounded reader. Two matching samples do not replace lifetime tracking.
    static std::optional<ClientFieldFrame> copy_from_call(
        std::uint64_t image_base, const NativeClientFrameCall& call,
        NativeRangeReader read, void* context, NativeFieldClockBuild build = NativeFieldClockBuild::retained) noexcept;

    std::optional<RoutedClientFieldSelection> select(ClientFieldCollector& collector,
                                                     const NativeFieldSite& site) const noexcept;
    void clear(ClientFieldCollector& collector, const NativeFieldSite& site,
               const RoutedClientFieldSelection& selected) const noexcept;
    bool complete(ClientFieldCollector& collector, const NativeFieldSite& site,
                  const RoutedClientFieldSelection& selected, std::uint8_t previous_phase) const noexcept;
    std::optional<CopiedClientFieldPhase> phase(const RoutedClientFieldSelection& selected) const noexcept;
    std::optional<CopiedSeasonClock> copy_registered_clock(
        std::uint64_t image_base, const NativeRegisteredClockStore& store, const RoutedClientFieldSelection& selected,
        NativeRangeReader read, void* context) const noexcept;
    std::optional<CopiedClientFieldTime> time(
        const NativeFieldSite& site, std::uint64_t producer, const RoutedClientFieldSelection& selected,
        std::span<const std::uint8_t> record) const noexcept;
    NativeFieldClockBuild build() const noexcept { return build_; }

private:
    friend class TransitionStoreObservation;
    friend class SeasonFieldStream;
    bool operator==(const ClientFieldFrame&) const = default;

    ClientFieldFrame(ClientFieldOwnerRoute route, std::uint16_t previous_index,
                     std::uint16_t index, std::uint8_t phase, NativeFieldClockBuild build) noexcept;

    ClientFieldOwnerRoute route_;
    std::uint16_t previous_index_;
    std::uint16_t index_;
    std::uint8_t phase_;
    NativeFieldClockBuild build_;
};

// A pre-store observation bound to the current transition call. A second
// sample at the next instruction must confirm the exact store result.
class TransitionStoreObservation {
public:
    static std::optional<TransitionStoreObservation> capture(
        std::uint64_t image_base, const NativeClientFrameCall& transition, std::uint64_t transition_caller_stack,
        const NativeFieldStoreRegisters& store, NativeRangeReader read, void* context,
        NativeFieldClockBuild build = NativeFieldClockBuild::retained) noexcept;

    const NativeFieldSite& site() const noexcept { return site_; }
    const ClientFieldFrame& before() const noexcept { return before_; }
    std::optional<ClientFieldFrame> finish(
        std::uint32_t next_rva, std::uint64_t stack, NativeRangeReader read, void* context) const noexcept;

private:
    TransitionStoreObservation(std::uint64_t image_base, NativeClientFrameCall transition, NativeFieldSite site,
                               std::uint64_t stack, std::uint32_t next_rva, ClientFieldFrame before,
                               ClientFieldFrame expected) noexcept;

    std::uint64_t image_base_;
    NativeClientFrameCall transition_;
    NativeFieldSite site_;
    std::uint64_t stack_;
    std::uint32_t next_rva_;
    ClientFieldFrame before_;
    ClientFieldFrame expected_;
};

// The known alternate path can only invalidate. A provider reports a gap
// for a relevant alternate store it cannot scope to the ordered stream.
std::optional<NativeFieldSite> copy_alternate_field_store(
    std::uint64_t image_base, const NativeFieldStoreRegisters& store, NativeRangeReader read, void* context,
    NativeFieldClockBuild build = NativeFieldClockBuild::retained) noexcept;

// Takes a copied 2.04.08 world clock value whose owner has been qualified.
std::optional<NativeClockReading> decode_native_clock(std::uint64_t ticks) noexcept;

// Decode a copied getCurrentFieldTime record. A structurally valid result
// alone does not establish a loaded field or distinguish a native fallback.
std::optional<NativeClockReading> decode_native_field_time(
    std::span<const std::uint8_t> record) noexcept;

}  // namespace pywel
