#pragma once

#include "field_gateway_windows.hpp"
#include "field_relay.hpp"
#include "water_diagnostic.hpp"
#include "water_removal_capture_windows.hpp"
#include "season_world.hpp"

#include <mutex>

namespace pywel {

// The sink may copy the frame for planning through the same observer. The
// reference is valid only during delivery. Delivery alone permits no publication.
using FieldFrameSink = void (*)(void*, std::uint64_t, const CallbackSeasonFrame&) noexcept;

// Keep this address, its observer, and the reader/sink context alive until
// retirement has drained both callbacks and relay paths.
class WindowsFieldGatewayBinding {
public:
    WindowsFieldGatewayBinding(FieldObserverCallbacks& callbacks, NativeRangeReader read,
                               FieldFrameSink deliver, void* context) noexcept
        : callbacks_(callbacks), read_(read), deliver_(deliver), context_(context) {}
    WindowsFieldGatewayBinding(const WindowsFieldGatewayBinding&) = delete;
    WindowsFieldGatewayBinding& operator=(const WindowsFieldGatewayBinding&) = delete;

    FieldGatewayTarget target() noexcept;
    std::uint64_t observer_lifetime() const noexcept { return callbacks_.lifetime(); }
    NativeFieldClockBuild field_clock_build() const noexcept { return callbacks_.field_clock_build(); }

private:
    friend class FieldGatewayRegistrations;
    static void observe(const GatewaySnapshot* snapshot, void* context) noexcept;

    FieldObserverCallbacks& callbacks_;
    const NativeRangeReader read_;
    const FieldFrameSink deliver_;
    void* const context_;
};

struct WindowsFieldRelayPlacement {
    std::uint32_t site_rva;
    std::uint64_t gateway;
    std::uint32_t capacity;
};

struct WindowsFieldRelay {
    FieldRelayCode code;
    std::uint64_t gateway;
    GeneratedFieldGateway image;
};

class WindowsFieldRelayPlan {
public:
    std::span<const WindowsFieldRelay, field_relay_count> relays() const noexcept { return relays_; }

private:
    friend class FieldGatewayRegistrations;
    friend class WindowsFieldRelaySession;
    friend std::optional<WindowsFieldRelayPlan> plan_windows_field_relays(
        std::uint64_t, std::span<const WindowsFieldRelayPlacement>, WindowsFieldGatewayBinding&,
        NativeRangeReader, void*) noexcept;

    explicit WindowsFieldRelayPlan(WindowsFieldGatewayBinding& binding) noexcept
        : binding_address_(reinterpret_cast<std::uintptr_t>(&binding)), lifetime_(binding.observer_lifetime()) {}
    bool matches_binding(const WindowsFieldGatewayBinding& binding) const noexcept;

    std::uintptr_t binding_address_;
    std::uint64_t lifetime_;
    std::array<WindowsFieldRelay, field_relay_count> relays_{};
};

// Builds the complete byte plan before any gateway or redirect is published.
std::optional<WindowsFieldRelayPlan> plan_windows_field_relays(
    std::uint64_t image_base, std::span<const WindowsFieldRelayPlacement> placements,
    WindowsFieldGatewayBinding& binding, NativeRangeReader read, void* context) noexcept;

using SelectedActorSink = void (*)(void*, ObservedNativeSelectedActor) noexcept;
using NativeGatewayAdmission = bool (*)(void*, std::uint32_t, const GatewaySnapshot*) noexcept;

// One owner thread receives the selected actor synchronously while the native
// guards are live. The sink must not use the actor pointer after delivery.
// Keep the binding and its context alive until both relay paths are drained.
class WindowsSelectedActorGatewayBinding {
public:
    WindowsSelectedActorGatewayBinding(std::uint64_t image, std::uint32_t thread, NativeRangeReader read,
                                       SelectedActorSink deliver, void* context,
                                       NativeGatewayAdmission admit = nullptr) noexcept
        : image_(image), thread_(thread), read_(read), deliver_(deliver), context_(context), admit_(admit) {}
    WindowsSelectedActorGatewayBinding(const WindowsSelectedActorGatewayBinding&) = delete;
    WindowsSelectedActorGatewayBinding& operator=(const WindowsSelectedActorGatewayBinding&) = delete;

