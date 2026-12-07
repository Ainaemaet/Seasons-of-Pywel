#include "native_nas_water_scene.hpp"
#include "nas_diagnostics.hpp"
#include "nas_resident_witness.hpp"

#include <array>
#include <cmath>
#include <cstring>
#include <utility>

namespace pywel {
namespace {

constexpr std::uintptr_t address_limit = 0x00007fffffff0000;
constexpr std::array<std::uint8_t, 16> placement{
    0x8b, 0x87, 0xa3, 0x55, 0x54, 0x00, 0x6f, 0x7a, 0x04, 0, 0, 0, 0, 0, 0, 0,
};

struct Reader {
    NativeRangeReader read;
    void* context;

    static bool contains(std::uintptr_t address, std::size_t size) noexcept
    {
        return address >= 0x10000 && size && size <= address_limit && address <= address_limit - size;
    }

    bool operator()(void* out, std::uintptr_t address, std::size_t size) const noexcept
    {
        return read && contains(address, size)
            && read(context, address, {static_cast<std::uint8_t*>(out), size}) == size;
    }

    template<class T>
    bool at(std::uintptr_t address, T& out) const noexcept
    {
        return (*this)(&out, address, sizeof(out));
    }
};

bool scene_transform(Reader read, std::uintptr_t scene, const NativeWaterSceneLayout& layout,
                     NativeNasWaterTransform native, water_scene_graph::TiledTransform& output) noexcept
{
    return native ? native(read.context, scene, output) : read.at(scene + layout.transform, output);
}

bool matches_transform(const water_scene_graph::TiledTransform& transform) noexcept
{
    float global[10]{};
    if (!water_scene_graph::ToCreateTransform(transform, global)) {
        return false;
    }
    return global[0] == 1 && global[1] == 1 && global[2] == 1
        && global[3] == 0 && global[4] == 0 && global[5] == 0 && std::abs(global[6]) == 1
        && std::abs(global[7] - (-10175.39453125f)) <= .005f && global[8] == 512.2406005859375f
        && std::abs(global[9] - (-4408.37255859375f)) <= .005f;
}

enum class OwnerState { waiting, live, invalid };

OwnerState observe_owner(Reader read, std::uintptr_t image, std::uintptr_t scene,
                         std::uintptr_t& cell, std::uintptr_t& header,
                         const NativeNasWaterSceneTypes& types) noexcept
{
    if (!read.at(scene + 0x78, cell)) {
        return OwnerState::invalid;
    }
    if (!cell) {
        return OwnerState::waiting;
    }
    if (!Reader::contains(cell, 16) || !read.at(cell + 8, header)) {
        return OwnerState::invalid;
    }
    if (!header) {
        return OwnerState::waiting;
    }
    std::uint8_t atomic = 0, dead = 1;
    std::uintptr_t type = 0;
    return header >= 0x10028 && Reader::contains(header, 0x16)
        && read.at(cell + 4, atomic) && atomic == 1
        && read.at(header + 0x15, dead) && !dead
        && read.at(header - 0x28, type) && type == image + types.collection
        ? OwnerState::live : OwnerState::invalid;
}

std::optional<NativeNasCurtainScene> inspect_curtain(
    std::uintptr_t image, std::uintptr_t scene, Reader read, const NativeNasCurtainSceneSites& sites) noexcept
{
    constexpr std::array<std::uint8_t, 16> uid43{
        0x77, 0x45, 0xdc, 0x8a, 0x64, 0x09, 0xd8, 0x5e, 0xd3, 0xdb, 0x60, 0x8f, 0, 0, 0, 0};
    constexpr char effect_name[] = "fx_waterfall_20m_a__waterfall1.action.effect";
    const auto& types = sites.scene;
    const auto& layout = types.layout;
    const auto at_placement = [&](water_scene_graph::TiledTransform& transform) {
        std::array<std::uint8_t, 16> uuid{};
        std::uintptr_t type = 0;
        std::uint8_t dead = 1;
        float global[10]{};
        return read.at(scene + layout.uuid, uuid) && uuid == uid43
            && read.at(scene, type) && type == image + types.scene
            && read.at(scene + 0x3d, dead) && !dead
            && read.at(scene + layout.transform, transform) && water_scene_graph::ToCreateTransform(transform, global)
            && std::abs(global[7] - nas_waterfall_lip_xz[0]) <= .005f
            && std::abs(global[8] - 525.065673828125f) <= .005f
            && std::abs(global[9] - nas_waterfall_lip_xz[1]) <= .005f;
    };
    NativeNasCurtainScene source{scene, 0, {}};
    if (!Reader::contains(scene, 0x21c) || !Reader::contains(image, 0x13cc4000)
        || !at_placement(source.transform)) return {};

    // The header, exact list member, weak backlink and typed filename all come
    // from the retained live switch. Recheck them before reporting a match.
    struct Effect {
        std::uintptr_t list, component, owner, holder, chars;
        std::uint32_t count, slot;
        bool operator==(const Effect&) const = default;
    };
    const auto original = [&]() -> std::optional<Effect> {
        Effect match{};
        std::array<std::uintptr_t, 64> entries{};
        if (!read.at(scene + layout.components, match.list) || !read.at(scene + layout.component_count, match.count)
            || !match.count || match.count > entries.size()
            || !read(entries.data(), match.list, match.count * sizeof(std::uintptr_t))) return {};
        for (unsigned i = 0; i < match.count; ++i) {
            const auto component = entries[i];
            std::uintptr_t type = 0, back = 0;
            if (!component) continue;
            if (!Reader::contains(component, 0xd8) || !read.at(component, type)) return {};
            if (type != image + sites.effect) continue;
            Effect candidate{match.list, component, 0, 0, 0, match.count, i};
            char name[sizeof(effect_name)]{};
            if (!read.at(component + 0xa8, type) || type != image + sites.reference
                || !read.at(component + 0x60, candidate.owner) || !Reader::contains(candidate.owner, 16)
                || !read.at(candidate.owner + 8, back) || back != scene + 0x28
                || !read.at(component + 0xd0, candidate.holder) || !read.at(candidate.holder, candidate.chars)
                || !read.at(candidate.chars, name) || std::memcmp(name, effect_name, sizeof(name))) continue;
            if (match.component) return {};
            match = candidate;
        }
        return match.component ? std::optional{match} : std::nullopt;
    };
    const auto initial = original();
    if (initial && original() == initial) source.effect = initial->component;
    water_scene_graph::TiledTransform after{};
    if (!at_placement(after) || std::memcmp(&after, &source.transform, sizeof(after))) return {};
    return source;
}

}  // namespace

bool matches_nas_curtain_effect_206(
    std::uintptr_t image, NativeRangeReader provider, void* context, const NativeNasCurtainSceneSites& sites) noexcept
{
    const Reader read{provider, context};
    const auto slot = [&](std::uintptr_t table, std::size_t offset, std::uintptr_t entry) {
        std::uintptr_t pointer = 0;
        return read.at(image + table + offset, pointer) && pointer == image + entry;
    };
    const auto instruction = [&]<std::size_t N>(std::uintptr_t rva, const std::array<std::uint8_t, N>& expected) {
        std::array<std::uint8_t, N> observed{};
        return read.at(image + rva, observed) && observed == expected;
    };
    const auto published_table = [&]<std::size_t N>(std::uintptr_t rva, std::uintptr_t table,
                                                    const std::array<std::uint8_t, N>& store) {
        constexpr std::array<std::uint8_t, 3> load{0x48,0x8d,0x05};
        std::int32_t relative = 0;
        return instruction(rva, load) && read.at(image + rva + load.size(), relative)
            && static_cast<std::int64_t>(rva + 7) + relative == static_cast<std::int64_t>(table)
            && instruction(rva + 7, store);
    };
    return Reader::contains(image, 0x13cc4000)
        && published_table(0x3415875, sites.effect, std::array<std::uint8_t, 3>{0x48,0x89,0x01})
        && published_table(0x34158fc, sites.reference, std::array<std::uint8_t, 3>{0x48,0x89,0x02})
        && slot(sites.effect, 0x298, 0x3418100) && slot(sites.effect, 0x2a0, 0x3418520)
        && slot(sites.effect, 0x2e8, 0x34164d0) && slot(sites.effect, 0x2f0, 0x3416700)
        && slot(sites.reference, 0x2a8, 0x340d570)
        && instruction(0x3418ef2, std::array<std::uint8_t, 10>{0x4c,0x8d,0xb7,0x50,0x02,0,0,0x4d,0x89,0x3e})
        && published_table(0xff79b2e, sites.instance, std::array<std::uint8_t, 3>{0x48,0x89,0x01})
        && published_table(0xf9a6987, sites.resource, std::array<std::uint8_t, 4>{0x48,0x89,0x41,0x28})
        && instruction(0x355ec14, std::array<std::uint8_t, 13>{0x48,0x89,0x9f,0xb8,0x02,0,0,0x89,0xb7,0xc0,0x02,0,0});
}

NasCurtainSceneObservation inspect_initialized_nas_curtain(
    std::uintptr_t image, std::uintptr_t scene, NativeRangeReader provider, void* context,
    const NativeNasCurtainSceneSites& sites) noexcept
{
    using Result = NasCurtainSceneObservation;
    const auto source = inspect_curtain(image, scene, {provider, context}, sites);
    if (!source) return Result::unrelated;
    return source->effect ? Result::original_effect : Result::placement;
}

namespace {

enum class CurtainSceneKind { private_variant, authored_ripple };

std::uintptr_t inspect_curtain_effect_component(
    std::uintptr_t image, std::uintptr_t scene, std::string_view effect,
    CurtainSceneKind kind, bool before_add, NativeRangeReader provider, void* context,
    const NativeNasCurtainSceneSites& sites) noexcept
{
    if (effect.empty() || effect.size() >= 240 || !Reader::contains(scene, 0x23c)
        || !Reader::contains(image, 0x13cc4000)) return 0;
    const Reader read{provider, context};
    const auto& types = sites.scene;
    const auto& layout = types.layout;
    struct Binding {
        std::uintptr_t list, component, cell, holder, chars;
        bool operator==(const Binding&) const = default;
    };
    const auto inspect = [&]() -> std::optional<Binding> {
        Binding binding{};
        std::uintptr_t type = 0, owner = 0;
        std::uint32_t count = 0, children = 0;
        std::uint8_t dead = 1, prototype = 0, callback = 0, enabled = 0;
        char name[240]{};
        if (!read.at(scene, type) || type != image + types.scene
            || !read.at(scene + 0x3d, dead) || dead
            || !read.at(scene + layout.component_count, count) || count != 1
            || (kind == CurtainSceneKind::private_variant
                && (!read.at(scene + layout.child_count, children) || children))
            || !read.at(scene + layout.components, binding.list) || !read.at(binding.list, binding.component)
            || !Reader::contains(binding.component, 0xd8) || !read.at(binding.component, type)
            || type != image + sites.effect
            || !read.at(binding.component + 0x1a, prototype) || (prototype & 2)
            || !read.at(binding.component + 0x50, callback) || callback == 1
            || !read.at(binding.component + 0x58, enabled) || (before_add && enabled != 1)
            || !read.at(binding.component + 0x60, binding.cell)) return {};
        if (binding.cell) {
            if (!Reader::contains(binding.cell, 16) || !read.at(binding.cell + 8, owner)
                || owner != scene + 0x28) return {};
        } else if (!before_add || !read.at(binding.component + 0x10, owner) || owner != scene) {
            return {};
        }
        if (!read.at(binding.component + 0xa8, type) || type != image + sites.reference
            || !read.at(binding.component + 0xd0, binding.holder) || !read.at(binding.holder, binding.chars)
            || !read(name, binding.chars, effect.size() + 1) || name[effect.size()]
            || std::string_view(name, effect.size()) != effect) return {};
        return binding;
    };
    const auto first = inspect();
    return first && inspect() == first ? first->component : 0;
}

}  // namespace

std::uintptr_t inspect_nas_private_curtain(
    std::uintptr_t image, std::uintptr_t scene, std::string_view effect, bool before_add,
    NativeRangeReader provider, void* context, const NativeNasCurtainSceneSites& sites) noexcept
{
    return inspect_curtain_effect_component(image, scene, effect, CurtainSceneKind::private_variant,
                                          before_add, provider, context, sites);
}

std::optional<NativeNasCurtainRipples> read_nas_curtain_ripples(
    std::uintptr_t image, const NativeNasCurtainScene& source, std::uintptr_t collection,
    NativeRangeReader provider, void* context, const NativeNasCurtainSceneSites& sites) noexcept
{
    // UID 412 and UID 465 in the pinned main-world Nas placement.
    constexpr std::array<std::array<std::uint8_t, 16>, 2> identifiers{{
        {0x77,0x45,0xdc,0x8a,0x64,0x09,0xd8,0x5e,0xd3,0xdb,0x60,0x8f,2,0,0,0},
        {0x77,0x45,0xdc,0x8a,0x64,0x09,0xd8,0x5e,0xd3,0xdb,0x60,0x8f,4,0,0,0},
    }};
    const auto& types = sites.scene;
    const auto& layout = types.layout;
    constexpr std::string_view reference = "fx_water_decal_a__decal2_1.action.effect";
    if (!source.effect || !Reader::contains(collection, 0x3e)) return {};
    const Reader read{provider, context};
    struct Evidence {
        std::uintptr_t children = 0, root_owner = 0;
        std::uint32_t count = 0;
        NativeNasCurtainRipples ripples{};
        std::array<std::uintptr_t, 2> owner{};
        bool operator==(const Evidence&) const = default;
    };
    const auto inspect = [&]() -> std::optional<Evidence> {
        const auto root = inspect_curtain(image, source.scene, read, sites);
        if (!root || root->effect != source.effect) return {};
        Evidence result;
        std::uintptr_t header = 0;
        if (observe_owner(read, image, source.scene, result.root_owner, header, types) != OwnerState::live
            || header != collection + 0x28) return {};
        std::array<std::uintptr_t, 64> children{};
        if (!read.at(source.scene + layout.children, result.children)
            || !read.at(source.scene + layout.child_count, result.count)
            || result.count < identifiers.size() || result.count > children.size()
            || !read(children.data(), result.children, result.count * sizeof(std::uintptr_t))) return {};
        for (std::uint32_t i = 0; i < result.count; ++i) {
            const auto child = children[i];
            if (!child) continue;
            std::array<std::uint8_t, 16> uuid{};
            if (!Reader::contains(child, 0x23c) || !read.at(child + layout.uuid, uuid)) return {};
            for (std::size_t j = 0; j < identifiers.size(); ++j) {
                if (identifiers[j] != uuid) continue;
                if (result.ripples[j].scene || child == source.scene
                    || observe_owner(read, image, child, result.owner[j], header, types) != OwnerState::live
                    || header != collection + 0x28) return {};
                const auto effect = inspect_curtain_effect_component(image, child, reference,
                    CurtainSceneKind::authored_ripple, false, provider, context, sites);
                if (!effect || effect == source.effect) return {};
                result.ripples[j] = {child, effect};
            }
        }
        // Reject aliased Effects and a snapshot with neither authored child.
        if (result.ripples[0].effect == result.ripples[1].effect) return {};
        return result;
    };
    const auto first = inspect();
    return first && inspect() == first ? std::optional{first->ripples} : std::nullopt;
}

namespace {

template<class Bound>
std::optional<NativeNasCurtainInstance> read_nas_effect_instance(
    std::uintptr_t image, std::uintptr_t scene, std::uintptr_t effect, std::uintptr_t collection,
    std::string_view expected_label, Reader read, Bound bound, const NativeNasCurtainSceneSites& sites,
    bool private_copy = false) noexcept
{
    if (!Reader::contains(effect, 0x298) || !Reader::contains(collection, 0x3e)) return {};
    const auto& types = sites.scene;
    struct State {
        std::uintptr_t instance, resource, emitters, owner_cell, label, chars;
        std::uint64_t identity;
        std::uint32_t flags, count;
        std::uint8_t enabled, initialized;
        bool operator==(const State&) const = default;
    };
    std::array<std::uint64_t,31> last_diagnostic{};
    const auto snapshot = [&]() -> std::optional<State> {
        State s{};
        std::uintptr_t owner_header = 0, stage = 0, type = 0, back = 0, payload = 0;
        std::uint64_t instance_identity = 0;
        std::uint8_t scene_status = 0, resource_status = 0, flags = 0, initialized = 0, queued = 0, route = 0, decoded = 0, dead = 1;
        std::uint8_t prototype = 0, callback = 0;
        std::array<char, 64> label{};
        std::uint16_t check = 0;
        const auto fails = [&](std::uint16_t code, bool failure) { check = code; return failure; };
        const bool refused =
            fails(1,!bound() || observe_owner(read,image,scene,s.owner_cell,owner_header,types)!=OwnerState::live || owner_header!=collection+0x28)
            || fails(2,!read.at(scene+0x58,scene_status) || scene_status!=5)
            || fails(3,!read.at(scene+0xfd,flags) || (flags&0x18)!=0x18)
            || fails(4,!read.at(effect+0x1a,prototype) || (prototype&2))
            || fails(5,!read.at(effect+0x50,callback) || callback==1)
            || fails(6,!read.at(effect+0x58,s.enabled) || s.enabled>1)
            || fails(7,!read.at(effect+0x5b,initialized) || !initialized)
            || fails(8,!read.at(effect+0x5c,s.initialized))
            || fails(9,!read.at(effect+0x240,stage) || stage)
            || fails(10,!read.at(effect+0x290,route) || route)
            || fails(11,!read.at(effect+0x294,queued) || queued)
            || fails(12,!read.at(effect+0x268,s.identity) || s.identity==UINT64_MAX)
            || fails(13,!read.at(effect+0xd8,s.resource) || !Reader::contains(s.resource,0x191))
            || fails(14,!read.at(s.resource,type) || type!=image+sites.resource)
            || fails(15,!read.at(s.resource+0x15,dead) || dead)
            || fails(16,!read.at(s.resource+0x190,resource_status) || resource_status!=3)
            || fails(17,!read.at(s.resource+0x191,decoded) || decoded==1 || decoded==3 || decoded==4)
            || fails(18,!read.at(s.resource+0x50,s.label) || !read.at(s.label,s.chars))
            || fails(19,expected_label.size()>=label.size())
            || fails(20,!read(label.data(),s.chars,expected_label.size()+1) || label[expected_label.size()]
                         || std::string_view(label.data(),expected_label.size())!=expected_label)
            || fails(21,!read.at(effect+0x250,s.instance) || !Reader::contains(s.instance,0x2c4))
            || fails(22,!read.at(s.instance,type) || type!=image+sites.instance)
            || fails(23,!read.at(s.instance+0x28,back) || back!=effect)
            || fails(24,!read.at(s.instance+0x48,payload) || payload!=s.resource)
            || fails(25,!read.at(s.instance+0x80,instance_identity) || instance_identity!=s.identity)
            || fails(26,!read.at(s.instance+0x88,s.flags))
            || fails(27,!read.at(s.instance+0x2c0,s.count) || !s.count || s.count>256)
            || fails(28,!read.at(s.instance+0x2b8,s.emitters) || !Reader::contains(s.emitters,s.count*0x310u));
        if (expected_label == "fx/bg/fx_waterfall_20m_a") {
            const std::array<std::uint64_t,31> values{scene,effect,collection,s.owner_cell,owner_header,scene_status,
                flags,prototype,callback,s.enabled,initialized,s.initialized,stage,route,queued,s.identity,
                s.resource,type,dead,decoded,s.label,s.chars,s.instance,back,payload,instance_identity,
                s.flags,s.count,s.emitters,resource_status,private_copy};
            last_diagnostic = values;
            nas_diagnostics::emit(private_copy ? nas_diagnostics::Kind::effect_private : nas_diagnostics::Kind::effect_source,
                refused ? check : 0,values);
        }
        if (refused) return {};
        return s;
    };
    const auto state = snapshot();
    if (!state) return {};
    if (snapshot() != state) {
        if (expected_label == "fx/bg/fx_waterfall_20m_a")
            nas_diagnostics::emit(private_copy ? nas_diagnostics::Kind::effect_private : nas_diagnostics::Kind::effect_source,
                39,last_diagnostic);
        return {};
    }
    const bool usable = state->enabled && state->initialized && !(state->flags & 0x500);
    return NativeNasCurtainInstance{state->instance, state->resource, state->identity, state->flags,
                                    state->enabled != 0, usable};
}

}  // namespace

std::optional<NativeNasCurtainInstance> read_nas_curtain_instance(
    std::uintptr_t image, std::uintptr_t scene, std::uintptr_t effect, std::uintptr_t collection,
    std::string_view private_reference, NativeRangeReader provider, void* context,
    const NativeNasCurtainSceneSites& sites) noexcept
{
    const Reader read{provider, context};
    const auto bound = [&] {
        if (!private_reference.empty())
            return inspect_nas_private_curtain(image, scene, private_reference, false, provider, context, sites) == effect;
        const auto original = inspect_curtain(image, scene, read, sites);
        return original && original->effect == effect;
    };
    return read_nas_effect_instance(image, scene, effect, collection, "fx/bg/fx_waterfall_20m_a", read, bound, sites,
                                    !private_reference.empty());
}

std::optional<NativeNasCurtainInstance> read_nas_curtain_ripple_instance(
    std::uintptr_t image, const NativeNasCurtainScene& source, std::uintptr_t collection,
    const NativeNasCurtainRipples& ripples, std::size_t index, NativeRangeReader provider, void* context,
    const NativeNasCurtainSceneSites& sites) noexcept
{
    if (index >= ripples.size() || !ripples[index].effect) return {};
    const auto [scene, effect] = ripples[index];
    const auto bound = [&] {
        const auto current = read_nas_curtain_ripples(image, source, collection, provider, context, sites);
        return current && (*current)[index] == ripples[index];
    };
    return read_nas_effect_instance(image, scene, effect, collection, "fx/bg/fx_water_decal_a",
                                    Reader{provider, context}, bound, sites);
}

bool matches_nas_water_mesh_reference(
    std::uintptr_t image, std::uintptr_t mesh, std::string_view path,
    NativeRangeReader provider, void* context, const NativeNasWaterSceneTypes& types) noexcept
{
    const Reader read{provider, context};
    std::uintptr_t type = 0, back = 0, text = 0, chars = 0;
    std::uint8_t flags = 0;
    char actual[240]{};
    return !path.empty() && path.size() < sizeof(actual)
        && Reader::contains(image, 0x13cc4000) && Reader::contains(mesh, 0x168)
        && read.at(mesh, type) && type == image + types.mesh
        && read.at(mesh + 0x138, type) && type == image + types.reference
        && read.at(mesh + 0x148, back) && back == mesh
        && read.at(mesh + 0x152, flags) && !(flags & 8)
        && read.at(mesh + 0x160, text) && read.at(text, chars)
        && read(actual, chars, path.size() + 1) && !actual[path.size()]
        && std::string_view(actual, path.size()) == path;
}

bool observe_nas_west_curtain_contact_meshes(
    std::uintptr_t image, const NativeNasCurtainScene& source, std::uintptr_t collection,
    NativeRangeReader provider, void* context, const NativeNasCurtainSceneSites& sites) noexcept
{
    // Direct child UID 411 at the west curtain. Eight other placements reuse this prefab.
    constexpr std::array<std::uint8_t, 16> contact_id{
        0x77,0x45,0xdc,0x8a,0x64,0x09,0xd8,0x5e,0xd3,0xdb,0x60,0x8f,1,0,0,0};
    constexpr std::array<std::string_view, 2> paths{
        "object/01_nature/water/waterfall_effect_20_20_01a_00.pami",
        "object/01_nature/water/waterfall_effect_20_20_01a_00_cutoff.pami"};
    const auto& types = sites.scene;
    const auto& layout = types.layout;
    if (!source.effect || !Reader::contains(collection, 0x3e)) return false;
    const Reader read{provider, context};

    struct Evidence {
        std::uintptr_t children = 0, root_owner = 0, contact = 0, owner = 0, components = 0;
        std::uint32_t child_count = 0;
        std::array<std::uintptr_t, paths.size()> meshes{}, weak_owners{};
        bool operator==(const Evidence&) const = default;
    };
    const auto inspect = [&]() -> std::optional<Evidence> {
        const auto root = inspect_curtain(image, source.scene, read, sites);
        if (!root || root->effect != source.effect
            || std::memcmp(&root->transform, &source.transform, sizeof(root->transform))) return {};

        Evidence result;
        std::uintptr_t header = 0;
        std::array<std::uintptr_t, 64> children{};
        if (observe_owner(read, image, source.scene, result.root_owner, header, types) != OwnerState::live
            || header != collection + 0x28
            || !read.at(source.scene + layout.children, result.children)
            || !read.at(source.scene + layout.child_count, result.child_count)
            || !result.child_count || result.child_count > children.size()
            || !read(children.data(), result.children, result.child_count * sizeof(std::uintptr_t))) return {};
        for (std::uint32_t i = 0; i < result.child_count; ++i) {
            const auto child = children[i];
            if (!child) continue;
            std::array<std::uint8_t, contact_id.size()> actual{};
            if (!Reader::contains(child, layout.uuid + actual.size()) || !read.at(child + layout.uuid, actual)) return {};
            if (actual != contact_id) continue;
            if (result.contact || child == source.scene) return {};
            result.contact = child;
        }

        std::uintptr_t type = 0;
        std::uint8_t retired = 1;
        std::uint32_t count = 0;
        if (!result.contact || !Reader::contains(result.contact, layout.component_count + sizeof(count))
            || !read.at(result.contact, type) || type != image + types.scene
            || !read.at(result.contact + 0x3d, retired) || retired
            || observe_owner(read, image, result.contact, result.owner, header, types) != OwnerState::live
            || header != collection + 0x28
            || !read.at(result.contact + layout.component_count, count) || count != paths.size()
            || !read.at(result.contact + layout.components, result.components)
            || !read.at(result.components, result.meshes)) return {};

        // Accept either component order. Both exact typed references and their weak scene links must agree.
        if (!matches_nas_water_mesh_reference(image, result.meshes[0], paths[0], provider, context, types))
            std::swap(result.meshes[0], result.meshes[1]);
        for (std::size_t i = 0; i < paths.size(); ++i) {
            const auto mesh = result.meshes[i];
            std::uintptr_t back = 0;
            if (!matches_nas_water_mesh_reference(image, mesh, paths[i], provider, context, types)
                || !read.at(mesh + 0x60, result.weak_owners[i])
                || !Reader::contains(result.weak_owners[i], 16)
                || !read.at(result.weak_owners[i] + 8, back) || back != result.contact + 0x28) return {};
        }
        return result;
    };
    const auto first = inspect();
    return first && inspect() == first;
}

bool observe_nas_curtain_spray_meshes(
    std::uintptr_t image, const NativeNasCurtainScene& source, std::uintptr_t collection,
    NativeRangeReader provider, void* context, const NativeNasCurtainSceneSites& sites) noexcept
{
    // UID 413 under UID 412, and UID 466 under UID 465. The prefab is shared
    // with other waterfalls, so mesh identity is meaningful only at these placements.
    constexpr std::array<std::array<std::uint8_t, 16>, 2> identifiers{{
        {0x77,0x45,0xdc,0x8a,0x64,0x09,0xd8,0x5e,0xd3,0xdb,0x60,0x8f,3,0,0,0},
        {0x77,0x45,0xdc,0x8a,0x64,0x09,0xd8,0x5e,0xd3,0xdb,0x60,0x8f,5,0,0,0},
    }};
    constexpr std::string_view path = "object/01_nature/water/waterfall_effect_spray_0001.pami";
    const auto& types = sites.scene;
    const auto& layout = types.layout;
    const Reader read{provider, context};
    struct Spray {
        std::uintptr_t children = 0, scene = 0, owner = 0;
        std::uintptr_t components = 0, mesh = 0, mesh_owner = 0;
        std::uint32_t child_count = 0;
        bool operator==(const Spray&) const = default;
    };
    struct Evidence {
        NativeNasCurtainRipples ripples;
        std::array<Spray, 2> sprays{};
        bool operator==(const Evidence&) const = default;
    };

    const auto inspect = [&]() -> std::optional<Evidence> {
        const auto ripples = read_nas_curtain_ripples(image, source, collection, provider, context, sites);
        if (!ripples) return {};
        Evidence result{*ripples};
        for (std::size_t i = 0; i < result.sprays.size(); ++i) {
            auto& spray = result.sprays[i];
            const auto ripple = (*ripples)[i].scene;
            std::array<std::uintptr_t, 64> children{};
            if (!ripple || !read.at(ripple + layout.children, spray.children)
                || !read.at(ripple + layout.child_count, spray.child_count) || !spray.child_count
                || spray.child_count > children.size()
                || !read(children.data(), spray.children, spray.child_count * sizeof(std::uintptr_t))) return {};
            for (std::uint32_t j = 0; j < spray.child_count; ++j) {
                const auto child = children[j];
                if (!child) continue;
                std::array<std::uint8_t, 16> uuid{};
                if (!Reader::contains(child, 0x21c) || !read.at(child + layout.uuid, uuid)) return {};
                if (uuid != identifiers[i]) continue;
                if (spray.scene) return {};
                spray.scene = child;
            }

            std::uintptr_t type = 0, header = 0, back = 0;
            std::uint32_t count = 0;
            std::uint8_t dead = 1;
            if (!spray.scene || !read.at(spray.scene, type) || type != image + types.scene
                || !read.at(spray.scene + 0x3d, dead) || dead
                || observe_owner(read, image, spray.scene, spray.owner, header, types) != OwnerState::live
                || header != collection + 0x28
                || !read.at(spray.scene + layout.component_count, count) || count != 1
                || !read.at(spray.scene + layout.components, spray.components) || !read.at(spray.components, spray.mesh)
                || !matches_nas_water_mesh_reference(image, spray.mesh, path, provider, context, types)
                || !read.at(spray.mesh + 0x60, spray.mesh_owner) || !Reader::contains(spray.mesh_owner, 16)
                || !read.at(spray.mesh_owner + 8, back) || back != spray.scene + 0x28) return {};
        }
        return result;
    };
    const auto first = inspect();
    return first && inspect() == first;
}

namespace {

std::optional<NativeNasWaterScene> inspect_river(
    std::uintptr_t image, std::uintptr_t scene, NativeRangeReader provider, void* context,
    const NativeNasWaterSceneTypes& types, NativeNasWaterTransform native_transform, bool world_placement) noexcept
{
    const Reader read{provider, context};
    const auto& layout = types.layout;
    std::uintptr_t type = 0, components = 0;
    std::uint8_t atomic = 0, dead = 1;
    std::uint32_t count = 0;
    std::array<std::uint8_t, 16> uuid{};
    std::array<std::uintptr_t, 64> entries{};
    NativeNasWaterScene source{scene, 0, {}};
    if (!Reader::contains(image, 0x13cc4000) || !Reader::contains(scene, 0x21c)
        || !read.at(scene + layout.uuid, uuid) || uuid != placement) return {};
    if (!world_placement) record_nas_resident_witness(NasResidentWitness::river_uuid);
    if (!read.at(scene, type) || type != image + types.scene
        || !read.at(scene + 0x3c, atomic) || atomic != 1
        || !read.at(scene + 0x3d, dead) || dead) return {};
    if (!world_placement) record_nas_resident_witness(NasResidentWitness::river_type);
    if (!scene_transform(read, scene, layout, native_transform, source.transform)
        || !water_scene_graph::Valid(source.transform)
        || (world_placement && !matches_transform(source.transform))) return {};
    if (!world_placement) record_nas_resident_witness(NasResidentWitness::river_local);
    if (!read.at(scene + layout.component_count, count) || !count || count > entries.size()
        || !read.at(scene + layout.components, components)
        || !read(entries.data(), components, count * sizeof(entries.front()))) {
        return std::nullopt;
    }
    if (!world_placement) record_nas_resident_witness(NasResidentWitness::river_members);
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto component = entries[i];
        if (!component) {
            continue;
        }
        if (!read.at(component, type)) {
            return std::nullopt;
        }
        if (type == image + types.mesh) {
            if (!world_placement) record_nas_resident_witness(NasResidentWitness::river_mesh);
            std::uint8_t initialized = 0;
            if (source.mesh || !matches_nas_water_mesh_reference(image, component, nas_water_original_path,
                                                                 provider, context, types)) {
                return std::nullopt;
            }
            if (!world_placement) record_nas_resident_witness(NasResidentWitness::river_reference);
            if (!read.at(component + 0x58, initialized) || !initialized) return std::nullopt;
            if (!world_placement) record_nas_resident_witness(NasResidentWitness::river_initialized);
            source.mesh = component;
        }
    }
    return source.mesh ? std::optional{source} : std::nullopt;
}

}  // namespace

