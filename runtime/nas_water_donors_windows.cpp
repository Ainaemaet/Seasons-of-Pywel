#include "nas_water_donors_windows.hpp"
#include "nas_resident_witness.hpp"
#include "nas_ice_movement.hpp"
#include "native_nas_ice_movement_guard.hpp"
#include "nas_diagnostics.hpp"
#include "native_token_status_observation.hpp"

#include "nas_water_reader_windows.hpp"
#include "nas_water_resources_windows.hpp"
#include "nas_curtain_visibility.hpp"
#include "native_nas_curtain_creation.hpp"
#include "native_nas_water_profile.hpp"
#include "native_nas_water_scene.hpp"
#include "native_nas_water_stage.hpp"
#include "regional_water_scene_observation.hpp"
#include "regional_water_refresh.hpp"
#include "regional_water_live_guards.hpp"
#include <map>
#include "water_profile.hpp"
#include "calendar_profile.hpp"
#ifdef PYWEL_LIVE_SEASONS
#include "native_season_sampler.hpp"
#endif
#ifdef PYWEL_NAS_FISHING
#include "nas_fishing_windows.hpp"
#endif

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <memory>
#include <new>

namespace pywel {
namespace {

using Queue = void (*)(void*);
using Drain = std::uintptr_t (*)(void*);
using GuardedConsumer = std::uintptr_t (*)(void*, float, float);
using SceneInit = void (*)(void*, void*);
using OwnerSet = void (*)(void*, void*);
using OwnerRemove = std::uintptr_t (*)(void*, void*);
using Completion = std::uintptr_t (*)(void*, void*, const void*, std::uint8_t);
using Cleanup = std::uintptr_t (*)(void*);
using DestroyTokens = void (*)(void*, const std::uint64_t*, std::uint32_t, std::uint32_t);
Queue previous_queue = nullptr;
Drain previous_drain = nullptr;
GuardedConsumer previous_guarded_consumer = nullptr;
SceneInit previous_scene_init = nullptr;
OwnerSet previous_owner_set = nullptr;
OwnerRemove previous_owner_remove = nullptr;
NativeNasWaterRegistration::Forwarding::Add previous_add = nullptr;
Completion previous_completion = nullptr;
Cleanup previous_cold_cleanup = nullptr, previous_summer_cleanup = nullptr;
DestroyTokens previous_destroy_tokens = nullptr;
native_token_status_observation::Native previous_token_status = nullptr;
nas_ice_movement::Native previous_ice_movement = nullptr;
nas_ice_movement::Surface ice_movement_surface;
std::uint64_t image = 0;
const NativeNasWaterProfile* profile = &nas_water_retained_profile;
const NativeNasCurtainProfile* curtain_profile = nullptr;

bool token_status_entry(void* self) noexcept
{
    return native_token_status_observation::observe(self,previous_token_status,image,
        reinterpret_cast<std::uintptr_t>(_ReturnAddress()),
        [](std::uintptr_t address,std::span<std::uint8_t> bytes) {
            SIZE_T count=0;
            return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),
                bytes.data(),bytes.size(),&count) ? static_cast<std::size_t>(count) : 0;
        },[] { return GetLastError(); },[](DWORD value) { SetLastError(value); },
        [](std::uint16_t code,const auto& values) { nas_diagnostics::emit(nas_diagnostics::Kind::token_status,code,values); });
}
water_pami::Api api;
NativeNasWaterDonors donors;
water_scene_lease::Native scene_api;
NativeNasWaterSceneCapture scene_capture;
NativeNasWaterSceneCapture curtain_capture;
std::array<NativeNasCurtainPrefab, 2> curtain_prefabs;
NativeNasCurtainPrefab::Api curtain_prefab_api;
NativeNasCurtainCreation::Api curtain_creation_api;
using SetCurtainEnabled = void (*)(void*, const std::uint8_t*);
SetCurtainEnabled set_curtain_enabled = nullptr;
struct CurtainReplacement {
    NativeNasCurtainCreation creation;
    bool added = false;
};
struct CurtainSession {
    std::uintptr_t source = 0, collection = 0;
    std::array<std::unique_ptr<CurtainReplacement>, 2> replacements{};
    NasCurtainVisibility visibility;
    std::optional<ULONGLONG> ripple_cold_observed_at, curtain_mesh_scan_at;
    bool source_retired = false;
};
std::unique_ptr<CurtainSession> curtain_session;
NasLipPlayback lip_playback;
NativeNasWaterStage stage;
NativeNasWaterStage::Api stage_api;
NativeNasWaterRetirement::Api retirement_api{};
enum class Cycle { idle, registering_ice, canceling_ice, retiring_original, frozen,
                   registering_liquid, retiring_ice, thawed, canceled, stopped };
enum class Removal { none, original, solid, rollback };
enum class WaterChoice : int { automatic = -2, unchanged = -1, off = 0, thin = 1, thick = 2, solid = 3 };
constinit std::atomic<Cycle> cycle{Cycle::idle};
Removal pending_removal = Removal::none;
bool enable_changes = false;
constinit std::atomic<WaterChoice> choice{WaterChoice::unchanged};
constinit std::atomic<std::uint64_t> regional_selection_revision{0};
constinit std::atomic<WaterChoice> applied_choice{WaterChoice::unchanged};
constinit std::atomic<WaterChoice> rolled_back_choice{WaterChoice::unchanged};
constinit NasResidentRiverCover authored_scene_cover;
bool authored_scene_supported = false;

struct ResidentRiver {
    water_pami::Phase phase{};
    water_scene_lease::Lease lease;
    NativeNasWaterScene scene{};
    NativeNasWaterStage::Resident identity{};
    std::uintptr_t collection = 0;
};
std::array<ResidentRiver, 2> resident_rivers;
ResidentRiver* active_river = nullptr;
constinit std::atomic<std::uintptr_t> resident_river_scene{0};
bool resident_transition = false;
enum class FreezePreparation { queue, source, donor, stage, submission };
enum class QueueProgress { waiting, foreign_thread, no_world, owner_refused,
                           world_changed, world_unavailable_after, reader_lost,
                           waiting_for_dmm, reader_refused, entered };
constinit std::atomic<QueueProgress> queue_progress{QueueProgress::waiting};
constinit std::atomic<std::uintptr_t> admitted_physics_queue{0};
constinit std::atomic<FreezePreparation> freeze_preparation{FreezePreparation::queue};
SRWLOCK scene_lock = SRWLOCK_INIT;

struct CaptureWindow {
    water_pami::Phase phase;
    NativeNasWaterLineage lineage;
    water_scene_graph::Owner::Observation collection{};
    bool capture_source = true;
};

struct RetirementObservation {
    NativeNasWaterRetirement::Context context;
    water_scene_graph::Owner::Observation collection;
};

std::optional<CaptureWindow> capture_window;
std::atomic<unsigned> observers{0};
thread_local const RetirementObservation* retirement_observation = nullptr;
thread_local std::uintptr_t removal_consumer = 0;
constinit std::atomic<std::uintptr_t> captured_scene{0};
constinit std::atomic<std::uintptr_t> captured_curtain{0};
constinit std::atomic<bool> installed{false};
constinit std::atomic_flag attempted{};
constinit std::atomic<bool> foreign_shutdown{false};
thread_local unsigned callback_depth = 0;
thread_local unsigned guarded_depth = 0;
thread_local const NativeNasWaterOwner* inside = nullptr;

struct Callback {
    unsigned& depth;
    explicit Callback(unsigned& nesting = callback_depth) noexcept : depth(nesting) { ++depth; }
    ~Callback() { --depth; }
};

struct OwnerScope {
    explicit OwnerScope(const NativeNasWaterOwner& owner) noexcept { inside = &owner; }
    ~OwnerScope()
    {
        inside = nullptr;
        donors.leave();
    }
};

struct SceneLock {
    SceneLock() noexcept { AcquireSRWLockExclusive(&scene_lock); }
    ~SceneLock() { ReleaseSRWLockExclusive(&scene_lock); }
};

struct Observer {
    bool admitted = false;

    explicit Observer(bool candidate = true) noexcept
    {
        if (!candidate) {
            return;
        }
        const SceneLock lock;
        if (capture_window && !foreign_shutdown.load(std::memory_order_acquire)) {
            observers.fetch_add(1, std::memory_order_relaxed);
            admitted = true;
        }
    }
    ~Observer()
    {
        if (admitted) {
            observers.fetch_sub(1, std::memory_order_release);
        }
    }
};

struct RetirementScope {
    const RetirementObservation* previous = retirement_observation;
    explicit RetirementScope(const RetirementObservation& observation) noexcept
    {
        retirement_observation = &observation;
    }
    ~RetirementScope() { retirement_observation = previous; }
};

void set_capture_window(std::optional<CaptureWindow> window) noexcept
{
    const SceneLock lock;
    if (foreign_shutdown.load(std::memory_order_acquire)) window.reset();
    if (window && capture_window && window->phase.Same(capture_window->phase)) {
        return;
    }
    authored_scene_cover.set_phase(window ? std::optional{window->phase} : std::nullopt);
    capture_window = window;
}

void publish_authored_cover(const water_pami::Phase& phase, std::optional<IceCover> cover) noexcept
{
    const SceneLock lock;
    authored_scene_cover.publish(phase, cover);
}

