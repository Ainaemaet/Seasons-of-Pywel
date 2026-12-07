#include "native_water_source.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <numeric>
#include <utility>

namespace pywel {
namespace {

template<std::size_t Size>
bool matches_native_window(std::uint64_t image, std::uint32_t rva, const std::uint8_t (&expected)[Size],
                           NativeRangeReader read, void* context) noexcept
{
    std::array<std::uint8_t, Size> bytes{};
    return read(context, image + rva, bytes) == Size && std::ranges::equal(bytes, expected);
}

constexpr std::uint32_t scene_init_return = 0x3df53e4;
constexpr std::uint32_t cold_cleanup_queue_call = 0x10912944;
constexpr std::uint32_t summer_cleanup_queue_call = 0x109992b9;
constexpr std::uint32_t owner_update_drain_return = 0x3cec4d3;
constexpr std::array<std::uint32_t, 2> drain_body_dispatch{0x3cd9cb6, 0x3cd9ccf};
constexpr std::uint64_t drain_physics_proxy = 0x6e90190;
constexpr std::uint64_t drain_remove_bodies_target = 0x34f25b0;
constexpr std::uint32_t world_presence_entry = 0x3ccfef0;
constexpr std::uint32_t world_active_entry = 0x3ccff90;
constexpr std::uint32_t world_active_after_prologue = 0x3ccff9c;
constexpr std::uint32_t world_active_positive = 0x3cd0020;
constexpr std::uint32_t queued_removal_dispatch_call = 0x452a11b;
constexpr std::uint64_t default_world_remove_bodies = 0x453db40;
constexpr std::uint32_t world_deactivation_handle_read = 0x453e873;
constexpr std::uint32_t world_deactivation_active_store = 0x453e8d5;
constexpr auto world_body_index_mask = std::uint32_t{0xffffff};
constexpr auto world_bodies_per_page = std::uint32_t{42};
constexpr auto world_body_stride = std::uint64_t{0xc0};
constexpr auto world_token_resolver_offset = std::uint64_t{0x10e8};
constexpr auto world_token_bucket_stride = std::uint64_t{0x80};
constexpr auto world_token_hash_multiplier = std::uint64_t{0xff51afd7ed558ccd};
constexpr std::size_t max_copied_water_token_buckets = 16;
constexpr std::uint32_t presence_resolver_return = 0x3ccff12;
constexpr std::uint32_t active_resolver_return = 0x3ccffb2;
constexpr std::uint32_t shape_active_return = 0x3cbcd71;
constexpr std::uint32_t shape_body_return = 0x3cbcd8d;
constexpr std::uint32_t shape_dispatch_call = 0x3cbcdb1;
constexpr std::uint32_t body_resolver_return = 0x3ccfe92;
constexpr std::uint32_t world_body_entry = 0x3ccfe70;
constexpr std::uint64_t shape_dispatch_table_slot = 0x704f550;
constexpr std::uint32_t water_query_return = 0x7d80a7;
constexpr std::uint32_t water_hit_converter_return = 0x3cfc743;
constexpr std::uint32_t water_classification_return = 0x7d80cf;
constexpr std::uint32_t water_hit_shape_return = 0x3cfad2a;
constexpr std::uint64_t water_hit_origin = 0x71c08f0;
constexpr std::uint32_t water_status_fallback_return = 0x7d62f4;
constexpr std::uint32_t water_clearance_return = 0x7d816f;
constexpr std::uint32_t water_fallback_after_outputs = 0x7d8192;
constexpr std::uint32_t water_correction_gate_return = 0x98cb5e;
constexpr std::uint64_t water_correction_enabled = 0x7109c48;
constexpr std::uint32_t water_correction_query_return = 0x98ccf4;
constexpr std::uint32_t water_correction_converter_return = 0x3cfbce0;
constexpr std::uint32_t water_correction_classification_return = 0x98cd1b;
constexpr std::uint64_t selected_player_guard_offset = 0xf8;
constexpr std::size_t actor_guard_size = 0x11;
constexpr std::size_t lookup_guard_offset = 0x20;
constexpr std::uint64_t actor_lookup_guard_vtable = 0x5900448;
constexpr std::uint64_t actor_session_slot = 0x71c0100;
constexpr std::uint64_t common_actor_guard_vtable = 0x5900468;
constexpr std::array<std::uint64_t, 3> client_actor_vtables{0x5914848, 0x5914d58, 0x5915278};
constexpr std::uint64_t pinned_water_image = 0x140000000;
constexpr std::uint64_t actor_retain_slot = 0xc0;
constexpr std::uint32_t actor_retain_entry = 0x5adcf0;
constexpr std::uint32_t selected_actor_retain_return = 0x192d8c1;
constexpr std::uint64_t retain_saved_guard_offset = 0x50;
// The first offset includes the two return words and the guard constructor's
// push rdi and sub rsp,0x30. The second is the existing parent guard offset.
constexpr std::uint64_t retain_output_guard_offset = selected_actor_retention_parent_offset
    + sizeof(std::uint64_t) + selected_player_guard_offset;
constexpr std::uint64_t retain_lookup_guard_offset = retain_output_guard_offset + lookup_guard_offset;

constexpr std::array<std::uint32_t, 2> actor_movement_update_returns{0x96063d, 0x960e75};
constexpr std::uint32_t actor_physics_mode_selector_return = 0x9755ec;
constexpr std::uint32_t actor_physics_mode_setter_return = 0x975603;
constexpr std::uint32_t physics_mode_store = 0x397cdbf;
constexpr std::uint64_t actor_root_vtable = 0x59459f0;
constexpr std::uint64_t actor_physics_vtable = 0x608bd18;
constexpr std::uint64_t support_controller_vtable = 0x5a9ae70;
constexpr std::uint64_t support_query_slot = 0x70dd0f8;
constexpr std::uint32_t support_controller_return = 0x398809d;
constexpr std::uint32_t support_worker_return = 0x1311831;
constexpr std::uint32_t support_query_return = 0x1311a2a;
constexpr std::uint32_t support_converter_return = 0x3cfca3b;
constexpr std::uint32_t support_classification_return = 0x1311bf8;
constexpr std::uint32_t support_publication_return = 0x397f112;
constexpr std::uint32_t support_key_store = 0x397f9c1;
constexpr std::uint32_t support_consumer_return = 0xb08795;
constexpr std::uint32_t support_primary_key_read = 0xb02762;
constexpr std::uint64_t support_consumer_frame_bytes = support_consumer_local_bytes + sizeof(std::uint64_t);
constexpr std::uint64_t presence_proxy_frame = 0x40 + 0x50 + 0x160;
constexpr std::uint64_t presence_concrete_frame = presence_proxy_frame + 0x30;
constexpr std::uint32_t presence_default_return = 0x3509875;
constexpr std::uint32_t presence_alternate_return = 0x350988b;
constexpr std::uint32_t presence_guarded_return = 0x3509a55;
constexpr std::uint32_t presence_proxy_caller_return = 0x3d0c95d;
constexpr std::uint32_t presence_wrapper_caller_return = 0x5c2a2a;
constexpr std::uint32_t presence_consumer_return = support_primary_key_dispatch + 5;
constexpr std::uint32_t support_substep_return = 0x3983475;
constexpr std::uint32_t support_step_return = 0x397b01c;
constexpr std::array<std::uint32_t, 6> support_publisher_callers{
    0x1313e4e, 0x3977d55, 0x397e809, support_publication_return, 0x3981d17, 0x398322b
};
constexpr bool at_support_return(std::uint32_t rva) noexcept
{
    return rva == support_physics_update_return || rva == support_physics_return_capture;
}

constexpr std::size_t physics_mode_offset = 0x2ee;
constexpr std::uint32_t swimability_query_gate_return = 0x5bb1b0;
constexpr std::uint32_t swimability_actor_virtual_return = 0x24ca80d;
constexpr std::uint64_t swimability_condition_vtable = 0x5c7c5d8;
constexpr std::size_t actor_water_status = 0x108;
constexpr std::uint32_t water_state_selected_actor_return = 0x7e6ace;
constexpr std::uint32_t water_state_status_read = 0x7e6aec;
constexpr std::uint32_t water_state_test_return = 0x7e646d;
constexpr std::uint32_t water_state_store = 0x7e64a3;
constexpr std::size_t water_state_offset = 0x1be0;
constexpr std::uint32_t water_status_build_return = 0x7e0ebe;
constexpr std::uint32_t water_status_update_return = 0x7e10ef;
constexpr std::uint32_t water_status_worker_return = 0x7e05d2;
constexpr std::uint32_t water_status_guard_return = 0x7e05f1;
constexpr std::uint32_t water_status_after_copy = 0x7e069c;
constexpr std::size_t actor_water_working_status = 0x1478;
constexpr std::size_t actor_water_status_bytes = 0x70;
constexpr std::uint32_t navigation_tile_return = 0x217c9dc;
constexpr std::uint32_t navigation_tile_sample_call = 0x217ca32;
constexpr std::uint32_t navigation_cache_miss_return = 0x217e6a7;
constexpr std::uint32_t navigation_cache_write_return = 0x217e6c8;
constexpr std::uint32_t navigation_cache_read_return = 0x217e7bd;
constexpr std::uint32_t navigation_cache_single_clear_return = 0x217def3;
constexpr std::uint64_t navigation_level_vtable = 0x5cbdf98;
constexpr std::uint32_t navigation_generation_return = 0x217e599;
constexpr std::uint32_t navigation_voxel_provider_return = 0x2179d8d;
constexpr std::uint64_t navigation_provider_slot = 0x70dbfe0;
constexpr std::uint64_t navigation_voxel_provider_target = 0x3ce2390;
constexpr std::uint32_t navigation_bounds_query_return = 0x45b51ae;
constexpr std::uint32_t navigation_bounds_key_store = 0x46a6e87;
constexpr std::uint64_t navigation_simd_owner_vtable = 0x56c4b40;
constexpr std::uint64_t navigation_simd_query = 0x46a7200;
constexpr std::uint32_t navigation_candidate_sample_return = 0x3ce2c91;
constexpr std::uint32_t navigation_shape_return = 0x3ce7910;
constexpr std::uint32_t top_shape_body_return = 0x3513d27;
constexpr auto direct_token_bit = std::uint64_t{1} << 63;
constexpr std::uint64_t physics_context_slot = 0x70dc2f0;
constexpr std::uint64_t fallback_world_slot = 0x71ac260;
constexpr std::uint64_t world_vtable = 0x60df460;
constexpr std::uint64_t world_factory_vtable = 0x60df198;
constexpr std::uint64_t world_membership_vtable = 0x60def90;
constexpr std::uint64_t physics_owner_slot = 0x70ddac8;
constexpr std::uint64_t physics_owner_vtable = 0x60e16a0;
constexpr std::uint64_t physics_queue_offset = 0x10750;
constexpr auto max_address = std::numeric_limits<std::uint64_t>::max();
constexpr std::uint32_t stream_outer_return = 0x3e34f50;
constexpr std::uint32_t stream_consumer_return = 0x3defd8b;
constexpr std::uint32_t scene_removal_return = 0x3df750c;
constexpr std::uint64_t stream_core_vtable = 0x60ed268;
constexpr std::uint64_t scene_vtable = 0x590d1b8;
constexpr std::uint64_t mesh_vtable = 0x601c330;
constexpr std::uint64_t pami_ref_vtable = 0x6015150;
constexpr std::uint64_t pami_parent_vtable = 0x6096520;
constexpr std::uint64_t pami_header_vtable = 0x6096508;
constexpr std::uint64_t cold_attachment_vtable = 0x6094e38;
constexpr std::uint64_t summer_attachment_vtable = 0x6093528;
constexpr std::size_t max_components = 64;
constexpr std::size_t max_path_bytes = 256;
constexpr std::string_view hda_path_prefix = "leveldata/hda/hda_";

using native_bytes::present;
using native_bytes::value_at;

bool is_mesh_selector_return(std::uint32_t rva) noexcept
{
    return rva == water_mesh_init_selector_return || rva == water_mesh_update_selector_return;
}

bool is_attachment_observation(std::uint32_t rva) noexcept
{
    return is_mesh_selector_return(rva) || rva == water_scene_attachment_registration;
}

bool has_client_actor_vtable(CopiedNativeBytes actor, std::uint64_t image_base) noexcept
{
    const auto vtable = value_at<std::uint64_t>(actor.bytes, 0);
    return vtable >= image_base
        && std::ranges::find(client_actor_vtables, vtable - image_base) != client_actor_vtables.end();
}

bool matches_selected_player(std::uint64_t image, const NativeSelectedPlayerCopy& player) noexcept
{
    return image != 0 && image <= max_address - actor_session_slot - 7
        && present(player.actor, 0xa8) && present(player.session_slot, 8) && present(player.session, 0x38)
        && present(player.actor_manager, 0x60) && present(player.selected_user, 0xd8)
        && has_client_actor_vtable(player.actor, image) && player.actor.bytes[0x94] != 0
        && player.session_slot.address == image + actor_session_slot
        && value_at<std::uint64_t>(player.session_slot.bytes, 0) == player.session.address
        && value_at<std::uint64_t>(player.session.bytes, 0x30) == player.actor_manager.address
        && value_at<std::uint64_t>(player.actor_manager.bytes, 0x58) == player.selected_user.address
        && value_at<std::uint64_t>(player.actor.bytes, 0xa0) == player.selected_user.address
        && value_at<std::uint64_t>(player.selected_user.bytes, 0xd0) == player.actor.address;
}

bool matches_actor_guard(std::uint64_t vtable, std::uint64_t actor, CopiedNativeBytes guard) noexcept
{
    return present(guard, actor_guard_size) && value_at<std::uint64_t>(guard.bytes, 0) == vtable
        && value_at<std::uint64_t>(guard.bytes, 8) == actor && guard.bytes[0x10] == 1;
}

// The caller has already matched the active row and its world.
bool matches_active_body_key(const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
                             std::uint64_t key, const std::optional<NativeWaterHandleResolution>& resolution) noexcept
{
    const auto handle = value_at<std::uint32_t>(active.body.bytes, 0x50);
    if (key == max_address) {
        return false;
    }
    if ((key & direct_token_bit) != 0) {
        return !resolution && static_cast<std::uint32_t>(key) == handle;
    }
    return key == token.token.token && resolution && resolution->resolved
        && resolution->resolver_return_rva == body_resolver_return
        && resolution->receiver == active.receiver + 0x10c8
        && resolution->token_argument == key && resolution->handle == handle;
}

bool fits_float(double value) noexcept
{
    return std::isfinite(value) && std::abs(value) <= std::numeric_limits<float>::max();
}

bool matches_water_hit_horizontal(double raw, float origin, std::int16_t origin_tile,
                                  float world, float local, std::int16_t tile) noexcept
{
    constexpr float tile_size = 1000.0f;
    constexpr auto min_tile = std::numeric_limits<std::int16_t>::min();
    constexpr auto max_tile = std::numeric_limits<std::int16_t>::max();
    if (!fits_float(raw) || !std::isfinite(origin)) {
        return false;
    }

    const auto rounded = static_cast<float>(raw);
    const auto raw_tile = std::trunc(rounded / tile_size);
    if (!(raw_tile >= min_tile && raw_tile <= max_tile)) {
        return false;
    }
    const auto rebased = (rounded - raw_tile * tile_size) + origin;
    const auto carry = std::trunc(rebased / tile_size);
    if (!(carry >= min_tile && carry <= max_tile)) {
        return false;
    }

    // Refuse wrapped tile indices before interpreting the converted packet.
    const auto expected_tile = static_cast<int>(raw_tile) + origin_tile + static_cast<int>(carry);
    const auto expected_local = rebased - carry * tile_size;
    return tile == expected_tile && local == expected_local && world == tile * tile_size + expected_local;
}

bool matches_weak_owner(std::uint64_t link, CopiedNativeBytes copied_link,
                        std::uint64_t owner) noexcept
{
    return present(copied_link, 0x10) && link == copied_link.address
        && owner != 0 && owner <= std::numeric_limits<std::uint64_t>::max() - 0x28
        && value_at<std::uint64_t>(copied_link.bytes, 8) == owner + 0x28;
}

constexpr std::uint64_t scene_owner_link_offset = 0x78;

bool matches_scene_owner(std::uint64_t image, const NativeWaterSceneOwnerCopy& copy) noexcept
{
    return present(copy.scene, scene_owner_link_offset + 8) && present(copy.link, 0x10)
        && present(copy.header, 0x16) && copy.header.address > 0x28
        && value_at<std::uint64_t>(copy.scene.bytes, 0) == image + scene_vtable
        && value_at<std::uint64_t>(copy.scene.bytes, scene_owner_link_offset) == copy.link.address
        && value_at<std::uint64_t>(copy.link.bytes, 8) == copy.header.address
        && copy.header.bytes[0x15] == 0;
}

bool matches_physics_owner(std::uint64_t image_base, CopiedNativeBytes published,
                           CopiedNativeBytes owner) noexcept
{
    return image_base != 0 && image_base <= max_address - physics_owner_slot - 7
        && present(published, 8) && present(owner, 8)
        && published.address == image_base + physics_owner_slot
        && value_at<std::uint64_t>(published.bytes, 0) == owner.address
        && value_at<std::uint64_t>(owner.bytes, 0) == image_base + physics_owner_vtable;
}

bool matches_physics_queue(std::uint64_t image_base, const NativePhysicsQueueCopy& queue) noexcept
{
    return matches_physics_owner(image_base, queue.published_owner_slot, queue.owner)
        && queue.generation != 0 && queue.queue_argument != 0 && present(queue.owner_queue_link, 8)
        && queue.owner.address <= max_address - physics_queue_offset
        && queue.owner_queue_link.address == queue.owner.address + physics_queue_offset
        && value_at<std::uint64_t>(queue.owner_queue_link.bytes, 0) == queue.queue_argument;
}

bool matches_navigation_generation(std::uint64_t image, const NativeNavigationGenerationCopy& copy) noexcept
{
    return matches_physics_owner(image, copy.published_owner_slot, copy.provider)
        && copy.level_return_rva == navigation_generation_return
        && copy.provider_return_rva == navigation_voxel_provider_return
        && copy.level_argument != 0 && copy.provider_receiver == copy.provider.address
        && copy.provider_target == image + navigation_voxel_provider_target
        && present(copy.provider_slot, 8) && copy.provider_slot.address == image + navigation_provider_slot
        && value_at<std::uint64_t>(copy.provider_slot.bytes, 0) == copy.provider.address
        && present(copy.sample, 11) && copy.sample_argument == copy.sample.address;
}

bool matches_default_physics_world(std::uint64_t image_base, const NativePhysicsWorldCopy& copy) noexcept
{
    return image_base != 0 && image_base <= max_address - fallback_world_slot
        && copy.generation != 0 && present(copy.context_slot, 8) && present(copy.fallback_slot, 8)
        && present(copy.context, 0x68) && present(copy.world, 0x28)
        && copy.context_slot.address == image_base + physics_context_slot
        && value_at<std::uint64_t>(copy.context_slot.bytes, 0) == copy.context.address
        && copy.fallback_slot.address == image_base + fallback_world_slot
        && value_at<std::uint64_t>(copy.fallback_slot.bytes, 0) == copy.world.address
        && value_at<std::uint64_t>(copy.context.bytes, 0x60) == copy.world.address
        && value_at<std::uint64_t>(copy.world.bytes, 0) == image_base + world_vtable
        && value_at<std::uint64_t>(copy.world.bytes, 0x18) == image_base + world_factory_vtable
        && value_at<std::uint64_t>(copy.world.bytes, 0x20) == image_base + world_membership_vtable;
}

bool matches_world_lifetime_copy(std::uint64_t image, const NativeWaterWorldOwnerCopy& copy,
                                 const NativePhysicsWorldCopy& world) noexcept
{
    constexpr std::uint64_t owner_context_offset = 0x340;
    return matches_physics_owner(image, copy.published_owner, copy.owner)
        && matches_default_physics_world(image, world) && present(copy.context_link, 8)
        && copy.owner.address <= max_address - owner_context_offset - 7
        && copy.context_link.address == copy.owner.address + owner_context_offset
        && value_at<std::uint64_t>(copy.context_link.bytes, 0) == world.context.address;
}

bool matches_bound_physics_world(const BoundNativeWaterToken& token, const NativePhysicsWorldCopy& world) noexcept
{
    return world.world.address == token.world && world.generation == token.world_generation
        && matches_default_physics_world(token.token.attachment.image_base, world)
        && present(world.world, 0x128);
}

bool contains_water_body_index(CopiedNativeBytes world, std::uint32_t index) noexcept
{
    constexpr auto empty_world = std::numeric_limits<std::uint32_t>::max();
    const auto last = value_at<std::uint32_t>(world.bytes, 0x124);
    return index != world_body_index_mask && last != empty_world && index <= last;
}

std::optional<std::uint64_t> water_body_page_slot(CopiedNativeBytes world, std::uint32_t index) noexcept
{
    const auto table = value_at<std::uint64_t>(world.bytes, 0x40);
    const auto offset = static_cast<std::uint64_t>(index / world_bodies_per_page) * sizeof(std::uint64_t);
    if (table == 0 || table > max_address - offset - (sizeof(std::uint64_t) - 1)) {
        return std::nullopt;
    }
    return table + offset;
}

std::optional<std::uint64_t> water_body_row_address(CopiedNativeBytes page_slot, std::uint32_t index) noexcept
{
    const auto page = value_at<std::uint64_t>(page_slot.bytes, 0);
    const auto offset = (index % world_bodies_per_page) * world_body_stride;
    if (page == 0 || page > max_address - offset - 0x8c) {
        return std::nullopt;
    }
    return page + offset;
}

std::optional<NativeWaterMembership> read_water_body_row(
    std::uint32_t handle, bool active_check, CopiedNativeBytes world,
    CopiedNativeBytes page_pointer, CopiedNativeBytes body_copy) noexcept
{
    const auto index = handle & world_body_index_mask;
    if (!contains_water_body_index(world, index)) {
        return NativeWaterMembership::absent;
    }

    const auto slot = water_body_page_slot(world, index);
    if (!slot || page_pointer.address != *slot || !present(page_pointer, sizeof(std::uint64_t))) {
        return std::nullopt;
    }
    const auto address = water_body_row_address(page_pointer, index);
    if (!address || body_copy.address != *address || !present(body_copy, active_check ? 0x8d : 0x55)) {
        return std::nullopt;
    }

    const auto body = body_copy.bytes;
    const bool present_in_world = (body[0x54] & 3) != 0 && value_at<std::uint32_t>(body, 0x50) == handle;
    const bool active_in_world = present_in_world && active_check && (body[0x8c] & 1) != 0;
    if (!present_in_world) {
        return NativeWaterMembership::absent;
    }
    return active_in_world ? NativeWaterMembership::active : NativeWaterMembership::present;
}

std::optional<std::uint32_t> read_indirect_water_handle(
    std::uint64_t key, std::uint64_t world, CopiedNativeBytes resolver,
    std::span<const CopiedNativeBytes> buckets) noexcept
{
    if (world > max_address - world_token_resolver_offset - 0x13
        || !present(resolver, 0x14) || resolver.address != world + world_token_resolver_offset
        || buckets.empty() || buckets.size() > max_copied_water_token_buckets
        || !present(buckets.front(), world_token_bucket_stride)) {
        return std::nullopt;
    }

    const auto table = value_at<std::uint64_t>(resolver.bytes, 0);
    const auto mask = value_at<std::uint64_t>(resolver.bytes, 8);
    const auto shift = value_at<std::uint32_t>(resolver.bytes, 0x10);
    if (table == 0 || table > max_address - (world_token_bucket_stride - 1) || shift >= 64) {
        return std::nullopt;
    }

    const auto hash = key * world_token_hash_multiplier;
    const auto tag = static_cast<std::uint8_t>(hash >> 56);
    const auto initial_index = hash >> shift;
    const auto encoded_limit = buckets.front().bytes[0];
    // The home bucket supplies this limit even after the lookup wraps.
    const auto last_probe = encoded_limit < 0xcd
        ? static_cast<std::uint64_t>(encoded_limit)
        : (std::uint64_t{1} << ((encoded_limit - 0xc5u) & 63u)) - 1;

    const auto last_addressable_index = (max_address - table - (world_token_bucket_stride - 1))
        / world_token_bucket_stride;
    for (std::size_t probe = 0; probe < buckets.size() && probe <= last_probe; ++probe) {
        const auto index = (initial_index + probe) & mask;
        const auto& bucket = buckets[probe];
        if (index > last_addressable_index
            || !present(bucket, world_token_bucket_stride)
            || bucket.address != table + index * world_token_bucket_stride) {
            return std::nullopt;
        }

        for (std::size_t slot = 1; slot < 8; ++slot) {
            const auto entry = slot * 0x10;
            if (bucket.bytes[slot] == tag && (bucket.bytes[8 + slot] & 1) != 0
                && value_at<std::uint64_t>(bucket.bytes, entry) == key) {
                return value_at<std::uint32_t>(bucket.bytes, entry + 8);
            }
        }
    }
    return std::nullopt;
}

bool is_hda_path(std::string_view path) noexcept
{
    constexpr std::string_view suffix = ".pami";
    if (!path.starts_with(hda_path_prefix) || !path.ends_with(suffix)
        || path.size() <= hda_path_prefix.size() + suffix.size()) {
        return false;
    }
    const auto stem = path.substr(hda_path_prefix.size(), path.size() - hda_path_prefix.size() - suffix.size());
    return std::ranges::all_of(stem, [](char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
    });
}

std::optional<std::string_view> copied_hda_path(
    std::uint64_t owner_link, CopiedNativeBytes string_data, CopiedNativeBytes path_text) noexcept
{
    if (!present(string_data, 8) || !present(path_text, 1)
        || owner_link != string_data.address
        || value_at<std::uint64_t>(string_data.bytes, 0) != path_text.address) {
        return std::nullopt;
    }
    const auto text = path_text.bytes.first(std::min(path_text.bytes.size(), max_path_bytes));
    const auto end = std::ranges::find(text, 0);
    if (end == text.end()) {
        return std::nullopt;
    }
    const std::string_view path(reinterpret_cast<const char*>(text.data()),
                                static_cast<std::size_t>(end - text.begin()));
    return is_hda_path(path) ? std::optional{path} : std::nullopt;
}

char windows_path_char(char ch) noexcept
{
    if (ch == '\\') {
        return '/';
    }
    return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + 'a' - 'A') : ch;
}

bool matches_package_read(const DeliveredWaterAsset& delivered, const AuthoredWaterAsset& authored) noexcept
{
    const auto path = authored.absolute_paz_path;
    const auto descriptor = delivered.package_descriptor;
    if (path.size() < 8 || windows_path_char(path[0]) < 'a' || windows_path_char(path[0]) > 'z'
        || path[1] != ':' || windows_path_char(path[2]) != '/' || !path.ends_with(".paz")
        || !std::ranges::equal(delivered.opened_paz_path, path, {}, windows_path_char, windows_path_char)
        || descriptor.size() != 20 || authored.packed_bytes == 0 || authored.decoded_bytes == 0
        || delivered.decoded_bytes != authored.decoded_bytes) {
        return false;
    }
    return value_at<std::uint32_t>(descriptor, 0) == authored.byte_offset
        && value_at<std::uint32_t>(descriptor, 4) == authored.packed_bytes
        && value_at<std::uint32_t>(descriptor, 8) == authored.decoded_bytes
        && descriptor[0xc] == authored.packing;
}

std::uint64_t pami_parent_header(std::uint64_t image, CopiedNativeBytes parent) noexcept
{
    if (image != pinned_water_image || !present(parent, 0x3e) || parent.address > max_address - 0x3d
        || value_at<std::uint64_t>(parent.bytes, 0) != image + pami_parent_vtable
        || value_at<std::uint64_t>(parent.bytes, 0x28) != image + pami_header_vtable || parent.bytes[0x3d] != 0) {
        return 0;
    }
    return parent.address + 0x28;
}

std::optional<CopiedNativeBytes> copy_owned_range(NativeRangeReader read, void* context, std::uint64_t address,
                                                   std::span<std::uint8_t> bytes) noexcept
{
    if (!read || !address || bytes.empty() || address > max_address - (bytes.size() - 1)
        || read(context, address, bytes) != bytes.size()) {
        return std::nullopt;
    }
    return CopiedNativeBytes{address, bytes};
}

std::optional<NativeWaterSceneOwnerCopy> copy_scene_owner(
    std::uint64_t image, std::uint64_t scene, std::uint64_t expected_link, std::uint64_t expected_header,
    NativeRangeReader read, void* context, std::span<std::uint8_t> scene_bytes,
    std::span<std::uint8_t, 0x10> link_bytes, std::span<std::uint8_t, 0x16> header_bytes) noexcept
{
    const auto typed = copy_owned_range(read, context, scene, scene_bytes);
    if (!typed || value_at<std::uint64_t>(typed->bytes, 0) != image + scene_vtable
        || value_at<std::uint64_t>(typed->bytes, scene_owner_link_offset) != expected_link) {
        return std::nullopt;
    }
    const auto link = copy_owned_range(read, context, expected_link, link_bytes);
    if (!link) {
        return std::nullopt;
    }
    const auto owner = value_at<std::uint64_t>(link->bytes, 8);
    if (owner <= 0x28 || (expected_header && owner != expected_header)) {
        return std::nullopt;
    }
    const auto header = copy_owned_range(read, context, owner, header_bytes);
    if (!header || header->bytes[0x15] != 0) {
        return std::nullopt;
    }
    return NativeWaterSceneOwnerCopy{*typed, *link, *header};
}

struct WaterPathCopy {
    CopiedNativeBytes string;
    CopiedNativeBytes text;
};

std::optional<WaterPathCopy> copy_hda_path(NativeRangeReader read, void* context, std::uint64_t address,
    std::span<std::uint8_t, 8> string_bytes, std::span<std::uint8_t, max_path_bytes> text_bytes) noexcept
{
    const auto string = copy_owned_range(read, context, address, string_bytes);
    if (!string) {
        return std::nullopt;
    }
    const auto text = value_at<std::uint64_t>(string->bytes, 0);
    if (!text || text > max_address - (text_bytes.size() - 1)) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < text_bytes.size(); ++i) {
        const auto byte = text_bytes.subspan(i, 1);
        if (read(context, text + i, byte) != byte.size()
            || (i < hda_path_prefix.size() && byte.front() != static_cast<std::uint8_t>(hda_path_prefix[i]))) {
            return std::nullopt;
        }
        if (byte.front() == 0) {
            const CopiedNativeBytes path{text, text_bytes.first(i + 1)};
            if (copied_hda_path(address, *string, path)) {
                return WaterPathCopy{*string, path};
            }
            return std::nullopt;
        }
    }
    return std::nullopt;
}