std::optional<NativeNasWaterScene> inspect_nas_water_scene(
    std::uintptr_t image, std::uintptr_t scene, NativeRangeReader provider, void* context,
    const NativeNasWaterSceneTypes& types, NativeNasWaterTransform transform) noexcept
{
    return inspect_river(image, scene, provider, context, types, transform, true);
}

std::optional<NativeNasWaterScene> inspect_nas_water_candidate(
    std::uintptr_t image, std::uintptr_t scene, NativeRangeReader provider, void* context,
    const NativeNasWaterSceneTypes& types) noexcept
{
    return inspect_river(image, scene, provider, context, types, nullptr, false);
}

bool NativeNasWaterSceneCapture::capture(
    const water_pami::Phase& main, std::uint32_t initializer_thread, std::uintptr_t image,
    std::uintptr_t scene, const water_scene_lease::Native& native, NativeRangeReader read, void* context,
    const NativeNasWaterSceneTypes& types, NativeNasWaterTransform transform)
{
    if (lease_.Owned()) return false;
    const auto source = transform ? inspect_nas_water_candidate(image, scene, read, context, types)
                                 : inspect_nas_water_scene(image, scene, read, context, types);
    if (!source || !acquire(main, initializer_thread, image, scene, native, read, context, types)) return false;
    source_ = *source;
    transform_ = transform;
    local_transform_ = source->transform;
    world_resolved_ = !transform;
    return true;
}