bool copy_bytes(void* destination, std::uintptr_t from, std::size_t bytes) noexcept
{
    constexpr std::uintptr_t end = 0x00007fffffff0000;
    if (!destination || !bytes || bytes > 4096 || from < 0x10000 || from > end - bytes) {
        return false;
    }
    __try {
        std::memcpy(destination, reinterpret_cast<const void*>(from), bytes);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::size_t read_bytes(void*, std::uint64_t from, std::span<std::uint8_t> out) noexcept
{
    return copy_bytes(out.data(), from, out.size()) ? out.size() : 0;
}

bool is_main(std::uint32_t thread) noexcept
{
    std::uint32_t main = 0;
    return copy_bytes(&main, image + profile->queue.main_thread_global, sizeof(main)) && main == thread;
}

bool read_scene_world_transform(void*, std::uintptr_t scene, water_scene_graph::TiledTransform& output) noexcept
{
    const auto incoming = GetLastError();
    if (!profile || !scene || !stage_api.get_transform || !inside || !is_main(GetCurrentThreadId())) {
        SetLastError(incoming);
        return false;
    }
    alignas(16) water_scene_graph::TiledTransform storage{};
    const auto* returned = stage_api.get_transform(reinterpret_cast<void*>(scene), &storage);
    const bool copied = returned == &storage && water_scene_graph::Valid(storage);
    if (copied) output = storage;
    SetLastError(incoming);
    return copied;
}

std::uint64_t current_tls() noexcept
{
    std::uint64_t tls = 0;
    copy_bytes(&tls, __readgsqword(0x58), sizeof(tls));
    return tls;
}

std::optional<NativeNasWaterLineage> current_lineage(std::uint32_t thread) noexcept
{
    return inspect_nas_water_lineage(image, thread, current_tls(), read_bytes, nullptr, profile->queue);
}

bool admit(water_pami::Action action, const water_pami::Phase& phase) noexcept
{
    if (!inside || foreign_shutdown.load(std::memory_order_acquire)) {
        return false;
    }
    const auto thread = GetCurrentThreadId();
    const auto lineage = current_lineage(thread);
    return lineage && donors.admits(action, phase, {inside->manager, thread, *lineage});
}

bool published(const water_pami::Family& family) noexcept
{
    const auto* resources = current_nas_water_resources();
    return resources && resources->contains(family);
}

bool stage_current(const water_pami::Phase& phase) noexcept
{
    return admit(water_pami::Action::Inspect, phase) || admit(water_pami::Action::Release, phase);
}

#include "nas_regional_water_live.inl"

bool resident_current(const ResidentRiver& resident, const water_pami::Phase& phase) noexcept
{
    const auto scene = resident.scene.scene;
    const auto mesh = resident.scene.mesh;
    std::uintptr_t owner_cell = 0, owner_header = 0, owner_type = 0;
    std::uint8_t atomic = 0, dead = 1;
    return scene && resident.phase.Same(phase) && resident_river_scene.load(std::memory_order_acquire) == scene
        && resident.lease.Scene(phase, copy_bytes) == scene
        && copy_bytes(&owner_cell, scene + 0x78, 8) && owner_cell
        && resident.collection && copy_bytes(&atomic, owner_cell + 4, 1) && atomic == 1
        && copy_bytes(&owner_header, owner_cell + 8, 8) && owner_header == resident.collection + 0x28
        && copy_bytes(&owner_type, resident.collection, 8) && owner_type == image + profile->types.collection
        && copy_bytes(&dead, owner_header + 0x15, 1) && !dead
        && matches_nas_water_mesh_reference(image, mesh, resident.identity.parent_path, read_bytes, nullptr, profile->types)
        && read_nas_water_resource_pair(image, mesh, read_bytes, nullptr, profile->types) == resident.identity.resources
        && resident_river_scene.load(std::memory_order_acquire) == scene;
}

// Read-only movement observation. A saved queue phase labels the held lease;
// it never grants engine-call authority here. No native transform/status query.
bool movement_on_completed_ice(const std::array<float,3>& xyz) noexcept
{
    if (!installed.load(std::memory_order_acquire) || foreign_shutdown.load(std::memory_order_acquire)
        || !enable_changes || !is_main(GetCurrentThreadId())) return false;
    // A query can reenter from other native work. Refuse contention rather
    // than waiting recursively on the Scene observer lock.
    if (!TryAcquireSRWLockExclusive(&scene_lock)) return false;
    struct Unlock { ~Unlock() { ReleaseSRWLockExclusive(&scene_lock); } } unlock;
    if (!capture_window || foreign_shutdown.load(std::memory_order_acquire)) return false;
    observers.fetch_add(1,std::memory_order_relaxed);
    struct Leave { ~Leave() { observers.fetch_sub(1,std::memory_order_release); } } leave;
    const auto phase=capture_window->phase;
    const auto lineage=current_lineage(GetCurrentThreadId());
    if (!lineage || *lineage!=capture_window->lineage) return false;
    const auto* catalog=current_nas_water_resources();
    const auto cover=authored_scene_cover.observation();
    const auto wanted=catalog ? catalog->requested_river_cover() : std::nullopt;
    if (!catalog || !nas_ice_movement::firm_requested_and_resident(wanted,cover.cover)) return false;
    const NativeNasWaterScene* source=nullptr;
    const water_scene_lease::Lease* lease=nullptr;
    std::string_view parent=nas_water_original_path;
    std::uintptr_t collection=0;
    if (active_river) {
        if (!resident_current(*active_river,phase)) return false;
        source=&active_river->scene; lease=&active_river->lease;
        collection=active_river->collection; parent=active_river->identity.parent_path;
    } else if (capture_window->capture_source) {
        source=scene_capture.ready_scene(phase); lease=scene_capture.ready_lease(phase);
    }
    if (!source || !lease || lease->Scene(phase,copy_bytes)!=source->scene
        || !ice_movement_surface.standable(xyz,source->transform)) return false;
    std::uintptr_t cell=0,header=0;
    if (!copy_bytes(&cell,source->scene+0x78,8) || !cell || !copy_bytes(&header,cell+8,8)) return false;
    const water_scene_graph::Owner::Observation owner{cell,header,image+profile->types.collection};
    const auto owned_collection=owner.Collection(copy_bytes);
    if (!owned_collection || (collection && collection!=owned_collection)) return false;
    collection=owned_collection;
    const auto pair=read_nas_water_resource_pair(image,source->mesh,read_bytes,nullptr,profile->types);
    if (!pair) return false;
    const NativeNasWaterCollisionTarget target{image,source->scene,source->mesh,collection,parent,*pair,profile->types};
    const auto ready=inspect_nas_water_solid_collision(target,read_bytes,nullptr);
    water_scene_graph::TiledTransform local{};
    const auto unchanged_transform=[&] {
        return copy_bytes(&local,source->scene+profile->types.layout.transform,sizeof(local))
            && measure_nas_water_height(source->transform,local)==std::optional<double>{0.0};
    };
    if (ready.gate!=NativeNasWaterCollisionGate::ready || !unchanged_transform()) return false;
    for (const auto& attachment : ready.attachments) {
        if (!attachment.address) continue;
        std::uint8_t state=255, enabled=255;
        std::uint32_t flags=0;
        if (!copy_bytes(&state,attachment.address+0x190,1)
            || !copy_bytes(&enabled,attachment.address+0x180,1)
            || !copy_bytes(&flags,attachment.address+0x64,4)
            || state!=attachment.state || enabled!=attachment.enabled || flags!=attachment.lifecycle_flags) return false;
    }
    return lease->Scene(phase,copy_bytes)==source->scene
        && owner.Collection(copy_bytes)==collection
        && read_nas_water_resource_pair(image,source->mesh,read_bytes,nullptr,profile->types)==pair
        && current_lineage(GetCurrentThreadId())==lineage
        && catalog==current_nas_water_resources() && catalog->requested_river_cover()==wanted
        && authored_scene_cover.observation()==cover && !foreign_shutdown.load(std::memory_order_acquire);
}

std::uint8_t ice_movement_entry(std::uintptr_t receiver,const float* position) noexcept
{
    return nas_ice_movement::forward(previous_ice_movement,receiver,position,copy_bytes,
        [](const auto& xyz) {
            record_nas_resident_witness(NasResidentWitness::ice_movement_query);
            const bool dry=movement_on_completed_ice(xyz);
            if (dry) record_nas_resident_witness(NasResidentWitness::ice_movement_dry);
            return dry;
        },[] { return GetLastError(); },[](DWORD value) { SetLastError(value); });
}

bool source_current(std::uintptr_t scene, const water_pami::Phase& phase) noexcept
{
    if (!admit(water_pami::Action::Inspect, phase)) {
        return false;
    }
    if (active_river) {
        return active_river->scene.scene == scene && resident_current(*active_river, phase);
    }
    const SceneLock lock;
    if (!capture_window || !capture_window->phase.Same(phase) || !capture_window->capture_source
        || foreign_shutdown.load(std::memory_order_acquire)
        || scene_capture.refresh(phase, read_bytes, nullptr) != NativeNasWaterSceneCapture::State::ready) {
        return false;
    }
    const auto* source = scene_capture.ready_scene(phase);
    return source && source->scene == scene;
}

struct ReadySource {
    NativeNasWaterScene scene;
    const water_scene_lease::Lease* lease;
};

std::optional<ReadySource> ready_source(const water_pami::Phase& phase) noexcept
{
    if (active_river) {
        return resident_current(*active_river, phase)
            ? std::optional{ReadySource{active_river->scene, &active_river->lease}} : std::nullopt;
    }
    const SceneLock lock;
    if (capture_window && capture_window->capture_source && capture_window->phase.Same(phase)) {
        if (const auto* scene = scene_capture.ready_scene(phase)) {
            // Workers can revoke the capture. Only the native main thread
            // releases the lease itself, outside of the lock.
            return ReadySource{*scene, scene_capture.ready_lease(phase)};
        }
    }
    return std::nullopt;
}

std::uint32_t native_error()
{
    return GetLastError();
}

void set_native_error(std::uint32_t value)
{
    SetLastError(value);
}

bool add_entry(void* manager, void* request)
{
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    return NativeNasCurtainCreation::dispatch({previous_add, native_error, set_native_error},
                                              caller, manager, request, read_bytes, nullptr);
}

bool completion_current(const NativeNasWaterRegistration::Target& target) noexcept
{
    const SceneLock lock;
    if (!capture_window || !capture_window->phase.Same(target.phase)
        || foreign_shutdown.load(std::memory_order_acquire)) {
        return false;
    }
    const auto lineage = inspect_nas_water_default_lineage(image, read_bytes, nullptr, profile->queue);
    return lineage && *lineage == capture_window->lineage;
}

std::uintptr_t completion_entry(void* owner, void* context, const void* args, std::uint8_t result)
{
    const auto error = GetLastError();
    const Observer observer;
    auto& ice = stage.registration();
    auto& liquid = stage.liquid_registration();
    const auto address = reinterpret_cast<std::uintptr_t>(args);
    const auto ice_observed = observer.admitted
        ? ice.completion_enter(address, result, completion_current, read_bytes, nullptr) : std::nullopt;
    const auto liquid_observed = observer.admitted
        ? liquid.completion_enter(address, result, completion_current, read_bytes, nullptr) : std::nullopt;
    SetLastError(error);
    const auto returned = previous_completion(owner, context, args, result);
    const auto forwarded_error = GetLastError();
    if (ice_observed) {
        ice.completion_return(*ice_observed, completion_current, read_bytes, nullptr);
    }
    if (liquid_observed) {
        liquid.completion_return(*liquid_observed, completion_current, read_bytes, nullptr);
    }
    SetLastError(forwarded_error);
    return returned;
}

void scene_init_entry(void* scene, void* info)
{
    previous_scene_init(scene, info);
    const auto error = GetLastError();
    const Observer observer;
    const auto address = reinterpret_cast<std::uintptr_t>(scene);
    if(installed.load(std::memory_order_acquire) && !inside && !foreign_shutdown.load(std::memory_order_acquire)) {
        const auto* resources=published_climate_catalog();
        if(resources && resources->regional_water_count()) {
            const auto observed=inspect_initialized_regional_water(image,address,profile->types,read_bytes,nullptr,
                [&](std::string_view path){return resources->regional_binding(path);});
            if(observed && resources==published_climate_catalog()) {
                const std::array<std::uint64_t,8> values{observed->body,observed->mode_hint,observed->scene,observed->mesh,
                    observed->owner_cell,observed->uuid[0],observed->uuid[1],observer.admitted};
                nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,42,values,0,GetTickCount64(),GetCurrentThreadId());
                if(observer.admitted && regional_live.enabled) {
                    const SceneLock lock;
                    const auto current=inspect_nas_water_default_lineage(image,read_bytes,nullptr,profile->queue);
                    if(capture_window && current && *current==capture_window->lineage
                       && !foreign_shutdown.load(std::memory_order_acquire))
                        capture_regional_live(capture_window->phase,address,*resources);
                }
            }
        }
    }
    if (installed.load(std::memory_order_acquire) && curtain_profile
        && !inside && !foreign_shutdown.load(std::memory_order_acquire)) {
        const auto* catalog = published_climate_catalog();
        if (catalog && catalog->selects_river_on_request()) {
            const auto seen = catalog->startup_requests();
            const bool retain = observer.admitted && catalog->has_resident_curtains()
                && !captured_curtain.load(std::memory_order_acquire);
            if (retain || !(seen & NasWaterResources::curtain_original)) {
                const auto result = inspect_initialized_nas_curtain(image, address, read_bytes, nullptr,
                                                                    curtain_profile->scene);
                unsigned flags = NasWaterResources::scene_init;
                if (result != NasCurtainSceneObservation::unrelated) flags |= NasWaterResources::curtain_placement;
                if (result == NasCurtainSceneObservation::original_effect) flags |= NasWaterResources::curtain_original;
                if (flags & ~seen) catalog->observe_scene(flags);
                if (retain && result == NasCurtainSceneObservation::original_effect) {
                    const SceneLock lock;
                    const auto current = inspect_nas_water_default_lineage(image, read_bytes, nullptr, profile->queue);
                    if (capture_window && current && *current == capture_window->lineage
                        && !captured_curtain.load(std::memory_order_relaxed)
                        && !foreign_shutdown.load(std::memory_order_acquire)
                        && curtain_capture.capture_curtain(capture_window->phase, GetCurrentThreadId(), image,
                                                          address, scene_api, read_bytes, nullptr,
                                                          curtain_profile->scene)) {
                        captured_curtain.store(address, std::memory_order_release);
                        record_nas_resident_witness(NasResidentWitness::curtain_capture);
                    }
                }
            }
        }
    }
    if (observer.admitted && installed.load(std::memory_order_acquire)) {
        stage.registration().initialized(address, completion_current);
        stage.liquid_registration().initialized(address, completion_current);
    }
    if (observer.admitted && installed.load(std::memory_order_acquire) && !inside
        && !foreign_shutdown.load(std::memory_order_acquire)
        && !captured_scene.load(std::memory_order_acquire)
        && inspect_nas_water_candidate(image, address, read_bytes, nullptr, profile->types)) {
        record_nas_resident_witness(NasResidentWitness::river_candidate);
        const SceneLock lock;
        const auto current = inspect_nas_water_default_lineage(image, read_bytes, nullptr, profile->queue);
        if (capture_window && capture_window->capture_source && current && *current == capture_window->lineage
            && !foreign_shutdown.load(std::memory_order_acquire)
            && scene_capture.capture(capture_window->phase, GetCurrentThreadId(), image,
                                     address, scene_api, read_bytes, nullptr, profile->types, read_scene_world_transform)) {
            captured_scene.store(address, std::memory_order_release);
            record_nas_resident_witness(NasResidentWitness::river_capture);
        }
    }
    SetLastError(error);
}

void owner_set_entry(void* scene, void* owner)
{
    const auto error = GetLastError();
    const auto address = reinterpret_cast<std::uintptr_t>(scene);
    if(regional_live.enabled && address) {
        std::uintptr_t before=0,after=0;
        if(!copy_bytes(&before,address+0x78,8)
           || !copy_bytes(&after,reinterpret_cast<std::uintptr_t>(owner),8) || (before && before!=after))
            invalidate_regional_live(address,1);
    }
    if (address && captured_curtain.load(std::memory_order_acquire) == address) {
        const SceneLock lock;
        if (captured_curtain.load(std::memory_order_relaxed) == address) {
            std::uintptr_t cell = 0;
            if (copy_bytes(&cell, reinterpret_cast<std::uintptr_t>(owner), sizeof(cell)))
                curtain_capture.owner_changing(address, cell);
            else
                curtain_capture.removed(address);
        }
    }
    if (address && captured_scene.load(std::memory_order_acquire) == address) {
        const SceneLock lock;
        if (capture_window && capture_window->capture_source) {
            std::uintptr_t cell = 0;
            if (copy_bytes(&cell, reinterpret_cast<std::uintptr_t>(owner), sizeof(cell))) {
                scene_capture.owner_changing(address, cell);
            } else {
                scene_capture.removed(address);
            }
        }
    }
    SetLastError(error);
    previous_owner_set(scene, owner);
    const auto forwarded_error=GetLastError();
    if(regional_live.enabled && installed.load(std::memory_order_acquire) && !inside) {
        const Observer observer;
        if(observer.admitted) {
            const SceneLock lock;
            const auto* resources=published_climate_catalog();
            const auto current=inspect_nas_water_default_lineage(image,read_bytes,nullptr,profile->queue);
            if(resources && capture_window && current && *current==capture_window->lineage
               && !foreign_shutdown.load(std::memory_order_acquire))
                capture_regional_live(capture_window->phase,address,*resources);
        }
    }
    SetLastError(forwarded_error);
}

NativeNasWaterRetirement::Context retirement_context(
    const water_pami::Phase& phase, const NativeNasWaterLineage& lineage) noexcept
{
    return {phase, lineage.world + 0x18, lineage.physics_owner, lineage.physics_queue,
            phase.generation, GetCurrentThreadId()};
}

std::optional<RetirementObservation> observe_retirement() noexcept
{
    if (!installed.load(std::memory_order_acquire) || foreign_shutdown.load(std::memory_order_acquire)) {
        return std::nullopt;
    }
    const auto lineage = inspect_nas_water_observer_lineage(image, current_tls(), read_bytes, nullptr, profile->queue);
    const SceneLock lock;
    if (!lineage || !capture_window || *lineage != capture_window->lineage
        || !capture_window->collection.cell) {
        return std::nullopt;
    }
    return RetirementObservation{
        retirement_context(capture_window->phase, *lineage), capture_window->collection,
    };
}

bool retirement_current(const water_retirement::Lineage& expected,
                        const NativeNasWaterRetirement::Context& context) noexcept
{
    // Journal predicates run under the journal mutex. Recheck the selected
    // World and weak collection directly, without acquiring the capture lock.
    if (!retirement_observation || foreign_shutdown.load(std::memory_order_acquire)
        || !expected.collection || !retirement_observation->context.Same(context)
        || retirement_observation->context.observerThread != context.observerThread
        || context.observerThread != GetCurrentThreadId()) {
        return false;
    }
    const auto lineage = inspect_nas_water_observer_lineage(image, current_tls(), read_bytes, nullptr, profile->queue);
    return lineage && context.Same(retirement_context(context.phase, *lineage))
        && retirement_observation->collection.Collection(copy_bytes) == expected.collection;
}

bool removal_eligible(std::uintptr_t scene, std::uintptr_t collection, const water_pami::Phase& phase) noexcept
{
    if (!scene || !collection || !retirement_observation || !admit(water_pami::Action::Inspect, phase)) {
        return false;
    }
    const auto& context = retirement_observation->context;
    return phase.Same(context.phase) && retirement_current({context, scene, collection, scene}, context)
        && (pending_removal != Removal::original || source_current(scene, phase));
}

bool removal_guarded(std::uintptr_t scene, std::uintptr_t collection, const water_pami::Phase& phase) noexcept
{
    return removal_consumer
        && (pending_removal != Removal::original || resident_transition
            || static_cast<int>(choice.load(std::memory_order_acquire)) == stage.ice_mode())
        && removal_eligible(scene, collection, phase)
        && in_nas_water_removal_window(image, image + profile->removal.consumer_return,
                                       removal_consumer, collection, phase, read_bytes, nullptr, profile->removal);
}

struct NativeOwnerCall {
    void* collection;
    void* scene;
    DWORD incoming_error;
};

NativeNasWaterRetirement::Result forward_owner_call(void* opaque)
{
    const auto& call = *static_cast<NativeOwnerCall*>(opaque);
    SetLastError(call.incoming_error);
    const auto value = previous_owner_remove(call.collection, call.scene);
    return {value, GetLastError()};
}

std::uintptr_t owner_remove_entry(void* collection, void* scene)
{
    const auto error = GetLastError();
    const auto address = reinterpret_cast<std::uintptr_t>(scene);
    invalidate_regional_live(address,2);
    auto resident = address;
    if (resident) {
        resident_river_scene.compare_exchange_strong(resident, 0, std::memory_order_acq_rel);
    }
    if (address && captured_curtain.load(std::memory_order_acquire) == address) {
        const SceneLock lock;
        if (captured_curtain.load(std::memory_order_relaxed) == address)
            curtain_capture.removed(address);
    }
    if (address && captured_scene.load(std::memory_order_acquire) == address) {
        const SceneLock lock;
        if (capture_window && capture_window->capture_source
            && captured_scene.load(std::memory_order_relaxed) == address) {
            scene_capture.removed(address);
        }
    }
    auto* retirement = stage.original_retirement().tracks(address) ? &stage.original_retirement()
        : stage.solid_retirement().tracks(address) ? &stage.solid_retirement() : nullptr;
    const Observer observer(retirement != nullptr);
    NativeOwnerCall call{collection, scene, error};
    if (observer.admitted && retirement) {
        if (const auto observation = observe_retirement()) {
            const RetirementScope scope(*observation);
            const auto result = retirement->forward_owner(observation->context,
                reinterpret_cast<std::uintptr_t>(collection), address, forward_owner_call, &call);
            SetLastError(result.error);
            return result.value;
        }
    }
    SetLastError(error);
    return previous_owner_remove(collection, scene);
}

std::uintptr_t forward_cleanup(void* attachment, std::uintptr_t caller, Cleanup previous)
{
    const auto error = GetLastError();
    if (caller == image + profile->retirement.cleanup_return && NativeNasWaterRetirement::observing_cleanup()) {
        if (const auto observation = observe_retirement()) {
            const RetirementScope scope(*observation);
            NativeNasWaterRetirement::collect_cleanup(observation->context,
                reinterpret_cast<std::uintptr_t>(attachment), caller - image);
        }
    }
    SetLastError(error);
    return previous(attachment);
}

std::uintptr_t cold_cleanup_entry(void* attachment)
{
    return forward_cleanup(attachment, reinterpret_cast<std::uintptr_t>(_ReturnAddress()), previous_cold_cleanup);
}

std::uintptr_t summer_cleanup_entry(void* attachment)
{
    return forward_cleanup(attachment, reinterpret_cast<std::uintptr_t>(_ReturnAddress()), previous_summer_cleanup);
}

__declspec(noinline) void forward_observed_destroy(
    void* world, const std::uint64_t* tokens, std::uint32_t count, std::uint32_t category,
    const NativeNasWaterRetirement::Context& before, DWORD error)
{
    std::array<std::uint64_t, nas_water_retirement_token_limit> storage{};
    const auto batch = std::span{storage}.first(count);
    const auto copied = copy_nas_water_destroy_tokens(reinterpret_cast<std::uintptr_t>(tokens), batch, read_bytes, nullptr);
    SetLastError(error);
    previous_destroy_tokens(world, tokens, count, category);
    const auto forwarded_error = GetLastError();
    if (copied) {
        if (const auto after = observe_retirement()) {
            const auto receiver = reinterpret_cast<std::uintptr_t>(world);
            stage.original_retirement().destroyed(before, after->context, receiver, batch);
            stage.solid_retirement().destroyed(before, after->context, receiver, batch);
        }
    }
    SetLastError(forwarded_error);
}

void destroy_tokens_entry(void* world, const std::uint64_t* tokens, std::uint32_t count, std::uint32_t category)
{
    const auto error = GetLastError();
    const Observer observer(count && count <= nas_water_retirement_token_limit
        && (stage.original_retirement().tracking() || stage.solid_retirement().tracking()));
    if (observer.admitted) {
        if (const auto before = observe_retirement();
            before && before->context.world == reinterpret_cast<std::uintptr_t>(world)) {
            forward_observed_destroy(world, tokens, count, category, before->context, error);
            return;
        }
    }
    SetLastError(error);
    previous_destroy_tokens(world, tokens, count, category);
}

void refresh_scene(const CaptureWindow& window)
{
    {
        const SceneLock lock;
        if (!capture_window || !capture_window->phase.Same(window.phase)
            || !capture_window->capture_source || stage.original_retirement().attempted()
            || foreign_shutdown.load(std::memory_order_acquire)
            || scene_capture.refresh(window.phase, read_bytes, nullptr)
            != NativeNasWaterSceneCapture::State::invalidated) {
            return;
        }
        if (cycle != Cycle::idle) {
            // A naturally streamed removal cannot serve as our rollback
            // baseline. Retain any attempted native graph for pre-World drain.
            capture_window->capture_source = false;
            cycle = Cycle::stopped;
            pending_removal = Removal::none;
            return;
        }
        capture_window.reset();
        authored_scene_cover.set_phase(std::nullopt);
        captured_scene.store(0, std::memory_order_release);
    }
    // Native destruction can call back into Scene teardown. The closed window
    // keeps workers off the slot while this main-queue call runs without the lock.
    const auto current = current_lineage(window.phase.thread);
    if (current && *current == window.lineage
        && !foreign_shutdown.load(std::memory_order_acquire)
        && stage.release(window.phase, read_bytes, nullptr)
        && scene_capture.release(window.phase)) {
        // A refusal belongs to the Scene that was kept after rollback.
        rolled_back_choice.store(WaterChoice::unchanged, std::memory_order_release);
        set_capture_window(window);
    } else {
        donors.close();
    }
}

bool release_curtain(const water_pami::Phase& phase)
{
    constexpr std::uintptr_t releasing = 1;
    std::uintptr_t previous = 0;
    {
        const SceneLock lock;
        previous = captured_curtain.exchange(releasing, std::memory_order_acq_rel);
    }
    // The native destructor can reenter scene callbacks. Pause capture while
    // it runs and exclude callbacks that observed the previous address.
    const bool released = curtain_capture.release(phase);
    captured_curtain.store(released ? 0 : previous, std::memory_order_release);
    return released;
}

bool curtain_source_current(std::uintptr_t scene, const water_pami::Phase& phase)
{
    if (!admit(water_pami::Action::Inspect, phase)) return false;
    const SceneLock lock;
    if (!capture_window || !capture_window->phase.Same(phase)
        || curtain_capture.refresh(phase, read_bytes, nullptr) != NativeNasWaterSceneCapture::State::ready)
        return false;
    const auto* source = curtain_capture.ready_curtain(phase);
    return source && source->scene == scene;
}

std::optional<NativeNasCurtainCreation::Result> curtain_variant(
    const CurtainSession& session, unsigned variant, const water_pami::Phase& phase)
{
    const auto& slot = session.replacements[variant];
    return slot && slot->added ? slot->creation.active_scene(phase, read_bytes, nullptr) : std::nullopt;
}

std::optional<NativeNasCurtainInstance> inspect_curtain_variant(const CurtainSession& session,
    NasCurtainLayer layer, const water_pami::Phase& phase, std::uintptr_t* component = nullptr)
{
    const auto variant = static_cast<unsigned>(layer) - 1;
    const auto live = curtain_variant(session, variant, phase);
    if (!live || live->collection != session.collection) return {};
    if (component) *component = live->effect;
    return read_nas_curtain_instance(image, live->scene, live->effect, live->collection,
        nas_curtain_effect_references[variant], read_bytes, nullptr, curtain_profile->scene);
}

void park_curtain_variants(CurtainSession& session, const water_pami::Phase& phase)
{
    if (!set_curtain_enabled || !admit(water_pami::Action::Inspect, phase)) return;
    const auto observe = [&](NasCurtainLayer layer) { return inspect_curtain_variant(session, layer, phase); };
    const auto stop = [&](NasCurtainLayer layer, const NativeNasCurtainInstance& initial, bool enabled) {
        std::uintptr_t effect = 0;
        if (enabled || inspect_curtain_variant(session, layer, phase, &effect) != initial || !effect
            || !admit(water_pami::Action::Inspect, phase)) return false;
        const std::uint8_t disabled = 0;
        set_curtain_enabled(reinterpret_cast<void*>(effect), &disabled);
        return true;
    };
    for (const auto layer : {NasCurtainLayer::flowing, NasCurtainLayer::frozen})
        session.visibility.park(layer, observe, stop);
}

std::uintptr_t curtain_source_collection(const NativeNasCurtainScene& source, const water_pami::Phase& phase)
{
    if (!curtain_source_current(source.scene, phase)) return 0;
    std::uintptr_t cell = 0, header = 0, confirmed = 0;
    if (!copy_bytes(&cell, source.scene + 0x78, sizeof(cell)) || !cell
        || !copy_bytes(&header, cell + 8, sizeof(header))) return 0;
    const water_scene_graph::Owner::Observation owner{cell, header, image + profile->types.collection};
    const auto collection = owner.Collection(copy_bytes);
    return collection && curtain_source_current(source.scene, phase)
        && copy_bytes(&confirmed, source.scene + 0x78, sizeof(confirmed)) && confirmed == cell ? collection : 0;
}

bool recycle_retired_curtain_variants(CurtainSession& session, const water_pami::Phase& phase)
{
    if (!admit(water_pami::Action::Release, phase)) return false;
    bool recycled = false;
    for (unsigned variant = 0; variant < session.replacements.size(); ++variant) {
        auto& slot = session.replacements[variant];
        if (slot && slot->creation.release_after_streaming(phase, read_bytes, nullptr)) {
            session.visibility.clear_layer(static_cast<NasCurtainLayer>(variant + 1));
            slot.reset();
            recycled = true;
        }
    }
    return recycled;
}

void retire_streamed_curtains(const water_pami::Phase& phase)
{
    if (!curtain_session || !curtain_session->source_retired) return;
    auto& session = *curtain_session;
    recycle_retired_curtain_variants(session, phase);
    // A new collection may now create its own pair. Keep any ambiguous or
    // still-owned variant parked until it retires or the World drains.
    if (!session.replacements[0] && !session.replacements[1]) curtain_session.reset();
}

void advance_curtain_ripples(CurtainSession& session, const NativeNasCurtainScene& source,
    const water_pami::Phase& phase, const NasWaterResources& catalog, bool frozen)
{
    // A ripple may respawn or become ready while the curtain stays loaded.
    // Recheck settled cold emitters occasionally without scanning every tick.
    constexpr ULONGLONG rescan_interval_ms = 250;
    const auto now = GetTickCount64();
    if (frozen && session.ripple_cold_observed_at && now - *session.ripple_cold_observed_at < rescan_interval_ms)
        return;
    auto& lip = lip_playback.for_collection(phase, session.collection);
    if (!frozen && std::none_of(lip.begin(), lip.end(),
                               [](const auto& playback) { return playback.has_stop(); })) return;
    const auto ripples = read_nas_curtain_ripples(image, source, session.collection, read_bytes, nullptr,
                                               curtain_profile->scene);
    if (!ripples || !curtain_source_current(source.scene, phase)) return;

    constexpr std::array resumed_flags{NasWaterResources::curtain_ripple_412_resumed,
                                        NasWaterResources::curtain_ripple_465_resumed};
    unsigned resumed = 0;
    bool applied = true;
    for (std::size_t i = 0; i < ripples->size(); ++i) {
        auto& playback = lip[i];
        if (!frozen && !playback.has_stop()) continue;
        const auto observe = [&]() -> std::optional<NativeNasCurtainInstance> {
            if (curtain_source_collection(source, phase) != session.collection) return {};
            return read_nas_curtain_ripple_instance(image, source, session.collection, *ripples, i, read_bytes, nullptr,
                                                   curtain_profile->scene);
        };
        const auto set = [&](const NativeNasCurtainInstance& initial, bool enabled) {
            if (catalog.requested_curtain_frozen() != frozen || observe() != initial
                || catalog.requested_curtain_frozen() != frozen || !admit(water_pami::Action::Inspect, phase))
                return false;
            const std::uint8_t value = enabled ? 1 : 0;
            set_curtain_enabled(reinterpret_cast<void*>((*ripples)[i].effect), &value);
            return true;
        };
        const auto instance = observe();
        const bool restored = !frozen && instance && playback.restore_ready(*instance);
        if (!instance || !playback.reconcile_owned(*instance, frozen, observe, set)) {
            applied = false;
        } else if (restored) {
            resumed |= resumed_flags[i];
        }
    }
    if (frozen && applied && catalog.requested_curtain_frozen() == frozen) {
        session.ripple_cold_observed_at = now;
        catalog.observe_scene(NasWaterResources::curtain_ripples_inactive);
    } else if (resumed && catalog.requested_curtain_frozen() == frozen) {
        catalog.observe_scene(resumed);
    }
}

void advance_curtain(const CaptureWindow& window, const NasWaterResources& catalog,
                     const NativeNasCurtainScene& source, const water_scene_lease::Lease& lease)
{
    const auto& phase = window.phase;
    std::array<std::uint64_t, 27> trace_values{phase.manager,phase.generation,phase.thread,source.scene,source.effect};
    trace_values[24] = window.lineage.world; trace_values[25] = window.lineage.physics_owner;
    trace_values[26] = window.lineage.physics_queue;
    nas_diagnostics::Scope trace{nas_diagnostics::Kind::curtain,1,trace_values};
    if (!set_curtain_enabled || !curtain_creation_api.create) return;
    trace.code = 2;
    const auto requested = catalog.requested_curtain_frozen();
    if (!requested) return;
    trace_values[6] = *requested; trace_values[7] = static_cast<std::uint64_t>(catalog.observed_curtain_state());
    trace_values[8] = catalog.startup_requests();
    if (catalog.observed_curtain_state() < 0) catalog.observe_curtain_state(0);
    trace.code = 3;
    const auto collection = curtain_source_collection(source, phase);
    trace_values[5] = collection;
    if (!collection) return;
    if (!(catalog.startup_requests() & NasWaterResources::curtain_ripples_owned)) {
        const auto ripples = read_nas_curtain_ripples(image, source, collection, read_bytes, nullptr,
                                                   curtain_profile->scene);
        if (ripples && std::all_of(ripples->begin(), ripples->end(), [](const auto& slot) { return slot.effect != 0; })
            && curtain_source_current(source.scene, phase)) {
            catalog.observe_scene(NasWaterResources::curtain_ripples_owned);
        }
    }
    if (!curtain_session) {
        trace.code = 4;
        curtain_session.reset(new (std::nothrow) CurtainSession);
        if (!curtain_session) return;
        curtain_session->source = source.scene;
        curtain_session->collection = collection;
    }
    auto& session = *curtain_session;
    trace.code = 5;
    trace_values[11] = session.source_retired;
    if (session.collection != collection || (!session.source_retired && session.source != source.scene)) return;
    if (session.source_retired) {
        // Reuse only still-owned private Scenes from this exact collection.
        // A new collection needs its own qualified retirement sequence.
        for (unsigned variant = 0; variant < session.replacements.size(); ++variant) {
            if (!session.replacements[variant]) continue;
            const auto live = curtain_variant(session, variant, phase);
            if (!live || live->collection != collection) { trace.code = 6; return; }
        }
        session.source = source.scene;
        session.source_retired = false;
    }
    const auto seen = catalog.startup_requests();
    const bool need_spray = !(seen & NasWaterResources::curtain_spray_meshes_observed);
    const bool need_contact = &curtain_profile->scene == &nas_curtain_27031466_scene
        && !(seen & NasWaterResources::curtain_west_contact_observed);
    if (need_spray || need_contact) {
        const auto now = GetTickCount64();
        if (!session.curtain_mesh_scan_at || now - *session.curtain_mesh_scan_at >= 1000) {
            session.curtain_mesh_scan_at = now;
            unsigned observed = 0;
            if (need_spray && observe_nas_curtain_spray_meshes(image, source, collection, read_bytes, nullptr,
                                                             curtain_profile->scene)) {
                observed |= NasWaterResources::curtain_spray_meshes_observed;
            }
            if (need_contact && observe_nas_west_curtain_contact_meshes(image, source, collection, read_bytes,
                                                                     nullptr, curtain_profile->scene)) {
                observed |= NasWaterResources::curtain_west_contact_observed;
            }
            if (observed && curtain_source_collection(source, phase) == collection) {
                catalog.observe_scene(observed);
            }
        }
    }
    if (!*requested) session.ripple_cold_observed_at.reset();
    const unsigned variant = *requested ? 1u : 0u;
    const auto chosen = *requested ? NasCurtainLayer::frozen : NasCurtainLayer::flowing;
    auto& slot = session.replacements[variant];
    const auto observe = [&](NasCurtainLayer layer, std::uintptr_t* component = nullptr) -> std::optional<NativeNasCurtainInstance> {
        const auto copied = [&](std::optional<NativeNasCurtainInstance> value) {
            if (layer == NasCurtainLayer::original || layer == chosen) {
                const auto base = layer == NasCurtainLayer::original ? 12u : 17u;
                trace_values[base] = value ? value->instance : 0;
                trace_values[base + 1] = value ? value->resource : 0;
                trace_values[base + 2] = value ? value->flags : 0;
                trace_values[base + 3] = value ? value->identity : 0;
                trace_values[base + 4] = value ? 4u | static_cast<unsigned>(value->enabled)
                    | (static_cast<unsigned>(value->usable) << 1) : 0;
            }
            return value;
        };
        if (!curtain_source_current(source.scene, phase)) return {};
        if (layer == NasCurtainLayer::original) {
            if (curtain_source_collection(source, phase) != session.collection) return {};
            if (component) *component = source.effect;
            return copied(read_nas_curtain_instance(image, source.scene, source.effect, session.collection, {}, read_bytes,
                                             nullptr, curtain_profile->scene));
        }
        return copied(inspect_curtain_variant(session, layer, phase, component));
    };
    const auto set = [&](NasCurtainLayer layer, const NativeNasCurtainInstance& initial, bool enabled) {
        if (catalog.requested_curtain_frozen() != requested) return false;
        if (!enabled) {
            const auto selected = observe(chosen);
            if (!selected || !selected->usable) return false;
        }
        std::uintptr_t effect = 0;
        if (observe(layer, &effect) != initial || !effect || catalog.requested_curtain_frozen() != requested)
            return false;
        const std::uint8_t value = enabled ? 1 : 0;
        set_curtain_enabled(reinterpret_cast<void*>(effect), &value);
        return true;
    };
    if (!slot) {
        trace.code = 7;
        if (!session.visibility.ready_for_replacement(chosen, observe, set)) return;
        auto& prefab = curtain_prefabs[variant];
        trace.code = 8;
        if (!prefab.borrow_ready(phase, *requested, image + curtain_profile->prefab_type)
            || catalog.requested_curtain_frozen() != requested) return;
        trace.code = 9;
        slot.reset(new (std::nothrow) CurtainReplacement);
        if (!slot) return;
        slot->added = slot->creation.submit(curtain_creation_api, phase, source, lease, prefab,
                                           *requested, read_bytes, nullptr);
        trace.code = 10;
        if (!slot->added && slot->creation.can_discard_unstarted()) slot.reset();
    }
    trace_values[9] = slot != nullptr; trace_values[10] = slot && slot->added;
    trace_values[22] = session.replacements[0] && session.replacements[0]->added;
    trace_values[23] = session.replacements[1] && session.replacements[1]->added;
    if (!slot || !slot->added) {
        trace.code = 11;
        if (slot && recycle_retired_curtain_variants(session, phase))
            catalog.observe_curtain_state(0);
        return;
    }
    const std::array exists{true, session.replacements[0] && session.replacements[0]->added,
                           session.replacements[1] && session.replacements[1]->added};
    if (session.visibility.advance(chosen, exists, observe, set) && catalog.requested_curtain_frozen() == requested) {
        trace.code = 13;
        catalog.observe_curtain_state(*requested ? 2 : 1);
        advance_curtain_ripples(session, source, phase, catalog, *requested);
    } else if (recycle_retired_curtain_variants(session, phase)) {
        trace.code = 12;
        catalog.observe_curtain_state(0);
    } else trace.code = 12;
}

void refresh_curtain(const CaptureWindow& window, const NasWaterResources& catalog)
{
    using State = NativeNasWaterSceneCapture::State;
    State state;
    std::optional<NativeNasCurtainScene> source;
    const water_scene_lease::Lease* lease = nullptr;
    {
        const SceneLock lock;
        state = curtain_capture.refresh(window.phase, read_bytes, nullptr);
        if (const auto* current = curtain_capture.ready_curtain(window.phase)) {
            source = *current;
            lease = curtain_capture.ready_lease(window.phase);
            catalog.observe_scene(NasWaterResources::curtain_owned);
        }
    }
    if (state == State::invalidated && admit(water_pami::Action::Release, window.phase)) {
        catalog.observe_curtain_state(-1);
        if (curtain_session) {
            curtain_session->source_retired = true;
            curtain_session->visibility.clear_layer(NasCurtainLayer::original);
            curtain_session->ripple_cold_observed_at.reset();
            park_curtain_variants(*curtain_session, window.phase);
        }
        release_curtain(window.phase);
        retire_streamed_curtains(window.phase);
        return;
    }
    if (curtain_session && curtain_session->source_retired) {
        park_curtain_variants(*curtain_session, window.phase);
        retire_streamed_curtains(window.phase);
    }
    if (!source || !lease || !curtain_prefab_api.type) return;
    for (std::size_t variant = 0; variant < curtain_prefabs.size(); ++variant) {
        auto& prefab = curtain_prefabs[variant];
        if (prefab.prepare(curtain_prefab_api, window.phase, variant != 0) && prefab.advance(window.phase))
            catalog.observe_scene(variant ? NasWaterResources::curtain_frozen_ready : NasWaterResources::curtain_flowing_ready);
    }
    advance_curtain(window, catalog, *source, *lease);
}

bool release_streamed_resident(const CaptureWindow& window)
{
    if (!active_river || !active_river->phase.Same(window.phase) || cycle != Cycle::idle
        || resident_river_scene.load(std::memory_order_acquire)
        || observers.load(std::memory_order_acquire)
        || !admit(water_pami::Action::Release, window.phase)) return false;
    const auto scene = active_river->lease.Scene(window.phase, copy_bytes);
    std::uintptr_t cell = 0;
    // The captured removal must have relinquished the live collection.
    if (scene && (!copy_bytes(&cell, scene + 0x78, sizeof(cell)) || cell)) return false;
    if (!stage.release(window.phase, read_bytes, nullptr) || !active_river->lease.Release(window.phase))
        return false;
    active_river->scene = {};
    active_river = nullptr;
    rolled_back_choice.store(WaterChoice::unchanged, std::memory_order_release);
    const SceneLock lock;
    if (capture_window && capture_window->phase.Same(window.phase)) {
        authored_scene_cover.publish(window.phase, std::nullopt);
        capture_window->capture_source = true;
    }
    return true;
}

void diagnose_source(const CaptureWindow& window, const ReadySource& source,
                     const NativeNasWaterResourcePair& pair, IceCover cover)
{
    static std::uintptr_t previous_scene = 0;
    static std::uint64_t previous_generation = 0, previous_tick = 0;
    static int previous_cover = -1;
    const auto now = GetTickCount64();
    const auto mode = static_cast<int>(cover);
    if (previous_scene == source.scene.scene && previous_generation == window.phase.generation
        && previous_cover == mode && now >= previous_tick && now - previous_tick < 5000) return;
    if (!source.lease || !source_current(source.scene.scene, window.phase)) return;
    std::uintptr_t cell = 0, header = 0, confirmed = 0;
    if (!copy_bytes(&cell, source.scene.scene + 0x78, sizeof(cell)) || !cell
        || !copy_bytes(&header, cell + 8, sizeof(header))) return;
    const water_scene_graph::Owner::Observation owner{cell,header,image + profile->types.collection};
    const auto collection = owner.Collection(copy_bytes);
    if (!collection || !source_current(source.scene.scene, window.phase)
        || !copy_bytes(&confirmed, source.scene.scene + 0x78, sizeof(confirmed)) || confirmed != cell) return;
    const auto parent = active_river ? active_river->identity.parent_path : nas_water_original_path;
    const NativeNasWaterCollisionTarget target{image,source.scene.scene,source.scene.mesh,collection,parent,pair,profile->types};
    const auto evidence = mode >= 2 ? inspect_nas_water_solid_collision(target,read_bytes,nullptr)
                                   : inspect_nas_water_fluid_collision(target,read_bytes,nullptr);
    if (!source_current(source.scene.scene, window.phase)
        || read_nas_water_resource_pair(image,source.scene.mesh,read_bytes,nullptr,profile->types) != pair) return;
    record_nas_water_collision_evidence(evidence,
        {window.phase.manager,window.phase.generation,window.phase.thread,static_cast<std::uint64_t>(mode)},true);
    previous_scene = source.scene.scene; previous_generation = window.phase.generation;
    previous_tick = now; previous_cover = mode;
}

void diagnose_river(const CaptureWindow& window, const NasWaterResources& catalog)
{
    const auto receipt = stage.registration().receipt();
    const auto wanted = catalog.requested_river_cover();
    const std::array<std::uint64_t, 24> values{window.phase.manager,window.phase.generation,window.phase.thread,
        window.lineage.world,window.lineage.physics_owner,window.lineage.physics_queue,
        wanted ? static_cast<std::uint64_t>(*wanted) : UINT64_MAX,
        static_cast<std::uint64_t>(applied_choice.load()),static_cast<std::uint64_t>(choice.load()),
        static_cast<std::uint64_t>(rolled_back_choice.load()),static_cast<std::uint64_t>(cycle.load()),
        static_cast<std::uint64_t>(stage.ice_mode()),receipt.scene,receipt.factory_attempted,receipt.factory_returned_scene,
        static_cast<std::uint64_t>(receipt.add),receipt.initialization_completed,
        active_river ? active_river->scene.scene : 0,active_river ? active_river->scene.mesh : 0,
        active_river ? active_river->identity.resources.parent : 0,active_river ? active_river->identity.resources.child : 0,
        resident_transition,static_cast<std::uint64_t>(pending_removal),active_river ? active_river->collection : 0};
    nas_diagnostics::emit(nas_diagnostics::Kind::river,static_cast<std::uint16_t>(cycle.load()),values);
}

void refresh_authored_river(const CaptureWindow& window, const NasWaterResources& catalog)
{
    // Keep the last committed cover visible to the Almanac and anglers until
    // destruction and handoff establish the replacement's ownership.
    if (cycle == Cycle::retiring_original) return;
    if (active_river && !release_streamed_resident(window)) {
        const auto actual = resident_current(*active_river, window.phase)
            ? std::optional{active_river->identity.cover} : std::nullopt;
        publish_authored_cover(window.phase, actual);
        return;
    }
    refresh_scene(window);
    std::optional<IceCover> actual;
    if (const auto source = ready_source(window.phase)) {
        record_nas_resident_witness(NasResidentWitness::river_ready);
        const auto pair = read_nas_water_resource_pair(image, source->scene.mesh, read_bytes, nullptr, profile->types);
        if (pair) {
            std::array<water_pami::Family, NasWaterResources::mode_count> families;
            for (std::size_t i = 0; i < families.size(); ++i)
                families[i] = *catalog.pami_family(static_cast<int>(i));
            const auto mode = read_nas_water_resident_cover(image, source->scene, *pair, families,
                                                            read_bytes, nullptr, profile->types);
            if (mode && current_nas_water_resources() == &catalog && source_current(source->scene.scene, window.phase)) {
                actual = mode;
                diagnose_source(window,*source,*pair,*mode);
            }
        }
    }
    publish_authored_cover(window.phase, actual);
}

void release_retired_source(const water_pami::Phase& phase)
{
    {
        const SceneLock lock;
        if (!capture_window || !capture_window->phase.Same(phase)) {
            return;
        }
        capture_window->capture_source = false;
        captured_scene.store(0, std::memory_order_release);
    }
    // Keep publishing the collection and World for the liquid graph and its
    // completion callbacks, even though the original Scene has retired.
    scene_capture.release(phase);
}

void advance_authored_river(const CaptureWindow& window, const NasWaterResources& catalog)
{
    using Add = NativeNasWaterRegistration::Add;
    using State = NativeNasWaterStage::State;
    const auto& phase = window.phase;
    const auto wanted = catalog.requested_river_cover();
    pending_removal = Removal::none;

    if (cycle == Cycle::idle) {
        const auto actual = authored_scene_cover.observation().cover;
        if (!actual) return;
        const auto last_refusal = rolled_back_choice.load(std::memory_order_relaxed);
        if (wanted && last_refusal != WaterChoice::unchanged) {
            if (static_cast<WaterChoice>(*wanted) == last_refusal) return;
            rolled_back_choice.store(WaterChoice::unchanged, std::memory_order_release);
        }
        // Returning to the resident cover, or losing a qualified selection,
        // abandons a graph prepared during an earlier update.
        const auto pending = actual == wanted ? std::nullopt : wanted;
        if (!pending && stage.ice_mode() == -1) return;
        const auto source = ready_source(phase);
        if (!source || !source_current(source->scene.scene, phase)) return;
        if (!stage.release_unselected_graph(phase, pending, read_bytes, nullptr)) {
            cycle = Cycle::stopped;
            return;
        }
        if (!pending) return;
        const auto* target = catalog.pami_family(static_cast<int>(*pending));
        if (!target) return;
        donors.prepare(api, *catalog.pami_family(0), *target);
        const auto* donor = donors.surface_donor(phase, target->mode);
        if (!donor || !donor->Ready(phase, *target)) return;
        const auto pair = read_nas_water_resource_pair(image, source->scene.mesh, read_bytes, nullptr, profile->types);
        if (!pair) return;
        const NativeNasWaterStage::Resident identity{*actual,
            active_river ? active_river->identity.parent_path : nas_water_original_path, *pair};
        const auto prepared = stage.prepare(stage_api, phase, source->scene, *source->lease, *donor, *target,
                                            read_bytes, nullptr, &identity);
        if (prepared == State::refused) cycle = Cycle::stopped;
        if (prepared != State::staged) return;
        const auto witness = stage.observe_collection(phase, read_bytes, nullptr);
        if (!witness.cell || catalog.requested_river_cover() != pending) return;
        if (stage.submit(phase, *target, read_bytes, nullptr) || stage.registration().receipt().factory_attempted) {
            const SceneLock lock;
            if (capture_window && capture_window->phase.Same(phase)) {
                capture_window->collection = witness;
            }
            resident_transition = true;
            cycle = Cycle::registering_ice;
        }
        return;
    }

    const auto observation = observe_retirement();
    if (!observation || !observation->context.phase.Same(phase)) return;
    const RetirementScope scope(*observation);
    const auto& context = observation->context;
    const auto* target = catalog.pami_family(stage.ice_mode());
    const auto* donor = target ? donors.surface_donor(phase, target->mode) : nullptr;
    if (!target || !donor) return;

    // Once a native registration is in flight, settle its guarded transaction.
    // A newer menu choice is applied from that resident on the next pass.
    if (cycle == Cycle::registering_ice) {
        const auto source = ready_source(phase);
        if (!source) return;
        const auto receipt = stage.registration().receipt();
        if (receipt.add != Add::accepted || !receipt.factory_returned_scene) {
            cycle = Cycle::canceling_ice;
        } else if (stage.prepare_original_retirement(retirement_api, context, *source->lease, *donor, *target,
                                                     read_bytes, nullptr)) {
            pending_removal = Removal::original;
        }
    } else if (cycle == Cycle::canceling_ice) {
        const auto source = ready_source(phase);
        if (!source) return;
        if (stage.discard_detached_solid(phase, *source->lease, read_bytes, nullptr)
            || stage.finish_solid_retirement(context)) {
            if (observers.load(std::memory_order_acquire)) return;
            if (!stage.rearm_resident_after_rollback(context, *source->lease, read_bytes, nullptr)) {
                cycle = Cycle::stopped;
                return;
            }
            {
                const SceneLock lock;
                if (capture_window && capture_window->phase.Same(phase)) capture_window->collection = {};
            }
            resident_transition = false;
            // A later selection may retry from the preserved river. Keep this
            // exact rejected mode on hold so the same save cannot loop each frame.
            rolled_back_choice.store(static_cast<WaterChoice>(target->mode), std::memory_order_release);
            cycle = Cycle::idle;
        } else if (stage.prepare_solid_rollback(retirement_api, context, *source->lease, read_bytes, nullptr)) {
            pending_removal = Removal::rollback;
        }
    } else if (cycle == Cycle::retiring_original && stage.finish_original_retirement(context)
        && stage.ice_readiness(phase, *donor, *target, read_bytes, nullptr).gate == NativeNasWaterCollisionGate::ready) {
        auto& next = (&resident_rivers[0] == active_river) ? resident_rivers[1] : resident_rivers[0];
        next.phase = phase;
        next.collection = observation->collection.Collection(copy_bytes);
        if (!next.collection) return;
        {
            const SceneLock lock;
            if (!capture_window || !capture_window->phase.Same(phase)) return;
            capture_window->collection = {};
            capture_window->capture_source = false;
        }
        if (!stage.adopt_replacement(context, *donor, *target, next.lease, next.scene, next.identity,
                                                        read_bytes, nullptr)) {
            cycle = Cycle::stopped;
            return;
        }
        auto* previous = active_river;
        active_river = &next;
        resident_river_scene.store(next.scene.scene, std::memory_order_release);
        if (previous) {
            if (!previous->lease.Release(phase)) {
                cycle = Cycle::stopped;
                return;
            }
            previous->scene = {};
        } else {
            release_retired_source(phase);
        }
        resident_transition = false;
        if (resident_current(next, phase)) {
            publish_authored_cover(phase, next.identity.cover);
            cycle = Cycle::idle;
        } else {
            cycle = Cycle::stopped;
        }
    }
}

void advance_cycle(const CaptureWindow& window, const water_pami::Owner& donor,
                   const water_pami::Family& family)
{
    using Add = NativeNasWaterRegistration::Add;
    using Gate = NativeNasWaterCollisionGate;
    const auto requested = choice.load(std::memory_order_acquire);
    const auto staged_choice = static_cast<WaterChoice>(family.mode);
    const auto& phase = window.phase;
    pending_removal = Removal::none;

    if (cycle == Cycle::idle) {
        if (requested != staged_choice) {
            return;
        }
        const auto source = ready_source(phase);
        if (!source) {
            freeze_preparation.store(FreezePreparation::source, std::memory_order_relaxed);
            return;
        }
        if (!donor.Ready(phase, family)) {
            freeze_preparation.store(FreezePreparation::donor, std::memory_order_relaxed);
            return;
        }
        freeze_preparation.store(FreezePreparation::stage, std::memory_order_relaxed);
        const auto prepared = stage.prepare(stage_api, phase, source->scene, *source->lease, donor, family,
                                            read_bytes, nullptr);
        if (prepared == NativeNasWaterStage::State::refused) {
            cycle = Cycle::stopped;
        }
        if (prepared != NativeNasWaterStage::State::staged) {
            return;
        }
        freeze_preparation.store(FreezePreparation::submission, std::memory_order_relaxed);
        const auto witness = stage.observe_collection(phase, read_bytes, nullptr);
        if (!witness.cell || choice.load(std::memory_order_acquire) != staged_choice) {
            return;
        }
        if (stage.submit(phase, family, read_bytes, nullptr) || stage.registration().receipt().factory_attempted) {
            const SceneLock lock;
            if (capture_window && capture_window->phase.Same(phase)) {
                capture_window->collection = witness;
            }
            cycle = Cycle::registering_ice;
        }
        return;
    }

    const auto observation = observe_retirement();
    if (!observation || !observation->context.phase.Same(phase)) {
        return;
    }
    const RetirementScope scope(*observation);
    const auto& context = observation->context;

    switch (cycle.load(std::memory_order_relaxed)) {
    case Cycle::registering_ice: {
        const auto source = ready_source(phase);
        const auto receipt = stage.registration().receipt();
        if (!source) {
            break;
        }
        if (requested != staged_choice || receipt.add != Add::accepted || !receipt.factory_returned_scene) {
            cycle = Cycle::canceling_ice;
        } else if (stage.prepare_original_retirement(retirement_api, context, *source->lease, donor, family,
                                                     read_bytes, nullptr)) {
            pending_removal = Removal::original;
        }
        break;
    }
    case Cycle::canceling_ice: {
        const auto source = ready_source(phase);
        if (!source) {
            break;
        }
        if (stage.discard_detached_solid(phase, *source->lease, read_bytes, nullptr)
            || stage.finish_solid_retirement(context)) {
            cycle = Cycle::canceled;
        } else if (stage.prepare_solid_rollback(retirement_api, context, *source->lease, read_bytes, nullptr)) {
            pending_removal = Removal::rollback;
        }
        break;
    }
    case Cycle::retiring_original:
        if (stage.finish_original_retirement(context)
            && stage.ice_readiness(phase, donor, family, read_bytes, nullptr).gate == Gate::ready) {
            release_retired_source(phase);
            applied_choice.store(staged_choice, std::memory_order_relaxed);
            cycle = Cycle::frozen;
        }
        break;
    case Cycle::frozen:
        if (requested == WaterChoice::off && stage.prepare_liquid(phase, read_bytes, nullptr)
            && (stage.submit_liquid(phase, read_bytes, nullptr)
                || stage.liquid_registration().receipt().factory_attempted)) {
            cycle = Cycle::registering_liquid;
        }
        break;
    case Cycle::registering_liquid:
        if (const auto receipt = stage.liquid_registration().receipt();
            receipt.add != Add::accepted || !receipt.factory_returned_scene) {
            cycle = Cycle::stopped;
        } else if (stage.prepare_solid_retirement(retirement_api, context, read_bytes, nullptr)) {
            pending_removal = Removal::solid;
        }
        break;
    case Cycle::retiring_ice:
        if (stage.finish_solid_retirement(context)
            && stage.liquid_readiness(phase, read_bytes, nullptr).gate == Gate::ready) {
            cycle = Cycle::thawed;
        }
        break;
    case Cycle::idle:
    case Cycle::canceled:
    case Cycle::thawed:
    case Cycle::stopped:
        break;
    }
}

void consume_removal(std::uintptr_t consumer, std::uintptr_t caller)
{
    const auto thread = GetCurrentThreadId();
    if (!installed.load(std::memory_order_acquire) || !enable_changes || inside || guarded_depth != 1
        || caller != image + profile->removal.consumer_return || !is_main(thread)
        || pending_removal == Removal::none) {
        return;
    }
    const auto lineage = current_lineage(thread);
    const auto observation = observe_retirement();
    const auto* resources = current_nas_water_resources();
    if (!lineage || !observation || !resources) {
        return;
    }
    const auto& context = observation->context;
    const auto collection = observation->collection.Collection(copy_bytes);
    const NativeNasWaterOwner owner{context.phase.manager, thread, *lineage};
    if (!in_nas_water_removal_window(image, caller, consumer, collection, context.phase,
                                     read_bytes, nullptr, profile->removal)
        || !donors.enter_guarded(owner, context.phase)) {
        return;
    }

    const OwnerScope owner_scope(owner);
    const RetirementScope observation_scope(*observation);
    struct GuardedRemoval {
        explicit GuardedRemoval(std::uintptr_t address) noexcept { removal_consumer = address; }
        ~GuardedRemoval() { removal_consumer = 0; }
    };
    const GuardedRemoval guard(consumer);
    const auto source = ready_source(context.phase);
    if (pending_removal == Removal::original && source) {
        const auto mode = stage.ice_mode();
        const auto* donor = donors.surface_donor(context.phase, mode);
        const auto* family = resources->pami_family(mode);
        if (donor && family && stage.submit_original_retirement(context, *source->lease, *donor,
                *family, read_bytes, nullptr)) {
            cycle = Cycle::retiring_original;
            pending_removal = Removal::none;
        }
    } else if (pending_removal == Removal::solid) {
        if (stage.submit_solid_retirement(context, read_bytes, nullptr)) {
            cycle = Cycle::retiring_ice;
            pending_removal = Removal::none;
        }
    } else if (pending_removal == Removal::rollback && source
               && stage.submit_solid_rollback(context, *source->lease, read_bytes, nullptr)) {
        pending_removal = Removal::none;
    }
}

std::uintptr_t guarded_consumer_entry(void* context, float first, float second)
{
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    const auto incoming_error = GetLastError();
    const Callback callback(guarded_depth);
    SetLastError(incoming_error);
    const auto result = previous_guarded_consumer(context, first, second);
    const auto error = GetLastError();
    try {
        consume_removal(reinterpret_cast<std::uintptr_t>(context), caller);
    } catch (...) {
        // Never dispatch a second native removal after an uncertain attempt.
        if (is_main(GetCurrentThreadId())) {
            cycle = Cycle::stopped;
            pending_removal = Removal::none;
        }
    }
    SetLastError(error);
    return result;
}

void queue_entry(void* manager)
{
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    const auto error = GetLastError();
    Callback callback;
    const auto thread = GetCurrentThreadId();
    const bool native_update = installed.load(std::memory_order_acquire) && callback_depth == 1
        && caller == image + profile->queue.queue_return && !foreign_shutdown.load(std::memory_order_acquire);
    const bool eligible = native_update && is_main(thread);
    record_nas_resident_witness(NasResidentWitness::queue_hook);
    if (native_update) record_nas_resident_witness(NasResidentWitness::queue_caller);
    if (eligible) record_nas_resident_witness(NasResidentWitness::queue_thread);
    // The climate map can be requested before a river World has appeared.
    const auto reader = eligible ? advance_nas_water_reader() : NasWaterReaderProgress::refused;
    const auto* catalog = reader == NasWaterReaderProgress::ready ? published_climate_catalog() : nullptr;
    const bool authored = catalog
        && (catalog->selects_river_on_request() || catalog->startup_ice_mode() || catalog->startup_ice_from_climate());
    const bool resident_curtain = authored && curtain_profile
        && catalog->selects_river_on_request() && catalog->has_resident_curtains();
    const bool resident_river = authored && catalog->selects_river_on_request() && authored_scene_supported;
    if (authored && !resident_curtain && !resident_river) {
        queue_progress.store(QueueProgress::entered, std::memory_order_relaxed);
        SetLastError(error);
        previous_queue(manager);
        return;
    }
    const auto before = eligible ? current_lineage(thread) : std::nullopt;
    if (native_update && !before) {
        queue_progress.store(eligible ? QueueProgress::no_world : QueueProgress::foreign_thread,
                             std::memory_order_relaxed);
    }
    const auto owner = reinterpret_cast<std::uintptr_t>(manager);
    std::optional<CaptureWindow> window;
    if (before) {
        record_nas_resident_witness(NasResidentWitness::queue_world);
        if (reader != NasWaterReaderProgress::ready) {
            const auto progress = reader == NasWaterReaderProgress::waiting_for_dmm ? QueueProgress::waiting_for_dmm
                : reader == NasWaterReaderProgress::lost ? QueueProgress::reader_lost : QueueProgress::reader_refused;
            queue_progress.store(progress, std::memory_order_relaxed);
            set_capture_window(std::nullopt);
            SetLastError(error);
            previous_queue(manager);
            return;
        }
        if (const auto phase = donors.observe_queue({owner, thread, *before})) {
            // A drain for another queue must not retire this World.
            admitted_physics_queue.store(before->physics_queue, std::memory_order_release);
            window = CaptureWindow{*phase, *before, {}, !authored || resident_river};
        } else {
            queue_progress.store(QueueProgress::owner_refused, std::memory_order_relaxed);
        }
    }
    if (eligible) {
        set_capture_window(window);
    }
    SetLastError(error);
    previous_queue(manager);
    const auto forwarded_error = GetLastError();

    if (window) {
        const auto after = current_lineage(thread);
        const auto* resources = current_nas_water_resources();
        const NativeNasWaterOwner observed{owner, thread, window->lineage};
        if (after && resources && !foreign_shutdown.load(std::memory_order_acquire)
            && donors.enter_queue(observed, {owner, thread, *after})) {
            queue_progress.store(QueueProgress::entered, std::memory_order_relaxed);
            const NativeNasWaterOwner current{owner, thread, *after};
            const OwnerScope scope(current);
            record_nas_resident_witness(NasResidentWitness::queue_stable);
            if(regional_live.enabled) {
                try {advance_regional_live(window->phase,*resources);}
                catch(...) {++regional_live.capture_refused;}
            }
            if (authored) {
                if (resident_curtain) refresh_curtain(*window, *resources);
                if (resident_river) {
                    refresh_authored_river(*window, *resources);
                    if (enable_changes) {
                        try {
                            advance_authored_river(*window, *resources);
                        } catch (...) {
                            cycle = Cycle::stopped;
                            pending_removal = Removal::none;
                        }
                    }
                    diagnose_river(*window,*resources);
                }
                SetLastError(forwarded_error);
                return;
            }
            refresh_scene(*window);
            try {
                const auto requested = static_cast<int>(choice.load(std::memory_order_acquire));
                auto mode = stage.ice_mode();
                if (enable_changes && cycle == Cycle::idle && nas_water_ice_mode(mode) && mode != requested) {
                    // A change before submission can release the unregistered graph in this queue.
                    if (!stage.release(window->phase, read_bytes, nullptr)) {
                        cycle = Cycle::stopped;
                    }
                    mode = stage.ice_mode();
                }
                if (!nas_water_ice_mode(mode)) {
                    mode = enable_changes && nas_water_ice_mode(requested)
                        ? requested : static_cast<int>(WaterChoice::solid);
                }
                const auto& ice = *resources->pami_family(mode);
                donors.prepare(api, *resources->pami_family(0), ice);
                if (const auto* donor = donors.surface_donor(window->phase, mode)) {
                    if (enable_changes) {
                        advance_cycle(*window, *donor, ice);
                    } else if (const auto source = ready_source(window->phase); source && stage_api.current) {
                        stage.prepare(stage_api, window->phase, source->scene, *source->lease,
                                      *donor, ice, read_bytes, nullptr);
                    }
                }
            } catch (...) {
                // Preserve any explicitly owned partial reference for the native drain.
            }
        } else {
            set_capture_window(std::nullopt);
            if (!observers.load(std::memory_order_acquire) && !captured_scene.load(std::memory_order_acquire)
                && !captured_curtain.load(std::memory_order_acquire)
                && !foreign_shutdown.load(std::memory_order_acquire) && donors.abandon_unentered_queue(observed)) {
                admitted_physics_queue.store(0, std::memory_order_release);
            }
            const auto progress = !after ? QueueProgress::world_unavailable_after
                : *after != window->lineage ? QueueProgress::world_changed
                : !resources ? QueueProgress::reader_lost : QueueProgress::owner_refused;
            queue_progress.store(progress, std::memory_order_relaxed);
        }
    }
    SetLastError(forwarded_error);
}

std::uintptr_t drain_entry(void* queue)
{
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    const auto error = GetLastError();
    Callback callback;
    const auto thread = GetCurrentThreadId();
    bool entered = false;
    bool scene_released = false;
    const auto admitted = admitted_physics_queue.load(std::memory_order_acquire);
    if (installed.load(std::memory_order_acquire) && caller == image + profile->queue.drain_return
        && admitted && admitted == reinterpret_cast<std::uintptr_t>(queue)) {
        const bool foreign = !is_main(thread) || inside;
        if (foreign) foreign_shutdown.store(true, std::memory_order_release);
        set_capture_window(std::nullopt);
        if (!foreign) {
            const auto lineage = current_lineage(thread);
            if (lineage && lineage->physics_queue == reinterpret_cast<std::uintptr_t>(queue)) {
                entered = donors.enter_drain(thread, *lineage);
                if (entered) {
                    const OwnerScope scope(*donors.draining_owner());
                    captured_scene.store(0, std::memory_order_release);
                    const auto phase = donors.draining_phase();
                    if (cycle != Cycle::idle) {
                        cycle = Cycle::stopped;
                        pending_removal = Removal::none;
                    }
                    if (!observers.load(std::memory_order_acquire)) {
                        const auto context = retirement_context(phase, *lineage);
                        const auto pre_world = +[](const water_pami::Phase& p) {
                            return admit(water_pami::Action::Release, p);
                        };
                        if (const auto* catalog = published_climate_catalog()) catalog->observe_curtain_state(-1);
                        bool curtain_released = true;
                        if (curtain_session) {
                            for (auto& slot : curtain_session->replacements) {
                                if (slot)
                                    curtain_released = slot->creation.release_before_world(phase, pre_world) && curtain_released;
                            }
                            if (curtain_released) curtain_session.reset();
                        }
                        curtain_released = release_curtain(phase) && curtain_released;
                        for (auto& prefab : curtain_prefabs)
                            curtain_released = prefab.release(phase) && curtain_released;
                        bool residents_released = true;
                        if(const auto* resources=current_nas_water_resources())
                            residents_released=release_regional_live(phase,*resources);
                        resident_river_scene.store(0, std::memory_order_release);
                        for (auto& slot : resident_rivers) {
                            if (slot.lease.Owned() && !slot.lease.Release(phase)) residents_released = false;
                        }
                        if (residents_released) active_river = nullptr;
                        scene_released = stage.release_before_shutdown(context, pre_world, read_bytes, nullptr)
                            && scene_capture.release(phase) && curtain_released && residents_released;
                    }
                    if (scene_released) {
                        scene_released = donors.release();
                    }
                }
            } else {
                donors.close();
            }
        }
    }

    SetLastError(error);
    const auto result = previous_drain(queue);
    const auto forwarded_error = GetLastError();
    if (entered && scene_released) {
        donors.drain_forwarded();
        lip_playback = {};
        rolled_back_choice.store(WaterChoice::unchanged, std::memory_order_release);
        cycle = Cycle::idle;
        resident_transition = false;
    }
    SetLastError(forwarded_error);
    return result;
}

template<class Function>
Function target(const NativeNasWaterEntry& entry) noexcept
{
    // Installation validates the selected profile before resolving native calls.
    return reinterpret_cast<Function>(image + entry.rva);
}

}  // namespace