bool matches_scene_mesh(const NativeWaterSourceCopy& copy) noexcept
{
    if (copy.image_base == 0 || copy.image_base > max_address - pami_parent_vtable
        || !present(copy.scene, 0x21c) || !present(copy.mesh, 0x170)) {
        return false;
    }
    const auto scene = copy.scene.bytes;
    const auto mesh = copy.mesh.bytes;
    const auto count = value_at<std::uint32_t>(scene, 0x218);
    if (value_at<std::uint64_t>(scene, 0) != copy.image_base + scene_vtable
        || value_at<std::uint64_t>(mesh, 0) != copy.image_base + mesh_vtable
        || value_at<std::uint64_t>(mesh, 0x138) != copy.image_base + pami_ref_vtable
        || count == 0 || count > max_components
        || !present(copy.component_list, count * sizeof(std::uint64_t))
        || value_at<std::uint64_t>(scene, 0x210) != copy.component_list.address
        || !matches_weak_owner(value_at<std::uint64_t>(mesh, 0x60), copy.mesh_scene_link, copy.scene.address)) {
        return false;
    }

    unsigned mesh_memberships = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (value_at<std::uint64_t>(copy.component_list.bytes, i * 8) == copy.mesh.address) {
            ++mesh_memberships;
        }
    }
    const auto uuid = value_at<std::array<std::uint8_t, 16>>(scene, 0x200);
    return mesh_memberships == 1 && std::ranges::any_of(uuid, [](auto byte) { return byte != 0; });
}

std::optional<ObservedWaterSource> decode_current_water_source(const NativeWaterSourceCopy& copy) noexcept
{
    if (!matches_scene_mesh(copy)) {
        return std::nullopt;
    }
    const auto mesh = copy.mesh.bytes;
    const auto path = copied_hda_path(value_at<std::uint64_t>(mesh, 0x160), copy.path_string, copy.path_text);
    if (!path) {
        return std::nullopt;
    }
    const auto uuid = value_at<std::array<std::uint8_t, 16>>(copy.scene.bytes, 0x200);
    return ObservedWaterSource{copy.image_base, {value_at<std::uint64_t>(mesh, 0x168), copy.resource_generation},
                               *path, uuid, copy.scene.address, copy.scene_generation, copy.mesh.address};
}

}  // namespace

std::optional<ObservedWaterSource> decode_native_water_source(
    const NativeWaterSourceCopy& copy) noexcept
{
    return copy.initialization_return_rva == scene_init_return ? decode_current_water_source(copy) : std::nullopt;
}

bool matches_native_water_pami_lifecycle_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    if (image != pinned_water_image || !read) {
        return false;
    }
    constexpr std::uint8_t construct_entry[]{
        0x48, 0x89, 0x5c, 0x24, 0x20, 0x48, 0x89, 0x4c, 0x24, 0x08, 0x57,
        0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0xd9, 0xe8, 0xb9, 0x99, 0xae, 0xfc,
    };
    constexpr std::uint8_t type_parent[]{
        0x48, 0x8d, 0x05, 0x5e, 0xe8, 0x65, 0x02, 0x48, 0x89, 0x03,
        0x48, 0x8d, 0x05, 0x3c, 0xe8, 0x65, 0x02, 0x48, 0x89, 0x43, 0x28,
    };
    constexpr std::uint8_t constructed[]{
        0x48, 0x8b, 0xc3, 0x48, 0x8b, 0x5c, 0x24, 0x48, 0x48, 0x83, 0xc4, 0x20, 0x5f, 0xc3,
    };
    constexpr std::uint8_t destroy_thunk[]{0xe9, 0xcb, 0x3e, 0xf7, 0x0c};
    constexpr std::uint8_t header_thunk[]{0x48, 0x83, 0xe9, 0x28, 0xe9, 0x3b, 0xd4, 0xff, 0xff};
    constexpr std::uint8_t destroy_call[]{0x48, 0x89, 0xcf, 0xe8, 0x9c, 0x04, 0x00, 0x00};
    constexpr std::uint8_t destroy_entry[]{
        0x48, 0x89, 0x4c, 0x24, 0x08, 0x53, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55,
        0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x58, 0x48, 0x89, 0xce,
    };
    constexpr std::uint8_t ready[]{
        0x48, 0x8b, 0x41, 0x30, 0x48, 0x85, 0xc0, 0x74, 0x08, 0x80, 0x78, 0x30, 0x05, 0x0f, 0x93, 0xc0, 0xc3, 0xc3,
    };
    std::array<std::uint8_t, 8> method{};
    return read(context, image + pami_parent_vtable, method) == method.size()
        && value_at<std::uint64_t>(method, 0) == image + 0x3a37dc0
        && read(context, image + pami_header_vtable, method) == method.size()
        && value_at<std::uint64_t>(method, 0) == image + 0x3a3a97c
        && matches_native_window(image, 0x3a37c60, construct_entry, read, context)
        && matches_native_window(image, 0x3a37cbb, type_parent, read, context)
        && matches_native_window(image, water_pami_constructed, constructed, read, context)
        && matches_native_window(image, 0x3a37dc0, destroy_thunk, read, context)
        && matches_native_window(image, 0x3a3a97c, header_thunk, read, context)
        && matches_native_window(image, 0x109abc9c, destroy_call, read, context)
        && matches_native_window(image, water_pami_destroy, destroy_entry, read, context)
        && matches_native_window(image, 0x3a378f0, ready, read, context);
}

NativeWaterPamiLifetimeTrace::NativeWaterPamiLifetimeTrace(
    std::uint64_t image, std::span<PamiResourceLifetime> storage) noexcept : image_(image), slots_(storage)
{
    report_loss();
}

bool NativeWaterPamiLifetimeTrace::constructed(std::uint32_t rva, std::uint64_t parent, CopiedNativeBytes copy) noexcept
{
    if (rva != water_pami_constructed || !parent || parent > max_address - 0x3d) {
        return false;
    }
    const auto header = parent + 0x28;
    auto slot = std::ranges::find(slots_, header, &PamiResourceLifetime::header);
    if (slot != slots_.end()) {
        *slot = {};
    }
    if (copy.address != parent || pami_parent_header(image_, copy) != header || generation_ == max_address) {
        return false;
    }
    if (slot == slots_.end()) {
        slot = std::ranges::find(slots_, std::uint64_t{0}, &PamiResourceLifetime::header);
    }
    if (slot == slots_.end()) {
        return false;
    }
    *slot = {header, ++generation_};
    return true;
}

bool NativeWaterPamiLifetimeTrace::capture_constructed(std::uint32_t rva, std::uint64_t parent,
                                                       NativeRangeReader read, void* context) noexcept
{
    if (image_ != pinned_water_image || rva != water_pami_constructed) {
        return false;
    }
    std::array<std::uint8_t, 0x3e> bytes{};
    const auto copy = copy_owned_range(read, context, parent, bytes);
    return constructed(rva, parent, copy.value_or(CopiedNativeBytes{}));
}

bool NativeWaterPamiLifetimeTrace::retire(std::uint32_t rva, std::uint64_t parent) noexcept
{
    if (rva != water_pami_destroy || !parent || parent > max_address - 0x28) {
        return false;
    }
    const auto slot = std::ranges::find(slots_, parent + 0x28, &PamiResourceLifetime::header);
    if (slot == slots_.end()) {
        return false;
    }
    *slot = {};
    return true;
}

std::optional<PamiResourceLifetime> NativeWaterPamiLifetimeTrace::sample(std::uint64_t header) const noexcept
{
    if (!header) {
        return std::nullopt;
    }
    const auto slot = std::ranges::find(slots_, header, &PamiResourceLifetime::header);
    return slot == slots_.end() ? std::nullopt : std::optional{*slot};
}

std::optional<std::string_view> NativeWaterPamiLifetimeTrace::current_path(const RetainedPamiCopy& copy) const noexcept
{
    if (sample(copy.resource.header) != copy.resource || !present(copy.parent, 0x1e0)
        || pami_parent_header(image_, copy.parent) != copy.resource.header || copy.parent.bytes[0x58] < 5) {
        return std::nullopt;
    }
    return copied_hda_path(value_at<std::uint64_t>(copy.parent.bytes, 0x1d8), copy.path_string, copy.path_text);
}

void NativeWaterPamiLifetimeTrace::report_loss() noexcept
{
    std::ranges::fill(slots_, PamiResourceLifetime{});
}

bool matches_native_water_scene_lifecycle_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    if (image != pinned_water_image || !read) {
        return false;
    }
    constexpr std::uint8_t assign_owner[]{
        0x48, 0x8d, 0x59, 0x78, 0x48, 0x8b, 0xf2, 0x48, 0x8b, 0xf9, 0x48, 0x3b, 0xd3,
        0x74, 0x20, 0x48, 0x8b, 0xcb, 0xe8, 0x1a, 0xd7, 0xae, 0xfc, 0x48, 0x8b, 0x06,
        0x48, 0x89, 0x03, 0x48, 0x85, 0xc0, 0x74, 0x0d, 0x80, 0x78, 0x04, 0x00, 0x74, 0x05,
        0xf0, 0xff, 0x00, 0xeb, 0x02, 0xff, 0x00,
    };
    constexpr std::uint8_t propagate_owner[]{
        0x48, 0x8b, 0x9f, 0x30, 0x02, 0x00, 0x00, 0x8b, 0x87, 0x38, 0x02, 0x00, 0x00,
    };
    constexpr std::uint8_t initialize[]{
        0xe8, 0x9e, 0x1c, 0xff, 0xff, 0x45, 0x38, 0x66, 0x24, 0x74, 0x0c,
        0x48, 0x8d, 0x55, 0x88, 0x49, 0x8b, 0xcd, 0xe8, 0x7c, 0x33, 0xaf, 0xff, 0x49, 0x83, 0xc7, 0x08,
    };
    constexpr std::uint8_t remove_streamed[]{0x48, 0x8d, 0x4e, 0xd8, 0xe8, 0xf4, 0xef, 0xfe, 0xff};
    constexpr std::uint8_t remove_alternate[]{0x48, 0x8b, 0xd7, 0x49, 0x8b, 0xce, 0xe8, 0x26, 0x17, 0xfa, 0xff};
    constexpr std::uint8_t remove_entry[]{
        0x48, 0x89, 0x5c, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4c, 0x24, 0x08,
    };
    constexpr std::uint8_t destroy_entry[]{
        0x48, 0x89, 0x5c, 0x24, 0x10, 0x48, 0x89, 0x4c, 0x24, 0x08, 0x55, 0x56, 0x57,
        0x48, 0x83, 0xec, 0x20, 0x8b, 0xf2, 0x48, 0x8b, 0xf9, 0x48, 0x8d, 0x05, 0xdb, 0x08, 0x40, 0x05, 0x48, 0x89, 0x01,
    };
    std::array<std::uint8_t, 8> method{};
    return read(context, image + scene_vtable, method) == method.size()
        && value_at<std::uint64_t>(method, 0) == image + water_scene_destroy
        && read(context, image + scene_vtable + 0x400, method) == method.size()
        && value_at<std::uint64_t>(method, 0) == image + 0x38ea9e0
        && matches_native_window(image, 0x38ea9ef, assign_owner, read, context)
        && matches_native_window(image, water_scene_owner_retained, propagate_owner, read, context)
        && matches_native_window(image, 0x3df53cd, initialize, read, context)
        && matches_native_window(image, 0x3df7503, remove_streamed, read, context)
        && matches_native_window(image, 0x3e44dcf, remove_alternate, read, context)
        && matches_native_window(image, water_scene_remove, remove_entry, read, context)
        && matches_native_window(image, water_scene_destroy, destroy_entry, read, context);
}

NativeWaterSceneLifetimeTrace::NativeWaterSceneLifetimeTrace(
    std::uint64_t image, std::span<Slot> storage) noexcept : image_(image), slots_(storage)
{
    report_loss();
}

NativeWaterSceneLifetimeTrace::Slot* NativeWaterSceneLifetimeTrace::find(std::uint64_t scene) const noexcept
{
    const auto found = std::ranges::find(slots_, scene, &Slot::scene);
    return found == slots_.end() ? nullptr : &*found;
}

bool NativeWaterSceneLifetimeTrace::matches_pending(const Slot& slot, NativeWaterSceneBoundary event) noexcept
{
    return slot.pending_stack && slot.pending_stack == event.stack && slot.pending_thread == event.thread;
}

bool NativeWaterSceneLifetimeTrace::begin(NativeWaterSceneBoundary event, std::uint64_t destination,
                                         std::uint64_t link) noexcept
{
    if (image_ != pinned_water_image || event.rva != water_scene_owner_store || !event.scene) {
        return false;
    }
    auto* slot = find(event.scene);
    if (slot) {
        const bool reentered = slot->pending_stack != 0;
        *slot = {};
        if (reentered) {
            return false;
        }
    }
    if (!link || !event.stack || event.scene > max_address - scene_owner_link_offset - 7
        || destination != event.scene + scene_owner_link_offset) {
        return false;
    }
    if (!slot) {
        slot = find(0);
    }
    if (!slot) {
        return false;
    }
    *slot = Slot{event.scene, link, 0, event.stack, 0, event.thread};
    return true;
}

bool NativeWaterSceneLifetimeTrace::complete(NativeWaterSceneBoundary event,
                                             const NativeWaterSceneOwnerCopy& owner) noexcept
{
    auto* slot = event.scene ? find(event.scene) : nullptr;
    if (event.rva != water_scene_owner_retained || !slot || !slot->pending_stack) {
        return false;
    }
    if (!matches_pending(*slot, event) || event.scene != owner.scene.address
        || slot->link != owner.link.address || !matches_scene_owner(image_, owner) || generation_ == max_address) {
        *slot = {};
        return false;
    }
    *slot = Slot{event.scene, owner.link.address, owner.header.address, 0, ++generation_, 0};
    return true;
}

bool NativeWaterSceneLifetimeTrace::capture_retained(NativeWaterSceneBoundary event,
                                                       NativeRangeReader read, void* context) noexcept
{
    auto* slot = event.scene ? find(event.scene) : nullptr;
    if (event.rva != water_scene_owner_retained || !slot || !slot->pending_stack) {
        return false;
    }
    if (!matches_pending(*slot, event)) {
        *slot = {};
        return false;
    }
    std::array<std::uint8_t, scene_owner_link_offset + 8> scene{};
    std::array<std::uint8_t, 0x10> link{};
    std::array<std::uint8_t, 0x16> header{};
    const auto owner = copy_scene_owner(image_, event.scene, slot->link, 0, read, context, scene, link, header);
    return complete(event, owner.value_or(NativeWaterSceneOwnerCopy{}));
}

std::optional<NativeWaterMeshCopy> NativeWaterSceneLifetimeTrace::capture_selector(
    NativeWaterMeshSelectorReturn event, const NativeWaterPamiLifetimeTrace& pami,
    NativeRangeReader read, void* context, NativeWaterMeshStorage& storage) const noexcept
{
    return is_mesh_selector_return(event.rva)
        ? capture_mesh({event.rva, event.mesh, 0, 0}, pami, read, context, storage) : std::nullopt;
}

std::optional<NativeWaterMeshCopy> NativeWaterSceneLifetimeTrace::capture_registration(
    NativeWaterAttachmentRegistration event, const NativeWaterPamiLifetimeTrace& pami,
    NativeRangeReader read, void* context, NativeWaterMeshStorage& storage) const noexcept
{
    return event.rva == water_scene_attachment_registration && event.attachment && active_generation(event.scene)
        ? capture_mesh(event, pami, read, context, storage) : std::nullopt;
}

std::optional<NativeWaterMeshCopy> NativeWaterSceneLifetimeTrace::capture_mesh(
    NativeWaterAttachmentRegistration event, const NativeWaterPamiLifetimeTrace& pami,
    NativeRangeReader read, void* context, NativeWaterMeshStorage& storage) const noexcept
{
    if (image_ != pinned_water_image) {
        return std::nullopt;
    }
    const auto mesh = copy_owned_range(read, context, event.mesh, storage.mesh);
    if (!mesh || value_at<std::uint64_t>(mesh->bytes, 0) != image_ + mesh_vtable
        || value_at<std::uint64_t>(mesh->bytes, 0x138) != image_ + pami_ref_vtable) {
        return std::nullopt;
    }
    if (event.attachment) {
        const bool primary = value_at<std::uint64_t>(mesh->bytes, 0x240) == event.attachment;
        const bool companion = value_at<std::uint64_t>(mesh->bytes, 0x248) == event.attachment;
        if (primary == companion) {
            return std::nullopt;
        }
    }
    const auto mesh_scene_address = value_at<std::uint64_t>(mesh->bytes, 0x60);
    const auto mesh_scene = copy_owned_range(read, context, mesh_scene_address, storage.mesh_scene_link);
    if (!mesh_scene) {
        return std::nullopt;
    }
    const auto scene_header = value_at<std::uint64_t>(mesh_scene->bytes, 8);
    const auto* scene = scene_header > 0x28 ? find(scene_header - 0x28) : nullptr;
    if (!scene || !scene->generation || (event.scene && scene->scene != event.scene)) {
        return std::nullopt;
    }
    const auto header = value_at<std::uint64_t>(mesh->bytes, 0x168);
    const auto resource = pami.sample(header);
    if (!resource || header <= 0x28) {
        return std::nullopt;
    }
    const auto owner = copy_scene_owner(image_, scene->scene, scene->link, scene->owner,
        read, context, storage.scene, storage.scene_owner_link, storage.scene_owner_header);
    if (!owner) {
        return std::nullopt;
    }
    const auto count = value_at<std::uint32_t>(owner->scene.bytes, 0x218);
    if (!count || count > max_components) {
        return std::nullopt;
    }
    const auto components = copy_owned_range(read, context, value_at<std::uint64_t>(owner->scene.bytes, 0x210),
        std::span(storage.components).first(count * sizeof(std::uint64_t)));
    if (!components) {
        return std::nullopt;
    }

    NativeWaterSourceCopy source{image_, 0, resource->generation, scene->generation, owner->scene, *components,
                                 *mesh, *mesh_scene, {}, {}};
    if (!matches_scene_mesh(source)) {
        return std::nullopt;
    }
    const auto parent = copy_owned_range(read, context, header - 0x28, storage.pami_parent);
    if (!parent || pami_parent_header(image_, *parent) != header || parent->bytes[0x58] < 5) {
        return std::nullopt;
    }
    const auto mesh_path = copy_hda_path(read, context, value_at<std::uint64_t>(mesh->bytes, 0x160),
                                         storage.mesh_path_string, storage.mesh_path);
    if (!mesh_path) {
        return std::nullopt;
    }
    const auto pami_path = copy_hda_path(read, context, value_at<std::uint64_t>(parent->bytes, 0x1d8),
                                         storage.pami_path_string, storage.pami_path);
    if (!pami_path) {
        return std::nullopt;
    }
    source.path_string = mesh_path->string;
    source.path_text = mesh_path->text;
    const RetainedPamiCopy retained{*resource, *parent, pami_path->string, pami_path->text};
    const auto observed = current_mesh(scene->generation, source, owner->link, owner->header, pami, retained);
    if (!observed) {
        return std::nullopt;
    }

    const auto copy_attachment = [&](std::size_t slot, std::uint64_t table) -> std::optional<NativeWaterAttachmentCopy> {
        const auto address = value_at<std::uint64_t>(mesh->bytes, 0x240 + 8 * slot);
        if (!address || (event.attachment && address != event.attachment)
            || address == value_at<std::uint64_t>(mesh->bytes, 0x248 - 8 * slot)) {
            return std::nullopt;
        }
        const auto attachment = copy_owned_range(read, context, address, storage.attachments[slot]);
        if (!attachment || value_at<std::uint64_t>(attachment->bytes, 0) != image_ + table
            || attachment->bytes[0x16] != 1) {
            return std::nullopt;
        }
        const auto mesh_link_address = value_at<std::uint64_t>(attachment->bytes, 0x28);
        const auto mesh_link = copy_owned_range(read, context, mesh_link_address, storage.attachment_mesh_links[slot]);
        if (!mesh_link || !matches_weak_owner(mesh_link_address, *mesh_link, event.mesh)) {
            return std::nullopt;
        }
        return NativeWaterAttachmentCopy{event.rva, scene->generation, resource->generation, 0,
                                         *mesh, *mesh_scene, *attachment, *mesh_link};
    };
    auto cold = copy_attachment(0, cold_attachment_vtable);
    auto summer = copy_attachment(1, summer_attachment_vtable);
    if (event.attachment && !cold && !summer) {
        return std::nullopt;
    }
    return NativeWaterMeshCopy{*observed, cold, summer};
}

bool NativeWaterSceneLifetimeTrace::retire(NativeWaterSceneBoundary event) noexcept
{
    if ((event.rva != water_scene_remove && event.rva != water_scene_destroy) || !event.stack || !event.scene) {
        return false;
    }
    auto* slot = find(event.scene);
    if (!slot) {
        return false;
    }
    *slot = {};
    return true;
}

void NativeWaterSceneLifetimeTrace::report_loss() noexcept
{
    std::ranges::fill(slots_, Slot{});
}

std::optional<std::uint64_t> NativeWaterSceneLifetimeTrace::active_generation(std::uint64_t scene) const noexcept
{
    const auto* slot = scene ? find(scene) : nullptr;
    return slot && slot->generation ? std::optional{slot->generation} : std::nullopt;
}

std::optional<ObservedWaterSource> NativeWaterSceneLifetimeTrace::current(
    std::uint64_t sampled_generation, NativeWaterSourceCopy source,
    CopiedNativeBytes link, CopiedNativeBytes header) const noexcept
{
    if (!owns(sampled_generation, source, link, header)) {
        return std::nullopt;
    }
    source.scene_generation = sampled_generation;
    return decode_native_water_source(source);
}

std::optional<ObservedWaterSource> NativeWaterSceneLifetimeTrace::current_at_selector(
    std::uint64_t sampled_generation, NativeWaterMeshSelectorReturn event, NativeWaterSourceCopy source,
    CopiedNativeBytes link, CopiedNativeBytes header, const NativeWaterPamiLifetimeTrace& pami,
    const RetainedPamiCopy& retained) const noexcept
{
    if (!is_mesh_selector_return(event.rva) || event.mesh != source.mesh.address) {
        return std::nullopt;
    }
    return current_mesh(sampled_generation, source, link, header, pami, retained);
}

std::optional<ObservedWaterSource> NativeWaterSceneLifetimeTrace::current_mesh(
    std::uint64_t sampled_generation, NativeWaterSourceCopy source, CopiedNativeBytes link,
    CopiedNativeBytes header, const NativeWaterPamiLifetimeTrace& pami, const RetainedPamiCopy& retained) const noexcept
{
    if (!owns(sampled_generation, source, link, header)) {
        return std::nullopt;
    }
    const auto resource_path = pami.current_path(retained);
    if (!resource_path) {
        return std::nullopt;
    }
    source.scene_generation = sampled_generation;
    source.resource_generation = retained.resource.generation;
    const auto decoded = decode_current_water_source(source);
    return decoded && decoded->resource == retained.resource && decoded->pami_path == *resource_path
        ? decoded : std::nullopt;
}

bool NativeWaterSceneLifetimeTrace::owns(std::uint64_t sampled_generation, const NativeWaterSourceCopy& source,
                                         CopiedNativeBytes link, CopiedNativeBytes header) const noexcept
{
    const auto* slot = source.scene.address ? find(source.scene.address) : nullptr;
    return slot && sampled_generation && slot->generation == sampled_generation && source.image_base == image_
        && slot->link == link.address && slot->owner == header.address
        && matches_scene_owner(image_, {source.scene, link, header});
}

namespace {

std::optional<ObservedWaterAttachment> match_current_water_attachment(
    const ObservedWaterSource& source, const NativeWaterAttachmentCopy& copy) noexcept
{
    if (source.image_base == 0
        || source.image_base > std::numeric_limits<std::uint64_t>::max() - cold_attachment_vtable
        || source.scene_generation == 0 || copy.scene_generation != source.scene_generation
        || source.resource.header <= 0x28 || source.resource.generation == 0
        || copy.resource_generation != source.resource.generation || copy.attachment_generation == 0
        || !present(copy.mesh, 0x250) || copy.mesh.address != source.mesh_address
        || !present(copy.attachment, 0x30)) {
        return std::nullopt;
    }

    const auto mesh = copy.mesh.bytes;
    const auto attachment = copy.attachment.bytes;
    if (value_at<std::uint64_t>(mesh, 0) != source.image_base + mesh_vtable
        || value_at<std::uint64_t>(mesh, 0x138) != source.image_base + pami_ref_vtable
        || value_at<std::uint64_t>(mesh, 0x168) != source.resource.header
        || !matches_weak_owner(value_at<std::uint64_t>(mesh, 0x60), copy.mesh_scene_link, source.scene_address)
        || !matches_weak_owner(value_at<std::uint64_t>(attachment, 0x28),
                               copy.attachment_mesh_link, source.mesh_address)
        || attachment[0x16] != 1) {
        return std::nullopt;
    }

    const auto table = value_at<std::uint64_t>(attachment, 0);
    const bool primary = value_at<std::uint64_t>(mesh, 0x240) == copy.attachment.address;
    const bool companion = value_at<std::uint64_t>(mesh, 0x248) == copy.attachment.address;
    if (primary && !companion && table == source.image_base + cold_attachment_vtable) {
        return ObservedWaterAttachment{NativeWaterAttachmentRole::cold, source.image_base,
                                       copy.attachment.address, copy.attachment_generation, source.lifetime()};
    }
    if (companion && !primary && table == source.image_base + summer_attachment_vtable) {
        return ObservedWaterAttachment{NativeWaterAttachmentRole::summer, source.image_base,
                                       copy.attachment.address, copy.attachment_generation, source.lifetime()};
    }
    return std::nullopt;
}

}  // namespace

std::optional<ObservedWaterAttachment> match_native_water_attachment(
    const ObservedWaterSource& source, const NativeWaterAttachmentCopy& copy) noexcept
{
    return is_attachment_observation(copy.observation_rva)
        ? match_current_water_attachment(source, copy) : std::nullopt;
}

