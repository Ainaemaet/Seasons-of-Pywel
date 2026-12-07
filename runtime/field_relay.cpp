#include "field_relay.hpp"
#include "native_clock.hpp"
#include "native_water_source.hpp"

#include <algorithm>
#include <limits>

namespace pywel {
namespace {

constexpr std::uint64_t image_base_pinned = 0x140000000;
constexpr std::uint64_t image_end_pinned = image_base_pinned + 0x13cc4000;
constexpr std::size_t branch_size = 5;

enum class ReplayKind { plain, call, rip_data, before_observation };

struct Site {
    std::uint32_t rva;
    std::uint8_t size;
    std::array<std::uint8_t, 9> bytes;
    ReplayKind kind = ReplayKind::plain;
    std::uint32_t target_rva = 0;
};

constexpr std::array<Site, field_relay_count> sites{{
    {native_field_transition_call, 5, {0xe8, 0x8e, 0x5c, 0xc7, 0xff}, ReplayKind::call, 0x855c50},
    {native_field_transition_return, 9, {0x49, 0x8b, 0x45, 0x68, 0xc5, 0xfa, 0x10, 0x50, 0x74}},
    {native_field_owner_update_call, 5, {0xe8, 0x71, 0xf4, 0xe4, 0xff}, ReplayKind::call, 0xa2f460},
    {native_field_owner_update_return, 7, {0x80, 0x3d, 0x32, 0x14, 0x53, 0x06, 0x00},
        ReplayKind::rip_data, 0x7111428},
    {native_field_selection_store, 8, {0x66, 0x41, 0x89, 0xbe, 0xba, 0x02, 0x00, 0x00}},
    {native_field_selection_next, 8, {0x41, 0x83, 0xbd, 0xa4, 0x00, 0x00, 0x00, 0x00}},
    {native_field_clear_store, 9, {0x66, 0xc7, 0x85, 0xba, 0x02, 0x00, 0x00, 0xff, 0xff}},
    {native_field_clear_next, 7, {0x4c, 0x89, 0xb5, 0xc0, 0x02, 0x00, 0x00}},
    {native_field_completion_store, 8, {0x41, 0xc6, 0x85, 0x5c, 0x01, 0x00, 0x00, 0x18}},
    {native_field_completion_next, 5, {0x41, 0x83, 0x7d, 0x78, 0x00}},
    {native_field_alternate_store, 7, {0xc6, 0x87, 0x5c, 0x01, 0x00, 0x00, 0x18}},
    {native_field_clock_store, 7, {0xc5, 0xfc, 0x11, 0x07, 0x48, 0x8b, 0xc7}},
}};

constexpr auto steam_26776744_field = native_field_clock_sites(NativeFieldClockBuild::steam_26776744);
constexpr std::array<Site, field_relay_count> steam_26776744_field_sites{{
    {steam_26776744_field.transition_call, 5, {0xe8, 0x0a, 0xae, 0xc6, 0xff}, ReplayKind::call, 0x882cd0},
    {steam_26776744_field.transition_return(), 9, {0x49, 0x8b, 0x45, 0x68, 0xc5, 0xfa, 0x10, 0x50, 0x74}},
    {steam_26776744_field.owner_update_call, 5, {0xe8, 0xcd, 0x83, 0xe4, 0xff}, ReplayKind::call, 0xa602c0},
    {steam_26776744_field.owner_update_return(), 7, {0x80, 0x3d, 0x3e, 0x3e, 0x58, 0x06, 0x00},
        ReplayKind::rip_data, 0x719bd38},
    {steam_26776744_field.selection_store, 8, {0x66, 0x41, 0x89, 0xbe, 0xba, 0x02, 0x00, 0x00}},
    {steam_26776744_field.selection_next(), 5, {0x41, 0x83, 0x7d, 0x7c, 0x00}},
    {steam_26776744_field.clear_store, 9, {0x66, 0xc7, 0x85, 0xba, 0x02, 0x00, 0x00, 0xff, 0xff}},
    {steam_26776744_field.clear_next(), 7, {0x4c, 0x89, 0xb5, 0xc0, 0x02, 0x00, 0x00}},
    {steam_26776744_field.completion_store, 8, {0x41, 0xc6, 0x85, 0x4c, 0x02, 0x00, 0x00, 0x18}},
    {steam_26776744_field.completion_continuation, 5, {0xe8, 0x4e, 0x5b, 0x00, 0x00}, ReplayKind::call, 0x889360},
    {steam_26776744_field.alternate_store, 7, {0xc6, 0x87, 0x4c, 0x02, 0x00, 0x00, 0x19}},
    {steam_26776744_field.clock_store, 7, {0xc5, 0xfc, 0x11, 0x07, 0x48, 0x8b, 0xc7}},
}};

constexpr std::array<Site, selected_actor_relay_count> selected_actor_sites{{
    {selected_player_guard_call, 5, {0xe8, 0x75, 0xb6, 0x34, 0x01}, ReplayKind::call, 0x192d830},
    {selected_player_guard_return, 5, {0x90, 0x80, 0x7d, 0x08, 0x00}},
}};
static_assert(selected_player_guard_call + branch_size == selected_player_guard_return);

constexpr std::array<Site, water_update_relay_count> water_update_sites{{
    {support_movement_call, 5, {0xe8, 0xc7, 0xdc, 0xe5, 0xff}, ReplayKind::call, 0x966450},
    {support_physics_update_call, 5, {0xe8, 0x60, 0xc7, 0x01, 0x03}, ReplayKind::call, 0x3982f20},
    {support_physics_return_capture, 8, {0x49, 0x8b, 0x5b, 0x20, 0x49, 0x8b, 0x73, 0x28}},
    {support_publisher_capture, 7, {0x80, 0xb9, 0xee, 0x02, 0x00, 0x00, 0x00}},
    {support_after_key_store, 7, {0x48, 0x8b, 0x8b, 0xc0, 0x02, 0, 0}},
    {support_subkey_store, 6, {0x89, 0x81, 0xd0, 0x01, 0, 0}, ReplayKind::before_observation},
    {support_primary_key_load, 7, {0x4c, 0x8b, 0xb0, 0xc0, 0x01, 0, 0}},
    {support_primary_key_fallback, 7, {0x4c, 0x8b, 0xb0, 0xc8, 0x01, 0, 0}},
    {support_primary_key_dispatch, 5, {0xe8, 0x54, 0x02, 0xac, 0xff}, ReplayKind::call, 0x5c29d0},
    {support_movement_guard_return, 8, {0x90, 0x48, 0x8b, 0x07, 0x48, 0x8b, 0x48, 0x68}},
    {support_scheduled_call, 5, {0xe8, 0x15, 0xf2, 0x16, 0}, ReplayKind::call, 0xb08690},
    {support_scheduled_return, 7, {0x48, 0x83, 0xc3, 0x08, 0x48, 0x3b, 0xdf}},
    {support_contact_call, 5, {0xe8, 0xf0, 0x20, 0x00, 0x00}, ReplayKind::call, 0x39811d0},
    {support_selected_hit, 8, {0x89, 0x83, 0x80, 0x00, 0x00, 0x00, 0x33, 0xc0}},
}};

constexpr std::array<Site, water_presence_relay_count> water_presence_sites{{
    {support_presence_entry, 6, {0x4c, 0x8b, 0xca, 0x48, 0x8b, 0xd9}},
    {support_presence_row, 5, {0x44, 0x39, 0x4c, 0x0a, 0x50}},
    {support_presence_return, 8, {0x49, 0x8b, 0x5b, 0x20, 0x49, 0x8b, 0x73, 0x28}},
}};

constexpr std::array<Site, water_active_relay_count> water_active_sites{{
    {active_shape_predicate_entry, 6, {0x4c, 0x8b, 0xca, 0x48, 0x8b, 0xd9}},
    {active_shape_predicate_row, 8, {0xf6, 0x84, 0x08, 0x8c, 0, 0, 0, 1}},
    {active_shape_return_positive, 7, {0x49, 0x8b, 0x14, 0x24, 0x48, 0x8b, 0x06}},
    // The adjacent instruction is also entered from the positive path.
    {active_shape_return_negative, 5, {0xc4, 0xc1, 0x78, 0x28, 0xc1}},
}};

constexpr std::array<Site, water_factory_relay_count> water_factory_sites{{
    {water_cold_factory_call, 5, {0xe8, 0xb7, 0xf3, 0xff, 0xff}, ReplayKind::call, 0x3a02f60},
    {water_cold_alternate_factory_call, 5, {0xe8, 0x1d, 0xee, 0xff, 0xff}, ReplayKind::call, 0x3a02f60},
    {water_summer_factory_call, 5, {0xe8, 0x91, 0x0e, 0xfb, 0xff}, ReplayKind::call, 0x39e2540},
    // Observe the preceding LEA so neither short virtual CALL is relocated.
    {water_factory_proxy_capture, 7, {0x48, 0x8d, 0x95, 0xc8, 0, 0, 0}},
    {water_factory_world_capture, 7, {0x48, 0x8d, 0x95, 0xe0, 0, 0, 0}},
    {water_factory_world_return, 6, {0x48, 0x8b, 0x00, 0x48, 0x89, 0x06}},
    {water_factory_proxy_return, 7, {0x48, 0x8b, 0x9d, 0xc8, 0, 0, 0}},
    {water_cold_token_store, 7, {0x48, 0x89, 0x83, 0xb0, 0x01, 0, 0}, ReplayKind::before_observation},
    {water_cold_alternate_token_store, 7, {0x48, 0x89, 0x83, 0xb0, 0x01, 0, 0}, ReplayKind::before_observation},
    {water_summer_token_store, 7, {0x48, 0x89, 0x3c, 0xd0, 0xff, 0x46, 0x08}, ReplayKind::before_observation},
}};

constexpr bool world_factory_inline_site(const Site& site) noexcept
{
    return site.rva == water_factory_world_capture || site.rva == water_factory_world_return;
}

static_assert(std::ranges::count_if(water_factory_sites, world_factory_inline_site)
              == water_factory_relay_count - water_factory_slot_relay_count);
constexpr auto water_factory_slot_sites = [] {
    std::array<Site, water_factory_slot_relay_count> result{};
    std::ranges::copy_if(water_factory_sites, result.begin(), [](const Site& site) {
        return !world_factory_inline_site(site);
    });
    return result;
}();

constexpr std::array<Site, water_lifetime_relay_count> water_lifetime_sites{{
    {water_world_init_capture, 6, {0x4c, 0x8b, 0xf1, 0x45, 0x33, 0xff}},
    {water_world_ready_capture, 7, {0x49, 0x8b, 0x4d, 0x00, 0x48, 0x85, 0xc9}, ReplayKind::before_observation},
    {water_world_teardown_call, 5, {0xe8, 0x59, 0x05, 0x00, 0x00}, ReplayKind::call, 0x3ce96c0},
    {water_world_context_delete_call, 5, {0xe8, 0x23, 0x65, 0x7c, 0xff}, ReplayKind::call, 0x34ec0e0},
    {water_pami_construct_capture, 7, {0x48, 0x89, 0xbb, 0xf8, 0x01, 0x00, 0x00}, ReplayKind::before_observation},
    {water_pami_destroy_capture, 6, {0x48, 0x89, 0xce, 0x45, 0x31, 0xe4}},
    {water_scene_owner_release, 5, {0xe8, 0x1a, 0xd7, 0xae, 0xfc}, ReplayKind::call, 0x3d8120},
    {water_scene_owner_retained, 7, {0x48, 0x8b, 0x9f, 0x30, 0x02, 0x00, 0x00}},
    {water_scene_remove_capture, 6, {0x48, 0x8b, 0xf2, 0x48, 0x8b, 0xf9}},
    {water_scene_destroy_capture, 5, {0x8b, 0xf2, 0x48, 0x8b, 0xf9}},
    {water_mesh_init_selector_capture, 5, {0xe8, 0x5f, 0x11, 0x00, 0x00}, ReplayKind::call, 0x36e4960},
    {water_mesh_update_selector_return, 6, {0x48, 0x8b, 0x0f, 0x48, 0x85, 0xc9}},
    {water_mesh_release_primary, 5, {0xe8, 0xbc, 0x34, 0xcf, 0xfc}, ReplayKind::call, 0x3d7fa0},
    {water_mesh_release_companion, 5, {0xe8, 0x73, 0x34, 0xcf, 0xfc}, ReplayKind::call, 0x3d7fa0},
    {water_mesh_destroy_capture, 5, {0x89, 0xd7, 0x48, 0x89, 0xcb}},
    {water_cold_cleanup_capture, 7, {0x48, 0x8b, 0x91, 0xb0, 0x01, 0x00, 0x00}},
    {water_summer_cleanup_capture, 7, {0x48, 0x8b, 0x99, 0xb8, 0x01, 0x00, 0x00}},
    {water_cold_destroy_capture, 5, {0x89, 0xd7, 0x48, 0x89, 0xcb}},
    {water_summer_destroy_capture, 5, {0x89, 0xd3, 0x48, 0x89, 0xcf}},
    {water_scene_attachment_registration, 5, {0xe8, 0x8d, 0xb6, 0x0f, 0}, ReplayKind::call, 0x39e5890},
}};

constexpr std::array<Site, 1> water_guarded_body_site{{
    {guarded_water_body_return, 9, {0x8b, 0x50, 0x54, 0x81, 0xe2, 0, 0, 0, 0x04}},
}};

constexpr bool overlaps(std::uint64_t begin, std::uint64_t end,
                        std::uint64_t other_begin, std::uint64_t other_end) noexcept
{
    return begin < other_end && other_begin < end;
}

template<std::size_t Count>
constexpr bool valid_sites(const std::array<Site, Count>& sites) noexcept
{
    for (std::size_t i = 0; i < sites.size(); ++i) {
        const auto& site = sites[i];
        if (site.size < branch_size || site.size > site.bytes.size()
            || image_base_pinned + site.rva + site.size > image_end_pinned) {
            return false;
        }
        for (std::size_t j = 0; j < i; ++j) {
            if (overlaps(site.rva, site.rva + site.size, sites[j].rva, sites[j].rva + sites[j].size)) {
                return false;
            }
        }
    }
    return true;
}
static_assert(valid_sites(sites));
static_assert(valid_sites(steam_26776744_field_sites));
static_assert(valid_sites(selected_actor_sites));
static_assert(valid_sites(water_update_sites));
static_assert(valid_sites(water_presence_sites));
static_assert(valid_sites(water_active_sites));
static_assert(valid_sites(water_guarded_body_site));
static_assert(valid_sites(water_factory_sites));
static_assert(valid_sites(water_lifetime_sites));
static_assert(support_physics_update_call + branch_size == support_physics_update_return);
static_assert(support_movement_call + branch_size == support_movement_return);

template<std::size_t Count>
bool match_original(std::uint32_t rva, const std::array<std::uint8_t, Count>& expected,
                    NativeRangeReader read, void* context) noexcept
{
    std::array<std::uint8_t, Count> original{};
    return read(context, image_base_pinned + rva, original) == original.size() && original == expected;
}

bool put_relative(std::span<std::uint8_t, 4> bytes, std::uint64_t next, std::uint64_t target) noexcept
{
    constexpr std::uint64_t max_forward = 0x7fffffff;
    constexpr std::uint64_t max_backward = 0x80000000;
    const bool forward = target >= next;
    const auto distance = forward ? target - next : next - target;
    if (distance > (forward ? max_forward : max_backward)) {
        return false;
    }
    const auto bits = static_cast<std::uint32_t>(distance);
    const auto displacement = forward ? bits : std::uint32_t{0} - bits;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<std::uint8_t>(displacement >> (i * 8));
    }
    return true;
}

bool encode_branch(std::span<std::uint8_t, branch_size> bytes, std::uint8_t opcode,
                   std::uint64_t address, std::uint64_t target) noexcept
{
    bytes[0] = opcode;
    return put_relative(bytes.subspan<1, 4>(), address + branch_size, target);
}

bool encode_relay(const Site& site, const FieldRelayPlacement& placement, FieldRelayCode& code) noexcept
{
    const bool call = site.kind == ReplayKind::call;
    const bool observe_after_replay = site.kind == ReplayKind::before_observation;
    const auto prefix = observe_after_replay ? site.size : std::uint8_t{0};
    const auto replay_prefix = call || observe_after_replay ? std::size_t{0} : site.size;
    const auto resume_size = replay_prefix + (call ? branch_size : 1);
    if (placement.site_rva != site.rva || placement.replay_offset == 0
        || placement.replay_offset > placement.capacity || prefix > placement.capacity - placement.replay_offset
        || resume_size > placement.capacity - placement.replay_offset - prefix) {
        return false;
    }
    code.site = image_base_pinned + site.rva;
    code.replay = placement.gateway + placement.replay_offset + prefix;
    code.site_size = site.size;
    code.replay_size = static_cast<std::uint8_t>(resume_size);
    code.prefix_size = prefix;
    code.context_stack_bias = 8;
    std::fill_n(code.redirect.begin(), site.size, std::uint8_t{0x90});
    if (!encode_branch(std::span(code.redirect).first<branch_size>(), 0xe8, code.site, placement.gateway)) {
        return false;
    }

    std::copy_n(site.bytes.begin(), replay_prefix, code.resume.begin());
    auto resume = std::span(code.resume);
    if (site.kind == ReplayKind::rip_data
        && !put_relative(resume.subspan<2, 4>(), code.replay + site.size, image_base_pinned + site.target_rva)) {
        return false;
    }
    if (call) {
        return encode_branch(resume.first<branch_size>(), 0xe9, code.replay, image_base_pinned + site.target_rva);
    }
    // The audited inline instructions do not use RSP. Replay with the added
    // call return on the stack, then return through the site's NOP padding.
    resume[replay_prefix] = 0xc3;
    return true;
}

template<std::size_t Count>
std::optional<std::array<FieldRelayCode, Count>> plan_relays(
    const std::array<Site, Count>& sites, std::uint64_t image_base,
    std::span<const FieldRelayPlacement> placements, NativeRangeReader read, void* context) noexcept
{
    if (image_base != image_base_pinned || placements.size() != sites.size() || !read) {
        return std::nullopt;
    }

    std::array<FieldRelayCode, Count> plan{};
    for (std::size_t i = 0; i < sites.size(); ++i) {
        const auto& place = placements[i];
        if (place.gateway == 0 || place.gateway > std::numeric_limits<std::uint64_t>::max() - place.capacity) {
            return std::nullopt;
        }
        const auto end = place.gateway + place.capacity;
        if (overlaps(place.gateway, end, image_base_pinned, image_end_pinned)) {
            return std::nullopt;
        }
        for (std::size_t j = 0; j < i; ++j) {
            const auto& other = placements[j];
            if (overlaps(place.gateway, end, other.gateway, other.gateway + other.capacity)) {
                return std::nullopt;
            }
        }
        if (!encode_relay(sites[i], place, plan[i])) {
            return std::nullopt;
        }
    }

    for (std::size_t i = 0; i < sites.size(); ++i) {
        auto original = std::span(plan[i].original).first(sites[i].size);
        if (read(context, plan[i].site, original) != original.size()
            || !std::ranges::equal(original, std::span(sites[i].bytes).first(sites[i].size))) {
            return std::nullopt;
        }
    }
    return plan;
}

}  // namespace

