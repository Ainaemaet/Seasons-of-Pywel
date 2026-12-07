#include "native_nas_water_collision.hpp"

#include "native_water_cold_tokens.hpp"
#include "nas_diagnostics.hpp"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>

namespace pywel {
namespace {

constexpr std::uint32_t max_entries = 4096;
std::atomic<int> last_collision_gate{-1};
constexpr std::uintptr_t address_limit = 0x00007fffffff0000;

bool range(std::uintptr_t address, std::size_t size) noexcept
{
    return address >= 0x10000 && size && size <= address_limit && address <= address_limit - size;
}

struct Read {
    NativeRangeReader provider;
    void* context;

    bool operator()(void* out, std::uintptr_t address, std::size_t size) const noexcept
    {
        return provider && range(address, size)
            && provider(context, address, {static_cast<std::uint8_t*>(out), size}) == size;
    }

    template<class T> bool at(std::uintptr_t address, T& value) const noexcept
    {
        return (*this)(&value, address, sizeof(value));
    }

    template<class T> bool is(std::uintptr_t address, T expected) const noexcept
    {
        T observed{};
        return at(address, observed) && observed == expected;
    }

    bool weak(std::uintptr_t address, std::uintptr_t object) const noexcept
    {
        std::uintptr_t cell = 0, header = 0;
        return range(object, 0x3e) && at(address, cell) && range(cell, 16)
            && at(cell + 8, header) && header == object + 0x28 && is(header + 0x15, std::uint8_t{0});
    }
};

bool owns_member(Read read, std::uintptr_t entries, std::uint32_t count, std::uintptr_t object) noexcept
{
    if (!count || count > max_entries || !range(entries, static_cast<std::size_t>(count) * 8)) {
        return false;
    }
    std::uint32_t matches = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uintptr_t member = 0;
        if (!read.at(entries + static_cast<std::size_t>(i) * 8, member)) {
            return false;
        }
        matches += member == object;
    }
    return matches == 1;
}

bool read_tokens(Read read, bool cold, NativeNasWaterAttachmentEvidence& attachment) noexcept
{
    if (cold) {
        // Pinned Cold stores one physics token at +0x1b0. Its +0x1b8
        // lane holds floating-point state. Summer uses its own token array.
        water_cold_tokens::Tokens tokens;
        if (!water_cold_tokens::Inspect(water_cold_tokens::Layout::SingleToken20405, attachment.address, read, tokens)) {
            return false;
        }
        attachment.first_token = tokens.primary;
        attachment.token_count = tokens.Present();
        return true;
    }

    std::uintptr_t entries = 0;
    if (!read.at(attachment.address + 0x1c0, attachment.token_count)
        || !read.at(attachment.address + 0x1b8, entries) || attachment.token_count > max_entries
        || (attachment.token_count && !range(entries, static_cast<std::size_t>(attachment.token_count) * 8))) {
        return false;
    }
    for (std::uint32_t i = 0; i < attachment.token_count; ++i) {
        std::uint64_t token = UINT64_MAX;
        if (!read.at(entries + static_cast<std::size_t>(i) * 8, token) || token == UINT64_MAX) {
            return false;
        }
        if (i == 0) {
            attachment.first_token = token;
        }
    }
    return true;
}

bool attachment_slots_match(Read read, std::uintptr_t mesh,
                            const std::array<NativeNasWaterAttachmentEvidence, 2>& attachments) noexcept
{
    for (std::size_t i = 0; i < attachments.size(); ++i) {
        const auto& attachment = attachments[i];
        if (!read.is(mesh + 0x240 + i * 8, attachment.address)
            || (attachment.address && !read.is(attachment.address, attachment.type))) {
            return false;
        }
    }
    return true;
}

}  // namespace

void record_nas_water_collision_gate(NativeNasWaterCollisionGate gate) noexcept
{
    last_collision_gate.store(static_cast<int>(gate), std::memory_order_relaxed);
}