bool matches_native_water_attachment_lifecycle_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    if (image != pinned_water_image || !read) {
        return false;
    }
    constexpr std::uint8_t init_selector[]{
        0x48, 0x8b, 0xcb, 0xe8, 0x07, 0x0b, 0x00, 0x00, 0x48, 0x8b, 0xcb, 0xe8, 0x5f, 0x11, 0x00, 0x00,
    };
    constexpr std::uint8_t update_selector[]{
        0xe8, 0x87, 0x0e, 0x00, 0x00, 0x48, 0x8b, 0xcb, 0xe8, 0xcf, 0x05, 0x00, 0x00,
        0x48, 0x8b, 0x0f, 0x48, 0x85, 0xc9, 0x74, 0x24,
    };
    constexpr std::uint8_t primary_release[]{0x48, 0x8d, 0x8b, 0x40, 0x02, 0x00, 0x00, 0xe8, 0xbc, 0x34, 0xcf, 0xfc};
    constexpr std::uint8_t companion_release[]{0x48, 0x8d, 0x8b, 0x48, 0x02, 0x00, 0x00, 0xe8, 0x73, 0x34, 0xcf, 0xfc};
    constexpr std::uint8_t cold_cleanup[]{0xe9, 0x6b, 0xe7, 0xf0, 0x0c};
    constexpr std::uint8_t summer_cleanup[]{0xe9, 0xfb, 0x81, 0xf6, 0x0c};
    constexpr std::uint8_t cold_destroy[]{0xe9, 0xab, 0x5c, 0xf0, 0x0c};
    constexpr std::uint8_t summer_destroy[]{0xe9, 0xcb, 0xe7, 0xf5, 0x0c};
    constexpr std::uint8_t mesh_destroy[]{0xe9, 0xbb, 0xd0, 0x92, 0x0c};
    const auto method_matches = [=](std::uint64_t table_slot, std::uint32_t target) {
        std::array<std::uint8_t, 8> method{};
        return read(context, image + table_slot, method) == method.size()
            && value_at<std::uint64_t>(method, 0) == image + target;
    };
    return method_matches(mesh_vtable, water_mesh_destroy)
        && method_matches(cold_attachment_vtable, water_cold_destroy)
        && method_matches(summer_attachment_vtable, water_summer_destroy)
        && method_matches(cold_attachment_vtable + 0x3b8, water_cold_cleanup)
        && method_matches(summer_attachment_vtable + 0x3b8, water_summer_cleanup)
        && matches_native_window(image, 0x36e37f1, init_selector, read, context)
        && matches_native_window(image, 0x36e3d24, update_selector, read, context)
        && matches_native_window(image, 0x36e4ad8, primary_release, read, context)
        && matches_native_window(image, 0x36e4b21, companion_release, read, context)
        && matches_native_window(image, water_cold_cleanup, cold_cleanup, read, context)
        && matches_native_window(image, water_summer_cleanup, summer_cleanup, read, context)
        && matches_native_window(image, water_cold_destroy, cold_destroy, read, context)
        && matches_native_window(image, water_summer_destroy, summer_destroy, read, context)
        && matches_native_window(image, water_mesh_destroy, mesh_destroy, read, context);
}

bool matches_native_water_attachment_registration_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    if (image != pinned_water_image || !read) {
        return false;
    }
    constexpr std::uint8_t scene_entry[]{
        0x48, 0x85, 0xd2, 0x0f, 0x84, 0x98, 0x02, 0, 0, 0x48, 0x89, 0x5c, 0x24, 0x08,
        0x48, 0x89, 0x6c, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57, 0x41, 0x54,
        0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x20, 0x45, 0x0f, 0xb6, 0xf1,
        0x45, 0x0f, 0xb6, 0xf8, 0x48, 0x8b, 0xda, 0x48, 0x8b, 0xe9,
    };
    constexpr std::uint8_t retain_and_insert[]{
        0x80, 0x7b, 0x15, 0, 0x74, 0x07, 0x4c, 0x89, 0x64, 0x24, 0x58, 0xeb, 0x18,
        0x80, 0x7b, 0x14, 0, 0x74, 0x06, 0xf0, 0xff, 0x43, 0x10, 0xeb, 0x08, 0x8b, 0x43,
        0x10, 0xff, 0xc0, 0x89, 0x43, 0x10, 0xc6, 0x43, 0x16, 0x01, 0x48, 0x8d, 0x4e, 0x30,
        0x48, 0x8d, 0x54, 0x24, 0x58, 0xe8, 0xe9, 0x8c, 0xbf, 0xfc,
    };
    constexpr std::uint8_t registration[]{
        0x41, 0x80, 0xff, 0x01, 0x74, 0x06, 0x80, 0x7d, 0x58, 0x05, 0x72, 0x3a, 0x48, 0x8b, 0xcb,
        0xe8, 0x8d, 0xb6, 0x0f, 0, 0x48, 0x8b, 0x03, 0x48, 0x8b, 0xcb, 0xff, 0x90, 0x90, 0x03, 0, 0,
    };
    constexpr std::uint8_t mesh_entry[]{
        0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0x41, 0x60,
        0x48, 0x8b, 0xd9, 0x33, 0xff,
    };
    constexpr std::uint8_t primary[]{0x48, 0x8b, 0x93, 0x40, 0x02, 0, 0};
    constexpr std::uint8_t companion[]{0x48, 0x8b, 0x93, 0x48, 0x02, 0, 0};
    constexpr std::uint8_t companion_common[]{0x48, 0x8b, 0x93, 0x48, 0x02, 0, 0, 0xeb, 0x35};
    constexpr std::uint8_t mesh_dispatch[]{
        0x48, 0x85, 0xd2, 0x74, 0x22, 0x48, 0x8b, 0x43, 0x60, 0x4c, 0x8b, 0x40, 0x08,
        0x4d, 0x85, 0xc0, 0x49, 0x8d, 0x48, 0xd8, 0x48, 0x0f, 0x44, 0xcf, 0x45, 0x33,
        0xc9, 0x45, 0x33, 0xc0, 0x48, 0x8b, 0x01, 0xff, 0x90, 0x90, 0x03, 0, 0,
    };
    constexpr std::uint8_t cold_entry[]{
        0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0x01, 0x48, 0x8b, 0xd9, 0xff, 0x90, 0x50, 0x04, 0, 0,
    };
    constexpr std::uint8_t cold_factory[]{
        0x48, 0x8b, 0xcb, 0xe8, 0x1d, 0xee, 0xff, 0xff, 0x48, 0x89, 0x83, 0xb0, 0x01, 0, 0,
    };
    constexpr std::uint8_t helper_entry[]{0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0xd9};
    constexpr std::uint8_t helper_first_dispatch[]{0x48, 0x8b, 0x03, 0x48, 0x8b, 0xcb, 0xff, 0x90, 0x88, 0x03, 0, 0};
    constexpr std::uint8_t helper_second_dispatch[]{0x48, 0x8b, 0x01, 0xff, 0x90, 0x88, 0x03, 0, 0};
    constexpr std::uint8_t summer_thunk[]{0xe9, 0xcb, 0x19, 0xf6, 0x0c};
    constexpr std::uint8_t summer_wrapper_entry[]{0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0x41, 0x20, 0x48, 0x89, 0xcb};
    constexpr std::uint8_t summer_wrapper_tail[]{0x48, 0x89, 0xd9, 0x48, 0x83, 0xc4, 0x20, 0x5b, 0xe9, 0xd4, 0xea, 0x09, 0xf3};
    constexpr std::uint8_t summer_entry[]{
        0x48, 0x8b, 0xc4, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57,
        0x48, 0x81, 0xec, 0xc0, 0x09, 0, 0,
    };
    constexpr std::uint8_t summer_receiver[]{0x4c, 0x8b, 0xf9, 0x45, 0x33, 0xf6};
    const auto matches = [&]<std::size_t N>(std::uint32_t rva, const std::uint8_t (&bytes)[N]) {
        return matches_native_window(image, rva, bytes, read, context);
    };
    const auto matches_slot = [&](std::uint64_t slot_rva, std::uint32_t method) {
        std::array<std::uint8_t, 8> slot{};
        return read(context, image + slot_rva, slot) == slot.size()
            && value_at<std::uint64_t>(slot, 0) == image + method;
    };
    return matches_slot(scene_vtable + 0x390, 0x38e9fb0)
        && matches_slot(cold_attachment_vtable + 0x390, 0x3a040d0)
        && matches_slot(summer_attachment_vtable + 0x388, 0x3a30c30)
        && matches(0x3a040d0, cold_entry) && matches(0x3a0413b, cold_factory)
        && matches(0x39e5890, helper_entry) && matches(0x39e58ba, helper_first_dispatch)
        && matches(0x39e592e, helper_second_dispatch) && matches(0x3a30c30, summer_thunk)
        && matches(0x10992600, summer_wrapper_entry) && matches(0x1099265f, summer_wrapper_tail)
        && matches(0x3a31140, summer_entry) && matches(0x3a31181, summer_receiver)
        && matches(0x38e9fb0, scene_entry) && matches(0x38ea184, retain_and_insert)
        && matches(0x38ea1ef, registration) && matches(0x36e4960, mesh_entry)
        && matches(0x36e4999, primary) && matches(0x36e49a0, mesh_dispatch)
        && matches(0x36e49c7, companion_common)
        && matches(0x36e49d0, companion) && matches(0x36e49d7, mesh_dispatch)
        && matches(0x36e49fe, primary) && matches(0x36e4a05, mesh_dispatch);
}

std::optional<NativeWaterSceneRegistrationRoute> inspect_native_water_scene_registration_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    constexpr std::uint8_t registration_gate[]{
        0x8b, 0x42, 0x64, 0xa8, 0x10, 0x0f, 0x85, 0x47, 0x02, 0, 0, 0x83, 0xc8, 0x10, 0x89, 0x42, 0x64,
    };
    constexpr std::uint8_t epilogue[]{
        0x48, 0x8b, 0x5c, 0x24, 0x50, 0x48, 0x8b, 0x6c, 0x24, 0x60, 0x48, 0x8b, 0x74, 0x24, 0x68,
        0x48, 0x83, 0xc4, 0x20, 0x41, 0x5f, 0x41, 0x5e, 0x41, 0x5d, 0x41, 0x5c, 0x5f, 0xc3,
    };
    if (!matches_native_water_attachment_registration_route(image, read, context)
        || !matches_native_window(image, 0x38e9fe3, registration_gate, read, context)
        || !matches_native_window(image, 0x38ea235, epilogue, read, context)) {
        return std::nullopt;
    }
    return NativeWaterSceneRegistrationRoute{image + scene_vtable + 0x390, image + 0x38e9fb0};
}

namespace {

bool is_mesh_scene_return(std::uint64_t image, std::uint64_t caller) noexcept
{
    return std::ranges::any_of(water_mesh_registration_returns, [&](std::uint32_t rva) {
        return caller == image + rva;
    });
}

}  // namespace

std::optional<NativeWaterAttachmentRegistration> match_native_water_mesh_scene_call(
    std::uint64_t image, std::uint64_t caller, std::uint64_t mesh, std::uint64_t scene,
    std::uint64_t attachment, std::uint8_t flag0, std::uint8_t flag1) noexcept
{
    if (image != pinned_water_image || !mesh || !scene || !attachment || flag0 || flag1
        || !is_mesh_scene_return(image, caller)) {
        return std::nullopt;
    }
    return NativeWaterAttachmentRegistration{water_scene_attachment_registration, mesh, scene, attachment};
}

std::optional<std::uint64_t> read_native_water_mesh_registration_parent(
    std::uint64_t image, std::uint64_t return_slot, NativeRangeReader read, void* context) noexcept
{
    if (image != pinned_water_image) {
        return std::nullopt;
    }
    std::array<std::uint8_t, 16> parent{};
    if (!copy_owned_range(read, context, return_slot, parent)) {
        return std::nullopt;
    }
    const auto caller = value_at<std::uint64_t>(parent, 0);
    const auto mesh = value_at<std::uint64_t>(parent, 8);
    if (!mesh || !is_mesh_scene_return(image, caller)) {
        return std::nullopt;
    }
    return mesh;
}

std::optional<std::uint64_t> read_native_water_factory_scene_return_slot(
    std::uint64_t image, NativeWaterFactoryAttachmentScope scope, NativeRangeReader read, void* context) noexcept
{
    const bool cold = scope.rva == water_cold_alternate_factory_call || scope.rva == water_cold_alternate_token_store;
    const bool summer = scope.rva == water_summer_factory_call || scope.rva == water_summer_count_increment;
    const std::uint64_t scene_mesh_return = summer ? 0xa78 : 0x78;
    if (image != pinned_water_image || !scope.attachment || !scope.scene || !scope.stack
        || scope.stack > max_address - scene_mesh_return || (!cold && !summer)) {
        return std::nullopt;
    }
    const auto return_address = [&](std::uint64_t offset) -> std::uint64_t {
        std::array<std::uint8_t, 16> frame{};
        if (!copy_owned_range(read, context, scope.stack + offset, frame)
            || value_at<std::uint64_t>(frame, 0) != scope.attachment) {
            return 0;
        }
        return value_at<std::uint64_t>(frame, 8);
    };
    if (cold) {
        // Cold returns directly to the Scene attachment dispatch.
        if (return_address(0x20) != image + 0x38ea20f) {
            return std::nullopt;
        }
    } else {
        // The Summer wrapper restores its own stack and tail-jumps. The
        // factory body still returns to one of the helper's two virtual calls.
        const auto caller = return_address(0x9f0);
        if ((caller != image + 0x39e58c6 && caller != image + 0x39e5937)
            || return_address(0xa20) != image + 0x38ea203) {
            return std::nullopt;
        }
    }
    return scope.stack + scene_mesh_return;
}

std::optional<ObservedWaterAttachment> NativeWaterAttachmentLifetimeTrace::select(
    const ObservedWaterSource& source, NativeWaterAttachmentCopy copy) noexcept
{
    const bool same = active_ && active_->source == source.lifetime() && active_->address == copy.attachment.address;
    if (source.image_base != pinned_water_image || (!same && generation_ == max_address)) {
        report_loss();
        return std::nullopt;
    }
    copy.attachment_generation = same ? generation_ : generation_ + 1;
    auto selected = match_native_water_attachment(source, copy);
    if (!selected || selected->role != role_) {
        report_loss();
        return std::nullopt;
    }

    generation_ = selected->generation;
    active_ = selected;
    return selected;
}

std::optional<std::uint64_t> NativeWaterAttachmentLifetimeTrace::active_generation() const noexcept
{
    return active_ ? std::optional{generation_} : std::nullopt;
}

std::optional<ObservedWaterAttachment> NativeWaterAttachmentLifetimeTrace::current(
    const ObservedWaterSource& source, const NativeWaterAttachmentCopy& copy) const noexcept
{
    if (!active_ || active_->generation != copy.attachment_generation || active_->source != source.lifetime()) {
        return std::nullopt;
    }
    const auto observed = match_current_water_attachment(source, copy);
    return observed == active_ ? observed : std::nullopt;
}

bool NativeWaterAttachmentLifetimeTrace::retire(std::uint32_t rva, std::uint64_t receiver) noexcept
{
    if (!active_) {
        return false;
    }
    const bool primary = role_ == NativeWaterAttachmentRole::cold;
    const auto mesh = active_->source.mesh_address;
    const std::uint64_t slot = primary ? 0x240 : 0x248;
    const bool destroys_mesh = rva == water_mesh_destroy && receiver == mesh;
    const bool releases_slot = rva == (primary ? water_mesh_release_primary : water_mesh_release_companion)
        && mesh <= max_address - slot && receiver == mesh + slot;
    const bool retires_attachment = (rva == (primary ? water_cold_cleanup : water_summer_cleanup)
                                  || rva == (primary ? water_cold_destroy : water_summer_destroy))
        && receiver == active_->address;
    if (!destroys_mesh && !releases_slot && !retires_attachment) {
        return false;
    }
    report_loss();
    return true;
}

void NativeWaterAttachmentLifetimeTrace::report_loss() noexcept
{
    active_.reset();
}

namespace {

bool matches_owned_attachment_token(const ObservedWaterAttachment& selected, std::uint64_t token,
                                    CopiedNativeBytes attachment, CopiedNativeBytes entry,
                                    std::optional<std::uint32_t> index) noexcept
{
    if (selected.image_base == 0 || selected.image_base > max_address - cold_attachment_vtable
        || attachment.address != selected.address || !present(attachment, 0x1b8) || token == max_address) {
        return false;
    }
    const auto bytes = attachment.bytes;
    const auto table = value_at<std::uint64_t>(bytes, 0);
    if (selected.role == NativeWaterAttachmentRole::cold) {
        return table == selected.image_base + cold_attachment_vtable && value_at<std::uint64_t>(bytes, 0x1b0) == token;
    }
    if (selected.role != NativeWaterAttachmentRole::summer || table != selected.image_base + summer_attachment_vtable
        || !present(attachment, 0x1c8) || !present(entry, sizeof(std::uint64_t))) {
        return false;
    }
    const auto entries = value_at<std::uint64_t>(bytes, 0x1b8);
    const auto count = value_at<std::uint32_t>(bytes, 0x1c0);
    const auto capacity = value_at<std::uint32_t>(bytes, 0x1c4);
    if (entries == 0 || count == 0 || count > capacity) {
        return false;
    }
    const auto position = index.value_or(count - 1);
    const auto offset = static_cast<std::uint64_t>(position) * sizeof(std::uint64_t);
    return position < count && entries <= max_address - offset - (sizeof(std::uint64_t) - 1)
        && entry.address == entries + offset && value_at<std::uint64_t>(entry.bytes, 0) == token;
}

}  // namespace

std::optional<ObservedWaterToken> match_native_water_token_write(
    const ObservedWaterAttachment& selected, const NativeWaterTokenWriteCopy& copy) noexcept
{
    const auto rva = copy.executed_store_rva;
    const bool typed_store = selected.role == NativeWaterAttachmentRole::cold
        ? rva == water_cold_token_store || rva == water_cold_alternate_token_store
        : selected.role == NativeWaterAttachmentRole::summer && rva == water_summer_count_increment;
    if (!typed_store || selected.generation == 0 || copy.attachment_generation != selected.generation
        || copy.creation_id == 0
        || !matches_owned_attachment_token(selected, copy.factory_result, copy.attachment, copy.appended_token, std::nullopt)) {
        return std::nullopt;
    }
    return ObservedWaterToken{selected, copy.factory_result, copy.creation_id};
}

namespace {

std::optional<BoundNativeWaterToken> bind_native_water_factory_identity(
    const ObservedWaterToken& token, const NativeWaterFactoryCopy& factory, NativeWaterWorldIdentity world) noexcept
{
    const auto& attachment = token.attachment;
    if (factory.creation_return_rva != water_factory_world_return
        || token.token == max_address || factory.factory_token != token.token
        || token.creation_id == 0 || factory.creation_id != token.creation_id
        || attachment.address == 0 || factory.attachment != attachment.address
        || attachment.generation == 0 || factory.attachment_generation != attachment.generation
        || !world.address || !world.generation || world.address > max_address - 0x18
        || factory.receiver != world.address + 0x18) {
        return std::nullopt;
    }
    return BoundNativeWaterToken{token, world.address, world.generation};
}

}  // namespace

std::optional<BoundNativeWaterToken> bind_native_water_factory_world(
    const ObservedWaterToken& token, const NativeWaterFactoryCopy& factory,
    const NativePhysicsWorldCopy& world) noexcept
{
    return matches_default_physics_world(token.attachment.image_base, world)
        ? bind_native_water_factory_identity(token, factory, {world.world.address, world.generation})
        : std::nullopt;
}

std::optional<BoundNativeWaterToken> current_native_water_token(
    const BoundNativeWaterToken& token, const ObservedWaterAttachment& attachment,
    const NativePhysicsWorldCopy& world, const NativeWaterOwnedTokenCopy& copy) noexcept
{
    if (token.token.attachment != attachment || attachment.generation == 0 || token.token.creation_id == 0
        || !matches_bound_physics_world(token, world)
        || !matches_owned_attachment_token(attachment, token.token.token, copy.attachment, copy.entry, copy.entry_index)) {
        return std::nullopt;
    }
    return token;
}

namespace {

// Sizes include the saved return address. These paths use fixed stack
// frames between the attachment call, shared builder and world dispatch.
constexpr std::uint64_t cold_factory_frame = 0x1b0;
constexpr std::uint64_t shared_factory_frame = 0x1c0;
constexpr std::uint64_t world_factory_frame = 0x1d0;
constexpr std::uint64_t proxy_output_offset = 0x1c8;
constexpr std::uint64_t world_output_offset = 0x1e0;
constexpr std::uint64_t default_factory_proxy = 0x6e90190;
constexpr std::uint64_t default_factory_proxy_table = 0x5fa4c30;
constexpr std::uint32_t default_factory_proxy_entry = 0x35058f0;
constexpr std::uint32_t cold_shared_factory_return = 0x3a0356b;
constexpr std::uint32_t summer_shared_factory_return = 0x3a316af;

bool matches_factory_stack_word(CopiedNativeBytes copy, std::uint64_t slot, std::uint64_t value) noexcept
{
    return present(copy, 8) && copy.address == slot && value_at<std::uint64_t>(copy.bytes, 0) == value;
}

}  // namespace

bool matches_native_water_factory_route(std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    if (image != pinned_water_image || !read) {
        return false;
    }
    constexpr std::uint8_t primary_call[]{
        0x48, 0x8b, 0xcb, 0xe8, 0xb7, 0xf3, 0xff, 0xff, 0x48, 0x89, 0x83, 0xb0,
        0x01, 0x00, 0x00,
    };
    constexpr std::uint8_t alternate_call[]{
        0x48, 0x8b, 0xcb, 0xe8, 0x1d, 0xee, 0xff, 0xff, 0x48, 0x89, 0x83, 0xb0,
        0x01, 0x00, 0x00,
    };
    constexpr std::uint8_t cold_builder_frame[]{
        0x48, 0x8b, 0xc4, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56,
        0x41, 0x57, 0x48, 0x81, 0xec, 0x70, 0x01, 0x00, 0x00,
    };
    constexpr std::uint8_t cold_shared_call[]{
        0xe8, 0xd5, 0xef, 0xfd, 0xff, 0x48, 0x8b, 0xf0,
    };
    constexpr std::uint8_t summer_call[]{
        0xe8, 0x91, 0x0e, 0xfb, 0xff, 0x48, 0x8b, 0xf8, 0x49, 0x8d, 0xb7, 0xb8,
        0x01, 0x00, 0x00, 0x44, 0x8b, 0x46, 0x08, 0x8b, 0x4e, 0x0c,
    };
    constexpr std::uint8_t summer_append[]{
        0x8b, 0x56, 0x08, 0x48, 0x8b, 0x06, 0x48, 0x89, 0x3c, 0xd0, 0xff, 0x46,
        0x08,
    };
    constexpr std::uint8_t shared_frame[]{
        0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57, 0x48,
        0x8d, 0x6c, 0x24, 0x80, 0x48, 0x81, 0xec, 0x80, 0x01, 0x00, 0x00,
    };
    constexpr std::uint8_t initial_proxy[]{
        0x48, 0x8d, 0x05, 0x30, 0xd7, 0x4a, 0x03, 0x48, 0x89, 0x44, 0x24, 0x28,
    };
    constexpr std::uint8_t shared_dispatch[]{
        0x48, 0x8b, 0x4c, 0x24, 0x28, 0x48, 0x8b, 0x01, 0x49, 0xc7, 0xc1, 0xff,
        0xff, 0xff, 0xff, 0x4c, 0x8d, 0x44, 0x24, 0x40, 0x48, 0x8d, 0x95, 0xc8,
        0x00, 0x00, 0x00, 0xff, 0x50, 0x60, 0x48, 0x8b, 0x9d, 0xc8, 0x00, 0x00,
        0x00,
    };
    constexpr std::uint8_t world_frame[]{
        0x48, 0x89, 0x5c, 0x24, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55,
        0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0xac, 0x24, 0x70, 0xff, 0xff, 0xff,
        0x48, 0x81, 0xec, 0x90, 0x01, 0x00, 0x00, 0x4d, 0x8b, 0xe0, 0x48, 0x8b,
        0xf2,
    };
    constexpr std::uint8_t world_dispatch[]{
        0x48, 0x8b, 0x05, 0x99, 0x68, 0xbd, 0x03, 0x48, 0x8b, 0x48, 0x60, 0x48,
        0x85, 0xc9, 0x74, 0x06, 0x48, 0x83, 0xc1, 0x18, 0xeb, 0x03, 0x49, 0x8b,
        0xcd, 0x48, 0x8b, 0x01, 0x49, 0xc7, 0xc1, 0xff, 0xff, 0xff, 0xff, 0x4d,
        0x8b, 0xc4, 0x48, 0x8d, 0x95, 0xe0, 0x00, 0x00, 0x00, 0xff, 0x50, 0x60,
        0x48, 0x8b, 0x00, 0x48, 0x89, 0x06,
    };
    constexpr std::uint8_t shared_result[]{0x48, 0x8b, 0xc3};
    constexpr std::uint8_t world_result[]{0x48, 0x8b, 0xc7};
    const auto matches_slot = [=](std::uint64_t slot, std::uint64_t expected) {
        std::array<std::uint8_t, 8> bytes{};
        return read(context, image + slot, bytes) == bytes.size()
            && value_at<std::uint64_t>(bytes, 0) == image + expected;
    };
    return matches_slot(default_factory_proxy, default_factory_proxy_table)
        && matches_slot(default_factory_proxy_table + 0x60, default_factory_proxy_entry)
        && matches_slot(world_factory_vtable + 0x60, water_factory_world_entry)
        && matches_native_window(image, 0x3a03ba1, primary_call, read, context)
        && matches_native_window(image, 0x3a0413b, alternate_call, read, context)
        && matches_native_window(image, 0x3a02f60, cold_builder_frame, read, context)
        && matches_native_window(image, 0x3a03566, cold_shared_call, read, context)
        && matches_native_window(image, water_summer_factory_call, summer_call, read, context)
        && matches_native_window(image, 0x3a316ea, summer_append, read, context)
        && matches_native_window(image, 0x39e2540, shared_frame, read, context)
        && matches_native_window(image, 0x39e2a59, initial_proxy, read, context)
        && matches_native_window(image, 0x39e2a7c, shared_dispatch, read, context)
        && matches_native_window(image, default_factory_proxy_entry, world_frame, read, context)
        && matches_native_window(image, 0x3505a50, world_dispatch, read, context)
        && matches_native_window(image, 0x39e2ab6, shared_result, read, context)
        && matches_native_window(image, 0x453337c, world_result, read, context);
}

std::optional<NativeWaterWorldFactoryRoute> inspect_native_water_world_factory_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    constexpr std::uint8_t save_output[]{0x48, 0x89, 0x5c, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10};
    constexpr std::uint8_t take_arguments[]{
        0x49, 0x8b, 0xf1, 0x44, 0x8b, 0x0d, 0x99, 0x51, 0xba, 0x02, 0x4d, 0x8b, 0xe0,
        0x41, 0xbd, 0x98, 0, 0, 0, 0x48, 0x8b, 0xfa, 0x4c, 0x8b, 0xf1,
    };
    constexpr std::uint8_t store_sentinel[]{0x4c, 0x89, 0x2f};
    constexpr std::uint8_t store_output[]{0x48, 0x8b, 0x9d, 0xa8, 0x02, 0, 0, 0x48, 0x89, 0x3b};
    constexpr std::uint8_t return_output[]{
        0x48, 0x8b, 0xc3, 0x48, 0x8b, 0x9c, 0x24, 0xb8, 0x03, 0, 0, 0x48, 0x81, 0xc4,
        0x60, 0x03, 0, 0, 0x41, 0x5f, 0x41, 0x5e, 0x41, 0x5d, 0x41, 0x5c, 0x5f, 0x5e, 0x5d, 0xc3,
    };
    if (!matches_native_water_factory_route(image, read, context)
        || !matches_native_window(image, water_factory_world_entry, save_output, read, context)
        || !matches_native_window(image, 0x4532cad, take_arguments, read, context)
        || !matches_native_window(image, 0x4532e94, store_sentinel, read, context)
        || !matches_native_window(image, 0x453333a, store_sentinel, read, context)
        || !matches_native_window(image, 0x45337b1, store_output, read, context)
        || !matches_native_window(image, 0x45337e7, return_output, read, context)) {
        return std::nullopt;
    }
    return NativeWaterWorldFactoryRoute{
        image + world_factory_vtable + 0x60, image + water_factory_world_entry, image + water_factory_world_return,
    };
}

std::optional<std::uint64_t> match_native_water_world_factory_invocation(
    std::uint64_t image, std::uint64_t caller_return, std::uint64_t return_slot,
    std::uint64_t output, std::uint64_t descriptor, std::uint64_t requested_token) noexcept
{
    // The proxy passes on the descriptor built in the shared caller's frame.
    constexpr auto descriptor_offset = world_factory_frame + 0x40;
    constexpr auto return_bytes = sizeof(std::uint64_t);
    if (image != pinned_water_image || caller_return != image + water_factory_world_return
        || !return_slot || return_slot % 16 != 8 || return_slot > max_address - return_bytes - descriptor_offset
        || requested_token != max_address) {
        return std::nullopt;
    }
    const auto stack = return_slot + return_bytes;
    if (output != stack + world_output_offset || descriptor != stack + descriptor_offset) {
        return std::nullopt;
    }
    return stack;
}