std::optional<std::array<FieldRelayCode, field_relay_count>> plan_field_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context, NativeFieldClockBuild build) noexcept
{
    return plan_relays(build == NativeFieldClockBuild::steam_26776744 ? steam_26776744_field_sites : sites,
                       image_base, placements, read, context);
}

std::optional<std::array<FieldRelayCode, selected_actor_relay_count>> plan_selected_actor_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept
{
    auto relays = plan_relays(selected_actor_sites, image_base, placements, read, context);
    constexpr std::array<std::uint8_t, 49> selection_gate{
        0x48, 0x8b, 0x05, 0x74, 0xdf, 0xbd, 0x06, 0x48, 0x8b, 0x50, 0x30, 0x48,
        0x8b, 0x4d, 0x20, 0x48, 0x8b, 0x81, 0xa0, 0x00, 0x00, 0x00, 0x48, 0x39,
        0x42, 0x58, 0x0f, 0x85, 0x03, 0x01, 0x00, 0x00, 0x80, 0xb9, 0x94, 0x00,
        0x00, 0x00, 0x00, 0x0f, 0x84, 0xf6, 0x00, 0x00, 0x00, 0x48, 0x8d, 0x55,
        0xf8,
    };
    if (!relays || !match_original(0x5e2185, selection_gate, read, context)) {
        return std::nullopt;
    }
    return relays;
}