    FieldGatewayTarget target() noexcept;
    std::uint64_t image() const noexcept { return image_; }

private:
    static void observe(const GatewaySnapshot* snapshot, void* context) noexcept;

    const std::uint64_t image_;
    const std::uint32_t thread_;
    const NativeRangeReader read_;
    const SelectedActorSink deliver_;
    void* const context_;
    const NativeGatewayAdmission admit_;
    NativeSelectedActorTrace trace_;
};

// Builds paired gateway images and unwind data. No registration or redirect is published.
std::optional<std::array<WindowsFieldRelay, selected_actor_relay_count>> plan_windows_selected_actor_relays(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsSelectedActorGatewayBinding& binding,
    NativeRangeReader read, void* context) noexcept;

// Read the parent word from the pinned movement scheduler frame. The
// phase-2 routine tail-dispatches to the scheduler without adding a return.
std::optional<std::uint32_t> read_water_scheduler_phase_return(
    std::uint64_t image, std::uint64_t stack, NativeRangeReader read, void* context) noexcept;

// The consumer handles each event synchronously on the observing thread.
using WaterUpdateSink = void (*)(void*, const WaterUpdateEvent&) noexcept;

// Keep the binding and reader/sink context alive until relay paths drain.
class WindowsWaterUpdateGatewayBinding {
public:
    WindowsWaterUpdateGatewayBinding(std::uint64_t image, std::uint32_t thread, NativeRangeReader read,
                                     WaterUpdateSink deliver, void* context,
                                     NativeGatewayAdmission admit = nullptr) noexcept
        : image_(image), thread_(thread), read_(read), deliver_(deliver), context_(context), admit_(admit) {}
    WindowsWaterUpdateGatewayBinding(const WindowsWaterUpdateGatewayBinding&) = delete;
    WindowsWaterUpdateGatewayBinding& operator=(const WindowsWaterUpdateGatewayBinding&) = delete;

    FieldGatewayTarget target() noexcept;
    std::uint64_t image() const noexcept { return image_; }

private:
    static void observe(const GatewaySnapshot* snapshot, void* context) noexcept;

    const std::uint64_t image_;
    const std::uint32_t thread_;
    const NativeRangeReader read_;
    const WaterUpdateSink deliver_;
    void* const context_;
    const NativeGatewayAdmission admit_;
};

std::optional<std::array<WindowsFieldRelay, water_update_relay_count>> plan_windows_water_update_relays(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterUpdateGatewayBinding& binding,
    NativeRangeReader read, void* context) noexcept;

std::optional<std::array<WindowsFieldRelay, water_presence_relay_count>> plan_windows_water_presence_relays(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterUpdateGatewayBinding& binding,
    NativeRangeReader read, void* context) noexcept;

std::optional<std::array<WindowsFieldRelay, water_active_relay_count>> plan_windows_water_active_relays(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterUpdateGatewayBinding& binding,
    NativeRangeReader read, void* context) noexcept;

using WaterFactoryTokenSink = void (*)(void*, const BoundNativeWaterToken&) noexcept;

struct WaterFactoryGatewaySource {
    void* context;
    NativeRangeReader read;
    // The attachment requires fresh owner-protected copies. The World
    // callback takes a base address and returns its published identity only.
    std::optional<ObservedWaterAttachment> (*attachment)(void*, NativeWaterFactoryAttachmentScope) noexcept;
    std::optional<NativeWaterWorldIdentity> (*world)(void*, std::uint64_t) noexcept;
    WaterFactoryTokenSink deliver;

    bool operator==(const WaterFactoryGatewaySource&) const = default;
};

class WindowsWaterFactoryGatewayBinding {
public:
    class ThreadSlot {
        friend class WindowsWaterFactoryGatewayBinding;
        std::uint64_t owner_ = 0;
        std::optional<NativeWaterFactoryTrace> trace_;
    };

