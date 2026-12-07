#include "native_nas_water_stage.hpp"
#include "nas_diagnostics.hpp"

#include "nas_water_assets.hpp"
#include "native_water_scene_walk.hpp"

#include <algorithm>
#include <array>

namespace pywel {
namespace {

using Api = NativeNasWaterStage::Api;
using Phase = NativeNasWaterStage::Phase;
using Graph = water_scene_walk::Graph;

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
    return water_scene_walk::Inspect(scene, api.request.sceneVt, api.image + api.types.mesh, fresh, read, output,
                                     {}, api.types.layout);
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
    std::string_view path{};
    NativeNasWaterResourcePair binding{};
    const water_scene_graph::Graph* retained_keeper = nullptr;
    const Graph* keeper_members = nullptr;
};

thread_local const Operation* operation = nullptr;

struct OperationScope {
    nas_diagnostics::OwnedCall diagnostic_call;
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

bool bound_mesh(const Api& api, Read read, std::uintptr_t mesh, std::string_view path,
                const NativeNasWaterResourcePair& binding)
{
    return read_nas_water_resource_pair(api.image, mesh, read.provider, read.context, api.types) == binding
        && matches_nas_water_mesh_reference(api.image, mesh, path, read.provider, read.context, api.types);
}

bool still_bound(const Operation& op)
{
    return bound_mesh(op.api, op.read, op.mesh, op.path, op.binding);
}

bool route_origin(const Operation& op, const Phase& phase)
{
    if (!op.retained_keeper) {
        return op.original && op.api.source_current(op.original->scene, phase);
    }
    const auto keeper = op.retained_keeper->Scene(phase, op.read);
    std::uintptr_t owner = 0, container = 0;
    return keeper && keeper == op.keeper_members->nodes.front().scene
        && op.read.at(keeper + 0x78, owner) && !owner
        && op.read.at(keeper + 0x108, container) && !container
        && bound_mesh(op.api, op.read, root_mesh(*op.keeper_members), nas_water_original_path, op.binding);
}

bool route_current(const NativeNasWaterRegistration::Target& target)
{
    if (!operation || !operation->registration) {
        return false;
    }
    const auto& op = *operation;
    return op.api.current(target.phase) && route_origin(op, target.phase)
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
    return collection && op.registration->begin(
        {op.api.image, op.api.request, route_current, op.api.registration_add_return},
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
            && route_origin(op, phase);
    }
    if (!op.clone_output || !walk(op.api, op.read, scene, true, current) || !root_mesh(current)
        || !water_scene_walk::EquivalentFresh(*op.clone_members, current)
        || (op.retained_keeper && (scene == op.original->scene || root_mesh(current) == op.original->mesh))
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
        && op.read.at(scene + op.api.types.layout.component_count, count) && count && count <= components.size()
        && op.read.at(scene + op.api.types.layout.components, entries)
        && op.read(components.data(), entries, count * sizeof(std::uintptr_t))
        && std::count(components.begin(), components.begin() + count, mesh) == 1;
}

bool witness(const water_pami::FreshWitness& value, const Phase& phase)
{
    return operation && value.graph == reinterpret_cast<std::uintptr_t>(operation->target)
        && value.scene == operation->target->Scene(phase, operation->read)
        && fresh_mesh(value.mesh, phase);
}

water_scene_graph::Api graph_api(const Api& api)
{
    water_scene_graph::Api graph{};
    graph.type = api.metadata;
    graph.clone = api.clone;
    graph.current = api.current;
    graph.source = clone_source;
    graph.fresh = fresh_output;
    graph.native = api.request;
    graph.descriptorVt = api.image + api.types.descriptor;
    if (api.create && api.uuid) {
        graph.createInternal = api.create;
        graph.uuid = api.uuid;
        graph.root = route_root;
        graph.routeBegin = route_begin;
        graph.routeEnd = route_end;
    }
    return graph;
}

bool submit_registered(water_scene_graph::Graph& graph, const Operation& op, const Phase& phase,
                       const water_scene_graph::TiledTransform& transform)
{
    const auto scene = graph.Scene(phase, op.read);
    if (!scene || graph.Attempted() || op.registration->receipt().scene) {
        return false;
    }
    const OperationScope scope(op);
    bool returned = false;
    try {
        returned = graph.Submit(phase.manager, *op.owner, transform, phase, op.read);
    } catch (...) {
        op.registration->end(scene);
    }
    op.registration->factory_result(graph.Attempted(), returned);
    const auto receipt = op.registration->receipt();
    return receipt.factory_returned_scene && receipt.add == NativeNasWaterRegistration::Add::accepted;
}

template<class Resolve, class Inspect, class Confirm>
NativeNasWaterCollisionEvidence measure_collision(
    const Api& api, const Phase& phase, Read read, Resolve resolve,
    const water_scene_graph::Owner& owner, const NativeNasWaterCollisionTarget& target,
    const water_scene_graph::TiledTransform& authored, Inspect inspect, Confirm confirm)
{
    using Gate = NativeNasWaterCollisionGate;
    auto evidence = inspect();
    if (evidence.gate != Gate::ready) {
        return evidence;
    }
    if (!api.get_transform) {
        evidence.gate = Gate::transform;
        return evidence;
    }
    const auto current = [&] {
        return resolve() == target.scene && owner.Collection(phase, read) == target.collection;
    };
    if (!current()) {
        evidence.gate = Gate::changed;
        return evidence;
    }
    alignas(16) water_scene_graph::TiledTransform storage{}, observed{};
    const auto* native = api.get_transform(reinterpret_cast<void*>(target.scene), &storage);
    if (native == &storage) {
        observed = storage;
    } else if (!read(&observed, reinterpret_cast<std::uintptr_t>(native), sizeof(observed))) {
        evidence.gate = Gate::transform;
        return evidence;
    }
    const auto height = measure_nas_water_height(authored, observed);
    if (height) {
        evidence.height_delta = *height;
        evidence.read_mask |= 8;
    }
    if (!height || std::abs(*height) > .01) {
        evidence.gate = Gate::transform;
        return evidence;
    }
    if (!current() || !confirm()) {
        evidence.gate = Gate::changed;
        return evidence;
    }
    const auto after = inspect();
    if (after.gate != Gate::ready || after.container != evidence.container || after.attachments != evidence.attachments) {
        evidence.gate = Gate::changed;
    }
    return evidence;
}

}  // namespace

NativeNasWaterStage::State NativeNasWaterStage::prepare(
    const Api& api, const Phase& phase, const NativeNasWaterScene& source, const water_scene_lease::Lease& lease,
    const water_pami::Owner& donor, const water_pami::Family& family, NativeRangeReader provider, void* context,
    const Resident* resident)
{
    const nas_diagnostics::OwnedCall diagnostic_call;
    if (state_ != State::waiting) {
        return phase_.Same(phase) && (state_ == State::refused || ice_mode_ == family.mode)
            ? state_ : State::refused;
    }
    if (operation || !api.current || !api.source_current || !api.quiescent
        || !api.begin || !api.end || !api.bind || !api.current(phase)
        || (!nas_water_ice_mode(family.mode) && !(resident && family.mode == static_cast<int>(IceCover::open)))
        || family.role != water_pami::Role::WaterSurface || !donor.Ready(phase, family)) {
        return State::waiting;
    }
    const Read read{provider, context};
    if (!source_ready(api, phase, read, source) || lease.Scene(phase, read) != source.scene) {
        return State::waiting;
    }
    const auto source_path = resident ? resident->parent_path : nas_water_original_path;
    const auto initial = resident
        ? std::optional{NativeNasWaterBaselineEvidence{resident->resources}}
        : read_nas_water_baseline(api.image, source.mesh, provider, context, api.types);
    Graph original, keeper, solid;
    if (!initial || (resident
        && (!matches_nas_water_mesh_reference(api.image, source.mesh, source_path, provider, context, api.types)
            || read_nas_water_resource_pair(api.image, source.mesh, provider, context, api.types) != initial->resources
            || family.mode == static_cast<int>(resident->cover)))
        || !walk(api, read, source.scene, false, original) || !complete_members(original)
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
        const water_scene_graph::OwnerApi owner_api{api.request, api.current, api.image + api.types.collection};
        const auto graph = graph_api(api);

        const auto stage_graph = [&] {
            if (!graph.CanClone() || !owner_.Acquire(owner_api, phase, lease, read)
                || !keeper_.Clone(graph, phase, lease, read)
                || !matches_nas_water_mesh_reference(api.image, root_mesh(keeper), source_path,
                                                     provider, context, api.types)) {
                return false;
            }
            op.clone_members = &keeper;
            op.clone_output = &solid;
            if (!solid_.Clone(graph, phase, keeper_, read)) {
                return false;
            }
            solid_mesh_ = root_mesh(solid);
            op.target = &solid_;
            op.mesh = solid_mesh_;
            const water_fresh_mesh::Api guard_api{api.begin, api.end, api.current, fresh_mesh, api.image + api.types.mesh};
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
                && read_nas_water_resource_pair(api.image, solid_mesh_, provider, context, api.types)
                    == NativeNasWaterResourcePair{expected.parent, expected.child}
                && matches_nas_water_mesh_reference(api.image, solid_mesh_, family.parent, provider, context, api.types)
                && source_ready(api, phase, read, source) && owner_.Collection(phase, read) == owner
                && read_nas_water_resource_pair(api.image, source.mesh, provider, context, api.types) == initial->resources
                && walk(api, read, source.scene, false, after) && same_objects(original, after)
                && walk(api, read, keeper_.Scene(phase, read), true, keeper_after) && same_objects(keeper, keeper_after)
                && matches_nas_water_mesh_reference(api.image, root_mesh(keeper_after), source_path,
                                                    provider, context, api.types)
                && walk(api, read, solid_.Scene(phase, read), true, solid_after) && same_objects(solid, solid_after);
            if (bound_verified) {
                original_ = source;
                original_binding_ = initial->resources;
                baseline_ = initial;
                if (resident) {
                    resident_path_ = source_path;
                    resident_cover_ = resident->cover;
                }
                keeper_members_ = std::move(keeper_after);
                solid_members_ = std::move(solid_after);
                solid_binding_ = expected;
                ice_mode_ = family.mode;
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
    const nas_diagnostics::OwnedCall diagnostic_call;
    if (operation || state_ != State::staged || !phase_.Same(phase) || !api_.create || !api_.uuid
        || !api_.current(phase) || !family.parent || ice_mode_ != family.mode
        || family.role != water_pami::Role::WaterSurface) {
        return false;
    }
    const Operation op{api_, {provider, context}, &original_, nullptr, &solid_members_, nullptr, &solid_, solid_mesh_,
                       &registration_, &owner_, family.parent, {solid_binding_.parent, solid_binding_.child}};
    return submit_registered(solid_, op, phase, original_.transform);
}

NativeNasWaterCollisionEvidence NativeNasWaterStage::ice_readiness(
    const Phase& phase, const water_pami::Owner& donor, const water_pami::Family& family,
    NativeRangeReader provider, void* context) const
{
    using Gate = NativeNasWaterCollisionGate;
    const auto report = [&](NativeNasWaterCollisionEvidence evidence) {
        record_nas_water_collision_evidence(evidence,
            {phase.manager, phase.generation, phase.thread, static_cast<std::uint64_t>(ice_mode_)});
        return evidence;
    };
    const auto receipt = registration_.receipt();
    if (state_ != State::staged || !phase_.Same(phase) || !solid_.Attempted()
        || !receipt.factory_returned_scene || receipt.add != NativeNasWaterRegistration::Add::accepted
        || !receipt.initialization_completed || !api_.current(phase)) {
        return report({Gate::registration});
    }

    const Read read{provider, context};
    const auto scene = solid_.Scene(phase, read);
    const auto collection = owner_.Collection(phase, read);
    if (!scene || scene != receipt.scene || !collection) {
        return report({Gate::collection});
    }

    const NativeNasWaterResourcePair pair{solid_binding_.parent, solid_binding_.child};
    const bool thin = ice_mode_ == 1;
    const bool fluid = resident_cover_ && (thin || ice_mode_ == static_cast<int>(IceCover::open));
    const auto donor_current = [&] {
        water_pami::Evidence expected;
        return family.mode == ice_mode_ && family.role == water_pami::Role::WaterSurface
            && donor.Ready(phase, family, &expected) && pair == NativeNasWaterResourcePair{expected.parent, expected.child}
            && (!(thin || fluid) || api_.quiescent(reinterpret_cast<void*>(scene)));
    };
    if (!donor_current() || (thin && !baseline_)) {
        return report({Gate::family});
    }

    const NativeNasWaterCollisionTarget target{api_.image, scene, solid_mesh_, collection, family.parent, pair, api_.types};
    return report(measure_collision(api_, phase, read, [&] { return solid_.Scene(phase, read); }, owner_, target, original_.transform,
        [&] {
            if (fluid) {
                return inspect_nas_water_fluid_collision(target, provider, context);
            }
            return thin ? inspect_nas_water_thin_collision(target, *baseline_, provider, context)
                        : inspect_nas_water_solid_collision(target, provider, context);
        }, donor_current));
}

bool NativeNasWaterStage::prepare_original_retirement(
    const NativeNasWaterRetirement::Api& api, const NativeNasWaterRetirement::Context& context,
    const water_scene_lease::Lease& source, const water_pami::Owner& donor, const water_pami::Family& family,
    NativeRangeReader read, void* opaque)
{
    const Read source_read{read, opaque};
    if (!original_.scene || source.Scene(context.phase, source_read) != original_.scene
        || !api_.source_current(original_.scene, context.phase)) {
        return false;
    }
    if (resident_cover_) {
        using Gate = NativeNasWaterCollisionGate;
        return original_readiness(context.phase, source, read, opaque).gate == Gate::ready
            && ice_readiness(context.phase, donor, family, read, opaque).gate == Gate::ready
            && original_retirement_.prepare(api, context, source, owner_, read, opaque);
    }
    const auto captured = read_nas_water_baseline(api_.image, original_.mesh, read, opaque, api_.types);
    if (!captured || captured->resources != original_binding_) {
        return false;
    }
    if (ice_mode_ == 1) {
        baseline_ = captured;
    }
    if (ice_readiness(context.phase, donor, family, read, opaque).gate != NativeNasWaterCollisionGate::ready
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
        && (resident_cover_
            ? original_readiness(context.phase, source, read, opaque).gate == NativeNasWaterCollisionGate::ready
            : ice_mode_ != 1 || read_nas_water_baseline(api_.image, original_.mesh, read, opaque, api_.types) == baseline_)
        && ice_readiness(context.phase, donor, family, read, opaque).gate == NativeNasWaterCollisionGate::ready
        && original_retirement_.submit(context, source, owner_, read, opaque);
}

bool NativeNasWaterStage::finish_original_retirement(const NativeNasWaterRetirement::Context& context)
{
    if (!original_retired_ && baseline_ && phase_.Same(context.phase)
        && original_retirement_.origin() == NativeNasWaterRetirement::Origin::requested
        && original_retirement_.finish(context)) {
        original_retired_ = true;
    }
    return original_retired_ && phase_.Same(context.phase) && api_.current(context.phase);
}

bool NativeNasWaterStage::adopt_replacement(
    const NativeNasWaterRetirement::Context& context, const water_pami::Owner& donor, const water_pami::Family& family,
    water_scene_lease::Lease& destination, NativeNasWaterScene& adopted, Resident& identity,
    NativeRangeReader provider, void* opaque)
{
    using Gate = NativeNasWaterCollisionGate;
    const auto& phase = context.phase;
    const Read read{provider, opaque};
    if (!resident_cover_ || !original_retired_ || original_retirement_.tracking() || solid_retirement_.tracking()
        || destination.Owned() || ice_readiness(phase, donor, family, provider, opaque).gate != Gate::ready) {
        return false;
    }
    const auto scene = solid_.Scene(phase, read);
    const auto* held = solid_.RetainedLease(phase, read);
    if (!held || !held->CloneTo(phase, destination, phase, read)) {
        return false;
    }
    const auto physical = ice_readiness(phase, donor, family, provider, opaque);
    if (destination.Scene(phase, read) != scene || physical.gate != Gate::ready) {
        if (api_.current(phase)) {
            destination.Release(phase);
        }
        return false;
    }
    const NativeNasWaterScene replacement{scene, solid_mesh_, original_.transform};
    const Resident replacement_identity{static_cast<IceCover>(family.mode), family.parent,
                                        {solid_binding_.parent, solid_binding_.child}};
    if (!release_graphs(provider, opaque) || !api_.current(phase) || destination.Scene(phase, read) != scene
        || !registration_.reset_adopted(scene)
        || !original_retirement_.reset_requested_completion(context)) {
        return false;
    }
    clear_stage();
    adopted = replacement;
    identity = replacement_identity;
    return true;
}

bool NativeNasWaterStage::prepare_liquid(const Phase& phase, NativeRangeReader provider, void* context)
{
    if (operation || resident_cover_ || !original_retired_ || !baseline_ || !phase_.Same(phase) || !api_.current(phase)) {
        return false;
    }
    if (liquid_prepared_) {
        return true;
    }
    const Read read{provider, context};
    if (liquid_prepare_attempted_ || liquid_.Owned() || liquid_.Quarantined() || !owner_.Collection(phase, read)
        || !keeper_.Scene(phase, read)
        || !bound_mesh(api_, read, root_mesh(keeper_members_), nas_water_original_path, baseline_->resources)) {
        return false;
    }

    Graph members;
    const Operation op{api_, read, &original_, &solid_members_, &keeper_members_, &members,
                       nullptr, 0, nullptr, nullptr, nas_water_original_path, baseline_->resources,
                       &keeper_, &keeper_members_};
    const OperationScope scope(op);
    liquid_prepare_attempted_ = true;
    try {
        if (liquid_.Clone(graph_api(api_), phase, keeper_, read)
            && bound_mesh(api_, read, root_mesh(members), nas_water_original_path, baseline_->resources)) {
            liquid_mesh_ = root_mesh(members);
            liquid_members_ = std::move(members);
            liquid_prepared_ = true;
        }
    } catch (...) {
        // A detached clone still needs a qualified native release.
    }
    if (!liquid_prepared_ && liquid_.Owned()) {
        liquid_.Release(phase);
    }
    return liquid_prepared_;
}

bool NativeNasWaterStage::submit_liquid(const Phase& phase, NativeRangeReader provider, void* context)
{
    if (operation || !original_retired_ || !liquid_prepared_ || !phase_.Same(phase)
        || !api_.create || !api_.uuid || !api_.current(phase)) {
        return false;
    }
    const Operation op{api_, {provider, context}, &original_, nullptr, &liquid_members_, nullptr, &liquid_, liquid_mesh_,
                       &liquid_registration_, &owner_, nas_water_original_path, baseline_->resources,
                       &keeper_, &keeper_members_};
    return submit_registered(liquid_, op, phase, original_.transform);
}

NativeNasWaterCollisionEvidence NativeNasWaterStage::liquid_readiness(
    const Phase& phase, NativeRangeReader provider, void* context) const
{
    using Gate = NativeNasWaterCollisionGate;
    const auto receipt = liquid_registration_.receipt();
    if (!liquid_prepared_ || !baseline_ || !phase_.Same(phase) || !receipt.factory_returned_scene
        || receipt.add != NativeNasWaterRegistration::Add::accepted || !receipt.initialization_completed
        || !api_.current(phase)) {
        return {Gate::registration};
    }
    const Read read{provider, context};
    const auto scene = liquid_.Scene(phase, read);
    const auto collection = owner_.Collection(phase, read);
    if (!scene || scene != receipt.scene || !collection) {
        return {Gate::collection};
    }
    const auto quiescent = [&] {
        return liquid_.Scene(phase, read) == scene && api_.quiescent(reinterpret_cast<void*>(scene));
    };
    if (!quiescent()) {
        return {Gate::scene};
    }
    const NativeNasWaterCollisionTarget target{api_.image, scene, liquid_mesh_, collection,
                                                nas_water_original_path, baseline_->resources, api_.types};
    return measure_collision(api_, phase, read, [&] { return liquid_.Scene(phase, read); }, owner_, target, original_.transform,
        [&] { return inspect_nas_water_liquid_collision(target, *baseline_, provider, context); }, quiescent);
}

bool NativeNasWaterStage::prepare_solid_retirement(
    const NativeNasWaterRetirement::Api& api, const NativeNasWaterRetirement::Context& context,
    NativeRangeReader provider, void* opaque)
{
    if (liquid_readiness(context.phase, provider, opaque).gate != NativeNasWaterCollisionGate::ready) {
        return false;
    }
    const auto* source = solid_.RetainedLease(context.phase, Read{provider, opaque});
    return source && solid_retirement_.prepare(api, context, *source, owner_, provider, opaque);
}

bool NativeNasWaterStage::submit_solid_retirement(
    const NativeNasWaterRetirement::Context& context, NativeRangeReader provider, void* opaque)
{
    if (liquid_readiness(context.phase, provider, opaque).gate != NativeNasWaterCollisionGate::ready) {
        return false;
    }
    const auto* source = solid_.RetainedLease(context.phase, Read{provider, opaque});
    return source && solid_retirement_.submit(context, *source, owner_, provider, opaque);
}

NativeNasWaterCollisionEvidence NativeNasWaterStage::original_readiness(
    const Phase& phase, const water_scene_lease::Lease& source, NativeRangeReader provider, void* opaque) const
{
    using Gate = NativeNasWaterCollisionGate;
    if (!baseline_ || original_retirement_.attempted() || original_retired_ || !phase_.Same(phase)
        || !api_.current(phase) || !api_.source_current(original_.scene, phase)) {
        return {Gate::registration};
    }
    const Read read{provider, opaque};
    const auto resolve = [&] { return source.Scene(phase, read); };
    const auto collection = owner_.Collection(phase, read);
    if (!collection || resolve() != original_.scene) {
        return {Gate::collection};
    }
    const auto quiescent = [&] {
        return api_.source_current(original_.scene, phase)
            && api_.quiescent(reinterpret_cast<void*>(original_.scene));
    };
    if (!quiescent()) {
        return {Gate::scene};
    }
    const std::string_view path = resident_cover_ ? std::string_view(resident_path_) : nas_water_original_path;
    const NativeNasWaterCollisionTarget target{api_.image, original_.scene, original_.mesh, collection,
                                                path, baseline_->resources, api_.types};
    return measure_collision(api_, phase, read, resolve, owner_, target, original_.transform,
        [&] {
            if (resident_cover_) {
                return *resident_cover_ >= IceCover::thick
                    ? inspect_nas_water_solid_collision(target, provider, opaque)
                    : inspect_nas_water_fluid_collision(target, provider, opaque);
            }
            return inspect_nas_water_liquid_collision(target, *baseline_, provider, opaque);
        }, quiescent);
}

bool NativeNasWaterStage::discard_detached_solid(
    const Phase& phase, const water_scene_lease::Lease& source, NativeRangeReader provider, void* opaque)
{
    using Add = NativeNasWaterRegistration::Add;
    const auto add = registration_.receipt().add;
    if (!solid_.Attempted() || add == Add::accepted || add == Add::forwarding
        || original_readiness(phase, source, provider, opaque).gate != NativeNasWaterCollisionGate::ready) {
        return false;
    }
    const Read read{provider, opaque};
    const auto scene = solid_.Scene(phase, read);
    Graph actual;
    if (!scene || !walk(api_, read, scene, true, actual) || !same_objects(solid_members_, actual)
        || !api_.quiescent(reinterpret_cast<void*>(scene)) || solid_.Scene(phase, read) != scene
        || !api_.source_current(original_.scene, phase) || !solid_.Release(phase)) {
        return false;
    }
    solid_retired_ = true;
    return true;
}

bool NativeNasWaterStage::prepare_solid_rollback(
    const NativeNasWaterRetirement::Api& api, const NativeNasWaterRetirement::Context& context,
    const water_scene_lease::Lease& source, NativeRangeReader provider, void* opaque)
{
    if (!solid_.Attempted()
        || original_readiness(context.phase, source, provider, opaque).gate != NativeNasWaterCollisionGate::ready) {
        return false;
    }
    const auto* ice = solid_.RetainedLease(context.phase, Read{provider, opaque});
    return ice && solid_retirement_.prepare(api, context, *ice, owner_, provider, opaque);
}

bool NativeNasWaterStage::submit_solid_rollback(
    const NativeNasWaterRetirement::Context& context, const water_scene_lease::Lease& source,
    NativeRangeReader provider, void* opaque)
{
    if (original_readiness(context.phase, source, provider, opaque).gate != NativeNasWaterCollisionGate::ready) {
        return false;
    }
    const auto* ice = solid_.RetainedLease(context.phase, Read{provider, opaque});
    return ice && solid_retirement_.submit(context, *ice, owner_, provider, opaque);
}

bool NativeNasWaterStage::finish_solid_retirement(const NativeNasWaterRetirement::Context& context)
{
    if (!solid_retired_ && phase_.Same(context.phase)
        && solid_retirement_.complete(context) && (!solid_.Owned() || solid_.Release(context.phase))
        && solid_retirement_.finish(context)) {
        solid_retired_ = true;
    }
    return solid_retired_ && phase_.Same(context.phase) && api_.current(context.phase);
}

bool NativeNasWaterStage::rearm_resident_after_rollback(
    const NativeNasWaterRetirement::Context& context, const water_scene_lease::Lease& source,
    NativeRangeReader read, void* opaque)
{
    const auto& phase = context.phase;
    if (!resident_cover_ || !solid_retired_ || solid_.Owned() || solid_.Attempted()
        || solid_.Quarantined() || original_retirement_.tracking() || solid_retirement_.tracking()
        || original_readiness(phase, source, read, opaque).gate != NativeNasWaterCollisionGate::ready)
        return false;
    // The failed graph is gone and the original still owns its collision.
    // Drop only the stage's extra references and retire its callback receipts.
    if (!release_graphs(read, opaque) || !api_.current(phase) || !api_.source_current(original_.scene, phase))
        return false;
    if ((solid_retirement_.attempted() || solid_retirement_.origin() != NativeNasWaterRetirement::Origin::none)
        && !solid_retirement_.reset_requested_completion(context)) return false;
    if (!registration_.reset_rolled_back()) return false;
    clear_stage();
    return true;
}

water_scene_graph::Owner::Observation NativeNasWaterStage::observe_collection(
    const Phase& phase, NativeRangeReader read, void* context) const noexcept
{
    return owner_.Observe(phase, Read{read, context});
}

bool NativeNasWaterStage::owned() const noexcept
{
    return solid_.Owned() || solid_.Quarantined() || keeper_.Owned() || keeper_.Quarantined()
        || liquid_.Owned() || liquid_.Quarantined() || owner_.Owned() || owner_.Quarantined() || guard_.Active();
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
        || (liquid_.Owned() && !liquid_.Release(phase_))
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
    if (!phase_.Same(phase) || solid_.Attempted() || liquid_.Attempted()
        || !registration_.reset_unattempted() || !liquid_registration_.reset_unattempted()
        || !release_graphs(read, context)) {
        return false;
    }
    clear_stage();
    return true;
}

bool NativeNasWaterStage::release_unselected_graph(const Phase& phase, std::optional<IceCover> requested,
                                                   NativeRangeReader read, void* context)
{
    if (ice_mode_ == -1 || (requested && static_cast<int>(*requested) == ice_mode_)) return true;
    return release(phase, read, context);
}

void NativeNasWaterStage::clear_stage()
{
    api_ = {};
    phase_ = {};
    original_ = {};
    original_binding_ = {};
    resident_cover_.reset();
    resident_path_.clear();
    baseline_.reset();
    keeper_members_ = {};
    solid_members_ = {};
    liquid_members_ = {};
    solid_binding_ = {};
    ice_mode_ = -1;
    solid_mesh_ = liquid_mesh_ = 0;
    original_retired_ = liquid_prepare_attempted_ = liquid_prepared_ = solid_retired_ = false;
    state_ = State::waiting;
}

bool NativeNasWaterStage::release_before_shutdown(
    const NativeNasWaterRetirement::Context& context, water_scene_graph::Current pre_world,
    NativeRangeReader read, void* opaque)
{
    if (state_ == State::waiting) {
        return true;
    }
    if (!pre_world || !phase_.Same(context.phase) || context.observerThread != phase_.thread
        || !context.world || !context.physicsOwner || !context.physicsQueue
        || context.epoch != phase_.generation || !pre_world(context.phase)) {
        return false;
    }
    if (!solid_.Attempted() && !liquid_.Attempted() && !original_retirement_.tracking()
        && !solid_retirement_.tracking() && release(context.phase, read, opaque)) {
        return true;
    }
    if (!original_retirement_.release_before_shutdown(context)
        || !solid_retirement_.release_before_shutdown(context)
        || !release_graphs(read, opaque) || !registration_.reset_drained() || !liquid_registration_.reset_drained()) {
        return false;
    }
    clear_stage();
    return true;
}

}  // namespace pywel
