#include "native_nas_curtain_creation.hpp"

#include <algorithm>

namespace pywel {
namespace {

struct Reader {
    NativeRangeReader copy;
    void* context;

    bool operator()(void* out, std::uintptr_t address, std::size_t size) const noexcept
    {
        return copy && address >= 0x10000 && size <= 0x1000 && address <= 0x00007fffffff0000 - size
            && copy(context, address, {static_cast<std::uint8_t*>(out), size}) == size;
    }
};

}  // namespace

bool matches_nas_curtain_creation(
    std::uintptr_t image, NativeRangeReader read, void* context, const NativeNasCurtainProfile& sites) noexcept
{
    constexpr std::array<std::uint8_t, 11> add_call{
        0x48,0x8d,0x95,0xf0,0,0,0,0x48,0x8b,0xcf,0xe8};
    constexpr std::array<std::uint8_t, 19> typed_ready{
        0x48,0x8b,0xbd,0xc0,0x04,0,0,0x48,0x8b,0x07,0x48,0x8b,0xcf,0xff,0x90,0xa8,0x02,0,0};
    const Reader copy{read, context};
    std::array<std::uint8_t, add_call.size() + 4> add_seen{};
    std::array<std::uint8_t, typed_ready.size()> ready_seen{};
    constexpr std::array<std::uint8_t, 14> enable_dispatch{
        0xff,0x92,0xe8,0x02,0,0,0xeb,0x06,0xff,0x92,0xf0,0x02,0,0};
    std::array<std::uint8_t, enable_dispatch.size()> dispatch_seen{};
    return read && matches_nas_water_entry(image, sites.create, read, context)
        && copy(add_seen.data(), image + sites.add_return - add_seen.size(), add_seen.size())
        && std::ranges::equal(add_call, std::span(add_seen).first(add_call.size()))
        && native_bytes::value_at<std::uint32_t>(add_seen, add_call.size()) == sites.add - sites.add_return
        && copy(ready_seen.data(), image + sites.create.rva + 0x40, ready_seen.size()) && ready_seen == typed_ready
        && matches_nas_water_entry(image, sites.set_enabled, read, context)
        && copy(dispatch_seen.data(), image + sites.set_enabled.rva + 0xd7, dispatch_seen.size())
        && dispatch_seen == enable_dispatch
        && (sites.create.rva != nas_curtain_27031466_profile.create.rva
            || matches_nas_curtain_effect_206(image, read, context, sites.scene));
}

bool NativeNasCurtainCreation::submit(const Api& api, const Phase& phase, const NativeNasCurtainScene& source,
    const water_scene_lease::Lease& source_lease, NativeNasCurtainPrefab& prefab, bool frozen,
    NativeRangeReader read, void* context)
{
    if (submitting_ || attempted_ || owner_.Owned() || target_.Owned() || !api.image || !api.create || !api.sites
        || !api.owner.Complete() || !api.source_current || !api.source_current(source.scene, phase))
        return false;
    const Reader copy{read, context};
    float transform[10]{};
    if (source_lease.Scene(phase, copy) != source.scene || !water_scene_graph::ToCreateTransform(source.transform, transform))
        return false;
    auto* const reference = prefab.borrow_ready(phase, frozen, api.image + api.sites->prefab_type);
    if (!reference || !owner_.Acquire(api.owner, phase, source_lease, copy)) return false;
    api_ = api;
    phase_ = phase;
    source_ = source.scene;
    source_lease_ = &source_lease;
    collection_ = owner_.Collection(phase, copy);
    frozen_ = frozen;
    if (!source_current(read, context)) {
        source_lease_ = nullptr;
        owner_.Release(phase);
        return false;
    }
    attempted_ = true;
    read_ = read;
    context_ = context;
    submitting_ = this;
    alignas(16) const std::array<std::uint8_t, 0x20> callback{};
    alignas(16) const std::array<std::uint8_t, 0x60> descriptor{};
    const auto returned = api.create(reinterpret_cast<void*>(phase.manager), nullptr, callback.data(),
                                     descriptor.data(), reference, transform, 0, 1, 0);
    submitting_ = nullptr;
    const bool stable_source = source_current(read, context);
    source_lease_ = nullptr;
    read_ = nullptr;
    context_ = nullptr;
    const auto added = registration_.receipt();
    // A successful Add can outlive the source that admitted it. Preserve this
    // receipt for retirement even if the replacement cannot become active.
    registered_ = returned && returned == scene_ && target_.Owned()
        && added.scene == scene_ && added.add == NativeNasWaterRegistration::Add::accepted;
    accepted_ = registered_ && stable_source && target_.Scene(phase, copy) == scene_;
    return accepted_;
}

bool NativeNasCurtainCreation::source_current(NativeRangeReader read, void* context) const
{
    const Reader copy{read, context};
    std::uintptr_t source_cell = 0, owner_cell = 0;
    const auto weak = owner_.WeakSlot(phase_, copy);
    return source_lease_ && source_ && collection_ && weak
        && source_lease_->Scene(phase_, copy) == source_ && api_.source_current(source_, phase_)
        && owner_.Collection(phase_, copy) == collection_
        && copy(&source_cell, source_ + 0x78, sizeof(source_cell))
        && copy(&owner_cell, weak, sizeof(owner_cell)) && source_cell && source_cell == owner_cell;
}

bool NativeNasCurtainCreation::add_current(const NativeNasWaterRegistration::Target& target)
{
    const auto* active = submitting_;
    if (!active || !target.phase.Same(active->phase_) || target.scene != active->scene_
        || target.collection != active->collection_ || !active->source_current(active->read_, active->context_))
        return false;
    const Reader copy{active->read_, active->context_};
    return active->target_.Scene(target.phase, copy) == target.scene
        && active->owner_.WeakSlot(target.phase, copy) == target.weak_slot
        && inspect_nas_private_curtain(active->api_.image, target.scene, nas_curtain_effect_references[active->frozen_],
                                      true, active->read_, active->context_, active->api_.sites->scene) == active->effect_;
}

bool NativeNasCurtainCreation::dispatch(const Forwarding& native, std::uintptr_t caller, void* manager,
    void* request, NativeRangeReader read, void* context)
{
    auto* const active = submitting_;
    if (active && caller == active->api_.image + active->api_.sites->add_return)
        return active->route(native, caller, manager, request, read, context);
    return NativeNasWaterRegistration::dispatch(native, caller, manager, request, read, context);
}

bool NativeNasCurtainCreation::route(const Forwarding& native, std::uintptr_t caller, void* manager,
    void* request, NativeRangeReader read, void* context)
{
    const auto error = native.get_error();
    const auto refuse = [&] {
        native.set_error(error);
        return false;
    };
    if (seen_add_ || reinterpret_cast<std::uintptr_t>(manager) != phase_.manager || !source_current(read, context))
        return refuse();
    seen_add_ = true;
    const Reader copy{read, context};
    if (!target_.AcquireSceneOnly(phase_, api_.owner.native, reinterpret_cast<std::uintptr_t>(request), copy))
        return refuse();
    scene_ = target_.Scene(phase_, copy);
    effect_ = inspect_nas_private_curtain(
        api_.image, scene_, nas_curtain_effect_references[frozen_], true, read, context, api_.sites->scene);
    const NativeNasWaterRegistration::Target target{phase_, scene_, collection_, owner_.WeakSlot(phase_, copy)};
    if (!effect_ || !registration_.begin({api_.image, api_.owner.native, add_current, api_.sites->add_return}, target))
        return refuse();
    native.set_error(error);
    const bool added = NativeNasWaterRegistration::dispatch(native, caller, manager, request, read, context);
    registration_.end(scene_);
    return added;
}

std::optional<NativeNasCurtainCreation::Result> NativeNasCurtainCreation::active_scene(
    const Phase& phase, NativeRangeReader read, void* context) const
{
    const Reader copy{read, context};
    std::uintptr_t cell = 0, confirmed = 0;
    const auto weak = owner_.WeakSlot(phase, copy);
    if (!accepted_ || !phase_.Same(phase) || !weak || target_.Scene(phase, copy) != scene_
        || owner_.Collection(phase, copy) != collection_ || !copy(&cell, weak, sizeof(cell))
        || !copy(&confirmed, scene_ + 0x78, sizeof(confirmed)) || !cell || confirmed != cell)
        return {};
    return inspect_nas_private_curtain(api_.image, scene_, nas_curtain_effect_references[frozen_],
                                      false, read, context, api_.sites->scene) == effect_
        && copy(&confirmed, scene_ + 0x78, sizeof(confirmed)) && confirmed == cell
        && owner_.Collection(phase, copy) == collection_
        ? std::optional{Result{scene_, effect_, collection_}} : std::nullopt;
}

bool NativeNasCurtainCreation::release_after_streaming(
    const Phase& phase, NativeRangeReader read, void* context)
{
    if (!registered_ || !phase_.Same(phase) || !api_.owner.current(phase)) return false;
    if (target_.Owned()) {
        const Reader copy{read, context};
        const auto retired = [&] {
            std::uintptr_t type = 0, owner_cell = 0;
            std::uint8_t dead = 0;
            return copy(&type, scene_, sizeof(type)) && type == api_.owner.native.sceneVt
                && copy(&dead, scene_ + 0x3d, sizeof(dead)) && dead == 1
                && copy(&owner_cell, scene_ + 0x78, sizeof(owner_cell)) && !owner_cell;
        };
        if (!retired() || !api_.owner.current(phase) || !retired() || !target_.Release(phase)) return false;
        streamed_target_released_ = true;
    }
    if (!streamed_target_released_ || (owner_.Owned() && !owner_.Release(phase))) return false;
    registered_ = accepted_ = false;
    return true;
}

bool NativeNasCurtainCreation::release_before_world(const Phase& phase, water_scene_graph::Current draining)
{
    if (!(target_.Owned() || owner_.Owned() || attempted_)) return true;
    if (!phase_.Same(phase) || !draining || !draining(phase)) return false;
    if (target_.Owned() && !target_.Release(phase)) return false;
    if (owner_.Owned() && !owner_.Release(phase)) return false;
    // The host owns a separate One-Scene slot per world. An attempted native
    // Add stays closed until normal teardown finishes.
    registered_ = accepted_ = false;
    return true;
}

}  // namespace pywel