#ifdef PYWEL_NAS_FISHING
bool start_nas_fishing_schedule(AlmanacGameBuild build) noexcept
{
    if (!nas_water_reader_prepared()) return false;
    const auto init = MH_Initialize();
    return (init == MH_OK || init == MH_ERROR_ALREADY_INITIALIZED)
        && install_nas_fishing(build,reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),read_bytes);
}
#endif

NasFishingConditions current_nas_fishing_conditions(std::optional<Season> season) noexcept
{
    const auto* resources = current_nas_water_resources();
    if (!resources || foreign_shutdown.load(std::memory_order_acquire)) return {};
    // Use the verified resident when available. A startup read can bridge the
    // gap before the first Scene is ready, with its own ordered request revision.
    if (resources->selects_river_on_request()) {
        const auto actual = authored_scene_cover.observation();
        if (actual.cover) return {season, actual.cover, 0, actual.revision};
        const auto authored = resources->authored_fishing_cover();
        if (authored_scene_cover.observation() != actual) return {};
        return {season, authored.cover, 0, actual.revision, authored.revision};
    }
    const auto authored = resources->authored_fishing_cover();
    if (authored.cover) return {season, authored.cover, 0, 0, authored.revision};
    const auto state = cycle.load(std::memory_order_acquire);
    if (state == Cycle::idle || state == Cycle::thawed) return {season, IceCover::open};
    if (state == Cycle::frozen) {
        const int mode = static_cast<int>(applied_choice.load(std::memory_order_relaxed));
        if (nas_water_ice_mode(mode) && cycle.load(std::memory_order_acquire) == state) {
            return {season, static_cast<IceCover>(mode)};
        }
    }
    return {};
}