bool NativeWaterFactoryTrace::begin(std::uint32_t rva, std::uint64_t stack, std::uint64_t attachment,
                                    const ObservedWaterAttachment& selected) noexcept
{
    report_loss();
    std::uint32_t store_rva;
    switch (rva) {
    case water_cold_factory_call:
        store_rva = water_cold_token_store;
        break;
    case water_cold_alternate_factory_call:
        store_rva = water_cold_alternate_token_store;
        break;
    case water_summer_factory_call:
        store_rva = water_summer_count_increment;
        break;
    default:
        return false;
    }
    const bool cold = rva != water_summer_factory_call;
    const auto proxy_distance = shared_factory_frame + (cold ? cold_factory_frame : 0);
    if (image_ != pinned_water_image || selected.image_base != image_ || attachment == 0 || selected.address != attachment
        || selected.role != (cold ? NativeWaterAttachmentRole::cold : NativeWaterAttachmentRole::summer)
        || selected.generation == 0 || selected.source.scene_generation == 0 || selected.source.resource.generation == 0
        || stack <= proxy_distance + world_factory_frame || stack > max_address - 0x10 || creation_ == max_address) {
        return false;
    }

    ++creation_;
    const auto proxy_stack = stack - proxy_distance;
    pending_ = Pending{selected, store_rva, cold ? cold_shared_factory_return : summer_shared_factory_return,
                       stack, proxy_stack, proxy_stack - world_factory_frame};
    return true;
}

std::optional<NativeWaterFactoryFrame> NativeWaterFactoryTrace::frame(std::uint32_t rva, std::uint64_t stack) const noexcept
{
    if (!pending_) {
        return std::nullopt;
    }
    const auto& pending = *pending_;
    switch (pending.stage) {
    case Stage::proxy_call:
        if (rva == water_factory_proxy_call && stack == pending.proxy_stack) {
            return NativeWaterFactoryFrame{
                stack + proxy_output_offset, stack + shared_factory_frame - 8,
                pending.selected.role == NativeWaterAttachmentRole::cold ? pending.root_stack - 8 : 0,
            };
        }
        break;
    case Stage::world_call:
        if (rva == water_factory_world_call && stack == pending.world_stack) {
            return NativeWaterFactoryFrame{stack + world_output_offset, pending.proxy_stack - 8};
        }
        break;
    case Stage::world_return:
        if (rva == water_factory_world_return && stack == pending.world_stack) {
            return NativeWaterFactoryFrame{stack + world_output_offset};
        }
        break;
    case Stage::proxy_return:
        if (rva == water_factory_proxy_return && stack == pending.proxy_stack) {
            return NativeWaterFactoryFrame{stack + proxy_output_offset};
        }
        break;
    case Stage::store:
        if (rva == pending.store_rva && stack == pending.root_stack) {
            return NativeWaterFactoryFrame{0, 0, 0, pending.world_receiver - 0x18};
        }
        break;
    }
    return std::nullopt;
}

bool NativeWaterFactoryTrace::dispatch_proxy(const NativeWaterFactoryDispatch& event) noexcept
{
    if (!pending_ || pending_->stage != Stage::proxy_call || event.rva != water_factory_proxy_call
        || event.stack != pending_->proxy_stack || event.receiver != image_ + default_factory_proxy
        || event.target != image_ + default_factory_proxy_entry || event.output != event.stack + proxy_output_offset
        || !matches_factory_stack_word(event.caller_return, event.stack + shared_factory_frame - 8,
                                       image_ + pending_->proxy_caller)
        || (pending_->selected.role == NativeWaterAttachmentRole::cold
            && !matches_factory_stack_word(event.cold_builder_return, pending_->root_stack - 8,
                                           image_ + pending_->store_rva))) {
        report_loss();
        return false;
    }
    pending_->stage = Stage::world_call;
    return true;
}

bool NativeWaterFactoryTrace::dispatch_world(
    const NativeWaterFactoryDispatch& event, NativeWaterWorldIdentity world) noexcept
{
    if (!pending_ || pending_->stage != Stage::world_call || event.rva != water_factory_world_call
        || event.stack != pending_->world_stack || event.target != image_ + water_factory_world_entry
        || event.output != event.stack + world_output_offset
        || !matches_factory_stack_word(event.caller_return, pending_->proxy_stack - 8, image_ + water_factory_proxy_return)
        || !world.address || !world.generation || world.address > max_address - 0x18
        || event.receiver != world.address + 0x18) {
        report_loss();
        return false;
    }
    pending_->world_receiver = event.receiver;
    pending_->world_generation = world.generation;
    pending_->stage = Stage::world_return;
    return true;
}

bool NativeWaterFactoryTrace::receive(const NativeWaterFactoryResult& result) noexcept
{
    if (!pending_) {
        return false;
    }
    if (pending_->stage == Stage::world_return && result.rva == water_factory_world_return
        && result.stack == pending_->world_stack && result.returned_pointer == result.stack + world_output_offset
        && present(result.output, 8) && result.output.address == result.returned_pointer) {
        const auto token = value_at<std::uint64_t>(result.output.bytes, 0);
        if (token != max_address) {
            pending_->token = token;
            pending_->stage = Stage::proxy_return;
            return true;
        }
    }
    if (pending_->stage == Stage::proxy_return && result.rva == water_factory_proxy_return
        && result.stack == pending_->proxy_stack
        && matches_factory_stack_word(result.output, result.stack + proxy_output_offset, pending_->token)) {
        pending_->stage = Stage::store;
        return true;
    }
    report_loss();
    return false;
}

std::optional<BoundNativeWaterToken> NativeWaterFactoryTrace::store(
    std::uint64_t stack, const ObservedWaterAttachment& current,
    NativeWaterTokenWriteCopy copy, NativeWaterWorldIdentity world) noexcept
{
    const auto pending = std::exchange(pending_, std::nullopt);
    if (!pending || pending->stage != Stage::store || pending->root_stack != stack
        || pending->store_rva != copy.executed_store_rva || pending->selected != current
        || pending->world_generation != world.generation || pending->token != copy.factory_result) {
        return std::nullopt;
    }
    copy.creation_id = creation_;
    const auto token = match_native_water_token_write(current, copy);
    if (!token) {
        return std::nullopt;
    }
    const NativeWaterFactoryCopy factory{
        water_factory_world_return, pending->world_receiver, pending->token,
        current.address, current.generation, creation_,
    };
    return bind_native_water_factory_identity(*token, factory, world);
}

std::optional<NativeWaterMembershipRoute> inspect_native_water_membership_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    // The pinned PE has no declared base-relocation directory. Its native
    // dispatch tables contain absolute entries for this image base.
    if (image != pinned_water_image || !read) {
        return std::nullopt;
    }

    constexpr std::uint64_t alternate_membership_vtable = 0x56b9c78;
    constexpr std::uint64_t presence_offset = 0x70;
    constexpr std::uint64_t active_offset = 0x78;
    constexpr std::uint64_t body_offset = 0x80;
    constexpr std::array<std::uint32_t, 3> presence_returns{
        presence_default_return, presence_alternate_return, presence_guarded_return
    };
    constexpr std::uint8_t publish_alternate[]{
        0x48, 0x8d, 0x05, 0x54, 0x9e, 0x18, 0x01, 0x48, 0x89, 0x41, 0x20
    };
    constexpr std::uint8_t publish_default[]{
        0x48, 0x8d, 0x05, 0x29, 0xee, 0x3e, 0x02, 0x48, 0x89, 0x47, 0x20
    };
    constexpr std::uint8_t presence_dispatch[]{
        0x48, 0x83, 0xc1, 0x20, 0x48, 0x8b, 0x01, 0x48, 0x8b, 0xd3, 0xff, 0x50, 0x70
    };
    constexpr std::uint8_t guarded_frame[]{
        0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0x6c, 0x24, 0xc0, 0x48, 0x81, 0xec, 0x40, 0x01, 0, 0,
        0x48, 0x8b, 0xda, 0x65, 0x48, 0x8b, 0x04, 0x25, 0x58, 0, 0, 0, 0x48, 0x8b, 0x38
    };
    constexpr std::uint8_t guarded_request[]{
        0xc6, 0x45, 0x70, 0x42, 0xc6, 0x45, 0x70, 0x42, 0xc6, 0x45, 0x70, 0x42
    };
    constexpr std::uint8_t guarded_scope[]{
        0x48, 0x8d, 0x55, 0x70, 0x49, 0x8b, 0xce, 0xe8, 0x73, 0x10, 0xfe, 0xff,
        0x0f, 0xb6, 0x4d, 0x70, 0x80, 0xe1, 0xfe, 0x0a, 0xc8, 0x88, 0x4d, 0x70
    };
    constexpr std::uint8_t guarded_world[]{
        0x48, 0x8b, 0x05, 0xbc, 0x28, 0xbd, 0x03, 0x41, 0x83, 0xbe, 0xd0, 0, 0, 0, 0, 0x75, 0x06,
        0x48, 0x8b, 0x48, 0x60, 0xeb, 0x04, 0x48, 0x8b, 0x48, 0x78, 0x48, 0x83, 0xc1, 0x20
    };
    constexpr std::uint8_t guarded_release[]{0x48, 0x8d, 0x55, 0x70, 0x48, 0x8b, 0xce, 0xe8, 0x91, 0x13, 0xfe, 0xff};
    constexpr std::uint8_t guarded_primary[]{
        0x0f, 0xb6, 0x07, 0xa8, 0x04, 0x74, 0x4b, 0x0f, 0xb6, 0xd0, 0xd0, 0xea, 0x80, 0xe2, 0x01,
        0x45, 0x0f, 0xb6, 0xc6, 0x48, 0x8d, 0x0d, 0x6e, 0xa5, 0xc8, 0x03, 0xa8, 0x10, 0x74, 0x0f,
        0xe8, 0x3d, 0x9c, 0x06, 0xfe, 0x84, 0xc0, 0x0f, 0x84, 0x44, 0x01, 0, 0, 0xeb, 0x05,
        0xe8, 0x5e, 0x9b, 0x06, 0xfe, 0x45, 0x84, 0xff, 0x74, 0x1b
    };
    constexpr std::uint8_t shared_lock_import[]{0x48, 0x8b, 0xcb, 0xff, 0x15, 0x11, 0x2a, 0x04, 0x04};
    constexpr std::uint8_t active_dispatch[]{
        0x49, 0x8b, 0x14, 0x24, 0x48, 0x8b, 0x06, 0x48, 0x8b, 0x14, 0x13, 0x48, 0x8b, 0xce,
        0xff, 0x50, 0x78, 0x84, 0xc0, 0x0f, 0x84, 0x14, 0x01, 0x00, 0x00
    };
    constexpr std::uint8_t body_dispatch[]{
        0x49, 0x8b, 0x14, 0x24, 0x48, 0x8b, 0x06, 0x48, 0x8b, 0x14, 0x13, 0x48, 0x8b, 0xce,
        0xff, 0x90, 0x80, 0x00, 0x00, 0x00, 0x48, 0x8b, 0x70, 0x78
    };
    constexpr std::uint8_t body_entry_tail[]{
        0x48, 0x8b, 0x4b, 0x20, 0x44, 0x2b, 0xc8, 0x49, 0x63, 0xc1, 0x48, 0x8d, 0x04, 0x40,
        0x48, 0xc1, 0xe0, 0x06, 0x48, 0x03, 0x04, 0xd1, 0x48, 0x83, 0xc4, 0x20, 0x5b, 0xc3
    };
    constexpr std::uint8_t predicate_entry[]{
        0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x4c, 0x8b, 0xca, 0x48, 0x8b, 0xd9
    };
    constexpr std::uint8_t presence_checks[]{
        0xf6, 0x44, 0x0a, 0x54, 0x03, 0x74, 0x0f, 0x44, 0x39, 0x4c, 0x0a, 0x50, 0x75, 0x08, 0xb0, 0x01
    };
    constexpr std::uint8_t active_checks[]{
        0xf6, 0x44, 0x08, 0x54, 0x03, 0x74, 0x19, 0x44, 0x39, 0x4c, 0x08, 0x50, 0x75, 0x12,
        0xf6, 0x84, 0x08, 0x8c, 0x00, 0x00, 0x00, 0x01, 0x74, 0x08, 0xb0, 0x01
    };
    const auto matches = [&]<std::size_t Size>(std::uint32_t rva, const std::uint8_t (&expected)[Size]) {
        return matches_native_window(image, rva, expected, read, context);
    };
    if (!matches(0x452fe1d, publish_alternate) || !matches(0x3cf0160, publish_default)
        || !matches(0x350979f, guarded_frame) || !matches(0x35099ae, guarded_request)
        || !matches(0x35099f1, guarded_scope)
        || !matches(0x3509a2d, guarded_world) || !matches(0x3509a83, guarded_release)
        || !matches(0x34eac40, guarded_primary) || !matches(0x155481e, shared_lock_import)
        || !matches(0x3cbcd60, active_dispatch) || !matches(active_shape_return_positive, body_dispatch)
        || !matches(world_presence_entry, predicate_entry) || !matches(world_active_entry, predicate_entry)
        || !matches(world_body_entry, predicate_entry) || !matches(0x3ccfec0, body_entry_tail)
        || !matches(0x3ccff6b, presence_checks) || !matches(0x3cd0008, active_checks)) {
        return std::nullopt;
    }
    for (const auto return_rva : presence_returns) {
        if (!matches(return_rva - static_cast<std::uint32_t>(sizeof(presence_dispatch)), presence_dispatch)) {
            return std::nullopt;
        }
    }

    const NativeWaterMembershipRoute route{
        {image + world_membership_vtable + presence_offset, image + alternate_membership_vtable + presence_offset},
        {image + world_membership_vtable + active_offset, image + alternate_membership_vtable + active_offset},
        image + world_presence_entry, image + world_active_entry, presence_returns, shape_active_return,
        {image + world_membership_vtable + body_offset, image + alternate_membership_vtable + body_offset},
        image + world_body_entry, shape_body_return
    };
    constexpr auto word = sizeof(std::uint64_t);
    static_assert(active_offset == presence_offset + word && body_offset == active_offset + word);
    for (const auto slot : route.presence_slots) {
        std::array<std::uint8_t, 3 * word> methods{};
        if (read(context, slot, methods) != methods.size()
            || value_at<std::uint64_t>(methods, 0) != route.presence_entry
            || value_at<std::uint64_t>(methods, word) != route.active_entry
            || value_at<std::uint64_t>(methods, 2 * word) != route.body_entry) {
            return std::nullopt;
        }
    }
    return route;
}

std::optional<NativeWaterWorldOwnerCopy> copy_native_water_world_owner(
    std::uint64_t image, std::uint64_t owner, NativeRangeReader read, void* context,
    NativeWaterWorldOwnerStorage& storage) noexcept
{
    constexpr std::uint64_t owner_context_offset = 0x340;
    if (image != pinned_water_image || !read || !owner || owner > max_address - owner_context_offset - 7) {
        return std::nullopt;
    }
    const auto copy = [&](std::uint64_t address, auto& bytes) {
        return address && address <= max_address - (bytes.size() - 1)
            && read(context, address, bytes) == bytes.size();
    };
    const auto owner_slot = image + physics_owner_slot;
    const auto context_slot = image + physics_context_slot;
    const auto fallback_slot = image + fallback_world_slot;
    const auto context_link = owner + owner_context_offset;
    if (!copy(owner_slot, storage.published_owner)
        || value_at<std::uint64_t>(storage.published_owner, 0) != owner
        || !copy(owner, storage.owner) || value_at<std::uint64_t>(storage.owner, 0) != image + physics_owner_vtable
        || !copy(context_link, storage.context_link) || !copy(context_slot, storage.context_slot)) {
        return std::nullopt;
    }
    const auto native_context = value_at<std::uint64_t>(storage.context_slot, 0);
    if (native_context != value_at<std::uint64_t>(storage.context_link, 0)
        || !copy(native_context, storage.context) || !copy(fallback_slot, storage.fallback_slot)) {
        return std::nullopt;
    }
    const auto world = value_at<std::uint64_t>(storage.fallback_slot, 0);
    if (world != value_at<std::uint64_t>(storage.context, 0x60) || !copy(world, storage.world)
        || value_at<std::uint64_t>(storage.world, 0) != image + world_vtable
        || value_at<std::uint64_t>(storage.world, 0x18) != image + world_factory_vtable
        || value_at<std::uint64_t>(storage.world, 0x20) != image + world_membership_vtable) {
        return std::nullopt;
    }
    return NativeWaterWorldOwnerCopy{
        {owner_slot, storage.published_owner}, {owner, storage.owner}, {context_link, storage.context_link},
        {0, {context_slot, storage.context_slot}, {native_context, storage.context},
         {fallback_slot, storage.fallback_slot}, {world, storage.world}},
    };
}

bool matches_native_water_world_lifecycle_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    if (image != pinned_water_image || !read) {
        return false;
    }
    constexpr std::uint8_t entry[]{
        0x4c, 0x8b, 0xdc, 0x4d, 0x89, 0x4b, 0x20, 0x4d, 0x89, 0x43, 0x18,
        0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57,
        0x48, 0x81, 0xec, 0, 0x01, 0, 0, 0x0f, 0xb6, 0xda, 0x4c, 0x8b, 0xf1,
    };
    constexpr std::uint8_t world_call[]{0xe8, 0xae, 0x59, 0, 0};
    constexpr std::uint8_t context_call[]{0xe8, 0xd3, 0x10, 0x80, 0xff};
    constexpr std::uint8_t install_context[]{0x49, 0x89, 0x9e, 0x40, 0x03, 0, 0};
    constexpr std::uint8_t completed[]{0xb0, 0x01, 0x48, 0x81, 0xc4, 0, 0x01, 0, 0};
    constexpr std::uint8_t teardown[]{0xe8, 0x59, 0x05, 0, 0};
    constexpr std::uint8_t context_delete[]{0xe8, 0x23, 0x65, 0x7c, 0xff};
    constexpr std::uint8_t publish_owner[]{0x4c, 0x89, 0x35, 0xd7, 0x36, 0x3f, 0x03};
    constexpr std::uint8_t publish_world[]{0x48, 0x89, 0x3d, 0xcd, 0xc0, 0x4b, 0x03};
    constexpr std::uint8_t publish_context[]{0x48, 0x89, 0x35, 0xa7, 0x0a, 0xbf, 0x03};
    constexpr std::uint8_t clear_context[]{0x4c, 0x89, 0x2d, 0x6d, 0, 0xbf, 0x03};
    constexpr std::uint8_t clear_world[]{0x48, 0x89, 0x35, 0xd0, 0x28, 0x4c, 0x03};
    const auto matches = [&]<std::size_t Size>(std::uint32_t rva, const std::uint8_t (&expected)[Size]) {
        return matches_native_window(image, rva, expected, read, context);
    };
    std::array<std::uint8_t, 16> methods{};
    return read(context, image + physics_owner_vtable, methods) == methods.size()
        && value_at<std::uint64_t>(methods, 0) == image + 0x3ce90b0
        && value_at<std::uint64_t>(methods, 8) == image + water_world_initialize
        && matches(water_world_initialize, entry)
        && matches(0x3cea54d, world_call) && matches(0x3cea5d8, context_call)
        && matches(0x3cea5fa, install_context) && matches(water_world_initialized, completed)
        && matches(water_world_teardown_call, teardown) && matches(water_world_context_delete_call, context_delete)
        && matches(0x3cea3ea, publish_owner) && matches(0x3cf018c, publish_world) && matches(0x34eb842, publish_context)
        && matches(0x34ec27c, clear_context) && matches(0x3ce9989, clear_world);
}

std::optional<NativeWaterWorldInitializerRoute> inspect_native_water_world_initializer_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    constexpr std::uint8_t fifth_argument[]{
        0x4c, 0x8b, 0xac, 0x24, 0x60, 0x01, 0, 0, 0x4c, 0x89, 0xa9, 0xd8, 0x05, 0, 0,
    };
    constexpr std::uint8_t transfer_argument[]{
        0x4c, 0x8b, 0xac, 0x24, 0x50, 0x01, 0, 0, 0x49, 0x8b, 0x45, 0,
        0x49, 0x89, 0x86, 0xd0, 0x05, 0, 0, 0x4d, 0x89, 0x65, 0,
    };
    constexpr std::uint8_t fourth_argument[]{
        0x48, 0x8b, 0x84, 0x24, 0x58, 0x01, 0, 0, 0x48, 0x89, 0x81, 0xb0, 0, 0, 0,
    };
    constexpr std::uint8_t final_cleanup[]{
        0x49, 0x8b, 0x4d, 0, 0x48, 0x85, 0xc9, 0x74, 0x0e, 0x48, 0x8b, 0x01,
        0xba, 0x01, 0, 0, 0, 0xff, 0x10, 0x49, 0x89, 0x7d, 0,
    };
    constexpr std::uint8_t return_tail[]{0x41, 0x5f, 0x41, 0x5e, 0x41, 0x5d, 0x41, 0x5c, 0x5f, 0x5e, 0x5b, 0xc3};
    if (!matches_native_water_world_lifecycle_route(image, read, context)
        || !matches_native_window(image, 0x3ce9afb, fifth_argument, read, context)
        || !matches_native_window(image, 0x3cea897, transfer_argument, read, context)
        || !matches_native_window(image, 0x3ceabe1, fourth_argument, read, context)
        || !matches_native_window(image, 0x3ceafca, final_cleanup, read, context)
        || !matches_native_window(image, 0x3ceafea, return_tail, read, context)) {
        return std::nullopt;
    }
    return NativeWaterWorldInitializerRoute{image + physics_owner_vtable + 8, image + water_world_initialize};
}

std::optional<NativeWaterWorldOwnerRoute> inspect_native_water_world_owner_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    const auto initialize = inspect_native_water_world_initializer_route(image, read, context);
    constexpr std::uint32_t destroy_rva = 0x3ce90b0;
    constexpr std::uint8_t destructor[]{
        0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20, 0x8b, 0xda,
        0x48, 0x8b, 0xf9, 0xe8, 0x7c, 0, 0, 0, 0xf6, 0xc3, 0x01, 0x74, 0x37,
    };
    constexpr std::uint8_t return_owner[]{0x48, 0x8b, 0xc7, 0x48, 0x8b, 0x5c, 0x24, 0x30, 0x48, 0x83, 0xc4, 0x20, 0x5f, 0xc3};
    constexpr std::uint8_t select_owner[]{0x4d, 0x8b, 0x77, 0x58, 0x49, 0x8b, 0x06, 0x48, 0x8b, 0x70, 0x08};
    constexpr std::uint8_t call_initialize[]{
        0x4c, 0x89, 0x44, 0x24, 0x30, 0x4c, 0x89, 0x54, 0x24, 0x28,
        0x4c, 0x89, 0x5c, 0x24, 0x20, 0x4c, 0x8d, 0x85, 0x70, 0x01, 0, 0, 0x49, 0x8b, 0xce, 0xff, 0xd6,
    };
    if (!initialize || !matches_native_window(image, 0x40c8e17, select_owner, read, context)
        || !matches_native_window(image, 0x40c8e6a, call_initialize, read, context)
        || !matches_native_window(image, destroy_rva, destructor, read, context)
        || !matches_native_window(image, 0x3ce90ed, return_owner, read, context)
        || !matches_native_window(image, 0x3ce9100, return_owner, read, context)) {
        return std::nullopt;
    }
    return NativeWaterWorldOwnerRoute{*initialize, image + physics_owner_vtable, image + destroy_rva, image + 0x40c8e85};
}

bool NativeWaterWorldLifetimeTrace::start() noexcept
{
    const bool overlap = pending_.has_value() || invocation_.has_value();
    report_loss();
    return !overlap;
}

bool NativeWaterWorldLifetimeTrace::begin(NativeWaterWorldLifecycleBoundary event) noexcept
{
    constexpr std::uint64_t initializer_frame = 0x138;
    if (image_ != pinned_water_image || event.rva != water_world_initialize || !event.receiver
        || event.stack <= initializer_frame) {
        return false;
    }
    if (!start()) {
        return false;
    }
    pending_ = event;
    return true;
}

bool NativeWaterWorldLifetimeTrace::matches_pending(
    NativeWaterWorldLifecycleBoundary begin, NativeWaterWorldLifecycleBoundary end) noexcept
{
    constexpr std::uint64_t initializer_frame = 0x138;
    return end.stack == begin.stack - initializer_frame && end.receiver == begin.receiver && end.thread == begin.thread;
}

bool NativeWaterWorldLifetimeTrace::complete(NativeWaterWorldLifecycleBoundary event,
                                             const NativeWaterWorldOwnerCopy& copy) noexcept
{
    if (event.rva != water_world_initialized || !pending_) {
        return false;
    }
    const auto begin = *std::exchange(pending_, std::nullopt);
    return matches_pending(begin, event) && copy.owner.address == event.receiver && publish(copy);
}

bool NativeWaterWorldLifetimeTrace::publish(const NativeWaterWorldOwnerCopy& copy) noexcept
{
    if (generation_ == max_address) {
        return false;
    }
    auto world = copy.physics;
    world.generation = generation_ + 1;
    if (!matches_world_lifetime_copy(image_, copy, world)) {
        return false;
    }
    generation_ = world.generation;
    active_ = World{copy.owner.address, world.context.address, world.world.address};
    return true;
}

bool NativeWaterWorldLifetimeTrace::capture_completed(
    NativeWaterWorldLifecycleBoundary event, NativeRangeReader read, void* context) noexcept
{
    if (event.rva != water_world_initialized || !pending_) {
        return false;
    }
    if (!matches_pending(*pending_, event)) {
        pending_.reset();
        return false;
    }
    NativeWaterWorldOwnerStorage storage{};
    const auto copy = copy_native_water_world_owner(image_, event.receiver, read, context, storage);
    return complete(event, copy.value_or(NativeWaterWorldOwnerCopy{}));
}

bool NativeWaterWorldLifetimeTrace::begin_initializer(NativeWaterWorldInitializerInvocation invocation) noexcept
{
    if (image_ != pinned_water_image || !invocation.marker || !invocation.receiver || !invocation.thread || !start()) {
        return false;
    }
    invocation_ = invocation;
    return true;
}

bool NativeWaterWorldLifetimeTrace::complete_initializer(NativeWaterWorldInitializerInvocation invocation,
    std::uint8_t result, NativeRangeReader read, void* context) noexcept
{
    if (invocation_ != invocation) {
        return false;
    }
    invocation_.reset();
    if (result != 1) {
        return false;
    }
    NativeWaterWorldOwnerStorage storage{};
    const auto copy = copy_native_water_world_owner(image_, invocation.receiver, read, context, storage);
    return copy && publish(*copy);
}

bool NativeWaterWorldLifetimeTrace::retire(NativeWaterWorldLifecycleBoundary event) noexcept
{
    if (!event.stack || !event.receiver) {
        return false;
    }
    if (event.rva == water_world_teardown_call) {
        return retire_owner(event.receiver);
    }
    if (event.rva != water_world_context_delete_call || !active_ || event.receiver != active_->context) {
        return false;
    }

    report_loss();
    return true;
}

bool NativeWaterWorldLifetimeTrace::retire_owner(std::uint64_t receiver) noexcept
{
    if (!receiver || ((!active_ || receiver != active_->owner) && (!pending_ || receiver != pending_->receiver)
        && (!invocation_ || receiver != invocation_->receiver))) {
        return false;
    }
    report_loss();
    return true;
}

void NativeWaterWorldLifetimeTrace::report_loss() noexcept
{
    active_.reset();
    pending_.reset();
    invocation_.reset();
}

std::optional<std::uint64_t> NativeWaterWorldLifetimeTrace::active_generation() const noexcept
{
    return active_ ? std::optional{generation_} : std::nullopt;
}

std::optional<NativeWaterWorldIdentity> NativeWaterWorldLifetimeTrace::identity(std::uint64_t receiver) const noexcept
{
    return active_ && active_->address == receiver ? std::optional{NativeWaterWorldIdentity{receiver, generation_}}
                                                   : std::nullopt;
}

std::optional<NativePhysicsWorldCopy> NativeWaterWorldLifetimeTrace::current(
    std::uint64_t sampled_generation, const NativeWaterWorldOwnerCopy& copy) const noexcept
{
    auto world = copy.physics;
    world.generation = generation_;
    if (!active_ || sampled_generation != generation_ || active_->owner != copy.owner.address
        || active_->context != world.context.address || active_->address != world.world.address
        || !matches_world_lifetime_copy(image_, copy, world)) {
        return std::nullopt;
    }
    return world;
}

std::optional<NativePhysicsWorldCopy> NativeWaterWorldLifetimeTrace::copy_current(
    std::uint64_t receiver, NativeRangeReader read, void* context, NativeWaterWorldOwnerStorage& storage) const noexcept
{
    if (!active_ || receiver != active_->address) {
        return std::nullopt;
    }
    const auto copy = copy_native_water_world_owner(image_, active_->owner, read, context, storage);
    return copy ? current(generation_, *copy) : std::nullopt;
}