std::optional<std::array<FieldRelayCode, water_update_relay_count>> plan_water_update_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept
{
    auto relays = plan_relays(water_update_sites, image_base, placements, read, context);
    constexpr std::array<std::uint8_t, 8> stack_address{0x4c, 0x8d, 0x9c, 0x24, 0x80, 1, 0, 0};
    constexpr std::array<std::uint8_t, 9> publisher_prologue{0x40, 0x53, 0x55, 0x41, 0x54, 0x48, 0x83, 0xec, 0x40};
    constexpr std::uint32_t key_store = support_after_key_store - 3;
    constexpr std::array<std::uint8_t, 3> key_write{0x48, 0x89, 0x01};
    constexpr std::uint32_t subkey_load = support_after_key_store + 7;
    constexpr std::array<std::uint8_t, 17> subkey_path{
        0x8b, 0x87, 0x80, 0, 0, 0,       // mov eax, [rdi+0x80]
        0x89, 0x81, 0xd0, 0x01, 0, 0,   // mov [rcx+0x1d0], eax
        0xe9, 0x86, 0, 0, 0,            // jmp to the shared tail
    };
    constexpr std::uint32_t shared_tail = 0x397fa62;
    static_assert(subkey_load + subkey_path.size() + 0x86 == shared_tail);
    constexpr std::array<std::uint8_t, 9> consumer_stack{0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x60};
    constexpr std::array<std::uint8_t, 7> consumer_record{0x49, 0x8b, 0x80, 0xc0, 0x02, 0, 0};
    constexpr std::array<std::uint8_t, 6> consumer_branch{0x49, 0x83, 0xfe, 0xff, 0x75, 7};
    constexpr std::array<std::uint8_t, 8> consumer_args{0x49, 0x8b, 0xd6, 0x48, 0x8d, 0x4c, 0x24, 0x28};
    constexpr std::array<std::uint8_t, 8> consumer_call{0x48, 0x8b, 0xcf, 0xe8, 0xdb, 0x9e, 0xff, 0xff};
    constexpr std::array<std::uint8_t, 12> movement_guard_call{
        0x48, 0x8d, 0x8d, 0xb0, 0, 0, 0, 0xe8, 0x13, 0xdf, 0xa7, 0xff
    };
    constexpr std::array<std::uint8_t, 17> movement_frame{
        0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0x6c, 0x24, 0x80, 0x48, 0x81, 0xec, 0x80, 0x01, 0, 0
    };
    constexpr std::array<std::uint8_t, 23> scheduler_frame{
        0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56,
        0x41, 0x57, 0x48, 0x8d, 0x68, 0xa1, 0x48, 0x81, 0xec, 0xf8, 0, 0, 0,
    };
    constexpr std::array<std::uint8_t, 5> first_phase_call{0xe8, 0x98, 0, 0, 0};
    constexpr std::array<std::uint8_t, 5> second_phase_call{0xe8, 0x63, 0, 0, 0};
    constexpr std::array<std::uint8_t, 5> phase_scheduler_tail{0xe9, 0xa8, 0x8b, 0xff, 0xff};
    constexpr std::array<std::uint8_t, 7> scheduler_actor{0x48, 0x8b, 0x03, 0x48, 0x8b, 0x48, 0x68};
    constexpr std::array<std::uint8_t, 7> scheduler_owner{0x48, 0x8b, 0x89, 0xa0, 0x01, 0, 0};
    constexpr std::array<std::uint8_t, 5> scheduled_movement_stack{0x57, 0x48, 0x83, 0xec, 0x30};
    constexpr std::array<std::uint8_t, 26> physics_update_stack{
        0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56,
        0x41, 0x57, 0x48, 0x8d, 0xa8, 0x08, 0xf9, 0xff, 0xff, 0x48,
        0x81, 0xec, 0xb8, 0x07, 0x00, 0x00,
    };
    constexpr std::array<std::uint8_t, 5> substep_call{0xe8, 0xfb, 0x79, 0xff, 0xff};
    constexpr std::array<std::uint8_t, 24> substep_stack{
        0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57,
        0x48, 0x8d, 0xa8, 0xa8, 0xf2, 0xff, 0xff, 0x48, 0x81, 0xec,
        0x20, 0x0e, 0x00, 0x00,
    };
    constexpr std::array<std::uint8_t, 5> step_call{0xe8, 0x64, 0x38, 0x00, 0x00};
    constexpr std::array<std::uint8_t, 22> step_stack{
        0x55, 0x53, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d,
        0xa8, 0xc8, 0xfd, 0xff, 0xff, 0x48, 0x81, 0xec, 0x08, 0x03,
        0x00, 0x00,
    };
    constexpr std::array<std::uint8_t, 10> contact_args{0x48, 0x8d, 0x95, 0xc0, 0x00, 0x00, 0x00, 0x48, 0x8b, 0xcb};
    constexpr std::array<std::uint8_t, 10> controller_tail{0x48, 0x83, 0xc4, 0x30, 0x5f, 0xe9, 0x8d, 0x6d, 0x00, 0x00};
    constexpr std::array<std::uint8_t, 24> controller_dispatch{
        0x57, 0x48, 0x83, 0xec, 0x70, 0x48, 0x8b, 0xf9, 0x48, 0x8b,
        0xda, 0x48, 0x8b, 0x89, 0xb0, 0x01, 0x00, 0x00, 0x48, 0x8b,
        0x01, 0xff, 0x50, 0x10,
    };
    constexpr std::array<std::uint8_t, 4> script_stack{0x48, 0x83, 0xec, 0x38};
    constexpr std::array<std::uint8_t, 5> worker_call{0xe8, 0x0f, 0x00, 0x00, 0x00};
    constexpr std::array<std::uint8_t, 26> worker_stack{
        0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56,
        0x41, 0x57, 0x48, 0x8d, 0xa8, 0x98, 0xf3, 0xff, 0xff, 0x48,
        0x81, 0xec, 0x28, 0x0d, 0x00, 0x00,
    };
    constexpr std::array<std::uint8_t, 4> result_entries{0x4c, 0x8b, 0x75, 0x70};
    constexpr std::array<std::uint8_t, 14> hit_key_writes{
        0x4a, 0x8b, 0x44, 0x37, 0x40, 0x48, 0x89, 0x43, 0x78, 0x42,
        0x8b, 0x44, 0x37, 0x48,
    };
    static_assert(subkey_load + 6 == support_subkey_store);
    static_assert(support_physics_update_return + stack_address.size() == support_physics_return_capture);
    static_assert(support_publisher_entry + publisher_prologue.size() == support_publisher_capture);
    if (!relays || !match_original(support_physics_update_return, stack_address, read, context)
        || !match_original(support_publisher_entry, publisher_prologue, read, context)
        || !match_original(key_store, key_write, read, context)
        || !match_original(subkey_load, subkey_path, read, context)
        || !match_original(0xb0267f, consumer_stack, read, context)
        || !match_original(0xb02754, consumer_record, read, context)
        || !match_original(0xb02762, consumer_branch, read, context)
        || !match_original(0xb0276f, consumer_args, read, context)
        || !match_original(0xb0878d, consumer_call, read, context)
        || !match_original(0x96645f, movement_frame, read, context)
        || !match_original(0x9664c1, movement_guard_call, read, context)
        || !match_original(0x9993ea, scheduler_frame, read, context)
        || !match_original(support_scheduler_first_phase_return - branch_size, first_phase_call, read, context)
        || !match_original(support_scheduler_second_phase_return - branch_size, second_phase_call, read, context)
        || !match_original(0x9a0833, phase_scheduler_tail, read, context)
        || !match_original(0x999460, scheduler_actor, read, context)
        || !match_original(0x99946f, scheduler_owner, read, context)
        || !match_original(0xb0869a, scheduled_movement_stack, read, context)
        || !match_original(0x3982f23, physics_update_stack, read, context)
        || !match_original(0x3983470, substep_call, read, context)
        || !match_original(0x397ae73, substep_stack, read, context)
        || !match_original(0x397b017, step_call, read, context)
        || !match_original(0x397e883, step_stack, read, context)
        || !match_original(0x397f0d1, contact_args, read, context)
        || !match_original(0x39812e9, controller_tail, read, context)
        || !match_original(0x3988085, controller_dispatch, read, context)
        || !match_original(0x1311810, script_stack, read, context)
        || !match_original(0x131182c, worker_call, read, context)
        || !match_original(0x1311854, worker_stack, read, context)
        || !match_original(0x1311a61, result_entries, read, context)
        || !match_original(0x1311bc9, hit_key_writes, read, context)) {
        return std::nullopt;
    }
    return relays;
}

