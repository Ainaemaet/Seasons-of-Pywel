#pragma once

#include "season_world.hpp"

struct _CONTEXT;

namespace pywel {

struct GatewaySnapshot;

// The provider owns the context and supplies the bounded AVX feature
// region and its feature mask from the same observation.
std::optional<CopiedFieldContext> copy_windows_field_context(
    const _CONTEXT& native, std::uint64_t xstate_mask = 0,
    std::span<const std::uint8_t> avx_state = {}) noexcept;

std::optional<CopiedFieldContext> copy_windows_field_context(const GatewaySnapshot& snapshot) noexcept;

}  // namespace pywel