void record_nas_water_collision_evidence(const NativeNasWaterCollisionEvidence& e,
    const std::array<std::uint64_t, 4>& phase_and_mode, bool source) noexcept
{
    if (!source) record_nas_water_collision_gate(e.gate);
    const auto attachment = [](const NativeNasWaterAttachmentEvidence& a) {
        return std::uint64_t{a.enabled} | (std::uint64_t{a.state} << 8) | (std::uint64_t{a.read_mask} << 16);
    };
    const auto& a = e.attachments[0]; const auto& b = e.attachments[1];
    const std::array<std::uint64_t, 31> values{e.scene,e.mesh,e.collection,e.container,e.parent,e.child,
        std::bit_cast<std::uint64_t>(e.height_delta),e.scene_state,e.scene_flags,e.read_mask,e.mesh_ready,
        a.address,a.type,a.first_token,a.token_count,a.lifecycle_flags,attachment(a),
        b.address,b.type,b.first_token,b.token_count,b.lifecycle_flags,attachment(b),
        phase_and_mode[0],phase_and_mode[1],phase_and_mode[2],phase_and_mode[3],
        a.activation_owner,a.activation_enabled,b.activation_owner,b.activation_enabled};
    if (e.collection && (e.read_mask & 4)) {
        const auto start = source ? 0u : 2u;
        nas_diagnostics::watched_attachments[start].store(a.address,std::memory_order_relaxed);
        nas_diagnostics::watched_attachments[start + 1].store(b.address,std::memory_order_relaxed);
    }
    nas_diagnostics::emit(source ? nas_diagnostics::Kind::source : nas_diagnostics::Kind::collision,
        static_cast<std::uint16_t>(e.gate), values);
}

const char* nas_water_collision_status() noexcept
{
    constexpr std::array messages{
        "Nas candidate collision check: registration",
        "Nas candidate collision check: family",
        "Nas candidate collision check: scene",
        "Nas candidate collision check: collection",
        "Nas candidate collision check: mesh",
        "Nas candidate collision check: resource",
        "Nas candidate collision check: container",
        "Nas candidate collision check: attachment",
        "Nas candidate collision check: attachment owner",
        "Nas candidate collision check: membership",
        "Nas candidate collision check: lifecycle",
        "Nas candidate collision check: token",
        "Nas candidate collision check: physical role",
        "Nas candidate collision check: transform",
        "Nas candidate collision check: changed during read",
        "Nas candidate collision check: structurally ready; player footing unverified",
    };
    const auto gate = last_collision_gate.load(std::memory_order_relaxed);
    return gate >= 0 && static_cast<std::size_t>(gate) < messages.size() ? messages[gate]
        : "Nas candidate collision check: no candidate check yet";
}

std::optional<NativeNasWaterResourcePair> read_nas_water_resource_pair(
    std::uintptr_t image, std::uintptr_t mesh, NativeRangeReader provider, void* context,
    const NativeNasWaterSceneTypes& types) noexcept
{
    const Read read{provider, context};
    NativeNasWaterResourcePair pair;
    std::uint8_t state = 0;
    if (!types.parent || !types.child || !range(image, 0x13cc4000) || !range(mesh, 0x170)
        || !read.at(mesh + 0x168, pair.parent) || pair.parent < 0x10028 || !range(pair.parent, 0x69)
        || !read.is(pair.parent - 0x28, image + types.parent) || !read.is(pair.parent + 0x15, std::uint8_t{0})
        || !read.at(pair.parent + 0x30, state) || state < 5
        || !read.at(pair.parent - 0x28 + 0x90, pair.child) || pair.child < 0x10028 || !range(pair.child, 0x36f)
        || !read.is(pair.child - 0x28, image + types.child) || !read.is(pair.child + 0x15, std::uint8_t{0})
        || !read.is(pair.child - 0x28 + 0x394, std::array<std::uint8_t, 3>{5, 5, 5})) {
        return std::nullopt;
    }
    return pair;
}

