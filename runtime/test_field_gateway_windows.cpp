#include "field_context_windows.hpp"
#include "field_gateway_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <exception>
#include <iostream>
#include <stdexcept>

using pywel::GatewaySnapshot;

extern "C" {
GatewaySnapshot gateway_after{};
std::array<std::uint64_t, 6> gateway_unwind_pcs{};
std::uintptr_t gateway_dynamic_entry{};
std::array<std::array<std::uint8_t, 32>, 16> gateway_vectors{};
std::uint64_t gateway_expected_rsp{}, gateway_expected_site{}, gateway_expected_return{}, gateway_expected_resume{};
std::uint64_t gateway_native_rsp{}, gateway_native_return{}, gateway_expected_flags{};
std::uint32_t gateway_expected_mxcsr{}, gateway_replayed{};
void run_gateway_call();
void run_gateway_inline();
void fixture_observer();
void call_resume();
void run_generated_call();
void run_generated_inline();
extern const std::uint8_t generated_call_site[];
extern const std::uint8_t generated_inline_site[];
}

namespace {

GatewaySnapshot captured{};
std::optional<pywel::CopiedFieldContext> copied{};
unsigned callbacks = 0;
unsigned unwind_passes = 0;
bool backtrace_includes_native_return = false;
bool virtual_walk_includes_native_return = false;

bool unwinds_to_native_return(std::uint64_t pc, std::uint64_t rsp) noexcept
{
    DWORD64 image = 0;
    const auto function = RtlLookupFunctionEntry(pc, &image, nullptr);
    if (!function) {
        return false;
    }
    CONTEXT unwind{};
    unwind.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    unwind.Rip = pc;
    unwind.Rsp = rsp;
    PVOID handler_data = nullptr;
    DWORD64 establisher = 0;
    RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, pc, function, &unwind, &handler_data, &establisher, nullptr);
    return unwind.Rip == gateway_expected_return && unwind.Rsp == gateway_expected_rsp;
}

bool walk_to_native_return() noexcept
{
    CONTEXT current{};
    RtlCaptureContext(&current);
    for (unsigned frame = 0; frame < 12; ++frame) {
        if (current.Rip == gateway_expected_return) {
            return current.Rsp == gateway_expected_rsp;
        }
        DWORD64 image = 0;
        const auto function = RtlLookupFunctionEntry(current.Rip, &image, nullptr);
        if (!function) {
            return false;
        }
        const auto previous_stack = current.Rsp;
        PVOID handler_data = nullptr;
        DWORD64 establisher = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, current.Rip, function, &current,
                         &handler_data, &establisher, nullptr);
        if (current.Rsp <= previous_stack) {
            return false;
        }
    }
    return false;
}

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
    constexpr std::array<std::uint64_t, 6> stack_depths{8, 16, 0x2d0, 0x2d0, 16, 8};
    for (std::size_t i = 0; i < stack_depths.size(); ++i) {
        if (unwinds_to_native_return(gateway_unwind_pcs[i], snapshot->rsp - stack_depths[i])) {
            unwind_passes |= 1u << i;
        }
    }
    virtual_walk_includes_native_return = walk_to_native_return();
    std::array<void*, 12> frames{};
    const auto count = RtlCaptureStackBackTrace(0, static_cast<ULONG>(frames.size()), frames.data(), nullptr);
    backtrace_includes_native_return = std::find(frames.begin(), frames.begin() + count,
        reinterpret_cast<void*>(gateway_expected_return)) != frames.begin() + count;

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

