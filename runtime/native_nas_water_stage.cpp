#include "native_nas_water_stage.hpp"

#include "native_water_scene_walk.hpp"

#include <algorithm>
#include <array>

namespace pywel {
namespace {

using Api = NativeNasWaterStage::Api;
using Phase = NativeNasWaterStage::Phase;
using Graph = water_scene_walk::Graph;
constexpr std::uintptr_t mesh_table = 0x601c330;
constexpr std::uintptr_t collection_table = 0x60eaba0;
constexpr std::uintptr_t descriptor_table = 0x590bcf8;

struct Read {
    NativeRangeReader provider;
    void* context;

    bool operator()(void* out, std::uintptr_t address, std::size_t size) const noexcept
    {
        constexpr std::uintptr_t limit = 0x00007fffffff0000;
        return provider && address >= 0x10000 && size && size <= limit && address <= limit - size
            && provider(context, address, {static_cast<std::uint8_t*>(out), size}) == size;
    }

    template<class T> bool at(std::uintptr_t address, T& value) const noexcept
    {
        return (*this)(&value, address, sizeof(value));
    }
};

bool walk(const Api& api, Read read, std::uintptr_t scene, bool fresh, Graph& output)
{
    return water_scene_walk::Inspect(scene, api.request.sceneVt, api.image + mesh_table, fresh, read, output);
}

std::uintptr_t root_mesh(const Graph& graph)
{
    if (graph.meshes.size() != 1 || graph.meshes.front().scene != graph.nodes.front().scene) {
        return 0;
    }
    return graph.meshes.front().component;
}

bool complete_members(const Graph& graph)
{
    return std::ranges::all_of(graph.nodes, [](const auto& node) {
        return node.scene && std::ranges::all_of(node.components, [](const auto& component) {
            return component.object != 0;
        });
    });
}

bool same_objects(const Graph& before, const Graph& after)
{
    if (before.nodes.size() != after.nodes.size()) {
        return false;
    }
    for (std::size_t i = 0; i < before.nodes.size(); ++i) {
        const auto& a = before.nodes[i];
        const auto& b = after.nodes[i];
        if (a.scene != b.scene || a.type != b.type || a.parent != b.parent
            || !std::ranges::equal(a.components, b.components, [](const auto& x, const auto& y) {
                return x.object == y.object && x.type == y.type;
            })) {
            return false;
        }
    }
    return true;
}

bool source_ready(const Api& api, const Phase& phase, Read read, const NativeNasWaterScene& source)
{
    std::uintptr_t link = 0, header = 0;
    std::uint8_t scene_state = 0, mesh_ready = 0, flags = 0;
    return api.source_current(source.scene, phase)
        && read.at(source.scene + 0x58, scene_state) && scene_state >= 5
        && read.at(source.mesh + 0x5b, mesh_ready) && mesh_ready
        && read.at(source.mesh + 0x1a, flags) && !(flags & 2)
        && read.at(source.mesh + 0x60, link) && read.at(link + 8, header)
        && header == source.scene + 0x28;
}

struct Operation {
    const Api& api;
    Read read;
    const NativeNasWaterScene* original = nullptr;
    const Graph* original_members = nullptr;
    const Graph* clone_members = nullptr;
    Graph* clone_output = nullptr;
    const water_scene_graph::Graph* target = nullptr;
    std::uintptr_t mesh = 0;
    NativeNasWaterRegistration* registration = nullptr;
    const water_scene_graph::Owner* owner = nullptr;
    const water_pami::Family* family = nullptr;
    const water_pami::Evidence* binding = nullptr;
};

thread_local const Operation* operation = nullptr;

struct OperationScope {
    explicit OperationScope(const Operation& value) noexcept { operation = &value; }
    ~OperationScope() { operation = nullptr; }
};

bool clone_source(std::uintptr_t scene, const Phase& phase)
{
    if (!operation || !operation->clone_members || !operation->api.current(phase)
        || scene != operation->clone_members->nodes.front().scene) {
        return false;
    }
    const auto& op = *operation;
    const bool natural = op.original && scene == op.original->scene;
    Graph current;
    return (!natural || (source_ready(op.api, phase, op.read, *op.original)
                        && op.api.quiescent(reinterpret_cast<void*>(scene))))
        && walk(op.api, op.read, scene, !natural, current) && same_objects(*op.clone_members, current);
}

bool still_bound(const Operation& op)
{
    return op.binding && op.family && op.family->parent && op.family->mode == 3
        && op.family->role == water_pami::Role::WaterSurface
        && read_nas_water_resource_pair(op.api.image, op.mesh, op.read.provider, op.read.context)
            == NativeNasWaterResourcePair{op.binding->parent, op.binding->child}
        && matches_nas_water_mesh_reference(op.api.image, op.mesh, op.family->parent,
                                             op.read.provider, op.read.context);
}

bool route_current(const NativeNasWaterRegistration::Target& target)
{
    if (!operation || !operation->registration) {
        return false;
    }
    const auto& op = *operation;
    return op.api.current(target.phase) && op.api.source_current(op.original->scene, target.phase)
        && op.target->Scene(target.phase, op.read) == target.scene
        && op.owner->Collection(target.phase, op.read) == target.collection
        && op.owner->WeakSlot(target.phase, op.read) == target.weak_slot
        && still_bound(op);
}

bool route_root(std::uintptr_t manager, const Phase& phase)
{
    return operation && operation->registration && manager == phase.manager && operation->api.current(phase);
}

bool route_begin(std::uintptr_t scene, std::uintptr_t weak, const Phase& phase)
{
    if (!operation || !operation->registration) {
        return false;
    }
    const auto& op = *operation;
    const auto collection = op.owner->Collection(phase, op.read);
    return collection && op.registration->begin({op.api.image, op.api.request, route_current},
                                                {phase, scene, collection, weak});
}

void route_end(std::uintptr_t scene, const Phase&)
{
    if (operation && operation->registration) {
        operation->registration->end(scene);
    }
}

bool fresh_output(std::uintptr_t scene, const Phase& phase)
{
    if (!operation || !operation->clone_members || !operation->api.current(phase)) {
        return false;
    }
    const auto& op = *operation;
    Graph current;
    if (op.registration) {
        return op.target->Scene(phase, op.read) == scene && still_bound(op)
            && walk(op.api, op.read, scene, true, current) && same_objects(*op.clone_members, current)
            && op.api.source_current(op.original->scene, phase);
    }
    if (!op.clone_output || !walk(op.api, op.read, scene, true, current) || !root_mesh(current)
        || !water_scene_walk::EquivalentFresh(*op.clone_members, current)
        || (op.original_members != op.clone_members
            && !water_scene_walk::EquivalentFresh(*op.original_members, current))) {
        return false;
    }
    *op.clone_output = std::move(current);
    return true;
}

bool fresh_mesh(std::uintptr_t mesh, const Phase& phase)
{
    if (!operation || !operation->target || operation->mesh != mesh || operation->target->Attempted()) {
        return false;
    }
    const auto& op = *operation;
    const auto scene = op.target->Scene(phase, op.read);
    std::uintptr_t owner = 0, container = 0, entries = 0;
    std::uint32_t count = 0;
    std::array<std::uintptr_t, 64> components{};
    return scene && op.read.at(scene + 0x78, owner) && !owner
        && op.read.at(scene + 0x108, container) && !container
        && op.read.at(scene + 0x218, count) && count && count <= components.size()
        && op.read.at(scene + 0x210, entries)
        && op.read(components.data(), entries, count * sizeof(std::uintptr_t))
        && std::count(components.begin(), components.begin() + count, mesh) == 1;
}

bool witness(const water_pami::FreshWitness& value, const Phase& phase)
{
    return operation && value.graph == reinterpret_cast<std::uintptr_t>(operation->target)
        && value.scene == operation->target->Scene(phase, operation->read)
        && fresh_mesh(value.mesh, phase);
}

}  // namespace

NativeNasWaterStage::State NativeNasWaterStage::prepare(
    const Api& api, const Phase& phase, const NativeNasWaterScene& source, const water_scene_lease::Lease& lease,
    const water_pami::Owner& donor, const water_pami::Family& family, NativeRangeReader provider, void* context)
{
    if (state_ != State::waiting) {
        return phase_.Same(phase) ? state_ : State::refused;
    }
    if (operation || !api.current || !api.source_current || !api.quiescent
        || !api.begin || !api.end || !api.bind || !api.current(phase)
        || family.mode != 3 || family.role != water_pami::Role::WaterSurface || !donor.Ready(phase, family)) {
        return State::waiting;
    }
    const Read read{provider, context};
    if (!source_ready(api, phase, read, source) || lease.Scene(phase, read) != source.scene) {
        return State::waiting;
    }
    Graph original, keeper, solid;
    const auto initial = read_nas_water_resource_pair(api.image, source.mesh, provider, context);
    if (!initial || !walk(api, read, source.scene, false, original) || !complete_members(original)
        || root_mesh(original) != source.mesh
        || !api.quiescent(reinterpret_cast<void*>(source.scene))) {
        return State::waiting;
    }

    api_ = api;
    phase_ = phase;
    state_ = State::refused;
    try {
        Operation op{api, read, &source, &original, &original, &keeper};
        const OperationScope scope(op);
        const water_scene_graph::OwnerApi owner_api{api.request, api.current, api.image + collection_table};
        water_scene_graph::Api graph_api{};
        graph_api.type = api.metadata;
        graph_api.clone = api.clone;
        graph_api.current = api.current;
        graph_api.source = clone_source;
        graph_api.fresh = fresh_output;
        graph_api.native = api.request;
        graph_api.descriptorVt = api.image + descriptor_table;
        if (api.create && api.uuid) {
            graph_api.createInternal = api.create;
            graph_api.uuid = api.uuid;
            graph_api.root = route_root;
            graph_api.routeBegin = route_begin;
            graph_api.routeEnd = route_end;
        }

        const auto stage_graph = [&] {
            if (!graph_api.CanClone() || !owner_.Acquire(owner_api, phase, lease, read)
                || !keeper_.Clone(graph_api, phase, lease, read)
                || !matches_nas_water_mesh_reference(api.image, root_mesh(keeper), nas_water_original_path,
                                                     provider, context)) {
                return false;
            }
            op.clone_members = &keeper;
            op.clone_output = &solid;
            if (!solid_.Clone(graph_api, phase, keeper_, read)) {
                return false;
            }
            solid_mesh_ = root_mesh(solid);
            op.target = &solid_;
            op.mesh = solid_mesh_;
            const water_fresh_mesh::Api guard_api{api.begin, api.end, api.current, fresh_mesh, api.image + mesh_table};
            const auto owner = owner_.Collection(phase, read);
            if (!owner || !api.source_current(source.scene, phase)
                || !guard_.Enter(guard_api, phase, solid_mesh_, read)) {
                return false;
            }
            const water_pami::FreshWitness target{phase, solid.nodes.front().scene, solid_mesh_, owner,
                reinterpret_cast<std::uintptr_t>(&solid_), true, true, witness};
            const auto* reference = donor.BorrowForBind(phase, family, target);
            const bool bind_allowed = reference && api.source_current(source.scene, phase);
            if (bind_allowed) {
                api.bind(reinterpret_cast<void*>(solid_mesh_), reference);
            }
            const bool ended = guard_.Exit(phase, read);

            water_pami::Evidence expected{};
            Graph after, keeper_after, solid_after;
            const bool bound_verified = bind_allowed && ended && donor.Ready(phase, family, &expected)
                && read_nas_water_resource_pair(api.image, solid_mesh_, provider, context)
                    == NativeNasWaterResourcePair{expected.parent, expected.child}
                && matches_nas_water_mesh_reference(api.image, solid_mesh_, family.parent, provider, context)
                && source_ready(api, phase, read, source) && owner_.Collection(phase, read) == owner
                && read_nas_water_resource_pair(api.image, source.mesh, provider, context) == initial
                && walk(api, read, source.scene, false, after) && same_objects(original, after)
                && walk(api, read, keeper_.Scene(phase, read), true, keeper_after) && same_objects(keeper, keeper_after)
                && matches_nas_water_mesh_reference(api.image, root_mesh(keeper_after), nas_water_original_path,
                                                    provider, context)
                && walk(api, read, solid_.Scene(phase, read), true, solid_after) && same_objects(solid, solid_after);
            if (bound_verified) {
                original_ = source;
                original_binding_ = *initial;
                solid_members_ = std::move(solid_after);
                solid_binding_ = expected;
            }
            return bound_verified;
        };
        if (stage_graph()) {
            state_ = State::staged;
        }
    } catch (...) {
        // Release anything already retained while this queue still owns it.
    }
    if (state_ == State::refused) {
        release_graphs(provider, context);
    }
    return state_;
}

bool NativeNasWaterStage::submit(
    const Phase& phase, const water_pami::Family& family, NativeRangeReader provider, void* context)
{
    if (operation || state_ != State::staged || !phase_.Same(phase) || !api_.create || !api_.uuid
        || !api_.current(phase) || solid_.Attempted() || registration_.receipt().scene) {
        return false;
    }
    const Read read{provider, context};
    const auto scene = solid_.Scene(phase, read);
    if (!scene) {
        return false;
    }
    const Operation op{api_, read, &original_, nullptr, &solid_members_, nullptr, &solid_, solid_mesh_,
                       &registration_, &owner_, &family, &solid_binding_};
    const OperationScope scope(op);
    bool returned = false;
    try {
        returned = solid_.Submit(phase.manager, owner_, original_.transform, phase, read);
    } catch (...) {
        // A failed preflight or native return never grants a second registration.
        registration_.end(scene);
    }
    registration_.factory_result(solid_.Attempted(), returned);
    const auto receipt = registration_.receipt();
    return receipt.factory_returned_scene && receipt.add == NativeNasWaterRegistration::Add::accepted;
}

NativeNasWaterCollisionEvidence NativeNasWaterStage::solid_readiness(
    const Phase& phase, const water_pami::Owner& donor, const water_pami::Family& family,
    NativeRangeReader provider, void* context) const
{
    using Gate = NativeNasWaterCollisionGate;
    const auto receipt = registration_.receipt();
    if (state_ != State::staged || !phase_.Same(phase) || !solid_.Attempted()
        || !receipt.factory_returned_scene || receipt.add != NativeNasWaterRegistration::Add::accepted
        || !receipt.initialization_completed || !api_.current(phase)) {
        return {Gate::registration};
    }

    const Read read{provider, context};
    const auto scene = solid_.Scene(phase, read);
    const auto collection = owner_.Collection(phase, read);
    if (!scene || scene != receipt.scene || !collection) {
        return {Gate::collection};
    }

    const NativeNasWaterResourcePair pair{solid_binding_.parent, solid_binding_.child};
    const auto donor_current = [&] {
        water_pami::Evidence expected;
        return family.mode == 3 && family.role == water_pami::Role::WaterSurface
            && donor.Ready(phase, family, &expected) && pair == NativeNasWaterResourcePair{expected.parent, expected.child};
    };
    if (!donor_current()) {
        return {Gate::family};
    }

    const NativeNasWaterCollisionTarget target{api_.image, scene, solid_mesh_, collection, family.parent, pair};
    auto evidence = inspect_nas_water_solid_collision(target, provider, context);
    if (evidence.gate != Gate::ready) {
        return evidence;
    }
    if (!api_.get_transform) {
        evidence.gate = Gate::transform;
        return evidence;
    }
    if (solid_.Scene(phase, read) != scene || owner_.Collection(phase, read) != collection) {
        evidence.gate = Gate::changed;
        return evidence;
    }

    alignas(16) water_scene_graph::TiledTransform storage{}, observed{};
    const auto* native = api_.get_transform(reinterpret_cast<void*>(scene), &storage);
    if (native == &storage) {
        observed = storage;
    } else if (!read(&observed, reinterpret_cast<std::uintptr_t>(native), sizeof(observed))) {
        evidence.gate = Gate::transform;
        return evidence;
    }
    const auto height = measure_nas_water_height(original_.transform, observed);
    if (height) {
        evidence.height_delta = *height;
    }
    if (!height || std::abs(*height) > .01) {
        evidence.gate = Gate::transform;
        return evidence;
    }

    if (solid_.Scene(phase, read) != scene || owner_.Collection(phase, read) != collection || !donor_current()) {
        evidence.gate = Gate::changed;
        return evidence;
    }
    const auto current = inspect_nas_water_solid_collision(target, provider, context);
    if (current.gate != Gate::ready || current.container != evidence.container || current.attachments != evidence.attachments) {
        evidence.gate = Gate::changed;
    }
    return evidence;
}

bool NativeNasWaterStage::prepare_original_retirement(
    const NativeNasWaterRetirement::Api& api, const NativeNasWaterRetirement::Context& context,
    const water_scene_lease::Lease& source, const water_pami::Owner& donor, const water_pami::Family& family,
    NativeRangeReader read, void* opaque)
{
    const Read source_read{read, opaque};
    if (!original_.scene || source.Scene(context.phase, source_read) != original_.scene
        || !api_.source_current(original_.scene, context.phase)
        || solid_readiness(context.phase, donor, family, read, opaque).gate != NativeNasWaterCollisionGate::ready) {
        return false;
    }
    const auto captured = read_nas_water_baseline(api_.image, original_.mesh, read, opaque);
    if (!captured || captured->resources != original_binding_
        || !original_retirement_.prepare(api, context, source, owner_, read, opaque)) {
        return false;
    }
    baseline_ = captured;
    return true;
}

bool NativeNasWaterStage::submit_original_retirement(
    const NativeNasWaterRetirement::Context& context, const water_scene_lease::Lease& source,
    const water_pami::Owner& donor, const water_pami::Family& family, NativeRangeReader read, void* opaque)
{
    return baseline_ && original_.scene && original_retirement_.tracks(original_.scene) && !original_retirement_.attempted()
        && source.Scene(context.phase, Read{read, opaque}) == original_.scene
        && solid_readiness(context.phase, donor, family, read, opaque).gate == NativeNasWaterCollisionGate::ready
        && original_retirement_.submit(context, source, owner_, read, opaque);
}

bool NativeNasWaterStage::owned() const noexcept
{
    return solid_.Owned() || solid_.Quarantined() || keeper_.Owned() || keeper_.Quarantined()
        || owner_.Owned() || owner_.Quarantined() || guard_.Active();
}

bool NativeNasWaterStage::release_graphs(NativeRangeReader provider, void* context)
{
    if (!owned()) {
        return true;
    }
    if (operation || !api_.current(phase_)) {
        return false;
    }
    const Read read{provider, context};
    const Operation op{api_, read, nullptr, nullptr, nullptr, nullptr, &solid_, solid_mesh_};
    const OperationScope scope(op);
    if ((guard_.Active() && !guard_.Exit(phase_, read))
        || (solid_.Owned() && !solid_.Release(phase_))
        || (keeper_.Owned() && !keeper_.Release(phase_))
        || (owner_.Owned() && !owner_.Release(phase_))) {
        return false;
    }
    return !owned();
}

bool NativeNasWaterStage::release(const Phase& phase, NativeRangeReader read, void* context)
{
    if (state_ == State::waiting) {
        return true;
    }
    // An attempted native create needs an explicit retirement receipt, even
    // when Add refused or the factory did not return its candidate.
    if (!phase_.Same(phase) || solid_.Attempted() || !registration_.reset_unattempted()
        || !release_graphs(read, context)) {
        return false;
    }
    api_ = {};
    phase_ = {};
    original_ = {};
    original_binding_ = {};
    baseline_.reset();
    solid_members_ = {};
    solid_binding_ = {};
    solid_mesh_ = 0;
    state_ = State::waiting;
    return true;
}

}  // namespace pywel