bool matches_nas_water_resident_cover_route(
    std::uintptr_t image, NativeRangeReader provider, void* context, AlmanacGameBuild build) noexcept
{
    const Read read{provider, context};
    // The normal PAMI parser copies the StaticMesh Path into parent +0x88.
    // Its primary mesh reader gets the string pointer and cached length there.
    constexpr std::uint8_t parent_from_header[]{0x49, 0x8d, 0x55, 0xd8};
    constexpr std::uint8_t loader_call[]{0xe8, 0x24, 0xa6, 0xff, 0xff};
    constexpr std::uint8_t parent_arg[]{0x4c, 0x8b, 0xea};
    constexpr std::uint8_t path_store[]{
        0x49, 0x8d, 0x8d, 0x88, 0, 0, 0, 0x48, 0x8d, 0x95, 0x80, 0, 0, 0,
    };
    constexpr std::uint8_t path_read[]{
        0x49, 0x8b, 0x95, 0x88, 0, 0, 0, 0x48, 0x8b, 0x0a, 0x48, 0x85, 0xc9, 0x74,
        0x79, 0x80, 0x39, 0, 0x74, 0x74, 0x8b, 0x42, 0x08,
    };
    constexpr std::uint8_t child_link[]{0x48, 0x8b, 0x89, 0x90, 0, 0, 0};
    const auto matches = [&]<std::size_t N>(std::uintptr_t offset, const std::uint8_t (&expected)[N]) {
        std::array<std::uint8_t, N> bytes{};
        return read(bytes.data(), image + offset, bytes.size()) && std::ranges::equal(bytes, expected);
    };
    if (image != 0x140000000) return false;
    switch (build) {
    case AlmanacGameBuild::steam_26776744: {
        constexpr std::uint8_t mesh_tag[]{0x4c, 0x8d, 0x1d, 0x46, 0x52, 0xf2, 0x01};
        constexpr std::uint8_t path_tag[]{0x48, 0x8d, 0x3d, 0x4d, 0xb8, 0x94, 0x01};
        constexpr std::uint8_t assign[]{0xe8, 0xf3, 0x8d, 0x42, 0xfc};
        return matches(0x4040bce, parent_from_header)
            && matches(0x4040c17, loader_call) && matches(0x403b276, parent_arg)
            && matches(0x403b493, mesh_tag) && matches(0x403b4b0, path_tag)
            && matches(0x403b63a, path_store) && matches(0x403b63a + sizeof(path_store), assign)
            && matches(0x403bb6d, path_read) && matches(0x4230c1, child_link);
    }
    case AlmanacGameBuild::steam_27031466: {
        constexpr std::uint8_t mesh_tag[]{0x4c,0x8d,0x1d,0xce,0x28,0xf4,0x1};
        constexpr std::uint8_t path_tag[]{0x48,0x8d,0x3d,0x8d,0x9c,0x96,0x1};
        constexpr std::uint8_t assign[]{0xe8,0x63,0x9e,0x2c,0xfc};
        return matches(0x41afe3e, parent_from_header)
            && matches(0x41afe87, loader_call) && matches(0x41aa4e6, parent_arg)
            && matches(0x41aa703, mesh_tag) && matches(0x41aa720, path_tag)
            && matches(0x41aa8aa, path_store) && matches(0x41aa8aa + sizeof(path_store), assign)
            && matches(0x41aaddd, path_read) && matches(0x4321e1, child_link);
    }
    case AlmanacGameBuild::steam_26480954:
    case AlmanacGameBuild::steam_26636972: return false;
    }
    return false;
}

std::optional<IceCover> read_nas_water_resident_cover(
    std::uintptr_t image, const NativeNasWaterScene& source, const NativeNasWaterResourcePair& expected,
    std::span<const water_pami::Family> families, NativeRangeReader provider, void* context,
    const NativeNasWaterSceneTypes& types) noexcept
{
    const auto scene = inspect_nas_water_scene(image, source.scene, provider, context, types);
    if (!scene || scene->mesh != source.mesh
        || read_nas_water_resource_pair(image, source.mesh, provider, context, types) != expected) {
        return std::nullopt;
    }

    const Read read{provider, context};
    const auto parent = expected.parent - 0x28;
    std::uintptr_t name = 0, chars = 0;
    std::uint32_t length = 0;
    std::array<char, 240> path{};
    if (!read.at(parent + 0x88, name) || !range(name, 12)
        || !read.at(name, chars) || !read.at(name + 8, length) || !length || length >= path.size()
        || !read(path.data(), chars, length + 1) || path[length] != '\0') {
        return std::nullopt;
    }
    const std::string_view loaded(path.data(), length);
    const auto match = [&](const water_pami::Family& family) {
        return family.role == water_pami::Role::WaterSurface && family.child && loaded == family.child;
    };
    const auto family = std::ranges::find_if(families, match);
    const auto matches = std::ranges::count_if(families, match);
    std::optional<IceCover> mode;
    if (matches == 1 && family->mode >= 0 && family->mode <= static_cast<int>(IceCover::solid)) {
        mode = static_cast<IceCover>(family->mode);
    } else if (!matches && loaded == nas_water_original_mesh_path) {
        mode = IceCover::open;
    }
    // The string storage can retain its address and length across a replacement.
    std::array<char, 240> confirmed{};
    if (!mode || !read.is(parent + 0x88, name) || !read.is(name, chars)
        || !read.is(name + 8, length) || !read(confirmed.data(), chars, length + 1) || confirmed != path) {
        return std::nullopt;
    }
    // The native mesh and its resource pair can survive removal from the Scene.
    const auto current_scene = inspect_nas_water_scene(image, source.scene, provider, context, types);
    if (!current_scene || current_scene->mesh != source.mesh
        || read_nas_water_resource_pair(image, source.mesh, provider, context, types) != expected) {
        return std::nullopt;
    }
    return mode;
}