bool matches_native_water_guarded_body_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    if (!inspect_native_water_membership_route(image, read, context)) {
        return false;
    }

    constexpr std::uint8_t consumer_call[]{0xe8, 0x54, 0x02, 0xac, 0xff};
    constexpr std::uint8_t wrapper_frame[]{0x57, 0x48, 0x83, 0xec, 0x30};
    constexpr std::uint8_t wrapper_call[]{0xe8, 0x16, 0x9f, 0x74, 0x03};
    constexpr std::uint8_t presence_frame[]{0x40, 0x53, 0x48, 0x83, 0xec, 0x40};
    constexpr std::uint8_t lookup_call[]{0xe8, 0x79, 0x84, 0x80, 0xff};
    constexpr std::uint8_t lookup_frame[]{
        0x55, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0x6c, 0x24, 0xa0,
        0x48, 0x81, 0xec, 0x60, 0x01, 0, 0, 0x4d, 0x8b, 0xe1, 0x49, 0x8b, 0xd8,
    };
    constexpr std::uint8_t lookup_tls[]{0x65, 0x48, 0x8b, 0x04, 0x25, 0x58, 0, 0, 0, 0x48, 0x8b, 0x30};
    constexpr std::uint8_t request[]{0xc6, 0x85, 0xb0, 0, 0, 0, 0x42};
    constexpr std::uint8_t acquire[]{
        0x48, 0x8d, 0x95, 0xb0, 0, 0, 0, 0x49, 0x8b, 0xce, 0xe8, 0xea, 0x58, 0xfd, 0xff,
        0x0f, 0xb6, 0x8d, 0xb0, 0, 0, 0, 0x80, 0xe1, 0xfe, 0x0a, 0xc8, 0x88, 0x8d, 0xb0, 0, 0, 0,
    };
    constexpr std::uint8_t getter[]{
        0x48, 0x8b, 0x05, 0x2d, 0x71, 0xbc, 0x03, 0x41, 0x83, 0xbe, 0xd0, 0, 0, 0, 0,
        0x75, 0x06, 0x48, 0x8b, 0x48, 0x60, 0xeb, 0x04, 0x48, 0x8b, 0x48, 0x78,
        0x48, 0x83, 0xc1, 0x20, 0x48, 0x8b, 0x01, 0x48, 0x8b, 0xd3, 0xff, 0x90, 0x80, 0, 0, 0,
    };
    constexpr std::uint8_t row_use[]{0x8b, 0x50, 0x54, 0x81, 0xe2, 0, 0, 0, 0x04};
    constexpr std::uint8_t release[]{
        0x48, 0x8d, 0x95, 0xb0, 0, 0, 0, 0x49, 0x8b, 0xcf, 0xe8, 0x22, 0x5b, 0xfd, 0xff,
    };
    const auto matches = [&]<std::size_t Size>(std::uint32_t rva, const std::uint8_t (&expected)[Size]) {
        return matches_native_window(image, rva, expected, read, context);
    };
    return matches(support_primary_key_dispatch, consumer_call)
        && matches(0x5c29df, wrapper_frame) && matches(0x5c2a25, wrapper_call)
        && matches(0x3d0c940, presence_frame) && matches(0x3d0c982, lookup_call)
        && matches(0x3514e14, lookup_frame) && matches(0x3514e3a, lookup_tls)
        && matches(0x3515139, request) && matches(0x3515177, acquire)
        && matches(0x35151bc, getter) && matches(guarded_water_body_return, row_use)
        && matches(0x35152ef, release);
}

namespace {

template<class Value>
std::optional<Value> read_native_at(NativeRangeReader read, void* context,
                                    std::uint64_t base, std::uint64_t offset = 0) noexcept
{
    std::array<std::uint8_t, sizeof(Value)> bytes{};
    if (!base || base > max_address - offset - (bytes.size() - 1)
        || read(context, base + offset, bytes) != bytes.size()) {
        return std::nullopt;
    }
    return value_at<Value>(bytes, 0);
}

constexpr std::uint64_t default_physics_mode_offset = 0xfa3e0 + 0xd0;
constexpr std::uint8_t fresh_primary_shared = 0x47;

bool matches_default_physics_tls(NativeRangeReader read, void* context, std::uint64_t vector) noexcept
{
    const auto tls = read_native_at<std::uint64_t>(read, context, vector);
    return tls && read_native_at<std::uint32_t>(read, context, *tls, default_physics_mode_offset) == 0u;
}

std::optional<std::uint64_t> guarded_native_water_context(
    std::uint64_t image, NativeWaterGuardedPresenceCall call, NativeRangeReader read, void* context) noexcept
{
    constexpr std::uint64_t descriptor_offset = 0x178;
    if (image != pinned_water_image || !read || call.receiver <= 0x20
        || read_native_at<std::uint64_t>(read, context, call.return_slot) != image + presence_guarded_return
        || read_native_at<std::uint8_t>(read, context, call.return_slot, descriptor_offset) != fresh_primary_shared
        || !matches_default_physics_tls(read, context, call.tls_vector)) {
        return std::nullopt;
    }
    const auto owner = read_native_at<std::uint64_t>(read, context, image + physics_context_slot);
    if (!owner || read_native_at<std::uint64_t>(read, context, *owner, 0x60) != call.receiver - 0x20) {
        return std::nullopt;
    }
    return owner;
}

bool matches_native_water_body_guard(std::uint64_t image, NativeWaterGuardedBodyReturn event,
                                     NativeRangeReader read, void* context) noexcept
{
    return image == pinned_water_image && read && event.rva == guarded_water_body_return
        && event.body && event.token_argument != max_address
        && read_native_at<std::uint64_t>(read, context, event.stack, 0x188) == image + 0x3d0c987
        && read_native_at<std::uint64_t>(read, context, event.stack, 0x1d8) == image + 0x5c2a2a
        && read_native_at<std::uint64_t>(read, context, event.stack, 0x218) == image + presence_consumer_return
        && read_native_at<std::uint8_t>(read, context, event.stack, 0x1b0) == fresh_primary_shared
        && read_native_at<std::uint32_t>(read, context, event.tls_block, default_physics_mode_offset) == 0u;
}

std::optional<NativeWaterMembership> copy_guarded_water_body_row(
    CopiedNativeBytes world, std::uint32_t handle, std::optional<std::uint64_t> returned_body,
    NativeRangeReader read, void* context) noexcept
{
    const auto index = handle & world_body_index_mask;
    const auto slot = water_body_page_slot(world, index);
    std::array<std::uint8_t, sizeof(std::uint64_t)> page_bytes{};
    if (!slot || read(context, *slot, page_bytes) != page_bytes.size()) {
        return std::nullopt;
    }

    const CopiedNativeBytes page{*slot, page_bytes};
    const auto row = water_body_row_address(page, index);
    std::array<std::uint8_t, 0x8d> row_bytes{};
    if (!row || (returned_body && row != returned_body)
        || read(context, *row, row_bytes) != row_bytes.size()) {
        return std::nullopt;
    }

    return read_water_body_row(handle, true, world, page, {*row, row_bytes});
}

} // namespace

std::optional<NativePhysicsWorldCopy> NativeWaterWorldLifetimeTrace::copy_guarded_body_world(
    NativeWaterWorldIdentity expected, NativeWaterGuardedBodyReturn event, NativeRangeReader read, void* context,
    NativeWaterGuardedBodyWorldStorage& storage) const noexcept
{
    if (identity(expected.address) != expected || !matches_native_water_body_guard(image_, event, read, context)) {
        return std::nullopt;
    }

    const auto copy = [&](std::uint64_t address, auto& bytes) {
        return address && address <= max_address - (bytes.size() - 1)
            && read(context, address, bytes) == bytes.size();
    };
    const auto context_slot = image_ + physics_context_slot;
    const auto fallback_slot = image_ + fallback_world_slot;
    // The guarded getter uses the published context. The initializer's owner
    // object is unnecessary here and this frame supplies no protection for it.
    const auto native_context = active_->context;
    if (!copy(context_slot, storage.context_slot)
        || value_at<std::uint64_t>(storage.context_slot, 0) != native_context
        || !copy(native_context, storage.context)
        || value_at<std::uint64_t>(storage.context, 0x60) != expected.address
        || !copy(fallback_slot, storage.fallback_slot)
        || value_at<std::uint64_t>(storage.fallback_slot, 0) != expected.address
        || !copy(expected.address, storage.world)) {
        return std::nullopt;
    }

    const NativePhysicsWorldCopy world{
        expected.generation, {context_slot, storage.context_slot}, {native_context, storage.context},
        {fallback_slot, storage.fallback_slot}, {expected.address, storage.world},
    };
    return matches_default_physics_world(image_, world) ? std::optional{world} : std::nullopt;
}

bool matches_native_water_guarded_presence(
    std::uint64_t image, NativeWaterGuardedPresenceCall call, NativeRangeReader read, void* context) noexcept
{
    return guarded_native_water_context(image, call, read, context).has_value();
}

std::optional<NativeWaterMembership> match_native_water_membership(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& copy,
    const NativePhysicsWorldCopy& world) noexcept
{
    const bool active_check = copy.predicate_entry_rva == world_active_entry;
    if ((!active_check && copy.predicate_entry_rva != world_presence_entry)
        || copy.token_argument != token.token.token || copy.token_argument == max_address
        || !matches_bound_physics_world(token, world)
        || world.world.address > max_address - world_token_resolver_offset
        || copy.receiver != world.world.address + 0x20) {
        return std::nullopt;
    }

    std::uint32_t handle = static_cast<std::uint32_t>(copy.token_argument);
    if ((copy.token_argument & direct_token_bit) == 0) {
        const auto& resolved = copy.resolution;
        const auto return_rva = active_check ? active_resolver_return : presence_resolver_return;
        if (!resolved || resolved->resolver_return_rva != return_rva
            || resolved->receiver != world.world.address + world_token_resolver_offset
            || resolved->token_argument != copy.token_argument) {
            return std::nullopt;
        }
        if (!resolved->resolved) {
            return copy.predicate_result ? std::nullopt : std::optional{NativeWaterMembership::absent};
        }
        handle = resolved->handle;
    } else if (copy.resolution) {
        return std::nullopt;
    }

    const auto observed = read_water_body_row(handle, active_check, world.world, copy.page_pointer, copy.body);
    const auto expected = active_check ? NativeWaterMembership::active : NativeWaterMembership::present;
    if (!observed || copy.predicate_result != (*observed == expected)) {
        return std::nullopt;
    }
    return observed;
}

std::optional<NativeWaterMembership> read_copied_native_water_membership(
    const BoundNativeWaterToken& token, const NativeWaterMembershipSnapshot& snapshot,
    const NativePhysicsWorldCopy& world) noexcept
{
    const auto key = token.token.token;
    if (key == max_address || !matches_bound_physics_world(token, world)) {
        return std::nullopt;
    }

    if ((key & direct_token_bit) != 0) {
        if (snapshot.resolver.address != 0 || !snapshot.resolver.bytes.empty() || !snapshot.buckets.empty()) {
            return std::nullopt;
        }
        return read_water_body_row(static_cast<std::uint32_t>(key), true, world.world,
                                   snapshot.page_pointer, snapshot.body);
    }

    const auto handle = read_indirect_water_handle(key, world.world.address, snapshot.resolver, snapshot.buckets);
    if (!handle) {
        return std::nullopt;
    }
    return read_water_body_row(*handle, true, world.world, snapshot.page_pointer, snapshot.body);
}

std::optional<NativeWaterMembership> replay_guarded_native_water_membership(
    const BoundNativeWaterToken& expected, const std::optional<BoundNativeWaterToken>& current,
    const NativePhysicsWorldCopy& world, NativeWaterGuardedPresenceResult result,
    NativeRangeReader read, void* context) noexcept
{
    if (current != expected || result.token_argument != expected.token.token
        || (result.token_argument & direct_token_bit) == 0 || result.token_argument == max_address
        || !matches_bound_physics_world(expected, world)
        || result.call.receiver <= 0x20 || result.call.receiver - 0x20 != world.world.address
        || guarded_native_water_context(expected.token.attachment.image_base, result.call, read, context)
            != world.context.address) {
        return std::nullopt;
    }

    const auto index = static_cast<std::uint32_t>(result.token_argument) & world_body_index_mask;
    if (!contains_water_body_index(world.world, index)) {
        return result.present ? std::nullopt : std::optional{NativeWaterMembership::absent};
    }

    const auto membership = copy_guarded_water_body_row(world.world, static_cast<std::uint32_t>(result.token_argument),
                                                         std::nullopt, read, context);
    if (!membership || result.present != (*membership != NativeWaterMembership::absent)) {
        return std::nullopt;
    }
    return membership;
}

std::optional<NativeWaterMembership> capture_guarded_native_water_body(
    const BoundNativeWaterToken& expected, const std::optional<BoundNativeWaterToken>& current,
    const NativePhysicsWorldCopy& world, NativeWaterGuardedBodyReturn result, std::uint32_t observed_handle,
    NativeRangeReader read, void* context) noexcept
{
    const auto image = expected.token.attachment.image_base;
    if (current != expected || result.token_argument != expected.token.token
        || ((result.token_argument & direct_token_bit) != 0
            && static_cast<std::uint32_t>(result.token_argument) != observed_handle)
        || !matches_bound_physics_world(expected, world)
        || !matches_native_water_body_guard(image, result, read, context)) {
        return std::nullopt;
    }

    const auto owner = read_native_at<std::uint64_t>(read, context, image + physics_context_slot);
    if (!owner || *owner != world.context.address
        || read_native_at<std::uint64_t>(read, context, *owner, 0x60) != world.world.address
        || !contains_water_body_index(world.world, observed_handle & world_body_index_mask)) {
        return std::nullopt;
    }

    return copy_guarded_water_body_row(world.world, observed_handle, result.body, read, context);
}

std::optional<NativeWaterQueuedRemovalRoute> inspect_native_water_queued_removal_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    if (image != pinned_water_image || !read) {
        return std::nullopt;
    }

    constexpr std::uint8_t publish_factory[]{
        0x48, 0x8d, 0x05, 0x3c, 0xf0, 0x3e, 0x02, 0x48, 0x89, 0x47, 0x18
    };
    constexpr std::uint8_t manager_prologue[]{
        0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0xac,
        0x24, 0xc0, 0xfd, 0xff, 0xff, 0x48, 0x81, 0xec, 0x40, 0x03, 0x00, 0x00
    };
    constexpr std::uint8_t interpreter_prologue[]{
        0x55, 0x48, 0x81, 0xec, 0xd0, 0x00, 0x00, 0x00
    };
    constexpr std::uint8_t removal_prologue[]{
        0x44, 0x89, 0x4c, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4c, 0x24,
        0x08
    };
    constexpr std::uint8_t signed_count[]{0x48, 0x8d, 0x41, 0xe8, 0x49, 0x63, 0xd8};
    constexpr std::uint8_t scope_descriptor[]{
        0xc6, 0x84, 0x24, 0x78, 0x02, 0x00, 0x00, 0x60, 0xc6, 0x84, 0x24, 0x78, 0x02, 0x00,
        0x00, 0x60
    };
    constexpr std::uint8_t scope_acquire_and_dispatch[]{
        0x48, 0x8d, 0x94, 0x24, 0x78, 0x02, 0x00, 0x00, 0x48, 0x8b, 0xcb, 0xe8, 0xf1, 0xe4,
        0x7f, 0xff, 0x0f, 0xb6, 0x8c, 0x24, 0x78, 0x02, 0x00, 0x00, 0x80, 0xe1, 0xfe, 0x0a,
        0xc8, 0x88, 0x8c, 0x24, 0x78, 0x02, 0x00, 0x00, 0x33, 0xd2, 0x49, 0x8b, 0x8e, 0x40,
        0x03, 0x00, 0x00, 0xe8, 0x2f, 0x0c, 0x80, 0xff
    };
    constexpr std::uint8_t manager_world_and_dispatch[]{
        0x49, 0x8b, 0x45, 0x60, 0x48, 0x8d, 0x50, 0x18, 0x48, 0x85, 0xc0, 0x48, 0x0f, 0x44,
        0xd6, 0x48, 0x8b, 0x0b, 0xe8, 0xd9, 0xc8, 0x03, 0x01
    };
    constexpr std::uint8_t interpreter_dispatch[]{
        0x48, 0x8b, 0x03, 0x49, 0x8d, 0x53, 0x08, 0x45, 0x0f, 0xb6, 0x4b, 0x10, 0x41, 0xb8,
        0x01, 0x00, 0x00, 0x00, 0x48, 0x8b, 0xcb, 0xff, 0x90, 0x80, 0x00, 0x00, 0x00, 0xe9,
        0xc4, 0x08, 0x00, 0x00
    };
    constexpr std::uint8_t scope_release[]{
        0x48, 0x8d, 0x94, 0x24, 0x78, 0x02, 0x00, 0x00, 0x48, 0x8b, 0xcb, 0xe8, 0x85, 0xe3,
        0x7f, 0xff
    };
    constexpr std::uint8_t primary_lock_selection[]{
        0x0f, 0xb6, 0x07, 0xa8, 0x04, 0x74, 0x4b, 0x0f, 0xb6, 0xd0, 0xd0, 0xea, 0x80, 0xe2,
        0x01, 0x45, 0x0f, 0xb6, 0xc6, 0x48, 0x8d, 0x0d, 0x6e, 0xa5, 0xc8, 0x03, 0xa8, 0x10,
        0x74, 0x0f, 0xe8, 0x3d, 0x9c, 0x06, 0xfe, 0x84, 0xc0, 0x0f, 0x84, 0x44, 0x01, 0x00,
        0x00, 0xeb, 0x05, 0xe8, 0x5e, 0x9b, 0x06, 0xfe, 0x45, 0x84, 0xff
    };
    constexpr std::uint8_t secondary_lock_selection[]{
        0x80, 0x0f, 0x80, 0x0f, 0xb6, 0x17, 0xd0, 0xea, 0x45, 0x0f, 0xb6, 0xc6, 0x80, 0xe2,
        0x01, 0x48, 0x8d, 0x0d, 0x53, 0xa5, 0xc8, 0x03, 0xe8, 0x3e, 0x9b, 0x06, 0xfe
    };
    const auto matches = [&]<std::size_t Size>(std::uint32_t rva, const std::uint8_t (&expected)[Size]) {
        return matches_native_window(image, rva, expected, read, context);
    };
    if (!matches(0x3cf0155, publish_factory)
        || !matches(0x34ed1d5, manager_prologue)
        || !matches(0x452a06f, interpreter_prologue)
        || !matches(0x453db40, removal_prologue) || !matches(0x453db6a, signed_count)
        || !matches(0x3cec4f9, scope_descriptor)
        || !matches(0x3cec56f, scope_acquire_and_dispatch)
        || !matches(0x34ed770, manager_world_and_dispatch)
        || !matches(0x452a106, interpreter_dispatch)
        || !matches(0x3ceca8b, scope_release)
        || !matches(0x34eac40, primary_lock_selection)
        || !matches(0x34eac77, secondary_lock_selection)) {
        return std::nullopt;
    }

    constexpr std::uint32_t opcode_three_branch = 0x452aa50 + 3 * sizeof(std::uint32_t);
    const NativeWaterQueuedRemovalRoute route{image + world_factory_vtable + 0x80,
                                             image + default_world_remove_bodies};
    if (read_native_at<std::uint64_t>(read, context, route.slot) != route.original
        || read_native_at<std::uint32_t>(read, context, image + opcode_three_branch) != 0x452a106u) {
        return std::nullopt;
    }
    return route;
}

namespace {

std::optional<std::uint64_t> read_queued_water_removal_key(const NativeWaterQueuedRemovalCopy& copy) noexcept
{
    if (copy.token_count != 1 || copy.lane > 1 || !present(copy.record, 0x20)
        || copy.record.address > max_address - 0x1f || copy.token_argument != copy.record.address + 8
        || value_at<std::uint32_t>(copy.record.bytes, 0) != 0x02000020
        || value_at<std::uint16_t>(copy.record.bytes, 4) != 3 || copy.record.bytes[0x10] != copy.lane) {
        return std::nullopt;
    }
    const auto key = value_at<std::uint64_t>(copy.record.bytes, 8);
    return key == max_address ? std::nullopt : std::optional{key};
}

}  // namespace

bool matches_native_water_queued_removal(const BoundNativeWaterToken& token,
                                         const NativePhysicsWorldCopy& world,
                                         const NativeWaterQueuedRemovalCopy& copy) noexcept
{
    return copy.dispatch_call_rva == queued_removal_dispatch_call
        && matches_bound_physics_world(token, world)
        && token.world <= max_address - 0x18 && copy.receiver == token.world + 0x18
        && copy.target == token.token.attachment.image_base + default_world_remove_bodies
        && read_queued_water_removal_key(copy) == token.token.token;
}

namespace {

bool matches_stack_return(std::uint64_t image, std::uint64_t at, std::initializer_list<std::uint32_t> expected,
                          NativeRangeReader read, void* context) noexcept
{
    std::array<std::uint8_t, sizeof(std::uint64_t)> saved{};
    if (!image || !read || at > max_address - (saved.size() - 1) || read(context, at, saved) != saved.size()) {
        return false;
    }
    const auto address = value_at<std::uint64_t>(saved, 0);
    return address > image && std::ranges::find(expected, address - image) != expected.end();
}

bool matches_active_predicate_entry(const NativeWaterActivePredicateEntry& entry,
                                    const BoundNativeWaterToken& token) noexcept
{
    return entry.stack != 0 && entry.token_argument != max_address && entry.token_argument == token.token.token
        && token.world_generation != 0 && token.world != 0 && token.world <= max_address - 0x20
        && entry.receiver == token.world + 0x20;
}

std::optional<ObservedNativeWaterRow> read_active_row(NativeWaterActivePredicateEntry entry,
                                                     NativeWaterActivePredicateResult result) noexcept
{
    const auto index = result.handle & world_body_index_mask;
    const auto offset = (index % world_bodies_per_page) * world_body_stride;
    if (result.stack != entry.stack || result.receiver != entry.receiver
        || ((entry.token_argument & direct_token_bit) && static_cast<std::uint32_t>(entry.token_argument) != result.handle)
        || index == world_body_index_mask || result.page_index != index / world_bodies_per_page
        || result.row_offset != offset || result.page == 0 || result.page > max_address - offset - 0x8c) {
        return std::nullopt;
    }
    return ObservedNativeWaterRow{result.page + offset, result.handle};
}

}  // namespace

namespace {

constexpr std::uint64_t interpreter_return_offset = 8 + 0x8 + 0xd0;
constexpr std::uint64_t manager_return_offset = interpreter_return_offset + 8 + 0x38 + 0x340;

bool matches_queued_removal_stack(std::uint64_t image, NativeWaterQueuedRemovalScope scope,
                                  NativeRangeReader read, void* context) noexcept
{
    constexpr std::uint64_t descriptor_offset = manager_return_offset + 8 + 0x278;
    constexpr std::uint8_t fresh_primary_and_secondary_exclusive = 0xe5;
    const auto stack = scope.return_slot;
    return image == pinned_water_image && read && stack && stack <= max_address - descriptor_offset
        && matches_stack_return(image, stack, {0x452a121}, read, context)
        && matches_stack_return(image, stack + interpreter_return_offset, {0x34ed787}, read, context)
        && matches_stack_return(image, stack + manager_return_offset, {0x3cec5a1}, read, context)
        && read_native_at<std::uint8_t>(read, context, stack, descriptor_offset) == fresh_primary_and_secondary_exclusive
        && matches_default_physics_tls(read, context, scope.tls_vector);
}

}  // namespace

std::optional<NativeWaterQueuedRemovalRequest> read_native_water_queued_removal_request(
    std::uint64_t image, NativeWaterRemovalArguments arguments, NativeWaterQueuedRemovalScope scope,
    NativeRangeReader read, void* context) noexcept
{
    const auto receiver = reinterpret_cast<std::uintptr_t>(arguments.receiver);
    const auto tokens = reinterpret_cast<std::uintptr_t>(arguments.tokens);
    if (receiver <= 0x18 || tokens <= 8 || tokens > max_address - 0x17
        || arguments.count != 1 || arguments.lane > 1 || !matches_queued_removal_stack(image, scope, read, context)) {
        return std::nullopt;
    }

    const auto record_address = tokens - 8;
    std::array<std::uint8_t, 0x20> record{};
    if (read(context, record_address, record) != record.size()) {
        return std::nullopt;
    }
    const NativeWaterQueuedRemovalCopy command{queued_removal_dispatch_call, receiver, image + default_world_remove_bodies,
                                               tokens, 1, arguments.lane, {record_address, record}};
    const auto key = read_queued_water_removal_key(command);
    return key ? std::optional{NativeWaterQueuedRemovalRequest{receiver, *key, arguments.lane}} : std::nullopt;
}

bool matches_native_water_queued_removal_scope(
    const BoundNativeWaterToken& token, const NativePhysicsWorldCopy& world,
    const NativeWaterQueuedRemovalCopy& command, NativeWaterQueuedRemovalScope scope,
    NativeRangeReader read, void* context) noexcept
{
    constexpr std::uint64_t saved_owner_offset = manager_return_offset - 0x30;
    const auto image = token.token.attachment.image_base;
    const auto stack = scope.return_slot;
    if (!matches_native_water_queued_removal(token, world, command)
        || !matches_queued_removal_stack(image, scope, read, context)) {
        return false;
    }

    const auto owner = read_native_at<std::uint64_t>(read, context, stack, saved_owner_offset);
    if (!owner || !*owner || read_native_at<std::uint64_t>(read, context, image + physics_owner_slot) != *owner
        || read_native_at<std::uint64_t>(read, context, *owner) != image + physics_owner_vtable
        || read_native_at<std::uint64_t>(read, context, *owner, 0x340) != world.context.address
        || read_native_at<std::uint64_t>(read, context, image + physics_context_slot) != world.context.address
        || read_native_at<std::uint64_t>(read, context, world.context.address, 0x60) != world.world.address) {
        return false;
    }

    // The manager retains this world before publication. These copied fields
    // confirm a reference exists in the observation, without taking one.
    return value_at<std::uint64_t>(world.world.bytes, 8) != 0
        && value_at<std::int64_t>(world.world.bytes, 0x10) > 0;
}

bool NativeWaterQueuedRemovalTrace::begin(
    const BoundNativeWaterToken& token, const NativePhysicsWorldCopy& world,
    const NativeWaterQueuedRemovalCopy& command, NativeWaterQueuedRemovalScope scope,
    const NativeWaterMembershipSnapshot& membership, NativeRangeReader read, void* context) noexcept
{
    if (pending_) {
        report_loss();
        return false;
    }
    if (!matches_native_water_queued_removal_scope(token, world, command, scope, read, context)
        || read_copied_native_water_membership(token, membership, world) != NativeWaterMembership::active) {
        return false;
    }

    const ObservedNativeWaterRow row{membership.body.address, value_at<std::uint32_t>(membership.body.bytes, 0x50)};
    pending_ = Pending{token, scope, row, command.record.address, command.lane};
    return true;
}

std::optional<ObservedNativeWaterRow> NativeWaterQueuedRemovalTrace::finish(
    const BoundNativeWaterToken& current, const NativePhysicsWorldCopy& world,
    const NativeWaterQueuedRemovalCopy& command, NativeWaterQueuedRemovalScope scope,
    const NativeWaterMembershipSnapshot& membership, NativeRangeReader read, void* context) noexcept
{
    const auto pending = std::exchange(pending_, std::nullopt);
    if (!pending || current != pending->token || scope != pending->scope
        || command.record.address != pending->record || command.lane != pending->lane
        || !matches_native_water_queued_removal_scope(current, world, command, scope, read, context)
        || read_copied_native_water_membership(current, membership, world) != NativeWaterMembership::present
        || membership.body.address != pending->row.body
        || value_at<std::uint32_t>(membership.body.bytes, 0x50) != pending->row.handle) {
        return std::nullopt;
    }

    return pending->row;
}

std::optional<ObservedNativeWaterRow> forward_native_water_removal(
    NativeWaterRemovalMethod& original, NativeWaterRemovalArguments arguments, NativeWaterQueuedRemovalScope scope,
    NativeWaterRemovalCopySource copies, NativeRangeReader read, void* context)
{
    NativeWaterQueuedRemovalTrace trace;
    const auto observation = [&](NativeWaterRemovalPhase phase, const NativeWaterQueuedRemovalRequest& request)
        -> std::optional<NativeWaterRemovalObservation> {
        auto copy = copies(context, phase, arguments, scope);
        if (!copy || copy->command.receiver != request.receiver || copy->token.token.token != request.token
            || copy->command.token_argument != reinterpret_cast<std::uintptr_t>(arguments.tokens)
            || copy->command.token_count != 1 || copy->command.lane != request.lane) {
            return std::nullopt;
        }
        return copy;
    };

    const auto request = copies ? read_native_water_queued_removal_request(pinned_water_image, arguments, scope,
                                                                         read, context) : std::nullopt;
    bool started = false;
    if (request) {
        if (const auto entry = observation(NativeWaterRemovalPhase::entry, *request)) {
            started = trace.begin(entry->token, entry->world, entry->command, scope, entry->membership, read, context);
        }
    }
    original(arguments.receiver, arguments.tokens, arguments.count, arguments.lane);
    if (started && read_native_water_queued_removal_request(pinned_water_image, arguments, scope, read, context) == request) {
        if (const auto returned = observation(NativeWaterRemovalPhase::returned, *request)) {
            return trace.finish(returned->token, returned->world, returned->command, scope, returned->membership,
                                read, context);
        }
    }
    return std::nullopt;
}

