#include "nas_water_donors_windows.hpp"

#include "nas_water_reader_windows.hpp"
#include "nas_water_resources_windows.hpp"
#include "native_nas_water_queue.hpp"
#include "native_nas_water_scene.hpp"
#include "native_nas_water_stage.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <MinHook.h>

#include <atomic>

namespace pywel {
namespace {

using Queue = void (*)(void*);
using Drain = std::uintptr_t (*)(void*);
using SceneInit = void (*)(void*, void*);
using OwnerSet = void (*)(void*, void*);
using OwnerRemove = std::uintptr_t (*)(void*, void*);
using Completion = std::uintptr_t (*)(void*, void*, const void*, std::uint8_t);
using Cleanup = std::uintptr_t (*)(void*);
using DestroyTokens = void (*)(void*, const std::uint64_t*, std::uint32_t, std::uint32_t);
Queue previous_queue = nullptr;
Drain previous_drain = nullptr;
SceneInit previous_scene_init = nullptr;
OwnerSet previous_owner_set = nullptr;
OwnerRemove previous_owner_remove = nullptr;
NativeNasWaterRegistration::Forwarding::Add previous_add = nullptr;
Completion previous_completion = nullptr;
Cleanup previous_cold_cleanup = nullptr, previous_summer_cleanup = nullptr;
DestroyTokens previous_destroy_tokens = nullptr;
std::uint64_t image = 0;
water_pami::Api api;
NativeNasWaterDonors donors;
water_scene_lease::Native scene_api;
NativeNasWaterSceneCapture scene_capture;
NativeNasWaterStage stage;
NativeNasWaterStage::Api stage_api;
SRWLOCK scene_lock = SRWLOCK_INIT;

struct CaptureWindow {
    water_pami::Phase phase;
    NativeNasWaterLineage lineage;
};

std::optional<CaptureWindow> capture_window;
constinit std::atomic<std::uintptr_t> captured_scene{0};
constinit std::atomic<bool> installed{false};
constinit std::atomic_flag attempted{};
constinit std::atomic<bool> foreign_shutdown{false};
thread_local unsigned callback_depth = 0;
thread_local const NativeNasWaterOwner* inside = nullptr;

struct Callback {
    Callback() noexcept { ++callback_depth; }
    ~Callback() { --callback_depth; }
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

void set_capture_window(std::optional<CaptureWindow> window) noexcept
{
    const SceneLock lock;
    capture_window = window;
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
    return copy_bytes(&main, image + 0x6ea5c78, sizeof(main)) && main == thread;
}

std::optional<NativeNasWaterLineage> current_lineage(std::uint32_t thread) noexcept
{
    std::uint64_t tls = 0;
    if (!copy_bytes(&tls, __readgsqword(0x58), sizeof(tls))) {
        return std::nullopt;
    }
    return inspect_nas_water_lineage(image, thread, tls, read_bytes, nullptr);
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

bool source_current(std::uintptr_t scene, const water_pami::Phase& phase) noexcept
{
    if (!admit(water_pami::Action::Inspect, phase)) {
        return false;
    }
    const SceneLock lock;
    if (!capture_window || !capture_window->phase.Same(phase)
        || foreign_shutdown.load(std::memory_order_acquire)
        || scene_capture.refresh(phase, read_bytes, nullptr) != NativeNasWaterSceneCapture::State::ready) {
        return false;
    }
    const auto* source = scene_capture.ready_scene(phase);
    return source && source->scene == scene;
}

void prepare_solid_graph(const water_pami::Phase& phase, const water_pami::Family& family)
{
    const auto* donor = donors.solid_donor(phase);
    if (!stage_api.current || !donor) {
        return;
    }
    const water_scene_lease::Lease* lease = nullptr;
    NativeNasWaterScene source{};
    {
        const SceneLock lock;
        if (const auto* ready = scene_capture.ready_scene(phase)) {
            source = *ready;
            lease = scene_capture.ready_lease(phase);
        }
    }
    // Only this main queue or its qualified drain releases the Scene lease.
    // Worker callbacks can revoke it through source_current while we stage.
    if (lease) {
        stage.prepare(stage_api, phase, source, *lease, *donor, family, read_bytes, nullptr);
    }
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
    return NativeNasWaterRegistration::dispatch({previous_add, native_error, set_native_error},
                                                caller, manager, request, read_bytes, nullptr);
}

bool completion_current(const NativeNasWaterRegistration::Target& target) noexcept
{
    const SceneLock lock;
    if (!capture_window || !capture_window->phase.Same(target.phase)
        || foreign_shutdown.load(std::memory_order_acquire)) {
        return false;
    }
    const auto lineage = inspect_nas_water_default_lineage(image, read_bytes, nullptr);
    return lineage && *lineage == capture_window->lineage;
}

std::uintptr_t completion_entry(void* owner, void* context, const void* args, std::uint8_t result)
{
    const auto error = GetLastError();
    auto& ice = stage.registration();
    auto& liquid = stage.liquid_registration();
    const auto address = reinterpret_cast<std::uintptr_t>(args);
    const auto ice_observed = ice.completion_enter(address, result, completion_current, read_bytes, nullptr);
    const auto liquid_observed = liquid.completion_enter(address, result, completion_current, read_bytes, nullptr);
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
    const auto address = reinterpret_cast<std::uintptr_t>(scene);
    if (installed.load(std::memory_order_acquire)) {
        stage.registration().initialized(address, completion_current);
        stage.liquid_registration().initialized(address, completion_current);
    }
    if (installed.load(std::memory_order_acquire) && !inside
        && !foreign_shutdown.load(std::memory_order_acquire)
        && !captured_scene.load(std::memory_order_acquire)
        && inspect_nas_water_scene(image, address, read_bytes, nullptr)) {
        const SceneLock lock;
        const auto current = inspect_nas_water_default_lineage(image, read_bytes, nullptr);
        if (capture_window && current && *current == capture_window->lineage
            && !foreign_shutdown.load(std::memory_order_acquire)
            && scene_capture.capture(capture_window->phase, GetCurrentThreadId(), image,
                                     address, scene_api, read_bytes, nullptr)) {
            captured_scene.store(address, std::memory_order_release);
        }
    }
    SetLastError(error);
}

void owner_set_entry(void* scene, void* owner)
{
    const auto error = GetLastError();
    const auto address = reinterpret_cast<std::uintptr_t>(scene);
    if (address && captured_scene.load(std::memory_order_acquire) == address) {
        const SceneLock lock;
        if (capture_window) {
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
}

std::optional<NativeNasWaterRetirement::Context> retirement_context() noexcept
{
    std::uint64_t tls = 0;
    if (!installed.load(std::memory_order_acquire) || foreign_shutdown.load(std::memory_order_acquire)
        || !copy_bytes(&tls, __readgsqword(0x58), sizeof(tls))) {
        return std::nullopt;
    }
    const auto lineage = inspect_nas_water_observer_lineage(image, tls, read_bytes, nullptr);
    const SceneLock lock;
    if (!lineage || !capture_window || *lineage != capture_window->lineage
        || foreign_shutdown.load(std::memory_order_acquire)) {
        return std::nullopt;
    }
    return NativeNasWaterRetirement::Context{
        capture_window->phase, lineage->world + 0x18, lineage->physics_owner, lineage->physics_queue,
        capture_window->phase.generation, GetCurrentThreadId(),
    };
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
    if (address && captured_scene.load(std::memory_order_acquire) == address) {
        const SceneLock lock;
        if (capture_window) {
            scene_capture.removed(address);
        }
    }
    auto* retirement = stage.original_retirement().tracks(address) ? &stage.original_retirement()
        : stage.solid_retirement().tracks(address) ? &stage.solid_retirement() : nullptr;
    NativeOwnerCall call{collection, scene, error};
    if (retirement) {
        if (const auto context = retirement_context()) {
            const auto result = retirement->forward_owner(*context, reinterpret_cast<std::uintptr_t>(collection),
                                                          address, forward_owner_call, &call);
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
    if (caller == image + water_cold_tokens::CleanupCallerRva && NativeNasWaterRetirement::observing_cleanup()) {
        if (const auto context = retirement_context()) {
            NativeNasWaterRetirement::collect_cleanup(*context, reinterpret_cast<std::uintptr_t>(attachment), caller - image);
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
        if (const auto after = retirement_context()) {
            const auto receiver = reinterpret_cast<std::uintptr_t>(world);
            stage.original_retirement().destroyed(before, *after, receiver, batch);
            stage.solid_retirement().destroyed(before, *after, receiver, batch);
        }
    }
    SetLastError(forwarded_error);
}

void destroy_tokens_entry(void* world, const std::uint64_t* tokens, std::uint32_t count, std::uint32_t category)
{
    const auto error = GetLastError();
    if (count && count <= nas_water_retirement_token_limit
        && (stage.original_retirement().tracking() || stage.solid_retirement().tracking())) {
        if (const auto before = retirement_context(); before && before->world == reinterpret_cast<std::uintptr_t>(world)) {
            forward_observed_destroy(world, tokens, count, category, *before, error);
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
            || foreign_shutdown.load(std::memory_order_acquire)
            || scene_capture.refresh(window.phase, read_bytes, nullptr)
            != NativeNasWaterSceneCapture::State::invalidated) {
            return;
        }
        capture_window.reset();
        captured_scene.store(0, std::memory_order_release);
    }
    // Native destruction can call back into Scene teardown. The closed window
    // keeps workers off the slot while this main-queue call runs without the lock.
    const auto current = current_lineage(window.phase.thread);
    if (current && *current == window.lineage
        && !foreign_shutdown.load(std::memory_order_acquire)
        && stage.release(window.phase, read_bytes, nullptr)
        && scene_capture.release(window.phase)) {
        set_capture_window(window);
    } else {
        donors.close();
    }
}

void queue_entry(void* manager)
{
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    const auto error = GetLastError();
    Callback callback;
    const auto thread = GetCurrentThreadId();
    const bool eligible = installed.load(std::memory_order_acquire) && callback_depth == 1
        && caller == image + nas_water_queue_return && is_main(thread)
        && !foreign_shutdown.load(std::memory_order_acquire);
    const auto before = eligible ? current_lineage(thread) : std::nullopt;
    const auto owner = reinterpret_cast<std::uintptr_t>(manager);
    std::optional<CaptureWindow> window;
    if (before) {
        if (const auto phase = donors.observe_queue({owner, thread, *before})) {
            window = CaptureWindow{*phase, *before};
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
        if (after && resources && !foreign_shutdown.load(std::memory_order_acquire)
            && donors.enter_queue({owner, thread, window->lineage}, {owner, thread, *after})) {
            const NativeNasWaterOwner current{owner, thread, *after};
            const OwnerScope scope(current);
            refresh_scene(*window);
            try {
                const auto& solid = *resources->pami_family(3);
                donors.prepare(api, *resources->pami_family(0), solid);
                prepare_solid_graph(window->phase, solid);
                // Submission stays disabled until collision readiness and
                // native retirement can complete a reversible transaction.
            } catch (...) {
                // Preserve any explicitly owned partial reference for the native drain.
            }
        } else {
            set_capture_window(std::nullopt);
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
    if (installed.load(std::memory_order_acquire) && caller == image + nas_water_drain_return) {
        set_capture_window(std::nullopt);
        if (!is_main(thread) || inside) {
            foreign_shutdown.store(true, std::memory_order_release);
        } else {
            const auto lineage = current_lineage(thread);
            if (lineage && lineage->physics_queue == reinterpret_cast<std::uintptr_t>(queue)) {
                entered = donors.enter_drain(thread, *lineage);
                if (entered) {
                    const OwnerScope scope(*donors.draining_owner());
                    captured_scene.store(0, std::memory_order_release);
                    const auto phase = donors.draining_phase();
                    scene_released = stage.release(phase, read_bytes, nullptr)
                        && scene_capture.release(phase);
                    if (scene_released) {
                        donors.release();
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
    }
    SetLastError(forwarded_error);
    return result;
}

struct Entry {
    std::uintptr_t rva;
    std::array<std::uint8_t, 16> bytes;
};

constexpr Entry pami_ctor{0x3a371b0, {0x4c,0x8b,0xdc,0x49,0x89,0x4b,0x08,0x53,0x57,0x48,0x83,0xec,0x28,0x48,0x8b,0xd9}};
constexpr Entry path_ctor{0x14a6020, {0x48,0x8b,0xc4,0x48,0x89,0x58,0x18,0x48,0x89,0x48,0x08,0x55,0x56,0x57,0x41,0x54}};
constexpr Entry path_dtor{0x3e5fc0, {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,0x48,0x83,0xec,0x20,0x48}};
constexpr Entry path_assign{0x158cbd0, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x30,0x4c}};
constexpr Entry pami_load{0x3a37230, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x48,0x89,0x7c,0x24,0x18,0x55}};
constexpr Entry pami_dtor{0x2fe45e0, {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x4c,0x24,0x08,0x57,0x48,0x83,0xec,0x20,0x8b}};

// Build 199 request lifetime and natural Scene lifecycle entries, rechecked
// against the pinned executable before exposing any callback.
constexpr Entry scene_copy{0x32ad2d0, {0x48,0x89,0x4c,0x24,0x08,0x53,0x56,0x57,0x48,0x83,0xec,0x20,0x48,0x8b,0xfa,0x48}};
constexpr Entry scene_destroy{0x38e8450, {0xe9,0x3b,0xe9,0xd8,0x0c,0x6f,0xe9,0xd6,0xb1,0x37,0xff,0x2f,0x41,0xe9,0xed,0xed}};
constexpr Entry scene_init{0x38e8760, {0x48,0x89,0x5c,0x24,0x10,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57}};
constexpr Entry owner_set{0x38ea9e0, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x20,0x48}};
constexpr Entry owner_remove{0x3de6500, {0x48,0x89,0x5c,0x24,0x18,0x48,0x89,0x54,0x24,0x10,0x48,0x89,0x4c,0x24,0x08,0x55}};

constexpr Entry scene_metadata{0x50c780, {0xe9,0x0b,0x00,0x00,0x00,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc}};
constexpr Entry scene_clone{0x3d5f30, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x6c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57}};
constexpr Entry quiescent_scene{0x2905a40, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x20,0x48}};
constexpr Entry mesh_begin{0x3e4fd0, {0x80,0x49,0x1a,0x02,0xc3,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc}};
constexpr Entry mesh_end{0x3e4fe0, {0x80,0x61,0x1a,0xfd,0xc3,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc}};
constexpr Entry mesh_bind{0x36f0aa0, {0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x30,0x48}};

template<class Function>
Function target(const Entry& entry) noexcept
{
    std::array<std::uint8_t, 16> observed{};
    return read_bytes(nullptr, image + entry.rva, observed) == observed.size() && observed == entry.bytes
        ? reinterpret_cast<Function>(image + entry.rva) : nullptr;
}

}  // namespace

bool install_nas_water_donors(bool prepare_solid) noexcept
{
    if (attempted.test_and_set(std::memory_order_acq_rel) || !current_nas_water_resources()) {
        return false;
    }
    image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (!matches_nas_water_queue_image(image, read_bytes, nullptr)) {
        return false;
    }
    api = {
        target<water_pami::Api::EmptyCtor>(pami_ctor), target<water_pami::Api::PathCtor>(path_ctor),
        target<water_pami::Api::PathDtor>(path_dtor), target<water_pami::Api::Assign>(path_assign),
        target<water_pami::Api::Load>(pami_load), target<water_pami::Api::Destroy>(pami_dtor),
        copy_bytes, admit, published, image + 0x6015150, image + 0x6096520,
        image + 0x610edb8, image + 0x601c330,
    };
    scene_api = {target<water_scene_lease::Native::Copy>(scene_copy),
                 target<water_scene_lease::Native::Destroy>(scene_destroy),
                 image + 0x5f66450, image + 0x590d1b8};
    if (!api.Complete() || !scene_api.copy || !scene_api.destroy) {
        return false;
    }

    if (prepare_solid) {
        stage_api = {image, scene_api, stage_current, source_current,
                     target<water_scene_graph::Api::Type>(scene_metadata),
                     target<water_scene_graph::Api::Clone>(scene_clone),
                     target<NativeNasWaterStage::Api::Quiescent>(quiescent_scene),
                     target<water_fresh_mesh::Api::Change>(mesh_begin),
                     target<water_fresh_mesh::Api::Change>(mesh_end),
                     target<NativeNasWaterStage::Api::Bind>(mesh_bind)};
        if (!stage_api.metadata || !stage_api.clone || !stage_api.quiescent
            || !stage_api.begin || !stage_api.end || !stage_api.bind) {
            stage_api = {};
        }
    }
    const bool registration_ready = stage_api.current && matches_nas_water_registration_image(image, read_bytes, nullptr);
    if (registration_ready) {
        stage_api.create = reinterpret_cast<water_scene_graph::Api::CreateInternal>(image + nas_water_internal_create_rva);
        stage_api.uuid = reinterpret_cast<water_scene_graph::Api::Uuid>(image + nas_water_uuid_rva);
        if (matches_nas_water_get_transform(image, read_bytes, nullptr)) {
            stage_api.get_transform = reinterpret_cast<NativeNasWaterStage::Api::GetTransform>(
                image + nas_water_get_transform_rva);
        }
    }

    const bool retirement_ready = registration_ready && matches_nas_water_removal_image(image, read_bytes, nullptr)
        && matches_nas_water_retirement_image(image, read_bytes, nullptr);
    const auto init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        return false;
    }
    struct Hook {
        void* entry;
        void* callback;
        void* previous = nullptr;
    };
    std::array hook_storage{
        Hook{reinterpret_cast<void*>(image + nas_water_queue_rva), reinterpret_cast<void*>(queue_entry)},
        Hook{reinterpret_cast<void*>(image + nas_water_drain_rva), reinterpret_cast<void*>(drain_entry)},
        Hook{target<void*>(scene_init), reinterpret_cast<void*>(scene_init_entry)},
        Hook{target<void*>(owner_set), reinterpret_cast<void*>(owner_set_entry)},
        Hook{target<void*>(owner_remove), reinterpret_cast<void*>(owner_remove_entry)},
        Hook{reinterpret_cast<void*>(image + nas_water_add_rva), reinterpret_cast<void*>(add_entry)},
        Hook{reinterpret_cast<void*>(image + nas_water_completion_rva), reinterpret_cast<void*>(completion_entry)},
        Hook{reinterpret_cast<void*>(image + nas_water_cold_cleanup_rva), reinterpret_cast<void*>(cold_cleanup_entry)},
        Hook{reinterpret_cast<void*>(image + nas_water_summer_cleanup_rva), reinterpret_cast<void*>(summer_cleanup_entry)},
        Hook{reinterpret_cast<void*>(image + nas_water_destroy_rva), reinterpret_cast<void*>(destroy_tokens_entry)},
    };
    const std::size_t hook_count = retirement_ready ? 10 : registration_ready ? 7 : 5;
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