std::optional<NativeNasWaterBaselineEvidence> read_nas_water_baseline(
    std::uintptr_t image, std::uintptr_t mesh, NativeRangeReader provider, void* context,
    const NativeNasWaterSceneTypes& types) noexcept
{
    const auto pair = read_nas_water_resource_pair(image, mesh, provider, context, types);
    if (!pair || !range(mesh, 0x250)
        || !matches_nas_water_mesh_reference(image, mesh, nas_water_original_path, provider, context, types)) {
        return std::nullopt;
    }
    const Read read{provider, context};
    NativeNasWaterBaselineEvidence baseline{*pair};
    std::array<NativeNasWaterAttachmentEvidence, 2> attachments{};
    for (std::size_t i = 0; i < attachments.size(); ++i) {
        auto& attachment = attachments[i];
        if (!read.at(mesh + 0x240 + i * 8, attachment.address)) {
            return std::nullopt;
        }
        if (!attachment.address) {
            continue;
        }
        if (!range(attachment.address, 0x1c4)
            || (i && attachment.address == attachments.front().address)
            || !read.at(attachment.address, attachment.type)) {
            return std::nullopt;
        }
        const bool cold = attachment.type == image + types.cold;
        if ((!cold && attachment.type != image + types.summer)
            || !read_tokens(read, cold, attachment)) {
            return std::nullopt;
        }
        baseline.cold_physical |= cold && attachment.token_count != 0;
        baseline.summer_physical |= !cold && attachment.token_count != 0;
    }
    // The reference and physics attachments may change while the tokens are read.
    if (read_nas_water_resource_pair(image, mesh, provider, context, types) != pair
        || !matches_nas_water_mesh_reference(image, mesh, nas_water_original_path, provider, context, types)
        || !attachment_slots_match(read, mesh, attachments)) {
        return std::nullopt;
    }
    return baseline;
}

enum class CollisionKind { firm, thin, liquid };

