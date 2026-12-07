#pragma once

#include "native_bytes.hpp"
#include "native_clock.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace pywel {

inline constexpr std::size_t field_relay_count = 12;
inline constexpr std::size_t selected_actor_relay_count = 2;
inline constexpr std::size_t water_update_relay_count = 14;
inline constexpr std::size_t water_presence_relay_count = 3;
inline constexpr std::size_t water_active_relay_count = 4;
inline constexpr std::size_t water_factory_relay_count = 10;
inline constexpr std::size_t water_factory_slot_relay_count = water_factory_relay_count - 2;
inline constexpr std::size_t water_lifetime_relay_count = 20;

inline constexpr std::uint32_t water_world_init_capture = 0x3ce9af0;
inline constexpr std::uint32_t water_world_ready_capture = 0x3ceafca;
inline constexpr std::uint32_t water_pami_construct_capture = 0x3a37d9f;
inline constexpr std::uint32_t water_pami_destroy_capture = 0x109ac155;
inline constexpr std::uint32_t water_scene_owner_release = 0x38eaa01;
inline constexpr std::uint32_t water_scene_remove_capture = 0x3de6521;
inline constexpr std::uint32_t water_scene_destroy_capture = 0x50c8d1;
inline constexpr std::uint32_t water_mesh_init_selector_capture = 0x36e37fc;
inline constexpr std::uint32_t water_mesh_destroy_capture = 0x1000e1df;
inline constexpr std::uint32_t water_cold_cleanup_capture = 0x109128e3;
inline constexpr std::uint32_t water_summer_cleanup_capture = 0x10999224;
inline constexpr std::uint32_t water_cold_destroy_capture = 0x1090878f;
inline constexpr std::uint32_t water_summer_destroy_capture = 0x1098ef7a;
inline constexpr auto water_diagnostic_relay_count =
    selected_actor_relay_count + water_update_relay_count + water_presence_relay_count + water_active_relay_count + 1;
inline constexpr auto water_transport_relay_count =
    water_diagnostic_relay_count + water_lifetime_relay_count + water_factory_relay_count;
inline constexpr auto water_transport_slot_relay_count =
    water_diagnostic_relay_count + water_lifetime_relay_count + water_factory_slot_relay_count;

struct FieldRelayPlacement {
    std::uint32_t site_rva;
    std::uint64_t gateway;
    std::uint32_t capacity;
    std::uint32_t replay_offset;
};

struct FieldRelayCode {
    std::uint64_t site = 0;
    std::uint64_t replay = 0;
    std::uint8_t site_size = 0;
    std::uint8_t replay_size = 0;
    // First bytes of original that execute before the gateway snapshot.
    std::uint8_t prefix_size = 0;
    // Add to gateway-entry RSP to recover the original site stack.
    std::uint8_t context_stack_bias = 0;
    std::array<std::uint8_t, 9> original{};
    std::array<std::uint8_t, 9> redirect{};
    std::array<std::uint8_t, 10> resume{};
};

// Plans bytes only. Placements use the audited site order. No image or
// executable memory is changed, and the caller supplies the gateway body.
std::optional<std::array<FieldRelayCode, field_relay_count>> plan_field_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context, NativeFieldClockBuild build = NativeFieldClockBuild::retained) noexcept;

// Plans the selected-actor guard call and its adjacent return as one pair.
std::optional<std::array<FieldRelayCode, selected_actor_relay_count>> plan_selected_actor_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept;

// Plans the movement call, nested physics call and return, publisher entry
// after its prologue, the contact worker, both support stores and the primary-key consumer.
std::optional<std::array<FieldRelayCode, water_update_relay_count>> plan_water_update_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept;

// Plans the concrete presence predicate entry, handle comparison and proxy return.
std::optional<std::array<FieldRelayCode, water_presence_relay_count>> plan_water_presence_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept;

std::optional<std::array<FieldRelayCode, water_active_relay_count>> plan_water_active_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept;

// Plans the three factory roots, shared and world dispatches and returns,
// and the three observations after the original token stores execute.
std::optional<std::array<FieldRelayCode, water_factory_relay_count>> plan_water_factory_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept;

// Leave the World call and result instructions in place for the typed slot.
std::optional<std::array<FieldRelayCode, water_factory_slot_relay_count>> plan_water_factory_slot_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept;

// Plans observer relays for the pinned World, PAMI, Scene and Mesh
// lifetimes. World readiness covers the success branch with no final cleanup.
std::optional<std::array<FieldRelayCode, water_lifetime_relay_count>> plan_water_lifetime_relays(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept;

// Plans the single guarded movement body-return observer.
std::optional<std::array<FieldRelayCode, 1>> plan_water_guarded_body_relay(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept;

}  // namespace pywel