    WindowsWaterFactoryGatewayBinding(std::uint64_t image, std::uint32_t thread, WaterFactoryGatewaySource source) noexcept;
    // Keep this storage and the reader context alive through callback drain.
    WindowsWaterFactoryGatewayBinding(std::uint64_t image, std::span<ThreadSlot> threads,
                                      WaterFactoryGatewaySource source) noexcept;
    WindowsWaterFactoryGatewayBinding(const WindowsWaterFactoryGatewayBinding&) = delete;
    WindowsWaterFactoryGatewayBinding& operator=(const WindowsWaterFactoryGatewayBinding&) = delete;

    FieldGatewayTarget target() noexcept;
    void report_loss() noexcept;

    using WorldFactory = std::uint64_t* (*)(void*, std::uint64_t*, void*, std::uint64_t);

    // Invoke the original exactly once. Observe only a matched World dispatch
    // inside a previously witnessed proxy call on the same thread.
    std::uint64_t* forward_world_factory(
        WorldFactory original, std::uint64_t caller_return, std::uint64_t return_slot,
        void* receiver, std::uint64_t* output, void* descriptor, std::uint64_t requested_token);

private:
    friend class WindowsWaterDiagnosticBindings;
    friend class WindowsWaterDiagnosticSession;
    static void observe(const GatewaySnapshot*, void*) noexcept;
    static void clear(ThreadSlot&) noexcept;
    void clear_after_drain() noexcept;
    ThreadSlot* find_thread(std::uint64_t owner) noexcept;
    std::optional<BoundNativeWaterToken> capture(const GatewaySnapshot*, std::uint64_t owner) noexcept;
    bool dispatch(NativeWaterFactoryTrace&, const GatewaySnapshot&, std::uint32_t, NativeWaterFactoryFrame) noexcept;
    bool receive(NativeWaterFactoryTrace&, const GatewaySnapshot&, std::uint32_t, NativeWaterFactoryFrame) noexcept;
    std::optional<BoundNativeWaterToken> store(
        NativeWaterFactoryTrace&, const GatewaySnapshot&, std::uint32_t, NativeWaterFactoryFrame) noexcept;

    const std::uint64_t image_;
    const std::uint32_t thread_;
    const WaterFactoryGatewaySource source_;
    const std::span<ThreadSlot> threads_;
    ThreadSlot fixed_;
    std::mutex mutex_;
};

std::optional<std::array<WindowsFieldRelay, water_factory_relay_count>> plan_windows_water_factory_relays(
    std::uint64_t image, std::span<const WindowsFieldRelayPlacement> placements, FieldGatewayTarget target,
    NativeRangeReader read, void* context) noexcept;

std::optional<std::array<WindowsFieldRelay, water_factory_slot_relay_count>> plan_windows_water_factory_slot_relays(
    std::uint64_t image, std::span<const WindowsFieldRelayPlacement> placements, FieldGatewayTarget target,
    NativeRangeReader read, void* context) noexcept;

struct WaterLifetimeGatewayEvent {
    std::uint32_t rva;
    std::uint32_t thread;
    std::uint64_t stack;
    std::uint64_t object;
    // Scene owner reassignment only. Zero link invalidates the prior owner.
    std::uint64_t destination = 0;
    std::uint64_t link = 0;
    // Attachment registration only. The native parent owns both receivers.
    std::uint64_t registration_scene = 0;
    std::uint64_t registration_mesh = 0;
};

using WaterLifetimeGatewaySink = void (*)(void*, const WaterLifetimeGatewayEvent&) noexcept;

// The sink receives scalars synchronously on the originating thread. It
// must take protected copies before returning and serialize shared lifetimes.
class WindowsWaterLifetimeGatewayBinding {
public:
    WindowsWaterLifetimeGatewayBinding(std::uint64_t image, NativeRangeReader read, WaterLifetimeGatewaySink deliver,
                                        void* context) noexcept
        : image_(image), read_(read), deliver_(deliver), context_(context) {}
    WindowsWaterLifetimeGatewayBinding(const WindowsWaterLifetimeGatewayBinding&) = delete;
    WindowsWaterLifetimeGatewayBinding& operator=(const WindowsWaterLifetimeGatewayBinding&) = delete;

    FieldGatewayTarget target() noexcept;

private:
    static void observe(const GatewaySnapshot*, void*) noexcept;