bool NativeNasWaterSceneCapture::capture_curtain(
    const water_pami::Phase& main, std::uint32_t initializer_thread, std::uintptr_t image,
    std::uintptr_t scene, const water_scene_lease::Native& native, NativeRangeReader read, void* context,
    const NativeNasCurtainSceneSites& sites)
{
    if (lease_.Owned()) return false;
    const auto source = inspect_curtain(image, scene, {read, context}, sites);
    if (!source || !source->effect || !acquire(main, initializer_thread, image, scene, native, read, context, sites.scene))
        return false;
    curtain_ = *source;
    curtain_sites_ = &sites;
    local_transform_ = source->transform;
    world_resolved_ = true;
    return true;
}

bool NativeNasWaterSceneCapture::acquire(
    const water_pami::Phase& main, std::uint32_t initializer_thread, std::uintptr_t image,
    std::uintptr_t scene, const water_scene_lease::Native& native, NativeRangeReader read, void* context,
    const NativeNasWaterSceneTypes& types)
{
    if (!main.Same(main) || !initializer_thread || native.sceneVt != image + types.scene) return false;
    std::uintptr_t cell = 0, header = 0;
    const auto owner = observe_owner({read, context}, image, scene, cell, header, types);
    if (owner == OwnerState::invalid) {
        return false;
    }
    auto holding = main;
    holding.thread = initializer_thread;
    if (!lease_.AcquireBorrowedScene(holding, native, scene, Reader{read, context})) {
        return false;
    }
    main_ = main;
    holding_ = holding;
    types_ = types;
    image_ = image;
    if (owner == OwnerState::live) {
        owner_cell_ = cell;
        owner_header_ = header;
    }
    state_ = State::waiting_for_owner;
    return true;
}

