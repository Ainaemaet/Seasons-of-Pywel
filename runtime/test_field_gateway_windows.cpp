#include "field_context_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <array>
#include <cstddef>
#include <cstring>
#include <iostream>
#include <stdexcept>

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

extern "C" {
GatewaySnapshot gateway_after{};
std::array<std::array<std::uint8_t, 32>, 16> gateway_vectors{};
std::uint64_t gateway_expected_rsp{}, gateway_expected_site{}, gateway_expected_return{}, gateway_expected_resume{};
std::uint64_t gateway_native_rsp{}, gateway_native_return{}, gateway_expected_flags{};
std::uint32_t gateway_expected_mxcsr{}, gateway_replayed{};
void run_gateway_call();
void run_gateway_inline();
}

namespace {

GatewaySnapshot captured{};
std::optional<pywel::CopiedFieldContext> copied{};
unsigned callbacks = 0;

void require(bool ok, const char* text)
{
    if (!ok) {
        throw std::runtime_error(text);
    }
}

}  // namespace

extern "C" void copy_gateway_snapshot(const GatewaySnapshot* snapshot) noexcept
{
    ++callbacks;
    captured = *snapshot;
    CONTEXT context{};
    context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER | CONTEXT_FLOATING_POINT | CONTEXT_XSTATE;
    context.Rip = snapshot->rip;
    context.Rsp = snapshot->rsp;
    context.EFlags = static_cast<DWORD>(snapshot->flags);
    context.Rax = snapshot->gpr[0];
    context.Rbx = snapshot->gpr[1];
    context.Rcx = snapshot->gpr[2];
    context.Rbp = snapshot->gpr[4];
    context.Rdi = snapshot->gpr[6];
    context.R13 = snapshot->gpr[12];
    context.R14 = snapshot->gpr[13];
    std::memcpy(&context.Xmm0, snapshot->ymm[0].data(), sizeof(context.Xmm0));
    copied = pywel::copy_windows_field_context(context, std::uint64_t{1} << XSTATE_AVX,
                                               std::span(snapshot->ymm[0]).subspan(16));
}

namespace {

void verify_gateway(void (*run)(), bool call_entry)
{
    captured = {};
    gateway_after = {};
    copied.reset();
    callbacks = 0;
    gateway_replayed = 0;
    gateway_native_return = 0;
    run();
    require(callbacks == 1 && copied && gateway_replayed == 1, "gateway lost its callback or replay");
    require(captured.rip == gateway_expected_site && captured.rsp == gateway_expected_rsp
            && copied->rip == captured.rip && copied->rsp == captured.rsp
            && copied->r13 == captured.gpr[12] && copied->r14 == captured.gpr[13]
            && gateway_after.rip == gateway_expected_resume && gateway_after.rsp == gateway_expected_rsp,
            "gateway copied the wrong native RIP or pre-call RSP");
    const auto bias = call_entry ? std::uint64_t{8} : 0;
    require(gateway_native_rsp + bias == gateway_expected_rsp
            && gateway_native_return == (call_entry ? gateway_expected_return : 0),
            "gateway did not preserve the original call return or inline stack");
    for (std::size_t i = 0; i < captured.gpr.size(); ++i) {
        require(captured.gpr[i] == 0x101 + i && gateway_after.gpr[i] == captured.gpr[i],
                "gateway did not preserve a general register");
    }
    require(captured.flags == gateway_expected_flags && gateway_after.flags == captured.flags
            && captured.mxcsr == gateway_expected_mxcsr && gateway_after.mxcsr == captured.mxcsr,
            "gateway did not preserve RFLAGS or MXCSR");
    require(captured.ymm == gateway_vectors && gateway_after.ymm == gateway_vectors && copied->ymm0 == gateway_vectors[0],
            "gateway did not preserve both lanes of every YMM register");
}

}  // namespace

int main()
try {
    if (!IsProcessorFeaturePresent(PF_AVX_INSTRUCTIONS_AVAILABLE)) {
        std::cerr << "The synthetic gateway executable requires OS-enabled AVX.\n";
        return 2;
    }
    for (std::size_t reg = 0; reg < gateway_vectors.size(); ++reg) {
        for (std::size_t byte = 0; byte < gateway_vectors[reg].size(); ++byte) {
            gateway_vectors[reg][byte] = static_cast<std::uint8_t>(reg * 13 + byte + 1);
        }
    }
    verify_gateway(run_gateway_call, true);
    verify_gateway(run_gateway_inline, false);
    std::cout << "Synthetic call and inline gateways preserved registers, flags, AVX and continuation.\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