    const std::uint64_t image_;
    const NativeRangeReader read_;
    const WaterLifetimeGatewaySink deliver_;
    void* const context_;
};

// Consumes native lifecycle events synchronously and keeps scalar identities
// under one lock. The authored name/UUID and storage must outlive the source.
// The source owns access to its slots while callbacks can reach it.
// The name/UUID select the private diagnostic target; they do not prove delivery
// from its physical archive root.
class WindowsWaterLifetimeSource {
public:
    enum class WorldEntry { inline_relay, typed_initializer };
    using WorldInitializer = std::uint8_t (*)(void*, std::uint8_t, void**, std::uint64_t, void*,
                                              std::uint64_t, std::uint64_t);

    WindowsWaterLifetimeSource(std::uint64_t image, AuthoredWaterIdentity target,
        std::span<PamiResourceLifetime> pami_slots, std::span<NativeWaterSceneLifetimeTrace::Slot> scene_slots,
        NativeRangeReader read, void* context, WorldEntry world_entry, WaterFactoryTokenSink factory_sink = nullptr,
        std::span<std::optional<BoundNativeWaterToken>> candidate_slots = {}) noexcept;
    WindowsWaterLifetimeSource(const WindowsWaterLifetimeSource&) = delete;
    WindowsWaterLifetimeSource& operator=(const WindowsWaterLifetimeSource&) = delete;

    FieldGatewayTarget target() noexcept;
    WaterFactoryGatewaySource factory_source() noexcept;
    // A scoped queued request invalidates the matching candidate before the
    // original method runs. It supplies no evidence of removal success.
    WaterRemovalRequestObserver removal_observer() noexcept;
    void report_loss() noexcept;
    // An observation can identify a candidate for a later protected copy.
    std::optional<ObservedWaterAttachment> observed_attachment(NativeWaterAttachmentRole role) const noexcept;
    // This lookup checks published generations and refuses an ambiguous key.
    // Its result still requires a fresh native membership observation.
    std::optional<BoundNativeWaterToken> factory_candidate(std::uint64_t key) const noexcept;
    // Revalidate the registered attachment while its native factory
    // callback still runs within the protected Scene and Mesh parent.
    std::optional<ObservedWaterAttachment> copy_factory_attachment(NativeWaterFactoryAttachmentScope scope) const noexcept;
    // The caller owns the current native World scope and all copied ranges.
    std::optional<NativePhysicsWorldCopy> copy_world(std::uint64_t receiver,
                                                     NativeWaterWorldOwnerStorage& storage) const noexcept;
    // A factory candidate selects the lifetime to copy. The caller still
    // needs a same-call support record and live row membership.
    std::optional<NativePhysicsWorldCopy> copy_guarded_body_world(
        const BoundNativeWaterToken& candidate, NativeWaterGuardedBodyReturn event,
        NativeWaterGuardedBodyWorldStorage& storage) const noexcept;
    bool accepts_world_slots(std::uint64_t image) const noexcept;
    void retire_world_owner(void* owner) noexcept;
    void close_world_slots() noexcept;
    // Forward a call borrowed from the audited initializer slot. Only the
    // successful native return can publish the World.
    std::uint8_t forward_world_initializer(WorldInitializer original, void* owner, std::uint8_t mode,
                                           void** transferred, std::uint64_t argument, void* configuration,
                                           std::uint64_t sixth, std::uint64_t seventh);

    using SceneRegistration = void (*)(void*, void*, std::uint8_t, std::uint8_t);

    // Forward the original native method while a verified Mesh caller can
    // supply identity to the existing retention and factory observations.
    void forward_scene_registration(SceneRegistration original, std::uint64_t caller, std::uint64_t mesh,
                                    void* scene, void* attachment, std::uint8_t flag0, std::uint8_t flag1);

private:
    static std::size_t read_range(void*, std::uint64_t, std::span<std::uint8_t>) noexcept;
    static void deliver(void*, const WaterLifetimeGatewayEvent&) noexcept;
    static std::optional<ObservedWaterAttachment> factory_attachment(void*, NativeWaterFactoryAttachmentScope) noexcept;
    static std::optional<NativeWaterWorldIdentity> factory_world(void*, std::uint64_t) noexcept;
    static void deliver_factory_token(void*, const BoundNativeWaterToken&) noexcept;
    void select(NativeWaterMeshSelectorReturn event) noexcept;
    void register_attachment(NativeWaterAttachmentRegistration event) noexcept;
    bool matches_named(const ObservedWaterSource& source) const noexcept;
    bool matches_candidate_lifetime(const BoundNativeWaterToken& candidate) const noexcept;
    std::optional<BoundNativeWaterToken> find_candidate(std::uint64_t key) const noexcept;
    void remember_candidate(const BoundNativeWaterToken& candidate) noexcept;
    void clear_mesh() noexcept;

