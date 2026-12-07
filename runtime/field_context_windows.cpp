#include "field_context_windows.hpp"
#include "field_gateway_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstring>

namespace pywel {

std::optional<CopiedFieldContext> copy_windows_field_context(
    const CONTEXT& native, std::uint64_t xstate_mask, std::span<const std::uint8_t> avx_state) noexcept
{
    constexpr DWORD required = CONTEXT_CONTROL | CONTEXT_INTEGER;
    if ((native.ContextFlags & required) != required || native.Rip == 0 || native.Rsp == 0) {
        return std::nullopt;
    }

    CopiedFieldContext copy{native.Rip, native.Rsp, native.Rax, native.Rbx, native.Rcx,
                            native.Rbp, native.Rdi, native.R13, native.R14, std::nullopt};
    constexpr DWORD vector_flags = CONTEXT_FLOATING_POINT | CONTEXT_XSTATE;
    constexpr auto lane_bytes = sizeof(native.Xmm0);
    static_assert(lane_bytes * 2 == native_field_time_bytes);
    if ((native.ContextFlags & vector_flags) == vector_flags
        && (xstate_mask & (std::uint64_t{1} << XSTATE_AVX)) != 0 && avx_state.size() >= lane_bytes) {
        auto& ymm0 = copy.ymm0.emplace();
        std::memcpy(ymm0.data(), &native.Xmm0, lane_bytes);
        std::memcpy(ymm0.data() + lane_bytes, avx_state.data(), lane_bytes);
    }
    return copy;
}

std::optional<CopiedFieldContext> copy_windows_field_context(const GatewaySnapshot& snapshot) noexcept
{
    if (snapshot.rip == 0 || snapshot.rsp == 0) {
        return std::nullopt;
    }
    const auto& registers = snapshot.gpr;
    return CopiedFieldContext{snapshot.rip, snapshot.rsp, registers[0], registers[1], registers[2],
                              registers[4], registers[6], registers[12], registers[13], snapshot.ymm[0]};
}

}  // namespace pywel