static NativeNasWaterCollisionEvidence inspect_collision(
    const NativeNasWaterCollisionTarget& target, CollisionKind kind, const NativeNasWaterBaselineEvidence* baseline,
    NativeRangeReader provider, void* context) noexcept
{
    using Gate = NativeNasWaterCollisionGate;
    NativeNasWaterCollisionEvidence evidence;
    const Read read{provider, context};
    const auto fail = [&](Gate gate) { evidence.gate = gate; return evidence; };
    const auto& [image, scene, mesh, collection, parent, pair, types] = target;
    evidence.scene = scene; evidence.mesh = mesh; evidence.collection = collection;
    evidence.parent = pair.parent; evidence.child = pair.child;
    const auto scalar = [&](std::uintptr_t address, auto& value, std::uint32_t bit) {
        if (!read.at(address, value)) return false;
        evidence.read_mask |= bit; return true;
    };

    const bool firm = kind == CollisionKind::firm;
    if (!range(image, 0x13cc4000) || !range(scene, 0x21c)
        || !read.is(scene, image + types.scene) || !read.is(scene + 0x3d, std::uint8_t{0})
        || !scalar(scene + 0x58, evidence.scene_state, 1) || evidence.scene_state < 5
        || (firm && (!scalar(scene + 0xfd, evidence.scene_flags, 2) || (evidence.scene_flags & 0x18) != 0x18))) {
        return fail(Gate::scene);
    }
    if (!range(collection, 0x3e) || !read.is(collection, image + types.collection)
        || !read.weak(scene + 0x78, collection)) {
        return fail(Gate::collection);
    }
    std::uint8_t flags = 0;
    std::uintptr_t members = 0;
    std::uint32_t count = 0;
    if (!range(mesh, 0x250) || !read.is(mesh + 0x3d, std::uint8_t{0})
        || !read.weak(mesh + 0x60, scene) || !read.is(mesh + 0x58, std::uint8_t{1})
        || !scalar(mesh + 0x5b, evidence.mesh_ready, 4) || !evidence.mesh_ready
        || !read.at(mesh + 0x1a, flags) || (flags & 2)
        || !read.at(scene + types.layout.components, members)
        || !read.at(scene + types.layout.component_count, count) || !owns_member(read, members, count, mesh)) {
        return fail(Gate::mesh);
    }
    std::uint8_t summer_selector = 0;
    if (!matches_nas_water_mesh_reference(image, mesh, parent, provider, context, types)
        || read_nas_water_resource_pair(image, mesh, provider, context, types) != pair
        || !read.at(pair.child - 0x28 + 0x39e, summer_selector)) {
        return fail(Gate::resource);
    }

    std::uintptr_t list = 0;
    if (!read.at(scene + 0x108, evidence.container) || !range(evidence.container, 0x2c)
        || !read.is(evidence.container, image + types.container)
        || !read.at(evidence.container + 0x20, list) || !read.at(evidence.container + 0x28, count)
        || (firm && !count) || count > max_entries
        || (count && !range(list, static_cast<std::size_t>(count) * 8))) {
        return fail(Gate::container);
    }

    bool cold_physical = false, summer_physical = false;
    for (std::size_t i = 0; i < evidence.attachments.size(); ++i) {
        auto& attachment = evidence.attachments[i];
        if (!read.at(mesh + 0x240 + i * 8, attachment.address)) {
            return fail(Gate::attachment);
        }
        if (!attachment.address) {
            continue;
        }
        if (!range(attachment.address, 0x1c4)
            || (i && attachment.address == evidence.attachments.front().address)
            || !read.at(attachment.address, attachment.type)) {
            return fail(Gate::attachment);
        }
        const bool cold = attachment.type == image + types.cold;
        if (!cold && attachment.type != image + types.summer) {
            return fail(Gate::attachment);
        }
        if (!read.weak(attachment.address + 0x20, scene) || !read.weak(attachment.address + 0x28, mesh)) {
            return fail(Gate::attachment_owner);
        }
        if (!owns_member(read, list, count, attachment.address)) {
            return fail(Gate::membership);
        }
        const auto attachment_scalar = [&](std::uintptr_t offset, auto& value, std::uint32_t bit) {
            if (!read.at(attachment.address + offset, value)) return false;
            attachment.read_mask |= bit; return true;
        };
        if (!attachment_scalar(0x64, attachment.lifecycle_flags, 1)
            || !(attachment.lifecycle_flags & 0x100) || (attachment.lifecycle_flags & 0x400)
            || !attachment_scalar(0x180, attachment.enabled, 2) || attachment.enabled != 1
            || (firm && (!attachment_scalar(0x190, attachment.state, 4)
                              || attachment.state == 1 || attachment.state == 4 || attachment.state > 5))) {
            return fail(Gate::lifecycle);
        }
        // Current native completion preserves 2/3 or publishes 2. State 0
        // is a prepared token, so keep the old surface while it completes.
        if (firm && cold && types.completed_firm_cold
            && ((attachment.state != 2 && attachment.state != 3) || !(attachment.lifecycle_flags & 0x200)))
            return fail(Gate::lifecycle);
        if (!read_tokens(read, cold, attachment)) {
            return fail(Gate::token);
        }
        attachment.read_mask |= 8;
        // Diagnostic copy of the exact native activation prerequisite. It
        // does not alter readiness and only follows this typed owned attachment.
        std::uintptr_t confirmed_activation = 0;
        if (attachment_scalar(0x178,attachment.activation_owner,16)
            && range(attachment.activation_owner,0x11)
            && read.at(attachment.activation_owner + 0x10,attachment.activation_enabled)) {
            attachment.read_mask |= 32;
            if (read.at(attachment.address + 0x178,confirmed_activation)
                && confirmed_activation == attachment.activation_owner) attachment.read_mask |= 64;
        }
        cold_physical |= cold && attachment.token_count != 0;
        summer_physical |= !cold && attachment.token_count != 0;
    }
    if ((kind == CollisionKind::thin
         && ((!baseline->cold_physical && !baseline->summer_physical)
             || baseline->cold_physical != cold_physical || baseline->summer_physical != summer_physical))
        || (!firm && !baseline && !cold_physical && !summer_physical)
        || ((firm || (baseline && baseline->cold_physical)) && !cold_physical)
        || ((summer_selector || (baseline && baseline->summer_physical)) && !summer_physical)) {
        return fail(Gate::physical_role);
    }
    if (!read.weak(scene + 0x78, collection) || !read.is(mesh + 0x168, pair.parent)
        || !read.is(pair.parent - 0x28 + 0x90, pair.child) || !read.is(scene + 0x108, evidence.container)
        || !attachment_slots_match(read, mesh, evidence.attachments)) {
        return fail(Gate::changed);
    }
    for (const auto& attachment : evidence.attachments) {
        if (attachment.address && (!read.weak(attachment.address + 0x20, scene)
                                   || !read.weak(attachment.address + 0x28, mesh))) {
            return fail(Gate::changed);
        }
    }
    return fail(Gate::ready);
}