    const std::uint64_t image_;
    const AuthoredWaterIdentity named_;
    const WorldEntry world_entry_;
    const NativeRangeReader read_;
    void* const context_;
    const WaterFactoryTokenSink factory_sink_;
    const std::span<std::optional<BoundNativeWaterToken>> candidate_slots_;
    mutable std::mutex mutex_;
    NativeWaterPamiLifetimeTrace pami_;
    NativeWaterSceneLifetimeTrace scenes_;
    NativeWaterWorldLifetimeTrace world_;
    bool world_slots_closed_ = false;
    NativeWaterAttachmentLifetimeTrace cold_{NativeWaterAttachmentRole::cold};
    NativeWaterAttachmentLifetimeTrace summer_{NativeWaterAttachmentRole::summer};
    std::optional<NativeWaterSceneLifetime> mesh_;
    WindowsWaterLifetimeGatewayBinding binding_;
};

std::optional<std::array<WindowsFieldRelay, water_lifetime_relay_count>> plan_windows_water_lifetime_relays(
    std::uint64_t image, std::span<const WindowsFieldRelayPlacement> placements, FieldGatewayTarget target,
    NativeRangeReader read, void* context) noexcept;

std::optional<std::array<WindowsFieldRelay, 1>> plan_windows_water_guarded_body_relay(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterUpdateGatewayBinding& binding,
    NativeRangeReader read, void* context) noexcept;

struct FieldGatewayRegistry {
    void* context;
    // Seal the gateway and register all of its unwind ranges. A false
    // result leaves no registration for this slot. No site redirect is written.
    bool (*add)(void*, std::size_t, const WindowsFieldRelay&) noexcept;
    // A false result retains this registration and the associated storage.
    bool (*remove)(void*, std::size_t) noexcept;
};

// Retain any registered prefix on failure. The caller must prove that no
// gateway can be reached before removing registrations.
class FieldGatewayRegistrationSet {
public:
    explicit FieldGatewayRegistrationSet(FieldGatewayRegistry registry) noexcept : registry_(registry) {}
    FieldGatewayRegistrationSet(const FieldGatewayRegistrationSet&) = delete;
    FieldGatewayRegistrationSet& operator=(const FieldGatewayRegistrationSet&) = delete;

    bool valid() const noexcept { return registry_.add && registry_.remove; }
    bool prepare(std::span<const WindowsFieldRelay> relays) noexcept;
    bool retire() noexcept;
    std::size_t size() const noexcept { return registered_; }

private:
    const FieldGatewayRegistry registry_;
    std::size_t registered_ = 0;
};

// One owner serializes preparation and retirement. Keep the registry and
// callback object alive until retire() succeeds. The caller separately
// establishes that redirects cannot be entered and old paths are drained.
class FieldGatewayRegistrations {
public:
    FieldGatewayRegistrations(WindowsFieldGatewayBinding& binding, FieldGatewayRegistry registry) noexcept
        : binding_(binding), registrations_(registry) {}
    FieldGatewayRegistrations(const FieldGatewayRegistrations&) = delete;
    FieldGatewayRegistrations& operator=(const FieldGatewayRegistrations&) = delete;

    // Unwind readiness alone does not authorize publishing redirects.
    bool prepare(const WindowsFieldRelayPlan& plan) noexcept;
    bool unwind_ready() const noexcept { return !closing_ && registrations_.size() == field_relay_count; }
    bool retire(bool relay_paths_drained) noexcept;

private:
    friend class WindowsFieldRelaySession;
    void close_admission() noexcept;

    WindowsFieldGatewayBinding& binding_;
    FieldGatewayRegistrationSet registrations_;
    bool owns_binding_ = false;
    bool closing_ = false;
};

}  // namespace pywel