std::optional<std::array<FieldRelayCode, water_presence_relay_count>> plan_water_presence_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept
{
    auto relays = plan_relays(water_presence_sites, image_base, placements, read, context);
    constexpr std::array<std::uint8_t, 6> predicate_stack{0x40, 0x53, 0x48, 0x83, 0xec, 0x20};
    constexpr std::array<std::uint8_t, 6> proxy_caller_stack{0x40, 0x53, 0x48, 0x83, 0xec, 0x40};
    constexpr std::array<std::uint8_t, 5> wrapper_stack{0x57, 0x48, 0x83, 0xec, 0x30};
    constexpr std::array<std::uint8_t, 17> proxy_stack{
        0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0x6c, 0x24, 0xc0,
        0x48, 0x81, 0xec, 0x40, 0x01, 0, 0,
    };
    constexpr std::array<std::uint8_t, 8> proxy_tail{0x4c, 0x8d, 0x9c, 0x24, 0x40, 0x01, 0, 0};
    constexpr std::array<std::uint8_t, 3> virtual_call{0xff, 0x50, 0x70};
    constexpr std::array<std::uint8_t, 5> wrapper_call{0xe8, 0x16, 0x9f, 0x74, 0x03};
    constexpr std::array<std::uint8_t, 5> default_tail{0xe9, 0x18, 0x02, 0x00, 0x00};
    constexpr std::array<std::uint8_t, 8> alternate_presence_call{0xff, 0x50, 0x70, 0xe9, 0x02, 0x02, 0x00, 0x00};
    constexpr std::array<std::uint8_t, 7> row_present_branch{0xf6, 0x44, 0x0a, 0x54, 0x03, 0x74, 0x0f};
    constexpr std::array<std::uint8_t, 4> row_handle_branch{0x75, 0x08, 0xb0, 0x01};
    if (!relays || !match_original(0x3ccfef0, predicate_stack, read, context)
        || !match_original(0x3ccff6b, row_present_branch, read, context)
        || !match_original(0x3ccff77, row_handle_branch, read, context)
        || !match_original(0x3d0c940, proxy_caller_stack, read, context)
        || !match_original(0x5c29df, wrapper_stack, read, context)
        || !match_original(0x350979f, proxy_stack, read, context)
        || !match_original(0x3509a92, proxy_tail, read, context)
        || !match_original(0x5c2a25, wrapper_call, read, context)
        || !match_original(0x3d0c95a, virtual_call, read, context)
        || !match_original(0x3509872, virtual_call, read, context)
        || !match_original(0x3509875, default_tail, read, context)
        || !match_original(0x3509888, alternate_presence_call, read, context)
        || !match_original(0x3509a52, virtual_call, read, context)) {
        return std::nullopt;
    }
    return relays;
}