NativeNasWaterSceneCapture::State NativeNasWaterSceneCapture::refresh(
    const water_pami::Phase& main, NativeRangeReader read, void* context)
{
    if (!main_.Same(main) || !lease_.Owned()) {
        return State::empty;
    }
    if (state_ == State::invalidated) {
        return state_;
    }
    const Reader reader{read, context};
    const auto scene = lease_.Scene(holding_, reader);
    const auto local_current = [&] {
        if (curtain_sites_) {
            const auto observed = inspect_curtain(image_, scene, reader, *curtain_sites_);
            return observed && observed->effect == curtain_.effect
                && !std::memcmp(&observed->transform, &local_transform_, sizeof(local_transform_));
        }
        const auto observed = transform_ ? inspect_nas_water_candidate(image_, scene, read, context, types_)
                                        : inspect_nas_water_scene(image_, scene, read, context, types_);
        return observed && observed->mesh == source_.mesh
            && !std::memcmp(&observed->transform, &local_transform_, sizeof(local_transform_));
    };
    if (!local_current()) return state_ = State::invalidated;
    std::uintptr_t cell = 0, header = 0;
    const auto owner = observe_owner(reader, image_, scene, cell, header, types_);
    if (owner == OwnerState::waiting && !owner_cell_) {
        return state_ = State::waiting_for_owner;
    }
    if (owner != OwnerState::live || (owner_cell_ && (owner_cell_ != cell || owner_header_ != header))) {
        return state_ = State::invalidated;
    }
    if (!holding_.Same(main) && !lease_.Transfer(holding_, main, reader)) {
        return state_ = State::invalidated;
    }
    holding_ = main;
    if (transform_) {
        // Reuse the accepted capture sequence: the initializer retained only
        // native ownership and local metadata. Resolve world coordinates here,
        // after its collection and main-thread lease transfer have qualified.
        const auto observed = inspect_nas_water_scene(image_, scene, read, context, types_, transform_);
        if (!observed || observed->mesh != source_.mesh
            || (world_resolved_ && std::memcmp(&observed->transform, &source_.transform, sizeof(source_.transform))))
            return state_ = State::invalidated;
        source_.transform = observed->transform;
        std::uintptr_t after_cell = 0, after_header = 0;
        if (observe_owner(reader, image_, scene, after_cell, after_header, types_) != OwnerState::live
            || after_cell != cell || after_header != header || !local_current() || !lease_.Scene(holding_, reader))
            return state_ = State::invalidated;
        world_resolved_ = true;
    }
    owner_cell_ = cell;
    owner_header_ = header;
    return state_ = State::ready;
}