bool NativeWaterActiveBodyTrace::begin(
    NativeWaterActivePredicateEntry entry, const BoundNativeWaterToken& token) noexcept
{
    if (pending_) {
        report_loss();
        return false;
    }
    if (entry.rva != world_active_after_prologue || !matches_active_predicate_entry(entry, token)) {
        return false;
    }
    pending_ = Pending{entry, token, std::nullopt};
    return true;
}

std::optional<ObservedNativeWaterActiveBody> NativeWaterActiveBodyTrace::finish(
    NativeWaterActivePredicateResult result, const std::optional<BoundNativeWaterToken>& current) noexcept
{
    const auto pending = std::exchange(pending_, std::nullopt);
    if (!pending || !current || pending->token != current
        || pending->entry.rva != world_active_after_prologue || result.rva != world_active_positive) {
        return std::nullopt;
    }
    const auto row = read_active_row(pending->entry, result);
    return row ? std::optional{ObservedNativeWaterActiveBody{*current, row->body, row->handle}} : std::nullopt;
}

bool NativeWaterActiveBodyTrace::begin_shape(NativeWaterActivePredicateEntry entry, const BoundNativeWaterToken& token,
                                            NativeRangeReader read, void* context) noexcept
{
    return matches_active_predicate_entry(entry, token)
        && begin_shape(entry, token.token.attachment.image_base, token, read, context);
}

bool NativeWaterActiveBodyTrace::begin_shape(NativeWaterActivePredicateEntry entry, std::uint64_t image,
                                            NativeRangeReader read, void* context) noexcept
{
    return begin_shape(entry, image, std::nullopt, read, context);
}

bool NativeWaterActiveBodyTrace::begin_shape(
    NativeWaterActivePredicateEntry entry, std::uint64_t image, std::optional<BoundNativeWaterToken> token,
    NativeRangeReader read, void* context) noexcept
{
    if (entry.rva != active_shape_predicate_entry || !entry.stack || entry.stack > max_address - 0x30
        || entry.receiver <= 0x20 || entry.token_argument == max_address
        || !matches_stack_return(image, entry.stack + 0x28, {shape_active_return}, read, context)) {
        return false;
    }
    if (pending_) {
        report_loss();
        return false;
    }
    pending_ = Pending{entry, token, std::nullopt};
    return true;
}

bool NativeWaterActiveBodyTrace::capture_shape_row(NativeWaterActivePredicateResult row) noexcept
{
    if (!pending_ || pending_->entry.rva != active_shape_predicate_entry || row.stack != pending_->entry.stack) {
        return false;
    }
    if (pending_->shape_row || row.rva != active_shape_predicate_row || row.receiver != pending_->entry.receiver) {
        report_loss();
        return false;
    }
    pending_->shape_row = row;
    return true;
}

std::optional<ObservedNativeWaterActiveBody> NativeWaterActiveBodyTrace::finish_shape(
    NativeWaterActiveShapeReturn result, const std::optional<BoundNativeWaterToken>& current) noexcept
{
    const auto check = finish_shape_check(result, current);
    if (!check || !check->row || !check->token) {
        return std::nullopt;
    }
    return ObservedNativeWaterActiveBody{*check->token, check->row->body, check->row->handle};
}

std::optional<ObservedNativeWaterActiveCheck> NativeWaterActiveBodyTrace::finish_shape_check(
    NativeWaterActiveShapeReturn result, const std::optional<BoundNativeWaterToken>& current) noexcept
{
    if (!pending_ || pending_->entry.rva != active_shape_predicate_entry
        || result.stack != pending_->entry.stack + 0x30) {
        return std::nullopt;
    }
    const auto pending = *std::exchange(pending_, std::nullopt);
    const auto& entry = pending.entry;
    const bool negative = result.rva == active_shape_return_negative && result.al == 0;
    const bool positive = result.rva == active_shape_return_positive && result.al == 1;
    if (result.receiver != entry.receiver || (!positive && !negative)) {
        return std::nullopt;
    }
    if (negative || (pending.token && pending.token != current)) {
        return ObservedNativeWaterActiveCheck{entry.receiver, entry.token_argument, std::nullopt, std::nullopt};
    }
    if (!pending.shape_row) {
        return std::nullopt;
    }
    const auto row = read_active_row(entry, *pending.shape_row);
    return row ? std::optional{ObservedNativeWaterActiveCheck{entry.receiver, entry.token_argument, row, pending.token}}
               : std::nullopt;
}

bool ObservedNativeWaterBodyDeactivation::invalidates(const ObservedNativeWaterActiveBody& active) const noexcept
{
    return active.token.world == world && active.body == body && active.handle == handle;
}

bool NativeWaterBodyDeactivationTrace::begin(NativeWaterBodyDeactivationEntry entry) noexcept
{
    if (pending_) {
        report_loss();
        return false;
    }
    if (entry.rva != world_deactivation_handle_read || entry.stack == 0 || entry.receiver <= 0x18
        || entry.batch_entry == 0 || entry.batch_entry % sizeof(std::uint32_t) != 0
        || (entry.handle & world_body_index_mask) == world_body_index_mask) {
        return false;
    }
    pending_ = entry;
    return true;
}

std::optional<ObservedNativeWaterBodyDeactivation> NativeWaterBodyDeactivationTrace::before_store(
    NativeWaterBodyDeactivationStore store) noexcept
{
    const auto entry = std::exchange(pending_, std::nullopt);
    if (!entry || store.rva != world_deactivation_active_store || store.stack != entry->stack
        || store.receiver != entry->receiver || store.batch_entry != entry->batch_entry
        || store.body == 0 || store.body > max_address - 0x8c
        || store.row_index != (entry->handle & world_body_index_mask) % world_bodies_per_page) {
        return std::nullopt;
    }
    return ObservedNativeWaterBodyDeactivation{store.receiver - 0x18, store.body, entry->handle};
}

std::optional<ObservedWaterShapeMassDispatch> match_native_water_shape_mass_dispatch(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativeWaterShapeMassDispatchCopy& copy, const NativePhysicsWorldCopy& world) noexcept
{
    const auto image = token.token.attachment.image_base;
    if (copy.active_return_rva != shape_active_return || copy.body_return_rva != shape_body_return
        || copy.dispatch_call_rva != shape_dispatch_call
        || match_native_water_membership(token, active, world) != NativeWaterMembership::active
        || copy.body_receiver != active.receiver || copy.body_token_argument != active.token_argument
        || copy.returned_body != active.body.address || !present(copy.shape, 0x19)
        || copy.shape.address > max_address - 0x18 || copy.shape_argument != copy.shape.address
        || copy.shape.address != value_at<std::uint64_t>(active.body.bytes, 0x78)
        || copy.dispatch_target == 0 || image > max_address - shape_dispatch_table_slot - 7
        || !present(copy.dispatch_table_slot, 8)
        || copy.dispatch_table_slot.address != image + shape_dispatch_table_slot) {
        return std::nullopt;
    }

    const auto handle = value_at<std::uint32_t>(active.body.bytes, 0x50);
    if (active.resolution.has_value() != copy.body_resolution.has_value()) {
        return std::nullopt;
    }
    if (const auto& resolved = copy.body_resolution; resolved
        && (!resolved->resolved || resolved->resolver_return_rva != body_resolver_return
            || resolved->receiver != active.resolution->receiver
            || resolved->token_argument != active.token_argument || resolved->handle != handle)) {
        return std::nullopt;
    }

    const auto shape_type = copy.shape.bytes[0x18];
    const auto table = value_at<std::uint64_t>(copy.dispatch_table_slot.bytes, 0);
    const auto offset = static_cast<std::uint64_t>(shape_type) * 0x200 + 0x38;
    if (table == 0 || table > max_address - offset - 7 || !present(copy.dispatch_entry, 8)
        || copy.dispatch_entry.address != table + offset
        || value_at<std::uint64_t>(copy.dispatch_entry.bytes, 0) != copy.dispatch_target) {
        return std::nullopt;
    }
    return ObservedWaterShapeMassDispatch{token, handle, copy.returned_body, copy.shape.address,
                                      shape_type, copy.dispatch_target};
}

std::optional<ObservedWaterBodyPose> match_native_water_body_pose(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativeWaterShapeMassDispatchCopy& copy, const NativePhysicsWorldCopy& world) noexcept
{
    const auto shape = match_native_water_shape_mass_dispatch(token, active, copy, world);
    if (!shape) {
        return std::nullopt;
    }

    const auto body = active.body.bytes;
    ObservedWaterBodyPose pose{*shape, {}, {}};
    constexpr double tolerance = 1e-4;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        auto& column = pose.basis[axis];
        const auto offset = axis * sizeof(float);
        const auto position = static_cast<double>(value_at<float>(body, 0x30 + offset));
        const auto residual = static_cast<double>(value_at<float>(body, 0x40 + offset));
        pose.translation[axis] = position + residual;
        for (std::size_t component = 0; component < 3; ++component) {
            column[component] = value_at<float>(body, axis * 0x10 + component * sizeof(float));
        }
        if (!std::isfinite(pose.translation[axis])
            || !std::ranges::all_of(column, [](double value) { return std::isfinite(value); })) {
            return std::nullopt;
        }
        for (std::size_t previous = 0; previous <= axis; ++previous) {
            const auto dot = std::inner_product(column.begin(), column.end(), pose.basis[previous].begin(), 0.0);
            if (std::abs(dot - (previous == axis ? 1.0 : 0.0)) > tolerance) {
                return std::nullopt;
            }
        }
    }
    const auto& [x, y, z] = pose.basis;
    const std::array cross{x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2],
                           x[0] * y[1] - x[1] * y[0]};
    const auto handedness = std::inner_product(cross.begin(), cross.end(), z.begin(), 0.0);
    if (handedness <= 0.0) {
        return std::nullopt;
    }
    return pose;
}

namespace {

std::optional<ObservedWaterSurfaceHit> match_converted_water_hit(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativeWaterSurfaceHitCopy& copy, const NativePhysicsWorldCopy& world) noexcept
{
    const auto image = token.token.attachment.image_base;
    if (!copy.hit || copy.query_receiver == 0 || copy.classification_receiver != copy.query_receiver
        || copy.shape_return_rva != water_hit_shape_return || copy.body_return_rva != top_shape_body_return
        || match_native_water_membership(token, active, world) != NativeWaterMembership::active
        || copy.body_receiver != active.receiver || copy.returned_body != active.body.address
        || copy.returned_top_shape == 0
        || copy.returned_top_shape != value_at<std::uint64_t>(active.body.bytes, 0x78)
        || !present(copy.raw_hit, 0xa0) || copy.converter_input != copy.raw_hit.address
        || !present(copy.converted_hit, 0x48) || copy.converter_output != copy.converted_hit.address
        || !present(copy.origin, 0x10) || image > max_address - water_hit_origin - 0xf
        || copy.origin.address != image + water_hit_origin) {
        return std::nullopt;
    }

    const auto key = value_at<std::uint64_t>(copy.raw_hit.bytes, 0x60);
    if (key != value_at<std::uint64_t>(copy.converted_hit.bytes, 0x40) || key != copy.classified_key
        || key != copy.body_key || !matches_active_body_key(token, active, key, copy.body_resolution)) {
        return std::nullopt;
    }

    const auto raw = copy.raw_hit.bytes;
    const auto origin = copy.origin.bytes;
    const auto converted = copy.converted_hit.bytes;
    const auto position = value_at<std::array<float, 3>>(converted, 8);
    const auto raw_y = value_at<double>(raw, 0x18);
    const auto origin_y = value_at<float>(origin, 4);
    if (!fits_float(raw_y) || !std::isfinite(origin_y) || !std::isfinite(position[1])
        || static_cast<float>(raw_y) + origin_y != position[1]
        || !matches_water_hit_horizontal(value_at<double>(raw, 0x10), value_at<float>(origin, 0),
                                         value_at<std::int16_t>(origin, 0xc), position[0],
                                         value_at<float>(converted, 0x14), value_at<std::int16_t>(converted, 0x20))
        || !matches_water_hit_horizontal(value_at<double>(raw, 0x20), value_at<float>(origin, 8),
                                         value_at<std::int16_t>(origin, 0xe), position[2],
                                         value_at<float>(converted, 0x1c), value_at<std::int16_t>(converted, 0x22))) {
        return std::nullopt;
    }

    return ObservedWaterSurfaceHit{token, value_at<std::uint32_t>(active.body.bytes, 0x50),
                                   copy.returned_body, copy.returned_top_shape, position};
}

} // namespace

std::optional<ObservedWaterSurfaceHit> match_native_water_surface_hit(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativeWaterSurfaceHitCopy& copy, const NativePhysicsWorldCopy& world) noexcept
{
    if (copy.query_return_rva != water_query_return || copy.converter_return_rva != water_hit_converter_return
        || copy.classification_return_rva != water_classification_return || copy.classification != 8
        || copy.query_output != copy.converter_output) {
        return std::nullopt;
    }
    return match_converted_water_hit(token, active, copy, world);
}

std::optional<NativeSelectedActorRetentionRoute> inspect_native_selected_actor_retention_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    if (image != pinned_water_image || !read) {
        return std::nullopt;
    }

    constexpr std::uint8_t selection_call[]{
        0x80, 0x7d, 0x28, 0x00, 0x0f, 0x84, 0x23, 0x01, 0x00, 0x00, 0x48, 0x8b, 0x05, 0x74, 0xdf,
        0xbd, 0x06, 0x48, 0x8b, 0x50, 0x30, 0x48, 0x8b, 0x4d, 0x20, 0x48, 0x8b, 0x81, 0xa0, 0x00,
        0x00, 0x00, 0x48, 0x39, 0x42, 0x58, 0x0f, 0x85, 0x03, 0x01, 0x00, 0x00, 0x80, 0xb9, 0x94,
        0x00, 0x00, 0x00, 0x00, 0x0f, 0x84, 0xf6, 0x00, 0x00, 0x00, 0x48, 0x8d, 0x55, 0xf8,
        0xe8, 0x75, 0xb6, 0x34, 0x01, 0x90, 0x80, 0x7d, 0x08, 0x00
    };
    constexpr std::uint8_t guard_constructor[]{
        0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10,
        0x57, 0x48, 0x83, 0xec, 0x30
    };
    constexpr std::uint8_t retain_call[]{
        0xba, 0x04, 0x00, 0x00, 0x00, 0x41, 0xb8, 0x10, 0x00, 0x00, 0x00, 0x48, 0x8b, 0x07, 0x48,
        0x8b, 0xcf, 0xff, 0x90, 0xc0, 0x00, 0x00, 0x00, 0x84, 0xc0
    };
    constexpr std::uint8_t retain_guard_store[]{
        0x48, 0x8d, 0x0d, 0x0e, 0x80, 0x19, 0x04, 0x48, 0x89, 0x0b, 0x48, 0x89, 0x7b, 0x08, 0x88,
        0x43, 0x10, 0xc6, 0x43, 0x11, 0x00
    };
    constexpr std::uint8_t retain_thunk[]{0x41, 0x0f, 0xb7, 0xd0, 0xe9, 0x87, 0xcb, 0x06, 0x01};
    if (!matches_native_window(image, 0x5e217b, selection_call, read, context)
        || !matches_native_window(image, 0x192d830, guard_constructor, read, context)
        || !matches_native_window(image, 0x192d8aa, retain_call, read, context)
        || !matches_native_window(image, 0x192d8cb, retain_guard_store, read, context)
        || !matches_native_window(image, actor_retain_entry, retain_thunk, read, context)) {
        return std::nullopt;
    }

    NativeSelectedActorRetentionRoute route{{}, image + actor_retain_entry, selected_actor_retain_return,
                                             selected_player_guard_return};
    for (std::size_t i = 0; i < client_actor_vtables.size(); ++i) {
        route.slots[i] = image + client_actor_vtables[i] + actor_retain_slot;
        std::array<std::uint8_t, sizeof(std::uint64_t)> entry{};
        if (read(context, route.slots[i], entry) != entry.size()
            || value_at<std::uint64_t>(entry, 0) != route.entry) {
            return std::nullopt;
        }
    }
    return route;
}

std::optional<ObservedNativeSelectedActor> match_native_selected_actor_retained_call(
    std::uint64_t image, const NativeSelectedActorRetentionRoute& route,
    NativeSelectedActorRetainedCall call, NativeRangeReader read, void* context) noexcept
{
    if (!image || image > max_address - std::numeric_limits<std::uint32_t>::max() || !read
        || !route.retain_return || !route.selection_return || call.answer != 1 || call.operation != 4 || call.mask != 0x10
        || !call.return_slot || call.return_slot % alignof(std::uint64_t) != 0
        || call.return_slot > max_address - (retain_lookup_guard_offset + actor_guard_size - 1)
        || !call.actor || call.actor > max_address - 0xa7) {
        return std::nullopt;
    }

    std::array<std::uint8_t, retain_saved_guard_offset + sizeof(std::uint64_t)> frame{};
    if (read(context, call.return_slot, frame) != frame.size()
        || value_at<std::uint64_t>(frame, 0) != image + route.retain_return
        || value_at<std::uint64_t>(frame, selected_actor_retention_parent_offset) != image + route.selection_return
        || value_at<std::uint64_t>(frame, retain_saved_guard_offset) != call.return_slot + retain_output_guard_offset) {
        return std::nullopt;
    }

    const auto guard_address = call.return_slot + retain_lookup_guard_offset;
    std::array<std::uint8_t, actor_guard_size> guard{};
    if (read(context, guard_address, guard) != guard.size()
        || !matches_actor_guard(image + actor_lookup_guard_vtable, call.actor, {guard_address, guard})) {
        return std::nullopt;
    }

    std::array<std::uint8_t, 0xa8> actor{};
    if (read(context, call.actor, actor) != actor.size()
        || !has_client_actor_vtable({call.actor, actor}, image) || actor[0x94] == 0) {
        return std::nullopt;
    }
    const auto selected_user = value_at<std::uint64_t>(actor, 0xa0);
    if (!selected_user) {
        return std::nullopt;
    }
    return ObservedNativeSelectedActor{call.actor, selected_user};
}

bool NativeSelectedActorTrace::begin(NativeSelectedActorGuardCall call) noexcept
{
    if (pending_) {
        report_loss();
        return false;
    }
    constexpr auto last_guard_byte = selected_player_guard_offset + lookup_guard_offset + actor_guard_size - 1;
    if (call.rva != selected_player_guard_call || call.stack == 0 || call.stack > max_address - last_guard_byte
        || call.guard_argument != call.stack + selected_player_guard_offset
        || call.actor == 0 || call.actor > max_address - 0xa7 || call.selected_user == 0) {
        return false;
    }
    pending_ = call;
    return true;
}

std::optional<ObservedNativeSelectedActor> NativeSelectedActorTrace::finish(
    std::uint64_t image, NativeSelectedActorGuardReturn result, NativeRangeReader read, void* context) noexcept
{
    const auto call = std::exchange(pending_, std::nullopt);
    if (!call || result.rva != selected_player_guard_return || result.stack != call->stack
        || result.returned_guard != call->guard_argument || !read
        || image == 0 || image > max_address - common_actor_guard_vtable) {
        return std::nullopt;
    }
    std::array<std::uint8_t, lookup_guard_offset + actor_guard_size> guards{};
    if (read(context, result.returned_guard, guards) != guards.size()) {
        return std::nullopt;
    }
    const CopiedNativeBytes main_guard{result.returned_guard, guards};
    const CopiedNativeBytes lookup_guard{
        result.returned_guard + lookup_guard_offset, std::span{guards}.subspan(lookup_guard_offset)
    };
    if (!matches_actor_guard(image + common_actor_guard_vtable, call->actor, main_guard)
        || !matches_actor_guard(image + actor_lookup_guard_vtable, call->actor, lookup_guard)) {
        return std::nullopt;
    }
    std::array<std::uint8_t, 0xa8> actor{};
    if (read(context, call->actor, actor) != actor.size()
        || !has_client_actor_vtable({call->actor, actor}, image) || actor[0x94] == 0
        || value_at<std::uint64_t>(actor, 0xa0) != call->selected_user) {
        return std::nullopt;
    }
    return ObservedNativeSelectedActor{call->actor, call->selected_user};
}

std::optional<ObservedWaterSurfaceHit> match_native_player_water_surface_hit(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativePlayerWaterSurfaceHitCopy& copy, const NativePhysicsWorldCopy& world) noexcept
{
    const auto image = token.token.attachment.image_base;
    if (copy.fallback_return_rva != water_status_fallback_return
        || copy.main_player_guard_return_rva != selected_player_guard_return
        || !present(copy.status, 0x70) || !present(copy.actor_context, 0x10)
        || !matches_selected_player(image, copy.player)) {
        return std::nullopt;
    }

    const auto actor = copy.player.actor.address;
    if (copy.fallback_receiver != copy.status.address
        || value_at<std::uint64_t>(copy.status.bytes, 0x68) != copy.actor_context.address
        || value_at<std::uint64_t>(copy.actor_context.bytes, 8) != actor
        || copy.main_player_guard_receiver != actor
        || !matches_actor_guard(image + common_actor_guard_vtable, actor, copy.main_player_guard)) {
        return std::nullopt;
    }

    return match_native_water_surface_hit(token, active, copy.hit, world);
}

std::optional<ObservedPlayerWaterFallback> match_native_player_water_fallback(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativePlayerWaterFallbackCopy& copy, const NativePhysicsWorldCopy& world) noexcept
{
    constexpr std::size_t position_bytes = 3 * sizeof(float);
    const auto& hit = copy.first.hit;
    const auto& clearance = copy.clearance;
    if (!copy.invocation || copy.invocation != clearance.invocation
        || copy.invocation != copy.completion_invocation
        || clearance.query_return_rva != water_clearance_return || clearance.returned_al != 0
        || clearance.receiver != hit.query_receiver || clearance.output_packet != hit.query_output
        || !copy.first_query_input || clearance.input_packet != copy.first_query_input
        || copy.first_query_input == hit.query_output
        || copy.after_output_stores_rva != water_fallback_after_outputs || copy.returned_al != 1
        || !present(copy.position, position_bytes) || copy.position_argument != copy.position.address
        || !present(copy.success, 1) || copy.success_argument != copy.success.address || copy.success.bytes[0] != 1
        || copy.position.address > max_address - (position_bytes - 1)
        || (copy.success.address >= copy.position.address
            && copy.success.address - copy.position.address < position_bytes)) {
        return std::nullopt;
    }

    const auto first = match_native_player_water_surface_hit(token, active, copy.first, world);
    // The native XY and Z stores preserve the first packet's bits.
    if (!first || !std::ranges::equal(copy.position.bytes.first(position_bytes),
                                     hit.converted_hit.bytes.subspan(8, position_bytes))) {
        return std::nullopt;
    }
    return ObservedPlayerWaterFallback{*first, copy.position.address, copy.success.address};
}

std::optional<bool> match_native_water_correction_gate(const NativeWaterCorrectionGateCopy& copy) noexcept
{
    if (copy.predicate_return_rva != water_correction_gate_return || copy.receiver != copy.movement.address
        || !present(copy.movement, 0x68) || !present(copy.context, 0x148)
        || !present(copy.status_owner, 0xf91) || !present(copy.physics, 0x459)
        || value_at<std::uint64_t>(copy.movement.bytes, 0x60) != copy.context.address
        || value_at<std::uint64_t>(copy.context.bytes, 0xd8) != copy.status_owner.address
        || value_at<std::uint64_t>(copy.context.bytes, 0x140) != copy.physics.address) {
        return std::nullopt;
    }
    const auto status = copy.status_owner.bytes;
    if ((status[0xf90] != 0 && value_at<std::uint32_t>(status, 0xf70) != UINT32_MAX)
        || status[0x108 + 0x58] == 0) {
        return std::nullopt;
    }

    const bool permits = status[0x108 + 0x50] == 0
        && copy.physics.bytes[0x2ee] != 0 && copy.physics.bytes[0x458] == 0;
    return copy.returned_al == static_cast<std::uint8_t>(permits) ? std::optional<bool>{permits} : std::nullopt;
}

std::optional<ObservedWaterSurfaceHit> match_native_water_correction_hit(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativeWaterCorrectionHitCopy& copy, const NativePhysicsWorldCopy& world) noexcept
{
    const auto image = token.token.attachment.image_base;
    const auto& hit = copy.hit;
    if (hit.query_return_rva != water_correction_query_return
        || hit.converter_return_rva != water_correction_converter_return
        || hit.classification_return_rva != water_correction_classification_return
        || hit.query_output != hit.converter_output
        || (hit.classification != 0x38 && hit.classification != 0x39)
        || image == 0 || image > max_address - actor_session_slot - 7
        || !present(copy.enabled_flag, 1) || copy.enabled_flag.address != image + water_correction_enabled
        || copy.enabled_flag.bytes[0] == 0
        || !present(copy.gate.movement, 0x13d) || copy.gate.movement.bytes[0x13c] > 4
        || match_native_water_correction_gate(copy.gate) != true
        || !present(copy.session_slot, 8) || copy.session_slot.address != image + actor_session_slot
        || !present(copy.session, 0xe0) || !present(copy.query_owner, 0x18)
        || value_at<std::uint64_t>(copy.session_slot.bytes, 0) != copy.session.address
        || value_at<std::uint64_t>(copy.session.bytes, 0xd8) != copy.query_owner.address
        || value_at<std::uint64_t>(copy.query_owner.bytes, 0x10) != hit.query_receiver) {
        return std::nullopt;
    }

    return match_converted_water_hit(token, active, hit, world);
}

std::optional<ObservedWaterSupport> match_native_water_support(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativeWaterSupportCopy& copy, const NativePhysicsWorldCopy& world) noexcept
{
    const auto image = token.token.attachment.image_base;
    const auto& hit = copy.hit;
    if (copy.controller_return_rva != support_controller_return
        || copy.worker_return_rva != support_worker_return
        || copy.publication_return_rva != support_publication_return
        || copy.key_store_rva != support_key_store || copy.subkey_store_rva != support_subkey_store
        || hit.query_return_rva != support_query_return || hit.converter_return_rva != support_converter_return
        || hit.classification_return_rva != support_classification_return
        || image == 0 || image > max_address - support_query_slot - 7
        || !present(copy.physics, 0x459) || !present(copy.controller, 0x10) || !present(copy.query_slot, 8)
        || !present(copy.result_view, 0x10) || !present(copy.result_array, 0xc)
        || !present(copy.contact, 0x90) || !present(copy.support, 0x1d4)
        || !present(hit.converted_hit, 0x58)) {
        return std::nullopt;
    }

    const auto physics = copy.physics.bytes;
    const auto controller = copy.controller.bytes;
    const auto contact = copy.contact.bytes;
    if (copy.publication_receiver != copy.physics.address || copy.controller_receiver != copy.controller.address
        || value_at<std::uint64_t>(physics, 0) != image + actor_physics_vtable
        || value_at<std::uint64_t>(physics, 0x1b0) != copy.controller.address
        || value_at<std::uint64_t>(physics, 0x2c0) != copy.support.address || physics[0x458] != 1
        || value_at<std::uint64_t>(controller, 0) != image + support_controller_vtable
        || value_at<std::uint64_t>(controller, 8) != hit.query_receiver
        || copy.query_slot.address != image + support_query_slot
        || value_at<std::uint64_t>(copy.query_slot.bytes, 0) != hit.query_receiver
        || copy.controller_packet != copy.contact.address || copy.publication_packet != copy.contact.address
        || contact[0x84] != 0 || hit.query_output != copy.result_view.address
        || value_at<std::uint64_t>(copy.result_view.bytes, 0) != copy.result_array.address
        || value_at<std::uint64_t>(copy.result_view.bytes, 8) != 0) {
        return std::nullopt;
    }

    const auto entries = value_at<std::uint64_t>(copy.result_array.bytes, 0);
    const auto count = value_at<std::uint32_t>(copy.result_array.bytes, 8);
    const auto slot = hit.converted_hit.address;
    constexpr std::uint64_t result_stride = 0x58;
    if (entries == 0 || slot < entries || slot > max_address - (result_stride - 1)
        || (slot - entries) % result_stride != 0 || (slot - entries) / result_stride >= count) {
        return std::nullopt;
    }

    const auto body_hit = match_converted_water_hit(token, active, hit, world);
    if (!body_hit) {
        return std::nullopt;
    }

    const auto converted = hit.converted_hit.bytes;
    const auto key = value_at<std::uint64_t>(converted, 0x40);
    const auto subkey = value_at<std::uint32_t>(converted, 0x48);
    if (subkey != value_at<std::uint32_t>(hit.raw_hit.bytes, 0x70)
        || key != value_at<std::uint64_t>(contact, 0x78)
        || subkey != value_at<std::uint32_t>(contact, 0x80)
        || key != value_at<std::uint64_t>(copy.support.bytes, 0x1c0)
        || subkey != value_at<std::uint32_t>(copy.support.bytes, 0x1d0)
        || value_at<std::uint64_t>(converted, 0x50) != value_at<std::uint64_t>(contact, 0x88)
        || !std::ranges::equal(converted.subspan(8, 12), contact.subspan(0x68, 12))) {
        return std::nullopt;
    }
    return ObservedWaterSupport{*body_hit, copy.physics.address, copy.support.address, key, subkey};
}

