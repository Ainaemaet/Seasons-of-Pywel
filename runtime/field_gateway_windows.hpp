#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace pywel {

inline constexpr std::uint32_t windows_field_gateway_frame_bytes = 0xf00;

struct GatewaySnapshot {
    std::uint64_t rip, rsp, flags;
    std::array<std::uint64_t, 15> gpr;
    std::uint32_t mxcsr;
    std::array<std::uint8_t, 12> reserved;
    std::array<std::array<std::uint8_t, 32>, 16> ymm;
};

static_assert(offsetof(GatewaySnapshot, gpr) == 0x18);
static_assert(offsetof(GatewaySnapshot, mxcsr) == 0x90);
static_assert(offsetof(GatewaySnapshot, ymm) == 0xa0);
static_assert(sizeof(GatewaySnapshot) == 0x2a0);

struct FieldGatewayTarget {
    void (*observe)(const GatewaySnapshot*, void*) noexcept = nullptr;
    void* context = nullptr;
};

struct GatewayUnwindRange {
    std::uint32_t begin, end, unwind;
};

struct GeneratedFieldGateway {
    std::array<std::uint8_t, 1024> bytes{};
    std::array<GatewayUnwindRange, 3> ranges{};
    std::size_t used = 0;
};

// The planner uses this offset to address the replay from its gateway entry.
std::uint32_t windows_field_gateway_replay_offset() noexcept;

// The caller supplies the audited replay bytes. The generator refuses an
// unsupported current OS user-state layout and produces data only.
std::optional<GeneratedFieldGateway> generate_windows_field_gateway(
    std::uint64_t original_site, FieldGatewayTarget target, std::span<const std::uint8_t> replay) noexcept;

}  // namespace pywel
