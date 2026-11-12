#pragma once

#include "native_bytes.hpp"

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
inline constexpr auto water_diagnostic_relay_count =
    selected_actor_relay_count + water_update_relay_count + water_presence_relay_count + water_active_relay_count + 1;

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
    NativeRangeReader read, void* context) noexcept;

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

// Plans the single guarded movement body-return observer.
std::optional<std::array<FieldRelayCode, 1>> plan_water_guarded_body_relay(
    std::uint64_t image_base, std::span<const FieldRelayPlacement> placements,
    NativeRangeReader read, void* context) noexcept;

}  // namespace pywel