std::optional<std::array<FieldRelayCode, water_active_relay_count>> plan_water_active_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept
{
    auto relays = plan_relays(water_active_sites, image_base, placements, read, context);
    constexpr std::array<std::uint8_t, 6> prologue{0x40, 0x53, 0x48, 0x83, 0xec, 0x20};
    constexpr std::array<std::uint8_t, 4> row_branch{0x74, 0x08, 0xb0, 1};
    constexpr std::array<std::uint8_t, 5> shared_continuation_jump{0xe9, 0xbc, 0x00, 0x00, 0x00};
    constexpr std::array<std::uint8_t, 3> shared_continuation{0x49, 0x8b, 0x07};
    static_assert(active_shape_return_negative + branch_size == 0x3cbce92);
    constexpr std::array<std::uint8_t, 14> row_gate{
        0xf6, 0x44, 0x08, 0x54, 0x03, 0x74, 0x19, 0x44, 0x39, 0x4c, 0x08, 0x50,
        0x75, 0x12,
    };
    constexpr std::array<std::uint8_t, 14> call_args{
        0x49, 0x8b, 0x14, 0x24, 0x48, 0x8b, 0x06, 0x48, 0x8b, 0x14, 0x13, 0x48,
        0x8b, 0xce,
    };
    constexpr std::array<std::uint8_t, 3> caller{0xff, 0x50, 0x78};
    constexpr std::array<std::uint8_t, 8> caller_branch{0x84, 0xc0, 0x0f, 0x84, 0x14, 0x01, 0, 0};
    if (!relays || !match_original(0x3ccff90, prologue, read, context)
        || !match_original(0x3cd0008, row_gate, read, context)
        || !match_original(0x3cd001e, row_branch, read, context)
        || !match_original(0x3cbcd60, call_args, read, context)
        || !match_original(0x3cbcdd1, shared_continuation_jump, read, context)
        || !match_original(0x3cbce92, shared_continuation, read, context)
        || !match_original(0x3cbcd6e, caller, read, context)
        || !match_original(0x3cbcd71, caller_branch, read, context)) {
        return std::nullopt;
    }
    return relays;
}