namespace {

bool matches_movement_physics_link(NativeWaterMovementPhysicsCopy copy, CopiedNativeBytes actor,
                                   std::uint64_t image, std::uint64_t physics) noexcept
{
    return image && image <= max_address - actor_root_vtable
        && present(actor, 0x70) && present(copy.actor_component, 0x48) && present(copy.actor_root, 0x148)
        && present(copy.movement, 0x70)
        && value_at<std::uint64_t>(copy.actor_root.bytes, 0) == image + actor_root_vtable
        && value_at<std::uint64_t>(actor.bytes, 0x68) == copy.actor_component.address
        && value_at<std::uint64_t>(copy.actor_component.bytes, 0x40) == copy.actor_root.address
        && value_at<std::uint64_t>(copy.actor_root.bytes, 0xc8) == copy.movement.address
        && value_at<std::uint64_t>(copy.movement.bytes, 0x68) == actor.address
        && value_at<std::uint64_t>(copy.movement.bytes, 0x60) == copy.actor_root.address
        && value_at<std::uint64_t>(copy.actor_root.bytes, 0x140) == physics;
}

}  // namespace

std::optional<ObservedPlayerWaterSupport> match_native_player_water_support(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativePlayerWaterSupportCopy& copy, const NativePhysicsWorldCopy& world) noexcept
{
    if (copy.update_invocation == 0 || copy.publication_sequence == 0
        || copy.scheduled_return_rva != support_scheduled_return
        || copy.movement_return_rva != support_movement_return
        || copy.physics_update_return_rva != support_physics_update_return
        || copy.substep_return_rva != support_substep_return || copy.step_return_rva != support_step_return
        || !matches_selected_player(token.token.attachment.image_base, copy.player)
        || !present(copy.scheduler, 0x2a4) || copy.scheduler_receiver != copy.scheduler.address
        || !present(copy.scheduled_actor, 8) || !present(copy.actor_component, 0x1a8)
        || !present(copy.movement_owner, 0x10)) {
        return std::nullopt;
    }

    const auto actors = value_at<std::uint64_t>(copy.scheduler.bytes, 0x298);
    const auto count = value_at<std::uint32_t>(copy.scheduler.bytes, 0x2a0);
    const auto slot = copy.scheduled_actor.address;
    constexpr std::uint64_t stride = sizeof(std::uint64_t);
    const auto actor = copy.player.actor.address;
    if (actors == 0 || slot < actors || slot > max_address - (stride - 1)
        || (slot - actors) % stride != 0 || (slot - actors) / stride >= count
        || value_at<std::uint64_t>(copy.scheduled_actor.bytes, 0) != actor
        || value_at<std::uint64_t>(copy.actor_component.bytes, 0x1a0) != copy.movement_owner.address
        || copy.movement_owner_receiver != copy.movement_owner.address
        || value_at<std::uint64_t>(copy.movement_owner.bytes, 8) != actor
        || copy.movement_receiver != copy.movement.address
        || !matches_movement_physics_link({copy.actor_component, copy.actor_root, copy.movement},
                                          copy.player.actor, token.token.attachment.image_base, copy.physics_receiver)
        || copy.physics_receiver != copy.support.publication_receiver) {
        return std::nullopt;
    }

    const auto support = match_native_water_support(token, active, copy.support, world);
    if (!support) {
        return std::nullopt;
    }
    return ObservedPlayerWaterSupport{
        *support, actor, copy.player.session.address, copy.player.selected_user.address,
        copy.movement_owner_receiver, copy.movement.address, copy.actor_root.address,
        copy.update_invocation, copy.publication_sequence
    };
}

namespace {

constexpr std::size_t completed_physics_bytes = 0x459;
constexpr std::uint64_t support_record_vtable = 0x60cd660;
constexpr std::size_t support_reference_bytes = 0x18;
constexpr std::size_t support_key_offset = 0x1c0;
constexpr std::size_t support_subkey_offset = 0x1d0;
constexpr std::size_t completed_record_bytes = support_subkey_offset - support_key_offset + sizeof(std::uint32_t);

bool completed_physics_points_to(std::uint64_t image, std::span<const std::uint8_t> physics,
                                 std::uint64_t record) noexcept
{
    return value_at<std::uint64_t>(physics, 0) == image + actor_physics_vtable
        && value_at<std::int32_t>(physics, 0x10) > 0
        && value_at<std::uint64_t>(physics, 0x2c0) == record && physics[0x458] == 1;
}

bool matches_completed_support_reference(std::uint64_t image, std::span<const std::uint8_t> record) noexcept
{
    return image && image <= max_address - support_record_vtable && record.size() >= support_reference_bytes
        && value_at<std::uint64_t>(record, 0) == image + support_record_vtable
        && value_at<std::uint64_t>(record, 8) != 0 && value_at<std::int64_t>(record, 0x10) > 0;
}

bool completed_record_matches(std::span<const std::uint8_t> keys, std::uint64_t key, std::uint32_t subkey) noexcept
{
    return key != max_address && value_at<std::uint64_t>(keys, 0) == key
        && value_at<std::uint32_t>(keys, support_subkey_offset - support_key_offset) == subkey;
}

}  // namespace

bool matches_completed_native_player_water_support(
    const ObservedPlayerWaterSupport& sample, const NativeWaterSupportCompletionCopy& completion,
    const std::optional<BoundNativeWaterToken>& current, const NativeWaterMembershipCopy& active,
    const NativePhysicsWorldCopy& world) noexcept
{
    const auto& published = sample.support;
    const auto& hit = published.hit;
    if (sample.actor == 0 || sample.update_invocation == 0 || sample.publication_sequence == 0
        || completion.update_invocation != sample.update_invocation
        || completion.last_publication_sequence != sample.publication_sequence
        || !at_support_return(completion.return_rva)
        || completion.physics_receiver != published.physics || completion.physics.address != published.physics
        || !present(completion.physics, completed_physics_bytes)
        || !present(completion.support, support_key_offset + completed_record_bytes)
        || completion.support.address != published.record
        || completion.movement.movement.address != sample.movement
        || completion.movement.actor_root.address != sample.actor_root
        || !current || *current != hit.token
        || !matches_movement_physics_link(completion.movement, completion.player.actor,
                                          current->token.attachment.image_base, completion.physics_receiver)
        || completion.player.actor.address != sample.actor
        || completion.player.session.address != sample.session
        || completion.player.selected_user.address != sample.selected_user
        || !matches_selected_player(current->token.attachment.image_base, completion.player)
        || match_native_water_membership(*current, active, world) != NativeWaterMembership::active) {
        return false;
    }

    const auto physics = completion.physics.bytes;
    const auto support = completion.support.bytes;
    const auto image = current->token.attachment.image_base;
    return completed_physics_points_to(image, physics, published.record)
        && matches_completed_support_reference(image, support)
        && completed_record_matches(support.subspan(support_key_offset), published.key, published.subkey)
        && active.body.address == hit.body && value_at<std::uint32_t>(active.body.bytes, 0x50) == hit.handle
        && hit.top_shape != 0 && value_at<std::uint64_t>(active.body.bytes, 0x78) == hit.top_shape;
}

bool NativeWaterSupportTrace::movement_call(NativeWaterMovementCall call) noexcept
{
    expected_key_read_.reset();
    pending_presence_.reset();
    movement_.reset();
    movement_actor_.reset();
    if (entry_) {
        report_loss();
        return false;
    }
    if (call.rva != support_movement_call || call.stack <= support_physics_frame_bytes || !call.movement_owner) {
        return false;
    }
    movement_ = call;
    return true;
}

bool NativeWaterSupportTrace::capture_movement_actor(NativeWaterMovementGuardReturn event, std::uint64_t image,
                                                     NativeRangeReader read, void* context) noexcept
{
    if (!movement_ || event.stack != movement_->stack - support_physics_frame_bytes) {
        return false;
    }
    constexpr std::uint64_t guard_offset = 0x1b0;
    constexpr std::uint64_t component_owner_offset = 0x1a0;
    constexpr auto word = sizeof(std::uint64_t);
    if (movement_actor_ || entry_ || event.rva != support_movement_guard_return || !image || !event.physics
        || !event.movement || event.movement > max_address - 0x6f || event.actor_slot != event.movement + 0x68
        || event.stack > max_address - guard_offset - (word - 1) || event.guard != event.stack + guard_offset
        || !matches_stack_return(image, event.stack + support_physics_frame_bytes - word,
                                 {support_movement_return}, read, context)) {
        report_loss();
        return false;
    }

    std::array<std::uint8_t, word> pointer{};
    if (read(context, event.actor_slot, pointer) != pointer.size()) {
        report_loss();
        return false;
    }
    const auto actor = value_at<std::uint64_t>(pointer, 0);
    std::array<std::uint8_t, 0x70> header{};
    if (!actor || actor > max_address - (header.size() - 1)
        || read(context, actor, header) != header.size() || !has_client_actor_vtable({actor, header}, image)) {
        report_loss();
        return false;
    }
    const auto lock = value_at<std::uint64_t>(header, 8);
    const auto component = value_at<std::uint64_t>(header, 0x68);
    if (!lock || !component || component > max_address - component_owner_offset - (word - 1)
        || read(context, event.guard, pointer) != pointer.size() || value_at<std::uint64_t>(pointer, 0) != lock
        || read(context, component + component_owner_offset, pointer) != pointer.size()
        || value_at<std::uint64_t>(pointer, 0) != movement_->movement_owner) {
        report_loss();
        return false;
    }
    movement_actor_ = MovementActor{actor, event.movement, event.physics};
    return true;
}

bool NativeWaterSupportTrace::begin(NativeWaterPhysicsBoundary entry) noexcept
{
    expected_key_read_.reset();
    pending_presence_.reset();
    if (entry_) {
        report_loss();
        return false;
    }
    if (entry.rva != support_physics_update_call || entry.stack == 0 || entry.physics == 0
        || stamp_.update == max_address) {
        movement_.reset();
        movement_actor_.reset();
        return false;
    }
    if (movement_ && entry.stack != movement_->stack - support_physics_frame_bytes) {
        movement_.reset();
        movement_actor_.reset();
    }
    if (movement_actor_ && entry.physics != movement_actor_->physics) {
        report_loss();
        return false;
    }
    entry_ = entry;
    ++stamp_.update;
    stamp_.sequence = 0;
    lost_ = false;
    return true;
}

namespace {

constexpr std::uint64_t physics_update_frame = 0x7f8;
constexpr std::uint64_t support_substep_frame = 0xe58;
constexpr std::uint64_t support_step_frame = 0x338;
constexpr std::uint64_t contact_call_distance = physics_update_frame + support_substep_frame + support_step_frame + 24;
constexpr std::uint64_t hit_worker_frame = 0xd68;
constexpr std::uint64_t controller_script_frame = 0x38;
constexpr std::uint64_t controller_dispatch_frame = 0x78;
constexpr std::uint64_t hit_call_distance = hit_worker_frame + controller_script_frame + controller_dispatch_frame + 24;
constexpr std::uint64_t contact_packet_offset = 0x1c0;

}  // namespace

bool NativeWaterSupportTrace::contact_call(NativeWaterContactCall call, std::uint64_t image,
                                           NativeRangeReader read, void* context) noexcept
{
    contact_.reset();
    if (!entry_ || lost_ || call.rva != support_contact_call || call.physics != entry_->physics
        || !call.stack || entry_->stack <= contact_call_distance || call.stack != entry_->stack - contact_call_distance
        || call.stack > max_address - contact_packet_offset || call.packet != call.stack + contact_packet_offset
        || !matches_stack_return(image, call.stack + support_step_frame, {support_step_return}, read, context)
        || !matches_stack_return(image, entry_->stack - physics_update_frame - 16, {support_substep_return}, read, context)
        || !matches_stack_return(image, entry_->stack - 8, {support_physics_update_return}, read, context)) {
        return false;
    }
    contact_ = PendingContact{call, std::nullopt};
    return true;
}

bool NativeWaterSupportTrace::capture_selected_hit(NativeWaterSelectedHit event, std::uint64_t image,
                                                   NativeRangeReader read, void* context) noexcept
{
    if (!contact_ || event.rva != support_selected_hit || !event.stack || contact_->call.stack <= hit_call_distance
        || event.stack != contact_->call.stack - hit_call_distance) {
        return false;
    }

    // Every visit to this site in the same worker replaces the prior winner.
    contact_->hit.reset();
    if (!read || event.packet != contact_->call.packet
        || !matches_stack_return(image, event.stack + hit_worker_frame, {0x1311831}, read, context)
        || !matches_stack_return(image, event.stack + hit_worker_frame + controller_script_frame + 8,
                                 {0x398809d}, read, context)
        || !matches_stack_return(image, contact_->call.stack - 8, {0x397f0e0}, read, context)) {
        return false;
    }
    constexpr std::uint64_t result_stride = 0x58;
    constexpr std::uint64_t array_descriptor = 0x170;
    constexpr std::uint64_t key_offset = 0x40;
    std::array<std::uint8_t, 12> descriptor{};
    if (!event.entries || event.entry_offset % result_stride != 0
        || event.entries > max_address - (result_stride - 1)
        || event.entry_offset > max_address - (result_stride - 1) - event.entries
        || read(context, event.stack + array_descriptor, descriptor) != descriptor.size()
        || value_at<std::uint64_t>(descriptor, 0) != event.entries
        || event.entry_offset / result_stride >= value_at<std::uint32_t>(descriptor, 8)) {
        return false;
    }
    std::array<std::uint8_t, 12> key_pair{};
    if (read(context, event.entries + event.entry_offset + key_offset, key_pair) != key_pair.size()) {
        return false;
    }
    const auto key = value_at<std::uint64_t>(key_pair, 0);
    if (key == max_address || value_at<std::uint32_t>(key_pair, 8) != event.subkey) {
        return false;
    }
    contact_->hit = ContactKey{key, event.subkey};
    return true;
}

std::optional<WaterSupportPublicationStamp> NativeWaterSupportTrace::publisher(
    NativeWaterPublisherEntry event) noexcept
{
    expected_key_read_.reset();
    pending_presence_.reset();
    const auto contact = std::exchange(contact_, std::nullopt);
    published_contact_.reset();
    stored_contact_.reset();
    if (!entry_ || lost_) {
        return std::nullopt;
    }
    if (event.entry.rva != support_publisher_entry || event.entry.physics != entry_->physics
        || event.entry.stack == 0 || event.entry.stack >= entry_->stack || event.packet == 0
        || std::ranges::find(support_publisher_callers, event.caller_return_rva) == support_publisher_callers.end()
        || stamp_.sequence == max_address) {
        report_loss();
        return std::nullopt;
    }

    ++stamp_.sequence;
    sample_.reset();
    support_publisher_.reset();
    pending_key_.reset();
    if (event.caller_return_rva != support_publication_return) {
        return std::nullopt;
    }
    support_publisher_ = event;
    if (contact && contact->call.packet == event.packet && contact->call.stack - 8 == event.entry.stack) {
        published_contact_ = contact->hit;
    }
    return stamp_;
}

namespace {

bool matches_support_publisher_frame(const NativeWaterPublisherEntry& publisher,
                                     const NativeWaterPhysicsBoundary& boundary,
                                     std::uint64_t packet) noexcept
{
    return publisher.entry.stack > support_publisher_frame_bytes
        && boundary.stack == publisher.entry.stack - support_publisher_frame_bytes
        && boundary.physics == publisher.entry.physics && packet == publisher.packet;
}

}  // namespace

bool NativeWaterSupportTrace::capture_key(NativeWaterSupportStoreResult key) noexcept
{
    if (!support_publisher_) {
        return false;
    }
    if (pending_key_ || key.boundary.rva != support_after_key_store
        || !matches_support_publisher_frame(*support_publisher_, key.boundary, key.packet)
        || key.record_register <= 0x1c0 || key.record_register > max_address - 0x13
        || key.value == max_address) {
        report_loss();
        return false;
    }
    pending_key_ = key;
    return true;
}

std::optional<NativeWaterSupportStores> NativeWaterSupportTrace::capture_subkey(
    NativeWaterSupportStoreResult subkey) noexcept
{
    const auto key = std::exchange(pending_key_, std::nullopt);
    const auto hit = std::exchange(published_contact_, std::nullopt);
    if (!support_publisher_) {
        return std::nullopt;
    }
    if (!key) {
        support_publisher_.reset();
        return std::nullopt;
    }
    if (subkey.boundary.rva != support_after_subkey_store
        || !matches_support_publisher_frame(*support_publisher_, subkey.boundary, subkey.packet)
        || subkey.record_register != key->record_register - 0x1c0
        || subkey.value > std::numeric_limits<std::uint32_t>::max()) {
        report_loss();
        return std::nullopt;
    }

    const auto value = static_cast<std::uint32_t>(subkey.value);
    const bool selected_hit_matched = hit && hit->key == key->value && hit->subkey == value;
    if (selected_hit_matched) {
        stored_contact_ = ObservedNativeWaterSupportPublication{stamp_, subkey.record_register, key->value, value};
    }
    return NativeWaterSupportStores{*key, subkey, selected_hit_matched};
}

bool NativeWaterSupportTrace::observe(WaterSupportPublicationStamp stamp, const BoundNativeWaterToken& token,
                                     const NativeWaterMembershipCopy& active, NativePlayerWaterSupportCopy copy,
                                     const NativeWaterSupportStores& stores,
                                     const NativePhysicsWorldCopy& world) noexcept
{
    if (!entry_ || lost_ || stamp != stamp_ || !support_publisher_) {
        return false;
    }
    const auto publisher = *std::exchange(support_publisher_, std::nullopt);
    pending_key_.reset();
    if (copy.support.publication_packet != publisher.packet || copy.physics_receiver != entry_->physics
        || stores.key.boundary.rva != support_after_key_store
        || !matches_support_publisher_frame(publisher, stores.key.boundary, stores.key.packet)
        || stores.subkey.boundary.rva != support_after_subkey_store
        || !matches_support_publisher_frame(publisher, stores.subkey.boundary, stores.subkey.packet)) {
        return false;
    }

    copy.update_invocation = stamp_.update;
    copy.publication_sequence = stamp_.sequence;
    auto sample = match_native_player_water_support(token, active, copy, world);
    if (!sample || (movement_actor_ && (movement_actor_->actor != sample->actor
        || movement_actor_->movement != copy.movement_receiver || movement_actor_->physics != sample->support.physics))) {
        return false;
    }
    const auto& published = sample->support;
    if (published.record > max_address - 0x1d3 || stores.key.record_register != published.record + 0x1c0
        || stores.subkey.record_register != published.record || stores.key.value != published.key
        || stores.subkey.value != published.subkey) {
        return false;
    }
    sample->movement_actor_verified = movement_actor_.has_value();
    sample_ = sample;
    return true;
}

void NativeWaterSupportTrace::expect_primary_key(
    const NativeWaterMovementCall& movement, std::uint64_t physics, std::uint64_t record,
    std::uint64_t key, std::uint64_t guarded_actor, std::optional<ObservedPlayerWaterSupport> support,
    std::optional<ObservedNativeWaterSupportPublication> publication) noexcept
{
    expected_key_read_ = PendingPrimaryKey{{
        support_primary_key_read, support_consumer_return, movement.stack - support_consumer_frame_bytes,
        movement.movement_owner, physics, record, key
    }, support, guarded_actor, false, false, publication};
}

std::optional<NativeWaterSupportTrace::ReturnedSupport> NativeWaterSupportTrace::finish_physics_update(
    NativeWaterPhysicsBoundary boundary) noexcept
{
    if (!entry_) {
        return std::nullopt;
    }
    if (!at_support_return(boundary.rva) || boundary.stack != entry_->stack
        || boundary.physics != entry_->physics) {
        report_loss();
        return std::nullopt;
    }

    entry_.reset();
    support_publisher_.reset();
    pending_key_.reset();
    contact_.reset();
    published_contact_.reset();
    const auto stored = std::exchange(stored_contact_, std::nullopt);
    const auto movement_actor = std::exchange(movement_actor_, std::nullopt);
    ReturnedSupport returned{std::exchange(movement_, std::nullopt), std::exchange(sample_, std::nullopt), {}};
    if (lost_) {
        return std::nullopt;
    }
    if (returned.movement && movement_actor && stored && stored->stamp == stamp_
        && movement_actor->physics == boundary.physics) {
        returned.contact = stored;
        expect_primary_key(*returned.movement, boundary.physics, stored->record, stored->key,
                           movement_actor->actor, std::nullopt, stored);
    }
    return returned;
}

void NativeWaterSupportTrace::complete_without_copies(NativeWaterPhysicsBoundary boundary) noexcept
{
    finish_physics_update(boundary);
}

bool NativeWaterSupportTrace::complete_observed_record(NativeWaterPhysicsBoundary boundary, std::uint64_t image,
                                                      NativeRangeReader read, void* context) noexcept
{
    const auto returned = finish_physics_update(boundary);
    if (!returned || !returned->contact) {
        return false;
    }

    const auto& contact = *returned->contact;
    std::array<std::uint8_t, completed_physics_bytes> physics{};
    // The caller already owns these ranges. A positive count confirms the
    // copied record header, but cannot acquire or extend its lifetime.
    std::array<std::uint8_t, support_reference_bytes> header{};
    std::array<std::uint8_t, completed_record_bytes> keys{};
    if (!read || !image || image > max_address - actor_physics_vtable
        || boundary.physics > max_address - (physics.size() - 1)
        || contact.record > max_address - support_key_offset - (keys.size() - 1)
        || read(context, boundary.physics, physics) != physics.size()
        || !completed_physics_points_to(image, physics, contact.record)
        || read(context, contact.record, header) != header.size()
        || !matches_completed_support_reference(image, header)
        || read(context, contact.record + support_key_offset, keys) != keys.size()
        || !completed_record_matches(keys, contact.key, contact.subkey)) {
        expected_key_read_.reset();
        return false;
    }
    expected_key_read_->completed_record_verified = true;
    return true;
}

std::optional<ObservedPlayerWaterSupport> NativeWaterSupportTrace::complete(
    NativeWaterPhysicsBoundary boundary, CopiedNativeBytes physics, CopiedNativeBytes support,
    NativeWaterMovementPhysicsCopy movement, const NativeSelectedPlayerCopy& player,
    const std::optional<BoundNativeWaterToken>& current,
    const NativeWaterMembershipCopy& active, const NativePhysicsWorldCopy& world) noexcept
{
    const auto returned = finish_physics_update(boundary);
    const NativeWaterSupportCompletionCopy completion{
        stamp_.update, stamp_.sequence, boundary.rva, boundary.physics, physics, support, movement, player
    };
    if (!returned || !returned->sample
        || !matches_completed_native_player_water_support(*returned->sample, completion, current, active, world)) {
        if (expected_key_read_) {
            expected_key_read_->publication.reset();
        }
        return std::nullopt;
    }
    const auto& sample = *returned->sample;
    if (returned->movement && returned->movement->movement_owner == sample.movement_owner) {
        const auto& published = sample.support;
        auto native_publication = returned->contact;
        if (native_publication && (native_publication->record != published.record
            || native_publication->key != published.key || native_publication->subkey != published.subkey)) {
            native_publication.reset();
        }
        expect_primary_key(*returned->movement, published.physics, published.record, published.key,
                           sample.movement_actor_verified ? sample.actor : 0, sample, native_publication);
    }
    return sample;
}

bool NativeWaterSupportTrace::capture_primary_key_load(NativeWaterPrimaryKeyLoad load) noexcept
{
    if (!expected_key_read_) {
        return false;
    }
    const auto& expected = expected_key_read_->expected;
    if (expected_key_read_->loaded_primary || load.rva != support_primary_key_load || load.stack != expected.stack
        || load.movement_owner != expected.movement_owner || load.physics != expected.physics
        || load.record != expected.record) {
        expected_key_read_.reset();
        return false;
    }
    expected_key_read_->loaded_primary = true;
    return true;
}

bool NativeWaterSupportTrace::confirm_primary_key(NativeWaterPrimaryKeyRead read) noexcept
{
    pending_presence_.reset();
    const auto pending = std::exchange(expected_key_read_, std::nullopt);
    if (!pending) {
        return false;
    }
    const auto& expected = pending->expected;
    const bool dispatch = read.rva == support_primary_key_dispatch && pending->loaded_primary;
    if ((!dispatch && read.rva != expected.rva) || read.caller_return_rva != expected.caller_return_rva
        || read.stack != expected.stack || read.movement_owner != expected.movement_owner
        || read.physics != expected.physics || read.record != expected.record || read.key != expected.key) {
        return false;
    }
    if (dispatch && read.stack > presence_concrete_frame) {
        pending_presence_ = PendingSupportPresence{
            pending->support, read.stack, read.key, pending->guarded_actor, 0, 0, std::nullopt,
            pending->completed_record_verified, pending->publication
        };
    }
    return true;
}

bool NativeWaterSupportTrace::capture_presence_entry(
    NativeWaterSupportPresenceEntry entry, std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    if (!pending_presence_ || entry.stack != pending_presence_->consumer_stack - presence_concrete_frame) {
        return false;
    }
    auto& pending = *pending_presence_;
    if (pending.support) {
        const auto& token = pending.support->support.hit.token;
        if (token.token.attachment.image_base != image || token.world > max_address - 0x20
            || entry.receiver != token.world + 0x20) {
            pending_presence_.reset();
            return false;
        }
    }
    if (pending.receiver || entry.rva != support_presence_entry || !image || entry.receiver <= 0x20
        || entry.key != pending.key) {
        pending_presence_.reset();
        return false;
    }

    if (!matches_stack_return(image, entry.stack + 0x28,
                              {presence_default_return, presence_alternate_return, presence_guarded_return}, read, context)
        || !matches_stack_return(image, entry.stack + 0x188, {presence_proxy_caller_return}, read, context)
        || !matches_stack_return(image, entry.stack + 0x1d8, {presence_wrapper_caller_return}, read, context)
        || !matches_stack_return(image, entry.stack + 0x218, {presence_consumer_return}, read, context)) {
        pending_presence_.reset();
        return false;
    }
    pending.image = image;
    pending.receiver = entry.receiver;
    return true;
}

bool NativeWaterSupportTrace::capture_presence_row(NativeWaterSupportPresenceRow row) noexcept
{
    if (!pending_presence_ || !pending_presence_->receiver
        || row.stack != pending_presence_->consumer_stack - presence_concrete_frame) {
        return false;
    }
    auto& pending = *pending_presence_;
    const auto index = row.handle & world_body_index_mask;
    const auto offset = (index % world_bodies_per_page) * world_body_stride;
    if (pending.row || row.rva != support_presence_row || row.receiver != pending.receiver
        || index == world_body_index_mask || row.row_offset != offset
        || ((pending.key & direct_token_bit) && static_cast<std::uint32_t>(pending.key) != row.handle)
        || row.page == 0 || row.page > max_address - offset - 0x54) {
        pending_presence_.reset();
        return false;
    }
    const auto body = row.page + offset;
    if (pending.support) {
        const auto& hit = pending.support->support.hit;
        if (row.handle != hit.handle || body != hit.body) {
            pending_presence_.reset();
            return false;
        }
    }
    pending.row = ObservedNativeWaterRow{body, row.handle};
    return true;
}

std::optional<ObservedNativeWaterSupportPresence> NativeWaterSupportTrace::capture_presence_return(
    NativeWaterSupportPresenceReturn result, const std::optional<BoundNativeWaterToken>& current,
    NativeRangeReader read, void* context) noexcept
{
    if (!pending_presence_ || result.stack != pending_presence_->consumer_stack - presence_proxy_frame) {
        return std::nullopt;
    }
    const auto pending = *std::exchange(pending_presence_, std::nullopt);
    const bool present = result.al == 1;
    if (!pending.receiver || result.rva != support_presence_return || result.al > 1
        || (present && !pending.row)
        || (pending.support && (!current || *current != pending.support->support.hit.token))
        || !matches_stack_return(pending.image, result.stack + 0x158, {presence_proxy_caller_return}, read, context)) {
        return std::nullopt;
    }
    return ObservedNativeWaterSupportPresence{
        pending.support, pending.guarded_actor, pending.receiver, pending.key, present ? pending.row : std::nullopt,
        present, pending.completed_record_verified, present ? pending.publication : std::nullopt
    };
}

void NativeWaterSupportTrace::report_loss() noexcept
{
    lost_ = true;
    movement_.reset();
    movement_actor_.reset();
    expected_key_read_.reset();
    pending_presence_.reset();
    sample_.reset();
    support_publisher_.reset();
    pending_key_.reset();
    contact_.reset();
    published_contact_.reset();
    stored_contact_.reset();
}

void NativeWaterSupportTrace::end_scheduler_call() noexcept
{
    report_loss();
    entry_.reset();
}