std::optional<IceCover> observed_nas_resident_river() noexcept
{
    return authored_scene_cover.observation().cover;
}

const char* nas_water_profile_status() noexcept
{
    if (const auto* resources = published_climate_catalog();
        resources && (resources->selects_river_on_request() || resources->startup_ice_mode() || resources->startup_ice_from_climate())) {
        if (queue_progress.load(std::memory_order_relaxed) == QueueProgress::reader_lost)
            return "Ice pending. The resource reader lost its connection after startup.";
        if (resources->selects_river_on_request()) {
            const auto actual = observed_nas_resident_river();
            const auto desired = resources->requested_river_cover();
            if (!desired || !actual) return resources->river_status();
            // A visual family can be observed before the replacement's physical
            // transaction finishes. Keep reporting that pending transaction.
            switch (cycle.load(std::memory_order_relaxed)) {
            case Cycle::registering_ice: return "Waiting for the replacement Nas River surface and collision.";
            case Cycle::retiring_original: return "Waiting for the previous Nas River collision to retire.";
            default: break;
            }
            if (actual != desired) {
                if (rolled_back_choice.load(std::memory_order_acquire) == static_cast<WaterChoice>(*desired))
                    return "The river kept its previous surface. Choose a different Inland ice setting to continue.";
                switch (cycle.load(std::memory_order_relaxed)) {
                case Cycle::registering_ice: return "Waiting for the replacement Nas River surface and collision.";
                case Cycle::retiring_original: return "Waiting for the previous Nas River collision to retire.";
                case Cycle::stopped: return "The live Nas River update stopped. Reload to apply the saved water profile.";
                default: return "Water profile saved. Waiting for the loaded Nas River surface to change.";
                }
            }
            switch (*actual) {
            case IceCover::open: return "The loaded Nas river uses its open-water surface.";
            case IceCover::thin: return "The loaded Nas river uses the Thin ice surface.";
            case IceCover::thick: return "The loaded Nas river uses the Thick ice surface.";
            case IceCover::solid: return "The loaded Nas river uses the Solid ice surface.";
            default: return resources->river_status();
            }
        }
        const auto startup_choice = resources->startup_ice_from_climate()
            ? WaterChoice::automatic : static_cast<WaterChoice>(resources->startup_ice_mode());
        if (startup_choice != choice.load(std::memory_order_acquire)) {
            return "Water profile changed. Restart the game to load the new river surface.";
        }
        if (resources->startup_ice_from_climate()) {
            switch (static_cast<IceCover>(resources->startup_ice_mode())) {
            case IceCover::open: return "Auto selected open water at Nas on launch. Restart after changing seasons.";
            case IceCover::thin: return "Auto selected Thin ice at Nas on launch. Restart after changing seasons.";
            case IceCover::thick: return "Auto selected Thick ice at Nas on launch. Restart after changing seasons.";
            case IceCover::solid: return "Auto selected Solid ice at Nas on launch. Restart after changing seasons.";
            }
        }
        const auto requests = resources->startup_requests();
        if (!(requests & NasWaterResources::authored_surface))
            return "Ice selected for this launch. Waiting for the Nas river surface file.";
        if (!(requests & NasWaterResources::geometry))
            return "Nas ice surface requested. Waiting for its river mesh.";
        if (!(requests & NasWaterResources::collision))
            return "Nas ice mesh requested. Waiting for its collision data.";
        return "Nas ice surface, mesh and collision data requested. Check the ice at the bank.";
    }
    if (!installed.load(std::memory_order_acquire) || !enable_changes) {
        return "Live water changes are unavailable in this session.";
    }
    switch (cycle.load(std::memory_order_acquire)) {
    case Cycle::idle:
        if (nas_water_ice_mode(static_cast<int>(choice.load(std::memory_order_acquire)))) {
            switch (freeze_preparation.load(std::memory_order_relaxed)) {
            case FreezePreparation::queue:
                if (foreign_shutdown.load(std::memory_order_acquire)) {
                    return "Ice paused. The water World is shutting down.";
                }
                switch (queue_progress.load(std::memory_order_relaxed)) {
                case QueueProgress::foreign_thread: return "Ice pending. Water updated outside the verified game thread.";
                case QueueProgress::no_world: return "Ice pending. The water update had no verified World.";
                case QueueProgress::owner_refused: return "Ice pending. The water update owner could not be verified.";
                case QueueProgress::world_changed: return "Ice pending. The water World changed during the update.";
                case QueueProgress::world_unavailable_after: return "Ice pending. The water World could not be verified after the update.";
                case QueueProgress::reader_lost: return "Ice pending. The resource reader lost its connection after startup.";
                case QueueProgress::waiting_for_dmm: return "Ice pending. Waiting for DMM's package reader.";
                case QueueProgress::reader_refused: return "Ice pending. The package reader could not be verified.";
                case QueueProgress::entered: return "Water update reached. Preparing the Nas River ice resource.";
                case QueueProgress::waiting: return "Ice requested. Waiting for the game's water update.";
                }
                break;
            case FreezePreparation::source: return "Ice requested. Waiting for the target Nas River stretch to load.";
            case FreezePreparation::donor: return "Nas River found. Waiting for the ice resource.";
            case FreezePreparation::stage: return "Nas River found. Waiting to prepare the ice surface.";
            case FreezePreparation::submission: return "Ice surface prepared. Waiting for game registration.";
            }
        }
        return "Nas River test. Save an ice mode at the authored height to change the river.";
    case Cycle::registering_ice: return "Waiting for the Nas River ice surface and collision.";
    case Cycle::canceling_ice: return "Canceling ice and preserving the original river.";
    case Cycle::retiring_original: return "Waiting for the original river surface to retire.";
    case Cycle::frozen:
        return applied_choice.load(std::memory_order_relaxed) == WaterChoice::thin
            ? "Thin ice covers Nas River. The water still has fluid physics. Save Off to clear it."
            : "Nas River is frozen. Save Off at the authored height to thaw it.";
    case Cycle::registering_liquid: return "Waiting for the restored Nas River surface and collision.";
    case Cycle::retiring_ice: return "Waiting for the ice surface to retire.";
    case Cycle::thawed: return "Nas River thawed at its authored height.";
    case Cycle::canceled: return "Nas River freeze canceled.";
    case Cycle::stopped: return "Nas River test stopped.";
    }
    return "";
}