std::optional<std::array<FieldRelayCode, water_factory_relay_count>> plan_water_factory_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements, NativeRangeReader read,
    void* context) noexcept
{
    if (!matches_native_water_factory_route(image_base, read, context)) {
        return std::nullopt;
    }
    return plan_relays(water_factory_sites, image_base, placements, read, context);
}

std::optional<std::array<FieldRelayCode, water_factory_slot_relay_count>> plan_water_factory_slot_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements, NativeRangeReader read,
    void* context) noexcept
{
    if (!matches_native_water_factory_route(image_base, read, context)) {
        return std::nullopt;
    }
    return plan_relays(water_factory_slot_sites, image_base, placements, read, context);
}

std::optional<std::array<FieldRelayCode, water_lifetime_relay_count>> plan_water_lifetime_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements, NativeRangeReader read,
    void* context) noexcept
{
    constexpr std::array<std::uint8_t, 2> ready_without_cleanup{0x74, 0x0e};
    if (!matches_native_water_world_lifecycle_route(image_base, read, context)
        || !matches_native_water_pami_lifecycle_route(image_base, read, context)
        || !matches_native_water_scene_lifecycle_route(image_base, read, context)
        || !matches_native_water_attachment_lifecycle_route(image_base, read, context)
        || !matches_native_water_attachment_registration_route(image_base, read, context)
        || !match_original(water_world_ready_capture + 7, ready_without_cleanup, read, context)) {
        return std::nullopt;
    }
    return plan_relays(water_lifetime_sites, image_base, placements, read, context);
}

std::optional<std::array<FieldRelayCode, 1>> plan_water_guarded_body_relay(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept
{
    if (!matches_native_water_guarded_body_route(image_base, read, context)) {
        return std::nullopt;
    }
    return plan_relays(water_guarded_body_site, image_base, placements, read, context);
}

}  // namespace pywel