std::optional<std::uint8_t> match_native_actor_physics_mode_write(
    const NativeActorPhysicsModeWriteCopy& copy) noexcept
{
    if (copy.image_base == 0 || copy.image_base > max_address - actor_physics_vtable
        || std::ranges::find(actor_movement_update_returns, copy.update_return_rva)
            == actor_movement_update_returns.end()
        || copy.selector_return_rva != actor_physics_mode_selector_return
        || copy.setter_return_rva != actor_physics_mode_setter_return || copy.store_rva != physics_mode_store
        || !present(copy.actor, 0x70) || !present(copy.actor_component, 0x48)
        || !present(copy.actor_root, 0xd0) || !present(copy.movement, 0x3ae)
        || !present(copy.context, 0x148) || !present(copy.physics_before, physics_mode_offset + 1)
        || !present(copy.physics_after, physics_mode_offset + 1)) {
        return std::nullopt;
    }

    const auto physics_vtable = copy.image_base + actor_physics_vtable;
    if (!has_client_actor_vtable(copy.actor, copy.image_base)
        || value_at<std::uint64_t>(copy.actor.bytes, 0x68) != copy.actor_component.address
        || value_at<std::uint64_t>(copy.actor_component.bytes, 0x40) != copy.actor_root.address
        || value_at<std::uint64_t>(copy.actor_root.bytes, 0xc8) != copy.movement.address
        || copy.selector_receiver != copy.movement.address
        || value_at<std::uint64_t>(copy.movement.bytes, 0x60) != copy.context.address
        || value_at<std::uint64_t>(copy.context.bytes, 0x140) != copy.setter_receiver
        || copy.setter_receiver != copy.physics_before.address || copy.setter_receiver != copy.physics_after.address
        || value_at<std::uint64_t>(copy.physics_before.bytes, 0) != physics_vtable
        || value_at<std::uint64_t>(copy.physics_after.bytes, 0) != physics_vtable) {
        return std::nullopt;
    }

    const auto mode = copy.selector_mode;
    // Only the early override returns 2. Other paths return 0 or 1.
    if (mode > 2 || (copy.movement.bytes[0x3ad] != 0) != (mode == 2)
        || copy.setter_mode != mode || copy.physics_before.bytes[physics_mode_offset] == mode
        || copy.physics_after.bytes[physics_mode_offset] != mode) {
        return std::nullopt;
    }
    return mode;
}

std::optional<std::uint8_t> match_native_actor_swimability_cache(
    const NativeActorSwimabilityCacheCopy& copy) noexcept
{
    if (copy.image_base == 0 || copy.image_base > max_address - swimability_condition_vtable
        || copy.query_gate_return_rva != swimability_query_gate_return || copy.query_gate_al != 0
        || copy.actor_virtual_return_rva != swimability_actor_virtual_return
        || !present(copy.condition, 8) || !present(copy.actor, 0x70)
        || !present(copy.actor_component, 0x48) || !present(copy.actor_root, 0xe0)
        || !present(copy.status_owner, actor_water_status + 0x5a)) {
        return std::nullopt;
    }

    if (value_at<std::uint64_t>(copy.condition.bytes, 0) != copy.image_base + swimability_condition_vtable
        || !has_client_actor_vtable(copy.actor, copy.image_base)
        || copy.actor_virtual_receiver != copy.actor.address
        || value_at<std::uint64_t>(copy.actor.bytes, 0x68) != copy.actor_component.address
        || value_at<std::uint64_t>(copy.actor_component.bytes, 0x40) != copy.actor_root.address
        || value_at<std::uint64_t>(copy.actor_root.bytes, 0xd8) != copy.status_owner.address
        || copy.query_gate_receiver != copy.status_owner.address) {
        return std::nullopt;
    }

    const auto status = copy.status_owner.bytes.subspan(actor_water_status);
    if (status[0x58] == 0) {
        return std::nullopt; // The native path rebuilds the local copy.
    }

    std::uint8_t expected = 2;
    if (status[0x59] != 0) {
        expected = static_cast<std::uint8_t>(status[0x52] == 0);
    }
    if (copy.actor_result != expected || copy.condition_result != expected) {
        return std::nullopt;
    }
    return expected;
}

std::optional<ObservedPlayerWaterStateWrite> match_native_player_water_state_write(
    const NativePlayerWaterStateWriteCopy& copy) noexcept
{
    if (copy.update_invocation == 0 || copy.image_base == 0
        || copy.selected_actor_return_rva != water_state_selected_actor_return || copy.selected_actor_al != 1
        || copy.status_read_rva != water_state_status_read || copy.water_test_return_rva != water_state_test_return
        || copy.state_store_rva != water_state_store
        || !present(copy.actor, 0xa8) || !present(copy.actor_component, 0x48)
        || !present(copy.actor_root, 0xe0) || !present(copy.selected_user, 0xd8)
        || !present(copy.status_before, water_state_offset + 1)
        || !present(copy.status_after, water_state_offset + 1)) {
        return std::nullopt;
    }

    if (!has_client_actor_vtable(copy.actor, copy.image_base) || copy.actor.bytes[0x94] == 0
        || copy.selected_actor_receiver != copy.actor.address || copy.water_test_actor != copy.actor.address
        || value_at<std::uint64_t>(copy.actor.bytes, 0xa0) != copy.selected_user.address
        || value_at<std::uint64_t>(copy.selected_user.bytes, 0xd0) != copy.actor.address
        || value_at<std::uint64_t>(copy.actor.bytes, 0x68) != copy.actor_component.address
        || value_at<std::uint64_t>(copy.actor_component.bytes, 0x40) != copy.actor_root.address
        || value_at<std::uint64_t>(copy.actor_root.bytes, 0xd8) != copy.water_test_receiver
        || copy.status_before.address != copy.water_test_receiver || copy.status_after.address != copy.water_test_receiver) {
        return std::nullopt;
    }

    const auto previous = copy.status_before.bytes[water_state_offset];
    const bool current = copy.status_before.bytes[actor_water_status + 0x52] != 0;
    if (previous > 1 || copy.water_test_al != static_cast<std::uint8_t>(current)
        || copy.status_after.bytes[water_state_offset] != copy.water_test_al) {
        return std::nullopt;
    }
    return ObservedPlayerWaterStateWrite{previous != 0, current};
}

std::optional<ObservedPlayerWaterStatusPublication> match_native_player_water_status_publication(
    const NativePlayerWaterStateWriteCopy& earlier, const NativePlayerWaterStatusPublicationCopy& copy) noexcept
{
    if (copy.update_invocation != earlier.update_invocation
        || copy.build_return_rva != water_status_build_return
        || copy.state_update_return_rva != water_status_update_return
        || copy.worker_return_rva != water_status_worker_return
        || copy.guard_return_rva != water_status_guard_return || copy.after_copy_rva != water_status_after_copy
        || !present(copy.owner, 0x10) || copy.owner.address != earlier.water_test_receiver
        || copy.receiver != copy.owner.address
        || copy.receiver > max_address - actor_water_working_status - (actor_water_status_bytes - 1)
        || value_at<std::uint64_t>(copy.owner.bytes, 8) != earlier.actor.address
        || !present(copy.working_record, actor_water_status_bytes)
        || !present(copy.published_record, actor_water_status_bytes)
        || copy.working_record.address != copy.receiver + actor_water_working_status
        || copy.published_record.address != copy.receiver + actor_water_status
        || !std::ranges::equal(copy.working_record.bytes.first(actor_water_status_bytes),
                              copy.published_record.bytes.first(actor_water_status_bytes))) {
        return std::nullopt;
    }

    const auto write = match_native_player_water_state_write(earlier);
    if (!write || earlier.status_before.bytes[actor_water_status + 0x52]
            != earlier.status_after.bytes[actor_water_status + 0x52]) {
        return std::nullopt;
    }
    return ObservedPlayerWaterStatusPublication{*write, copy.published_record.bytes[0x52] != 0};
}

std::optional<ObservedNavigationTileRead> match_native_navigation_tile_read(
    const NativeNavigationTileReadCopy& copy) noexcept
{
    if (copy.lookup_return_rva != navigation_tile_return || copy.sample_call_rva != navigation_tile_sample_call
        || copy.image_base == 0 || copy.image_base > max_address - navigation_level_vtable
        || copy.level_generation == 0 || !present(copy.level, 0x1a4)
        || copy.level.address > max_address - 0x1a3 || copy.lookup_receiver != copy.level.address
        || value_at<std::uint64_t>(copy.level.bytes, 0) != copy.image_base + navigation_level_vtable
        || copy.level.bytes[0x15] != 0 || !present(copy.tile, 0xa8)
        || copy.tile.address > max_address - 0xa7 || copy.lookup_result != copy.tile.address
        || copy.sample_receiver != copy.tile.address
        || value_at<std::uint64_t>(copy.tile.bytes, 0xa0) != copy.level.address) {
        return std::nullopt;
    }

    const auto count = value_at<std::uint32_t>(copy.level.bytes, 0x1a0);
    const auto table = value_at<std::uint64_t>(copy.level.bytes, 0x198);
    const auto slot_offset = static_cast<std::uint64_t>(copy.lookup_index) * sizeof(std::uint64_t);
    if (copy.lookup_index >= count || table == 0 || table > max_address - slot_offset - 7
        || !present(copy.tile_slot, 8) || copy.tile_slot.address != table + slot_offset
        || value_at<std::uint64_t>(copy.tile_slot.bytes, 0) != copy.tile.address) {
        return std::nullopt;
    }

    for (std::size_t axis = 0; axis < copy.coordinates.size(); ++axis) {
        const auto offset = axis * sizeof(std::int32_t);
        const auto coordinate = copy.coordinates[axis];
        if (coordinate < value_at<std::int32_t>(copy.level.bytes, 0x170 + offset)
            || coordinate > value_at<std::int32_t>(copy.level.bytes, 0x17c + offset)
            || coordinate != value_at<std::int32_t>(copy.tile.bytes, 0x90 + offset)) {
            return std::nullopt;
        }
    }
    return ObservedNavigationTileRead{copy.image_base, copy.level.address, copy.level_generation,
                                      copy.tile.address, copy.coordinates};
}

bool matches_native_navigation_cache_refresh(const ObservedNavigationTileRead& tile,
                                             const NativeNavigationCacheRefreshCopy& copy) noexcept
{
    const auto& generation = copy.generation;
    const auto sample_size = copy.returned.size();
    if (!matches_navigation_generation(tile.image_base, generation)
        || generation.level_argument != tile.level || !present(copy.generated, sample_size)
        || generation.sample.address != copy.generated.address
        || copy.write_sample_argument != copy.generated.address
        || !std::ranges::equal(generation.sample.bytes.first(sample_size),
                               copy.generated.bytes.first(sample_size))) {
        return false;
    }

    if (copy.miss.return_rva != navigation_cache_miss_return || copy.miss.result != 0
        || copy.write.return_rva != navigation_cache_write_return || copy.write.result != copy.cell.address
        || copy.read.return_rva != navigation_cache_read_return || copy.read.result != 1
        || tile.level_generation == 0 || copy.level_generation != tile.level_generation
        || !present(copy.level, 0x150) || copy.level.address != tile.level || copy.level.bytes[0x15] != 0
        || !present(copy.tile, 0xb0) || copy.tile.address != tile.tile
        || value_at<std::array<std::int32_t, 3>>(copy.tile.bytes, 0x90) != tile.coordinates
        || value_at<std::uint64_t>(copy.tile.bytes, 0xa0) != tile.level
        || !present(copy.geometry, 0x38)
        || value_at<std::uint64_t>(copy.level.bytes, 0x148) != copy.geometry.address
        || !present(copy.block, 0x2a) || value_at<std::uint64_t>(copy.block.bytes, 0x10) != tile.tile
        || copy.block.bytes[0x28] != 0 || copy.block.bytes[0x29] != 0
        || !present(copy.coordinates, 3) || !present(copy.cell, sample_size)) {
        return false;
    }

    const auto same_cell = [&](const NativeNavigationCacheCall& call) {
        return call.receiver == copy.block.address && call.coordinate_argument == copy.coordinates.address;
    };
    if (!same_cell(copy.miss) || !same_cell(copy.write) || !same_cell(copy.read)) {
        return false;
    }

    const auto side = value_at<std::uint32_t>(copy.geometry.bytes, 0x14);
    const auto blocks_per_axis = value_at<std::uint32_t>(copy.geometry.bytes, 0x18);
    if (side == 0 || side > 256 || blocks_per_axis == 0 || blocks_per_axis > 256) {
        return false;
    }
    std::uint32_t block_index = 0;
    std::uint32_t cell_index = 0;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const auto coordinate = static_cast<std::uint32_t>(copy.coordinates.bytes[axis]);
        const auto block_coordinate = coordinate / side;
        const auto origin = copy.block.bytes[0x1c + axis];
        if (block_coordinate >= blocks_per_axis || coordinate < origin || coordinate - origin >= side) {
            return false;
        }
        block_index = block_index * blocks_per_axis + block_coordinate;
        cell_index = cell_index * side + coordinate - origin;
    }

    const auto block_table = value_at<std::uint64_t>(copy.tile.bytes, 0xa8);
    const auto cell_table = value_at<std::uint64_t>(copy.block.bytes, 0);
    const auto block_offset = static_cast<std::uint64_t>(block_index) * 0x30;
    const auto cell_offset = static_cast<std::uint64_t>(cell_index) * sample_size;
    if (block_index >= value_at<std::uint32_t>(copy.geometry.bytes, 0x30)
        || cell_index >= value_at<std::uint32_t>(copy.geometry.bytes, 0x34)
        || block_table == 0 || block_table > max_address - block_offset - 0x29
        || cell_table == 0 || cell_table > max_address - cell_offset - (sample_size - 1)
        || copy.block.address != block_table + block_offset || copy.cell.address != cell_table + cell_offset) {
        return false;
    }

    // The writer replaces the nine samples and merges the classification flags.
    constexpr std::size_t sample_count = 9;
    const auto flags = copy.cell.bytes[sample_count];
    const auto generated_flags = copy.generated.bytes[sample_count];
    return (generated_flags & 0x7f) != 0 && (flags & generated_flags) == generated_flags
        && std::ranges::equal(copy.cell.bytes.first(sample_count), copy.generated.bytes.first(sample_count))
        && std::ranges::equal(copy.cell.bytes.first(sample_size), copy.returned);
}

bool matches_native_navigation_cache_reset(const ObservedNavigationTileRead& tile,
                                           const NativeNavigationCacheResetCopy& reset,
                                           const NativeNavigationCacheRefreshCopy& refresh) noexcept
{
    constexpr std::size_t sample_count = 9;
    constexpr std::array<std::uint8_t, 11> empty_sample{
        0xfe, 0xfe, 0xfe, 0xfe, 0xfe, 0xfe, 0xfe, 0xfe, 0xfe, 0, 0
    };
    if (reset.clear.return_rva != navigation_cache_single_clear_return || reset.clear.result != 1
        || reset.level != tile.level || reset.tile != tile.tile || reset.level_generation != tile.level_generation
        || reset.clear.receiver != refresh.block.address || reset.clear.coordinate_argument != reset.coordinates.address
        || !present(reset.coordinates, 3) || !matches_native_navigation_cache_refresh(tile, refresh)
        || !std::ranges::equal(reset.coordinates.bytes.first(3), refresh.coordinates.bytes.first(3))) {
        return false;
    }

    const auto same_retained_cell = [&](const NativeNavigationCacheResetSnapshot& snapshot) {
        return present(snapshot.block, 0x2a) && snapshot.block.address == refresh.block.address
            && present(snapshot.cell, empty_sample.size()) && snapshot.cell.address == refresh.cell.address
            && std::ranges::equal(snapshot.block.bytes.first(0x18), refresh.block.bytes.first(0x18))
            && value_at<std::uint64_t>(snapshot.block.bytes, 8) == 0
            && std::ranges::equal(snapshot.block.bytes.subspan(0x1c, 3), refresh.block.bytes.subspan(0x1c, 3))
            && snapshot.block.bytes[0x28] == 0;
    };
    if (!same_retained_cell(reset.before) || !same_retained_cell(reset.after)) {
        return false;
    }

    const auto before_flags = reset.before.cell.bytes[sample_count];
    const auto after_block_count = value_at<std::uint32_t>(reset.after.block.bytes, 0x18);
    const auto lost_one = [](std::uint32_t before, std::uint32_t after) {
        return before != 0 && before - 1 == after;
    };
    return before_flags != 0 && (!reset.require_flag_0x40 || (before_flags & 0x40) != 0)
        && reset.after.block.bytes[0x29] == 0 && after_block_count != 0
        && lost_one(value_at<std::uint32_t>(reset.before.block.bytes, 0x18), after_block_count)
        && lost_one(reset.before.tile_occupancy, reset.after.tile_occupancy)
        && lost_one(reset.before.level_occupancy, reset.after.level_occupancy)
        && std::ranges::equal(reset.after.cell.bytes.first(empty_sample.size()), empty_sample);
}

bool matches_native_navigation_bounds_key(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativePhysicsWorldCopy& world, const NativeNavigationBoundsKeyCopy& copy,
    std::uint64_t candidate_key) noexcept
{
    const auto image = token.token.attachment.image_base;
    if (copy.query_return_rva != navigation_bounds_query_return || copy.key_store_rva != navigation_bounds_key_store
        || match_native_water_membership(token, active, world) != NativeWaterMembership::active
        || token.world > max_address - 0xb97 || !present(copy.owner_slot, 8)
        || copy.owner_slot.address != token.world + 0xb90 || !present(copy.owner, 0x10)
        || copy.query_receiver != copy.owner.address || copy.query_target != image + navigation_simd_query
        || value_at<std::uint64_t>(copy.owner_slot.bytes, 0) != copy.owner.address
        || value_at<std::uint64_t>(copy.owner.bytes, 0) != image + navigation_simd_owner_vtable
        || !present(copy.owner_context, 0x18)
        || value_at<std::uint64_t>(copy.owner.bytes, 8) != copy.owner_context.address
        || value_at<std::uint64_t>(copy.owner_context.bytes, 8) != copy.owner.address
        || value_at<std::uint64_t>(copy.owner_context.bytes, 0x10) != token.world + 0x28
        || !present(active.body, 0xb8) || copy.queried_body != active.body.address
        || copy.hit_index != (value_at<std::uint32_t>(active.body.bytes, 0x50) & 0xffffff)
        || candidate_key == max_address || candidate_key != value_at<std::uint64_t>(active.body.bytes, 0xb0)
        || !present(copy.output, 0x10) || copy.output_argument != copy.output.address
        || !present(copy.emitted_entry, 8)) {
        return false;
    }

    const auto count = value_at<std::uint32_t>(copy.output.bytes, 8);
    const auto capacity = value_at<std::uint32_t>(copy.output.bytes, 0xc) & 0x7fffffff;
    if (count == 0 || count > capacity) {
        return false;
    }
    const auto entries = value_at<std::uint64_t>(copy.output.bytes, 0);
    const auto offset = static_cast<std::uint64_t>(count - 1) * sizeof(std::uint64_t);
    return entries != 0 && entries <= max_address - offset - 7
        && copy.emitted_entry.address == entries + offset
        && value_at<std::uint64_t>(copy.emitted_entry.bytes, 0) == candidate_key;
}

bool matches_native_navigation_shape_sample(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativePhysicsWorldCopy& world, const NativeNavigationGenerationCopy& generation,
    const NativeNavigationShapeSampleCopy& copy) noexcept
{
    if (copy.sample_return_rva != navigation_candidate_sample_return
        || copy.shape_return_rva != navigation_shape_return || copy.body_return_rva != top_shape_body_return
        || !matches_navigation_generation(token.token.attachment.image_base, generation)
        || copy.provider_receiver != generation.provider_receiver || copy.sample_argument != generation.sample.address
        || match_native_water_membership(token, active, world) != NativeWaterMembership::active
        || copy.body_receiver != active.receiver || copy.returned_body != active.body.address
        || !present(copy.top_shape, 0x19) || copy.top_shape.bytes[0x18] == 9
        || copy.top_shape.address != value_at<std::uint64_t>(active.body.bytes, 0x78)
        || !present(copy.candidates, 0x10) || !present(copy.candidate, 0x18)
        || copy.candidate_argument != copy.candidate.address) {
        return false;
    }

    constexpr std::uint64_t candidate_stride = 0x18;
    constexpr std::uint32_t invalid_index = 0xffffff;
    const auto count = value_at<std::uint32_t>(copy.candidates.bytes, 8);
    const auto capacity = value_at<std::uint32_t>(copy.candidates.bytes, 0xc);
    const auto entries = value_at<std::uint64_t>(copy.candidates.bytes, 0);
    const auto offset = copy.candidate_index * candidate_stride;
    const auto key = value_at<std::uint64_t>(copy.candidate.bytes, 0);
    const auto packed = value_at<std::uint32_t>(copy.candidate.bytes, 8);
    if (copy.candidate_index >= count || count > capacity || entries == 0
        || entries > max_address - offset - (candidate_stride - 1)
        || copy.candidate.address != entries + offset || key != copy.body_key
        || packed != static_cast<std::uint32_t>(key) || (packed & invalid_index) == invalid_index
        || !matches_active_body_key(token, active, key, copy.body_resolution)) {
        return false;
    }

    // This non-compound conversion can update the packed classification at +0xa.
    return copy.sample_before.back() != copy.sample_after.back()
        && std::equal(copy.sample_before.begin(), copy.sample_before.end() - 1, copy.sample_after.begin());
}

std::optional<ObservedWaterRetirementRequest> match_native_water_retirement_request(
    const ObservedWaterToken& token, const NativeWaterRetirementRequestCopy& request,
    const NativePhysicsQueueCopy& queue) noexcept
{
    const auto& selected = token.attachment;
    if (token.token == max_address || selected.generation == 0
        || request.attachment_generation != selected.generation
        || !present(request.attachment, 0x68) || request.attachment.address != selected.address
        || !matches_physics_queue(selected.image_base, queue)
        || request.token_list == 0 || request.token_index >= request.token_count
        || !present(request.token_argument, 8)) {
        return std::nullopt;
    }

    const auto bytes = request.attachment.bytes;
    const auto table = value_at<std::uint64_t>(bytes, 0);
    const bool cold = selected.role == NativeWaterAttachmentRole::cold
        && table == selected.image_base + cold_attachment_vtable
        && request.cleanup_call_rva == cold_cleanup_queue_call && request.token_count == 1;
    const bool summer = selected.role == NativeWaterAttachmentRole::summer
        && table == selected.image_base + summer_attachment_vtable
        && request.cleanup_call_rva == summer_cleanup_queue_call;
    const auto offset = static_cast<std::uint64_t>(request.token_index) * sizeof(std::uint64_t);
    if ((!cold && !summer)
        || request.lane != ((~value_at<std::uint32_t>(bytes, 0x64)) & 1u)
        || request.token_list > max_address - offset - (sizeof(std::uint64_t) - 1)
        || request.token_argument.address != request.token_list + offset
        || value_at<std::uint64_t>(request.token_argument.bytes, 0) != token.token) {
        return std::nullopt;
    }

    return ObservedWaterRetirementRequest{
        token, queue.owner.address, queue.queue_argument, queue.generation, request.lane
    };
}

bool matches_native_water_drain_dispatch(
    const ObservedWaterRetirementRequest& request, const NativeWaterDrainDispatchCopy& dispatch,
    const NativePhysicsQueueCopy& queue) noexcept
{
    const auto image = request.token.attachment.image_base;
    if (dispatch.drain_caller_return_rva != owner_update_drain_return
        || dispatch.lane != request.lane || dispatch.lane >= drain_body_dispatch.size()
        || dispatch.dispatch_call_rva != drain_body_dispatch[dispatch.lane]
        || queue.owner.address != request.owner || queue.queue_argument != request.queue
        || queue.generation != request.queue_generation || !matches_physics_queue(image, queue)
        || dispatch.receiver != image + drain_physics_proxy
        || dispatch.target != image + drain_remove_bodies_target
        || dispatch.token_list == 0 || dispatch.token_index >= dispatch.token_count
        || !present(dispatch.token_entry, sizeof(std::uint64_t))) {
        return false;
    }

    const auto offset = static_cast<std::uint64_t>(dispatch.token_index) * sizeof(std::uint64_t);
    return dispatch.token_list <= max_address - offset - (sizeof(std::uint64_t) - 1)
        && dispatch.token_entry.address == dispatch.token_list + offset
        && value_at<std::uint64_t>(dispatch.token_entry.bytes, 0) == request.token.token;
}

bool matches_streamed_water_scene_removal(
    const ObservedWaterSource& source, const NativeWaterRemovalCopy& removal) noexcept
{
    if (removal.outer_return_rva != stream_outer_return || removal.consumer_return_rva != stream_consumer_return
        || removal.removal_return_rva != scene_removal_return || source.scene_generation == 0
        || removal.scene_generation != source.scene_generation || source.image_base == 0
        || source.image_base > std::numeric_limits<std::uint64_t>::max() - stream_core_vtable
        || !present(removal.core, 0xf58) || !present(removal.context, 0x60)
        || !present(removal.scene, 0x210) || !present(removal.owner_link, 0x10)
        || !present(removal.owner_header, 0x16) || removal.owner_header.address <= 0x28) {
        return false;
    }
    return removal.scene.address == source.scene_address && removal.scene_argument == source.scene_address
        && value_at<std::uint64_t>(removal.core.bytes, 0) == source.image_base + stream_core_vtable
        && value_at<std::uint64_t>(removal.core.bytes, 0xf50) == removal.context.address
        && value_at<std::uint64_t>(removal.context.bytes, 0x38) == removal.core.address
        && value_at<std::uint64_t>(removal.context.bytes, 0x58) == removal.owner_header.address
        && value_at<std::uint64_t>(removal.scene.bytes, 0) == source.image_base + scene_vtable
        && value_at<std::array<std::uint8_t, 16>>(removal.scene.bytes, 0x200) == source.scene_uuid
        && value_at<std::uint64_t>(removal.scene.bytes, 0x78) == removal.owner_link.address
        && value_at<std::uint64_t>(removal.owner_link.bytes, 8) == removal.owner_header.address
        && removal.owner_header.bytes[0x15] == 0
        && removal.owner_argument == removal.owner_header.address - 0x28;
}

std::optional<AuthoredWaterIdentity> qualify_native_water_origin(
    const ObservedWaterSource& source, const RetainedPamiCopy& retained,
    const DeliveredWaterAsset& delivered, const AuthoredWaterAsset& authored) noexcept
{
    const auto parent = retained.parent;
    if (source.resource != delivered.resource || source.resource != retained.resource
        || source.resource.header < 0x28 || source.resource.generation == 0
        || (authored.root != WaterArchiveRoot::base && authored.root != WaterArchiveRoot::dlc_01)
        || source.pami_path != authored.pami_path || delivered.pami_path != authored.pami_path
        || !matches_package_read(delivered, authored)
        || delivered.decoded_sha256 != authored.decoded_sha256
        || std::ranges::all_of(authored.decoded_sha256, [](auto byte) { return byte == 0; })
        || !present(parent, 0x1e0)
        || parent.address != source.resource.header - 0x28
        || source.image_base == 0 || source.image_base > std::numeric_limits<std::uint64_t>::max() - pami_parent_vtable
        || value_at<std::uint64_t>(parent.bytes, 0) != source.image_base + pami_parent_vtable
        || value_at<std::uint64_t>(parent.bytes, 0x28) != source.image_base + pami_header_vtable
        || parent.bytes[0x3d] != 0 || parent.bytes[0x58] < 5
        || std::ranges::all_of(source.scene_uuid, [](auto byte) { return byte == 0; })) {
        return std::nullopt;
    }
    const auto path = copied_hda_path(value_at<std::uint64_t>(parent.bytes, 0x1d8),
                                      retained.path_string, retained.path_text);
    if (!path || *path != source.pami_path) {
        return std::nullopt;
    }
    return AuthoredWaterIdentity{authored.root, source.pami_path, source.scene_uuid};
}

std::optional<QualifiedNativeWaterSurface> qualify_native_water_surface(
    const ObservedWaterSource& source, const RetainedPamiCopy& retained,
    const DeliveredWaterAsset& delivered, const AuthoredWaterAsset& authored,
    const ObservedWaterBodyPose& pose, const ObservedWaterSurfaceHit& hit,
    WaterFootprintPoint mark) noexcept
{
    const auto& shape = pose.shape;
    const auto& attachment = hit.token.token.attachment;
    const auto& [x, y, z] = hit.world_position;
    if (shape.token != hit.token || shape.handle != hit.handle || shape.body != hit.body
        || shape.shape != hit.top_shape || !std::isfinite(y)
        || attachment.image_base != source.image_base || attachment.source != source.lifetime()
        || !fits_float(mark.world_x) || !fits_float(mark.world_z)
        || x != static_cast<float>(mark.world_x) || z != static_cast<float>(mark.world_z)) {
        return std::nullopt;
    }

    const auto placement = qualify_native_water_origin(source, retained, delivered, authored);
    if (!placement) {
        return std::nullopt;
    }
    return QualifiedNativeWaterSurface{*placement, pose, hit.world_position};
}

}  // namespace pywel