std::optional<NasWaterStartupIce> nas_river_profile_selection() noexcept
{
    const auto requested = choice.load(std::memory_order_acquire);
    if (requested == WaterChoice::automatic) {
#ifdef PYWEL_LIVE_SEASONS
        const auto reading = current_water_resource_season();
        if (reading && choice.load(std::memory_order_acquire) == requested) return *reading;
#endif
        return {};
    }
    if (requested == WaterChoice::off || nas_water_ice_mode(static_cast<int>(requested)))
        return static_cast<IceCover>(requested);
    return {};
}

void request_nas_water_profile(const WaterPreferences& preferences) noexcept
{
    WaterChoice next = WaterChoice::unchanged;
    if (preferences.fixed_level_offset.value_or(0) == 0) {
        if (preferences.fixed_ice == IceCover::solid) {
            next = WaterChoice::solid;
        } else if (preferences.fixed_ice == IceCover::thin) {
            next = WaterChoice::thin;
        } else if (preferences.fixed_ice == IceCover::thick) {
            next = WaterChoice::thick;
        } else if (preferences.fixed_ice == IceCover::open) {
            next = WaterChoice::off;
        } else if (!preferences.fixed_ice) {
            next = WaterChoice::automatic;
        }
    }
    choice.store(next, std::memory_order_release);
    regional_selection_revision.fetch_add(1,std::memory_order_release);
}

