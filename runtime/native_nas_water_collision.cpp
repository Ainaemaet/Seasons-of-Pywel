#include "native_nas_water_collision.hpp"

#include "native_water_cold_tokens.hpp"

#include <cmath>

namespace pywel {
namespace {

constexpr std::uintptr_t scene_table = 0x590d1b8;
constexpr std::uintptr_t collection_table = 0x60eaba0;
constexpr std::uintptr_t container_table = 0x5f93900;
constexpr std::uint32_t max_entries = 4096;
constexpr std::uintptr_t address_limit = 0x00007fffffff0000;

bool range(std::uintptr_t address, std::size_t size) noexcept
{
    return address >= 0x10000 && size && size <= address_limit && address <= address_limit - size;
}

struct Read {
    NativeRangeReader provider;
    void* context;

    template<class T> bool at(std::uintptr_t address, T& value) const noexcept
    {
        return provider && range(address, sizeof(value))
            && provider(context, address, {reinterpret_cast<std::uint8_t*>(&value), sizeof(value)}) == sizeof(value);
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
        auto copy = [&](void* out, std::uintptr_t address, std::size_t size) {
            return read.provider && range(address, size)
                && read.provider(read.context, address, {static_cast<std::uint8_t*>(out), size}) == size;
        };
        if (!water_cold_tokens::Inspect(water_cold_tokens::Layout::SingleToken20405, attachment.address, copy, tokens)) {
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

}  // namespace

std::optional<NativeNasWaterResourcePair> read_nas_water_resource_pair(
    std::uintptr_t image, std::uintptr_t mesh, NativeRangeReader provider, void* context) noexcept
{
    const Read read{provider, context};
    NativeNasWaterResourcePair pair;
    std::uint8_t state = 0;
    if (!range(image, 0x13cc4000) || !range(mesh, 0x170)
        || !read.at(mesh + 0x168, pair.parent) || pair.parent < 0x10028 || !range(pair.parent, 0x69)
        || !read.is(pair.parent - 0x28, image + 0x6096520) || !read.is(pair.parent + 0x15, std::uint8_t{0})
        || !read.at(pair.parent + 0x30, state) || state < 5
        || !read.at(pair.parent - 0x28 + 0x90, pair.child) || pair.child < 0x10028 || !range(pair.child, 0x36f)
        || !read.is(pair.child - 0x28, image + 0x610edb8) || !read.is(pair.child + 0x15, std::uint8_t{0})
        || !read.is(pair.child - 0x28 + 0x394, std::array<std::uint8_t, 3>{5, 5, 5})) {
        return std::nullopt;
    }
    return pair;
}

std::optional<NativeNasWaterBaselineEvidence> read_nas_water_baseline(
    std::uintptr_t image, std::uintptr_t mesh, NativeRangeReader provider, void* context) noexcept
{
    const auto pair = read_nas_water_resource_pair(image, mesh, provider, context);
    if (!pair || !range(mesh, 0x250)
        || !matches_nas_water_mesh_reference(image, mesh, nas_water_original_path, provider, context)) {
        return std::nullopt;
    }
    const Read read{provider, context};
    NativeNasWaterBaselineEvidence baseline{*pair};
    for (std::uintptr_t offset : {0x240u, 0x248u}) {
        NativeNasWaterAttachmentEvidence attachment;
        if (!read.at(mesh + offset, attachment.address)) {
            return std::nullopt;
        }
        if (!attachment.address) {
            continue;
        }
        if (!range(attachment.address, 0x1c4) || !read.at(attachment.address, attachment.type)) {
            return std::nullopt;
        }
        const bool cold = attachment.type == image + nas_water_cold_vtable_rva;
        if ((!cold && attachment.type != image + nas_water_summer_vtable_rva)
            || !read_tokens(read, cold, attachment)) {
            return std::nullopt;
        }
        baseline.cold_physical |= cold && attachment.token_count != 0;
        baseline.summer_physical |= !cold && attachment.token_count != 0;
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
    const auto [image, scene, mesh, collection, parent, pair] = target;

    const bool firm = kind == CollisionKind::firm;
    std::uint8_t scene_state = 0, scene_flags = 0;
    if (!range(image, 0x13cc4000) || !range(scene, 0x21c)
        || !read.is(scene, image + scene_table) || !read.is(scene + 0x3d, std::uint8_t{0})
        || !read.at(scene + 0x58, scene_state) || scene_state < 5
        || (firm && (!read.at(scene + 0xfd, scene_flags) || (scene_flags & 0x18) != 0x18))) {
        return fail(Gate::scene);
    }
    if (!range(collection, 0x3e) || !read.is(collection, image + collection_table)
        || !read.weak(scene + 0x78, collection)) {
        return fail(Gate::collection);
    }
    std::uint8_t ready = 0, flags = 0;
    std::uintptr_t members = 0;
    std::uint32_t count = 0;
    if (!range(mesh, 0x250) || !read.is(mesh + 0x3d, std::uint8_t{0})
        || !read.weak(mesh + 0x60, scene) || !read.is(mesh + 0x58, std::uint8_t{1})
        || !read.at(mesh + 0x5b, ready) || !ready
        || !read.at(mesh + 0x1a, flags) || (flags & 2)
        || !read.at(scene + 0x210, members) || !read.at(scene + 0x218, count) || !owns_member(read, members, count, mesh)) {
        return fail(Gate::mesh);
    }
    std::uint8_t summer_selector = 0;
    if (!matches_nas_water_mesh_reference(image, mesh, parent, provider, context)
        || read_nas_water_resource_pair(image, mesh, provider, context) != pair
        || !read.at(pair.child - 0x28 + 0x39e, summer_selector)) {
        return fail(Gate::resource);
    }

    std::uintptr_t list = 0;
    if (!read.at(scene + 0x108, evidence.container) || !range(evidence.container, 0x2c)
        || !read.is(evidence.container, image + container_table)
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
        const bool cold = attachment.type == image + nas_water_cold_vtable_rva;
        if (!cold && attachment.type != image + nas_water_summer_vtable_rva) {
            return fail(Gate::attachment);
        }
        if (!read.weak(attachment.address + 0x20, scene) || !read.weak(attachment.address + 0x28, mesh)) {
            return fail(Gate::attachment_owner);
        }
        if (!owns_member(read, list, count, attachment.address)) {
            return fail(Gate::membership);
        }
        std::uint32_t lifecycle_flags = 0;
        std::uint8_t state = 0;
        if (!read.at(attachment.address + 0x64, lifecycle_flags)
            || !(lifecycle_flags & 0x100) || (lifecycle_flags & 0x400)
            || !read.is(attachment.address + 0x180, std::uint8_t{1})
            || (firm && (!read.at(attachment.address + 0x190, state)
                              || state == 1 || state == 4 || state > 5))) {
            return fail(Gate::lifecycle);
        }
        if (!read_tokens(read, cold, attachment)) {
            return fail(Gate::token);
        }
        cold_physical |= cold && attachment.token_count != 0;
        summer_physical |= !cold && attachment.token_count != 0;
    }
    if ((kind == CollisionKind::thin
         && ((!baseline->cold_physical && !baseline->summer_physical)
             || baseline->cold_physical != cold_physical || baseline->summer_physical != summer_physical))
        || ((firm || baseline->cold_physical) && !cold_physical)
        || ((summer_selector || (baseline && baseline->summer_physical)) && !summer_physical)) {
        return fail(Gate::physical_role);
    }
    if (!read.weak(scene + 0x78, collection) || !read.is(mesh + 0x168, pair.parent)
        || !read.is(pair.parent - 0x28 + 0x90, pair.child) || !read.is(scene + 0x108, evidence.container)
        || !read.is(mesh + 0x240, evidence.attachments[0].address)
        || !read.is(mesh + 0x248, evidence.attachments[1].address)) {
        return fail(Gate::changed);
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

bool matches_nas_water_get_transform(std::uintptr_t image, NativeRangeReader provider, void* context) noexcept
{
    constexpr std::array<std::uint8_t, 16> prefix{
        0x4c,0x8b,0xdc,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xec,0x90,0x00,0x00,0x00,0x48,
    };
    return range(image, 0x13cc4000) && Read{provider, context}.is(image + nas_water_get_transform_rva, prefix);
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