NativeNasWaterCollisionEvidence inspect_nas_water_solid_collision(
    const NativeNasWaterCollisionTarget& target, NativeRangeReader read, void* context) noexcept
{
    return inspect_collision(target, CollisionKind::firm, nullptr, read, context);
}

NativeNasWaterCollisionEvidence inspect_nas_water_thin_collision(
    const NativeNasWaterCollisionTarget& target, const NativeNasWaterBaselineEvidence& baseline,
    NativeRangeReader read, void* context) noexcept
{
    if (target.parent_path == nas_water_original_path || target.resources == baseline.resources) {
        return {NativeNasWaterCollisionGate::family};
    }
    return inspect_collision(target, CollisionKind::thin, &baseline, read, context);
}

NativeNasWaterCollisionEvidence inspect_nas_water_liquid_collision(
    const NativeNasWaterCollisionTarget& target, const NativeNasWaterBaselineEvidence& baseline,
    NativeRangeReader read, void* context) noexcept
{
    if (target.parent_path != nas_water_original_path || target.resources != baseline.resources) {
        return {NativeNasWaterCollisionGate::family};
    }
    return inspect_collision(target, CollisionKind::liquid, &baseline, read, context);
}

NativeNasWaterCollisionEvidence inspect_nas_water_fluid_collision(
    const NativeNasWaterCollisionTarget& target, NativeRangeReader read, void* context) noexcept
{
    return inspect_collision(target, CollisionKind::liquid, nullptr, read, context);
}

bool matches_nas_water_get_transform(
    std::uintptr_t image, NativeRangeReader provider, void* context, std::uintptr_t entry) noexcept
{
    constexpr std::array<std::uint8_t, 16> prefix{
        0x4c,0x8b,0xdc,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xec,0x90,0x00,0x00,0x00,0x48,
    };
    return range(image, 0x13cc4000) && Read{provider, context}.is(image + entry, prefix);
}

std::optional<double> measure_nas_water_height(
    const water_scene_graph::TiledTransform& authored, const water_scene_graph::TiledTransform& observed) noexcept
{
    if (!water_scene_graph::Valid(authored) || !water_scene_graph::Valid(observed)) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < 3; ++i) {
        if (std::abs(static_cast<double>(authored.scale[i]) - observed.scale[i]) > 1e-5) {
            return std::nullopt;
        }
    }
    bool same_rotation = true, opposite_rotation = true;
    for (std::size_t i = 0; i < 4; ++i) {
        same_rotation &= std::abs(static_cast<double>(authored.rotation[i]) - observed.rotation[i]) <= 1e-5;
        opposite_rotation &= std::abs(static_cast<double>(authored.rotation[i]) + observed.rotation[i]) <= 1e-5;
    }
    const auto x = [](const auto& transform) { return transform.position[0] + 1000.0 * transform.tileX; };
    const auto z = [](const auto& transform) { return transform.position[2] + 1000.0 * transform.tileZ; };
    if ((!same_rotation && !opposite_rotation) || std::abs(x(authored) - x(observed)) > .005
        || std::abs(z(authored) - z(observed)) > .005) {
        return std::nullopt;
    }
    const double delta = static_cast<double>(observed.position[1]) - authored.position[1];
    return std::abs(delta) <= 64 ? std::optional{delta} : std::nullopt;
}

}  // namespace pywel