const water_scene_lease::Lease* NativeNasWaterSceneCapture::ready_lease(
    const water_pami::Phase& main) const noexcept
{
    return state_ == State::ready && main_.Same(main) ? &lease_ : nullptr;
}

const NativeNasWaterScene* NativeNasWaterSceneCapture::ready_scene(
    const water_pami::Phase& main) const noexcept
{
    return source_.scene && ready_lease(main) ? &source_ : nullptr;
}

const NativeNasCurtainScene* NativeNasWaterSceneCapture::ready_curtain(const water_pami::Phase& main) const noexcept
{
    return curtain_.scene && ready_lease(main) ? &curtain_ : nullptr;
}

void NativeNasWaterSceneCapture::owner_changing(std::uintptr_t scene, std::uintptr_t next_cell) noexcept
{
    if (owner_cell_ && owner_cell_ != next_cell) {
        removed(scene);
    }
}

void NativeNasWaterSceneCapture::removed(std::uintptr_t scene) noexcept
{
    if (lease_.Owned() && (source_.scene == scene || curtain_.scene == scene)) {
        state_ = State::invalidated;
    }
}

bool NativeNasWaterSceneCapture::release(const water_pami::Phase& main)
{
    if (!lease_.Owned()) {
        return true;
    }
    if (!main_.Same(main) || !lease_.Release(holding_)) {
        return false;
    }
    main_ = holding_ = {};
    source_ = {};
    curtain_ = {};
    curtain_sites_ = nullptr;
    transform_ = nullptr;
    local_transform_ = {};
    world_resolved_ = false;
    types_ = {};
    image_ = owner_cell_ = owner_header_ = 0;
    state_ = State::empty;
    return true;
}

}  // namespace pywel