void verify_gateway(void (*run)(), bool call_entry, bool generated = false)
{
    captured = {};
    gateway_after = {};
    copied.reset();
    callbacks = 0;
    unwind_passes = 0;
    backtrace_includes_native_return = false;
    virtual_walk_includes_native_return = false;
    gateway_replayed = 0;
    gateway_native_return = 0;
    run();
    const bool generated_inline = generated && !call_entry;
    const auto expected_replay = generated_inline ? 0x101u : 1u;
    require(callbacks == 1 && copied && gateway_replayed == expected_replay, "gateway lost its callback or replay");
    require(captured.rip == gateway_expected_site && captured.rsp == gateway_expected_rsp
            && copied->rip == captured.rip && copied->rsp == captured.rsp
            && copied->r13 == captured.gpr[12] && copied->r14 == captured.gpr[13]
            && gateway_after.rip == gateway_expected_resume && gateway_after.rsp == gateway_expected_rsp,
            "gateway copied the wrong native RIP or pre-call RSP");
    const auto bias = call_entry ? std::uint64_t{8} : 0;
    require(gateway_native_rsp + bias == gateway_expected_rsp
            && gateway_native_return == (generated_inline ? 0 : gateway_expected_return),
            "gateway did not preserve the original call return or inline stack");
    if (unwind_passes != 0x3f || !virtual_walk_includes_native_return) {
        std::cerr << "Unwind checkpoint mask " << unwind_passes
                  << ", virtual stack walk " << virtual_walk_includes_native_return << '\n';
    }
    require(unwind_passes == 0x3f && virtual_walk_includes_native_return
            && (generated || backtrace_includes_native_return),
            "Windows could not unwind a gateway instruction region to the native call frame");
    if (generated && !backtrace_includes_native_return) {
        std::cout << "Fast stack capture omitted the generated return. The virtual unwind walk reached it.\n";
    }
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

class SyntheticGateway {
public:
    SyntheticGateway() = default;
    SyntheticGateway(const SyntheticGateway&) = delete;
    SyntheticGateway& operator=(const SyntheticGateway&) = delete;

    ~SyntheticGateway()
    {
        gateway_dynamic_entry = 0;
        if (!unregister()) {
            std::terminate();
        }
        if (allocation_) {
            VirtualFree(allocation_, 0, MEM_RELEASE);
        }
    }

    std::uintptr_t install(const pywel::GeneratedFieldGateway& image)
    {
        allocation_ = VirtualAlloc(nullptr, image.used, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        require(allocation_ != nullptr, "could not allocate standalone gateway");
        std::memcpy(allocation_, image.bytes.data(), image.used);
        DWORD previous = 0;
        require(VirtualProtect(allocation_, image.used, PAGE_EXECUTE_READ, &previous) != 0
                && FlushInstructionCache(GetCurrentProcess(), allocation_, image.used) != 0,
                "could not seal standalone gateway as executable read-only");

        for (std::size_t i = 0; i < functions_.size(); ++i) {
            const auto& range = image.ranges[i];
            functions_[i] = {range.begin, range.end, range.unwind};
        }
        const auto address = reinterpret_cast<std::uintptr_t>(allocation_);
        registered_ = RtlAddFunctionTable(functions_.data(), static_cast<DWORD>(functions_.size()), address) != FALSE;
        require(registered_, "Windows refused the generated unwind ranges");
        return address;
    }

    bool unregister() noexcept
    {
        if (registered_ && !RtlDeleteFunctionTable(functions_.data())) {
            return false;
        }
        registered_ = false;
        return true;
    }

private:
    void* allocation_ = nullptr;
    std::array<RUNTIME_FUNCTION, 3> functions_{};
    bool registered_ = false;
};

void verify_generated_gateway(bool call_entry)
{
    const auto site = reinterpret_cast<std::uintptr_t>(call_entry ? generated_call_site : generated_inline_site);
    const auto observer = reinterpret_cast<std::uintptr_t>(&fixture_observer);
    std::array<std::uint8_t, 14> replay{};
    std::size_t replay_length = 0;
    if (call_entry) {
        // A standalone tail jump avoids any relative range dependency between the fixture and its allocation.
        replay[0] = 0xff;
        replay[1] = 0x25;
        const auto destination = reinterpret_cast<std::uintptr_t>(&call_resume);
        std::memcpy(replay.data() + 6, &destination, sizeof(destination));
        replay_length = 14;
    } else {
        // Store seeded EAX to the fixture marker, then return through the site's padding.
        replay[0] = 0xa3;
        const auto destination = reinterpret_cast<std::uintptr_t>(&gateway_replayed);
        std::memcpy(replay.data() + 1, &destination, sizeof(destination));
        replay[9] = 0xc3;
        replay_length = 10;
    }
    const auto image = pywel::generate_windows_field_gateway(site, observer, std::span(replay).first(replay_length));
    require(image && image->ranges[2].begin == pywel::windows_field_gateway_replay_offset()
            && image->ranges[2].end - image->ranges[2].begin == replay_length,
            "generated gateway could not place the audited replay and unwind ranges");
    SyntheticGateway memory;
    const auto address = memory.install(*image);
    const auto flags = image->ranges[1].begin;
    gateway_dynamic_entry = address;
    gateway_unwind_pcs = {address, address + 1, address + 8, address + flags - 7,
                           address + flags, address + image->ranges[2].begin};
    verify_gateway(call_entry ? run_generated_call : run_generated_inline, call_entry, true);
    gateway_dynamic_entry = 0;
    require(memory.unregister(), "generated unwind registration did not drain in the standalone host");
    DWORD64 base = 0;
    require(RtlLookupFunctionEntry(address, &base, nullptr) == nullptr,
            "the removed dynamic gateway still has an unwind function");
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
    const std::array<std::uint8_t, 17> oversized{};
    require(!pywel::generate_windows_field_gateway(0, 1, std::span(oversized).first(1))
            && !pywel::generate_windows_field_gateway(1, 0, std::span(oversized).first(1))
            && !pywel::generate_windows_field_gateway(1, 1, {})
            && !pywel::generate_windows_field_gateway(1, 1, oversized),
            "invalid gateway inputs passed the byte generator");
    verify_generated_gateway(true);
    verify_generated_gateway(false);
    std::cout << "Static and generated gateways preserved machine state and unwound to their native returns.\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