bool install_nas_water_donors(AlmanacGameBuild build, bool prepare_solid, bool live_changes) noexcept
{
    if (attempted.test_and_set(std::memory_order_acq_rel) || !nas_water_reader_prepared()) {
        return false;
    }
    image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    switch (build) {
    case AlmanacGameBuild::steam_26480954: profile = &nas_water_retained_profile; break;
    case AlmanacGameBuild::steam_26776744: profile = &nas_water_26776744_profile; break;
    case AlmanacGameBuild::steam_27031466: profile = &nas_water_27031466_profile; break;
    case AlmanacGameBuild::steam_26636972: return false;
    }
    if (!matches_nas_water_queue_image(image, read_bytes, nullptr, profile->queue)
        || !matches_nas_water_scene_image(image, *profile, read_bytes, nullptr)) {
        return false;
    }
    curtain_profile = profile == &nas_water_26776744_profile ? &nas_curtain_26776744_profile
        : profile == &nas_water_27031466_profile ? &nas_curtain_27031466_profile : nullptr;
    authored_scene_supported = curtain_profile && matches_nas_water_resident_cover_route(image, read_bytes, nullptr, build);
    api = {
        target<water_pami::Api::EmptyCtor>(profile->pami_ctor), target<water_pami::Api::PathCtor>(profile->path_ctor),
        target<water_pami::Api::PathDtor>(profile->path_dtor), target<water_pami::Api::Assign>(profile->path_assign),
        target<water_pami::Api::Load>(profile->pami_load), target<water_pami::Api::Destroy>(profile->pami_dtor),
        copy_bytes, admit, published, image + profile->types.reference, image + profile->types.parent,
        image + profile->types.child, image + profile->types.mesh,
    };
    scene_api = {target<water_scene_lease::Native::Copy>(profile->scene_copy),
                 target<water_scene_lease::Native::Destroy>(profile->scene_destroy),
                 image + profile->request_table, image + profile->types.scene};
    if (curtain_profile && matches_nas_curtain_prefab(image, read_bytes, nullptr, *curtain_profile)) {
        curtain_prefab_api = {api.pathCtor, api.pathDtor,
            target<decltype(curtain_prefab_api.construct)>(curtain_profile->construct),
            target<decltype(curtain_prefab_api.destroy)>(curtain_profile->destroy),
            target<decltype(curtain_prefab_api.load)>(curtain_profile->load),
            target<decltype(curtain_prefab_api.ready)>(curtain_profile->ready),
            +[](water_pami::Action action, const water_pami::Phase& phase) {
                const auto* resources = current_nas_water_resources();
                return (action == water_pami::Action::Release || (resources && resources->has_resident_curtains()))
                    && admit(action, phase);
            },
            image + curtain_profile->prefab_type};
    }
    if (!api.Complete() || !scene_api.copy || !scene_api.destroy) {
        return false;
    }

    if (prepare_solid || live_changes) {
        stage_api = {image, scene_api, stage_current, source_current,
                     target<water_scene_graph::Api::Type>(profile->scene_metadata),
                     target<water_scene_graph::Api::Clone>(profile->scene_clone),
                     target<NativeNasWaterStage::Api::Quiescent>(profile->quiescent_scene),
                     target<water_fresh_mesh::Api::Change>(profile->mesh_begin),
                     target<water_fresh_mesh::Api::Change>(profile->mesh_end),
                     target<NativeNasWaterStage::Api::Bind>(profile->mesh_bind)};
        if (!stage_api.metadata || !stage_api.clone || !stage_api.quiescent
            || !stage_api.begin || !stage_api.end || !stage_api.bind) {
            stage_api = {};
        }
    }
    if(build==AlmanacGameBuild::steam_27031466 && live_changes) {
        if(!matches_regional_water_live_image(image,read_bytes,nullptr))return false;
        try {regional_live.sessions.reserve(8192);}
        catch(...) {return false;}
        regional_live.enabled=stage_api.bind!=nullptr;
    }
    const bool registration_ready = stage_api.current
        && matches_nas_water_registration_image(image, read_bytes, nullptr, profile->registration);
    if (registration_ready) {
        stage_api.create = reinterpret_cast<water_scene_graph::Api::CreateInternal>(image + profile->registration.create);
        stage_api.uuid = reinterpret_cast<water_scene_graph::Api::Uuid>(image + profile->registration.uuid);
        stage_api.get_transform = reinterpret_cast<NativeNasWaterStage::Api::GetTransform>(image + profile->transform);
        stage_api.registration_add_return = profile->registration.add_return;
        stage_api.types = profile->types;
    }

    const bool retirement_ready = registration_ready
        && matches_nas_water_removal_image(image, read_bytes, nullptr, profile->removal)
        && matches_nas_water_retirement_image(image, read_bytes, nullptr, profile->retirement);
    if (live_changes && retirement_ready && curtain_profile && curtain_prefab_api.type
        && matches_nas_curtain_creation(image, read_bytes, nullptr, *curtain_profile)) {
        curtain_creation_api = {image, {scene_api, stage_current, image + profile->types.collection},
            curtain_source_current, reinterpret_cast<NativeNasCurtainCreation::Create>(image + curtain_profile->create.rva),
            curtain_profile};
        set_curtain_enabled = target<SetCurtainEnabled>(curtain_profile->set_enabled);
    }
    if (build == AlmanacGameBuild::steam_27031466
        && (!live_changes || !authored_scene_supported || !curtain_creation_api.create || !set_curtain_enabled)) {
        return false;
    }
    if (live_changes) {
        if (!retirement_ready || !stage_api.get_transform) {
            return false;
        }
        retirement_api = {
            {image, scene_api, reinterpret_cast<NativeNasWaterRemoval::Api::Weak>(image + profile->removal.weak),
             stage_api.quiescent, reinterpret_cast<NativeNasWaterRemoval::Api::Owner>(image + profile->removal.owner_get),
             reinterpret_cast<NativeNasWaterRemoval::Api::Remove>(image + profile->removal.remove),
             stage_current, removal_eligible, removal_guarded, &profile->removal},
            {copy_bytes, retirement_current, scene_api.sceneVt, api.meshVt,
             image + profile->types.cold, image + profile->types.summer,
             nullptr, retirement_current, water_cold_tokens::Layout::SingleToken20405,
             profile->retirement.cleanup_return, profile->types.layout},
            &profile->retirement,
        };
        enable_changes = true;
    }
    const auto init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        return false;
    }
    struct Hook {
        void* entry;
        void* callback;
        void* previous = nullptr;
    };
    if (build == AlmanacGameBuild::steam_27031466) {
        HMODULE module=nullptr;
        if (!matches_nas_ice_movement(image,read_bytes,nullptr)
            || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(&ice_movement_entry),&module)) return false;
        const auto resource=FindResourceW(module,MAKEINTRESOURCEW(343),MAKEINTRESOURCEW(10));
        const auto loaded=resource ? LoadResource(module,resource) : nullptr;
        const auto* bytes=loaded ? static_cast<const std::uint8_t*>(LockResource(loaded)) : nullptr;
        if (!bytes || !ice_movement_surface.initialize({bytes,SizeofResource(module,resource)})) return false;
        std::array<std::uint8_t,native_token_status_observation::body.size()> actual{};
        if (!copy_bytes(actual.data(),image + native_token_status_observation::entry,actual.size())
            || actual != native_token_status_observation::body) return false;
    }
    std::array hook_storage{
        Hook{reinterpret_cast<void*>(image + profile->queue.queue), reinterpret_cast<void*>(queue_entry)},
        Hook{reinterpret_cast<void*>(image + profile->queue.drain), reinterpret_cast<void*>(drain_entry)},
        Hook{target<void*>(profile->scene_init), reinterpret_cast<void*>(scene_init_entry)},
        Hook{target<void*>(profile->owner_set), reinterpret_cast<void*>(owner_set_entry)},
        Hook{target<void*>(profile->owner_remove), reinterpret_cast<void*>(owner_remove_entry)},
        Hook{reinterpret_cast<void*>(image + profile->registration.add), reinterpret_cast<void*>(add_entry)},
        Hook{reinterpret_cast<void*>(image + profile->registration.completion), reinterpret_cast<void*>(completion_entry)},
        Hook{reinterpret_cast<void*>(image + profile->retirement.cold_body), reinterpret_cast<void*>(cold_cleanup_entry)},
        Hook{reinterpret_cast<void*>(image + profile->retirement.summer_body), reinterpret_cast<void*>(summer_cleanup_entry)},
        Hook{reinterpret_cast<void*>(image + profile->retirement.destroy), reinterpret_cast<void*>(destroy_tokens_entry)},
        Hook{reinterpret_cast<void*>(image + profile->removal.consumer),
             reinterpret_cast<void*>(guarded_consumer_entry)},
        Hook{reinterpret_cast<void*>(image + native_token_status_observation::entry),
             reinterpret_cast<void*>(token_status_entry)},
        Hook{reinterpret_cast<void*>(image + nas_ice_movement_entry),
             reinterpret_cast<void*>(ice_movement_entry)},
    };
    const std::size_t hook_count = live_changes ? (build == AlmanacGameBuild::steam_27031466 ? 13 : 11)
        : retirement_ready ? 10 : registration_ready ? 7 : 5;
    auto hooks = std::span{hook_storage}.first(hook_count);
    std::size_t created = 0;
    for (auto& hook : hooks) {
        if (!hook.entry || MH_CreateHook(hook.entry, hook.callback, &hook.previous) != MH_OK) {
            break;
        }
        ++created;
        if (!hook.previous) {
            break;
        }
    }
    if (created != hooks.size() || !hooks.back().previous) {
        while (created) {
            MH_RemoveHook(hooks[--created].entry);
        }
        return false;
    }
    previous_queue = reinterpret_cast<Queue>(hooks[0].previous);
    previous_drain = reinterpret_cast<Drain>(hooks[1].previous);
    previous_scene_init = reinterpret_cast<SceneInit>(hooks[2].previous);
    previous_owner_set = reinterpret_cast<OwnerSet>(hooks[3].previous);
    previous_owner_remove = reinterpret_cast<OwnerRemove>(hooks[4].previous);
    if (registration_ready) {
        previous_add = reinterpret_cast<NativeNasWaterRegistration::Forwarding::Add>(hooks[5].previous);
        previous_completion = reinterpret_cast<Completion>(hooks[6].previous);
    }
    if (retirement_ready) {
        previous_cold_cleanup = reinterpret_cast<Cleanup>(hooks[7].previous);
        previous_summer_cleanup = reinterpret_cast<Cleanup>(hooks[8].previous);
        previous_destroy_tokens = reinterpret_cast<DestroyTokens>(hooks[9].previous);
    }
    if (live_changes) {
        previous_guarded_consumer = reinterpret_cast<GuardedConsumer>(hooks[10].previous);
    }
    if (hooks.size() >= 12) previous_token_status = reinterpret_cast<native_token_status_observation::Native>(hooks[11].previous);
    if (hooks.size() == 13) previous_ice_movement = reinterpret_cast<nas_ice_movement::Native>(hooks[12].previous);

    // The reader pins this module. If a hook entered before a partial enable
    // failed, it can still forward through the retained trampoline.
    std::size_t enabled = 0;
    for (const auto& hook : hooks) {
        if (MH_EnableHook(hook.entry) != MH_OK) {
            while (enabled) {
                MH_DisableHook(hooks[--enabled].entry);
            }
            return false;
        }
        ++enabled;
    }
    installed.store(true, std::memory_order_release);
    return true;
}

}  // namespace pywel
