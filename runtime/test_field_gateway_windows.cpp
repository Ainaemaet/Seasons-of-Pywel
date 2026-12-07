#include "field_context_windows.hpp"
#include "field_relay_windows.hpp"
#include "water_diagnostic_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <exception>
#include <iostream>
#include <intrin.h>
#include <stdexcept>
#include <thread>

using pywel::GatewaySnapshot;

extern "C" {
GatewaySnapshot gateway_after{};
std::array<std::uint64_t, 6> gateway_unwind_pcs{};
std::uintptr_t gateway_dynamic_entry{};
std::array<std::array<std::uint8_t, 32>, 16> gateway_vectors{};
std::array<std::uint8_t, 64> gateway_wide_seed{}, gateway_wide_after{}, gateway_wide31_seed{}, gateway_wide31_after{};
std::uint32_t gateway_wide_mask_after{};
std::uint16_t gateway_x87_before{}, gateway_x87_seed = 0x077f, gateway_x87_after{};
float gateway_x87_value{};
std::uint64_t gateway_wide_observer_flags{}, gateway_wide_return_flags{};
std::uint64_t gateway_expected_rsp{}, gateway_expected_site{}, gateway_expected_return{}, gateway_expected_resume{};
std::uint64_t gateway_native_rsp{}, gateway_native_return{}, gateway_expected_flags{};
std::uint32_t gateway_expected_mxcsr{}, gateway_replayed{};
void run_gateway_call();
void run_gateway_inline();
void fixture_observer(const GatewaySnapshot*, void*) noexcept;
void call_resume();
void run_generated_call();
void run_generated_inline();
void run_generated_wide();
std::uint64_t run_factory_store_fixture(std::uint64_t gateway, std::uint64_t attachment,
                                        std::uint64_t token, std::uint64_t index);
std::uint64_t run_support_subkey_store_fixture(std::uint64_t gateway, std::uint64_t record, std::uint32_t value);
void fixture_wide_observer(const GatewaySnapshot*, void*) noexcept;
extern const std::uint8_t generated_call_site[];
extern const std::uint8_t generated_inline_site[];
extern const std::uint8_t generated_wide_site[];
}

namespace {

GatewaySnapshot captured{};
std::optional<pywel::CopiedFieldContext> copied{};
unsigned callbacks = 0;
unsigned unwind_passes = 0;
bool backtrace_includes_native_return = false;
bool virtual_walk_includes_native_return = false;
int gateway_cookie = 0;
bool cookie_matches = false;
std::uint64_t stack_frame_depth = 0x2d0;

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

extern "C" void copy_gateway_snapshot(const GatewaySnapshot* snapshot, void* cookie) noexcept
{
    ++callbacks;
    captured = *snapshot;
    cookie_matches = cookie == &gateway_cookie;
    const std::array<std::uint64_t, 6> stack_depths{8, 16, stack_frame_depth, stack_frame_depth, 16, 8};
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

    copied = pywel::copy_windows_field_context(*snapshot);
}

namespace {

void verify_gateway(void (*run)(), bool call_entry, bool generated = false)
{
    captured = {};
    gateway_after = {};
    copied.reset();
    callbacks = 0;
    cookie_matches = false;
    stack_frame_depth = generated ? pywel::windows_field_gateway_frame_bytes + 16 : 0x2d0;
    unwind_passes = 0;
    backtrace_includes_native_return = false;
    virtual_walk_includes_native_return = false;
    gateway_replayed = 0;
    gateway_native_return = 0;
    run();
    const bool generated_inline = generated && !call_entry;
    const auto expected_replay = generated_inline ? 0x101u : 1u;
    require(callbacks == 1 && copied && (!generated || cookie_matches)
            && gateway_replayed == expected_replay, "gateway lost its callback, binding or replay");
    require(captured.rip == gateway_expected_site && captured.rsp == gateway_expected_rsp
            && copied->rip == captured.rip && copied->rsp == captured.rsp
            && copied->rax == captured.gpr[0] && copied->rbx == captured.gpr[1]
            && copied->rcx == captured.gpr[2] && copied->rbp == captured.gpr[4]
            && copied->rdi == captured.gpr[6]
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

        DWORD count = 0;
        const auto add = [&](const pywel::GatewayUnwindRange& range) {
            functions_[count++] = {range.begin, range.end, range.unwind};
        };
        if (image.prefix) {
            add(*image.prefix);
        }
        for (const auto& range : image.ranges) {
            add(range);
        }
        const auto address = reinterpret_cast<std::uintptr_t>(allocation_);
        registered_ = RtlAddFunctionTable(functions_.data(), count, address) != FALSE;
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
    std::array<RUNTIME_FUNCTION, 4> functions_{};
    bool registered_ = false;
};

void verify_generated_gateway(bool call_entry)
{
    const auto site = reinterpret_cast<std::uintptr_t>(call_entry ? generated_call_site : generated_inline_site);
    const pywel::FieldGatewayTarget observer{fixture_observer, &gateway_cookie};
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

long observe_exception(EXCEPTION_POINTERS* info, DWORD expected, std::uintptr_t& address) noexcept
{
    if (info->ExceptionRecord->ExceptionCode != expected) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    address = reinterpret_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionAddress);
    return EXCEPTION_EXECUTE_HANDLER;
}

bool catch_gateway_exception(DWORD expected, std::uintptr_t& address) noexcept
{
    __try {
        run_generated_inline();
    } __except (observe_exception(GetExceptionInformation(), expected, address)) {
        return true;
    }
    return false;
}

void verify_exception_delivery()
{
    constexpr DWORD observer_exception = 0xe1475750;
    const auto site = reinterpret_cast<std::uintptr_t>(generated_inline_site);
    const auto quiet = [](const GatewaySnapshot*, void*) noexcept {};
    const auto raise = [](const GatewaySnapshot*, void*) noexcept {
        RaiseException(observer_exception, 0, 0, nullptr);
    };
    constexpr std::array<std::uint8_t, 3> fault{0x0f, 0x0b, 0xc3};
    constexpr std::array<std::uint8_t, 1> return_only{0xc3};

    for (const bool in_replay : {true, false}) {
        const pywel::FieldGatewayTarget observer{in_replay ? +quiet : +raise, nullptr};
        const auto replay = in_replay ? std::span<const std::uint8_t>(fault)
                                      : std::span<const std::uint8_t>(return_only);
        const auto image = pywel::generate_windows_field_gateway(site, observer, replay);
        require(image.has_value(), "could not generate the exception fixture");
        SyntheticGateway memory;
        const auto entry = memory.install(*image);
        gateway_dynamic_entry = entry;
        std::uintptr_t fault_address = 0;
        const auto expected = in_replay ? EXCEPTION_ILLEGAL_INSTRUCTION : observer_exception;
        const bool caught = catch_gateway_exception(expected, fault_address);
        gateway_dynamic_entry = 0;
        require(caught && fault_address != 0
                && (!in_replay || fault_address == entry + image->ranges.back().begin)
                && memory.unregister(), "the enclosing frame could not catch a generated gateway exception");
    }
    std::cout << "The enclosing Windows handler caught exceptions from the observer and generated replay.\n";
}

void verify_water_factory_gateway_binding()
{
    using namespace pywel;
    constexpr std::uint64_t image = 0x140000000, root = 0x810000, address = 0x420000;
    constexpr std::uint64_t world = 0x430000, context = 0x440000, entries = 0x450000, token = 0x1200002c;
    for (const bool cold : {true, false}) {
        const auto proxy = root - (cold ? 0x370 : 0x1c0);
        const auto native_world = proxy - 0x1d0;
        const auto proxy_output = proxy + 0x1c8;
        const auto world_output = native_world + 0x1e0;
        std::array<std::uint8_t, 8> proxy_target{}, world_target{}, builder_return{}, shared_return{}, world_return{};
        std::array<std::uint8_t, 8> output{}, context_slot{}, fallback_slot{};
        std::array<std::uint8_t, 0x68> context_bytes{};
        std::array<std::uint8_t, 0x28> world_bytes{};
        std::array<std::uint8_t, 0x1c8> attachment{};
        const auto put = [](auto& buffer, std::size_t offset, auto value) {
            std::memcpy(buffer.data() + offset, &value, sizeof(value));
        };
        put(proxy_target, 0, image + 0x35058f0);
        put(world_target, 0, image + 0x4532c80);
        put(builder_return, 0, image + water_cold_token_store);
        put(shared_return, 0, image + (cold ? 0x3a0356b : 0x3a316af));
        put(world_return, 0, image + water_factory_proxy_return);
        put(output, 0, token);
        put(context_slot, 0, context);
        put(fallback_slot, 0, world);
        put(context_bytes, 0x60, world);
        put(world_bytes, 0, image + 0x60df460);
        put(world_bytes, 0x18, image + 0x60df198);
        put(world_bytes, 0x20, image + 0x60def90);
        put(attachment, 0, image + (cold ? 0x6094e38 : 0x6093528));
        put(attachment, 0x1b0, token);
        put(attachment, 0x1b8, entries);
        put(attachment, 0x1c0, std::uint32_t{2});
        put(attachment, 0x1c4, std::uint32_t{3});
        struct Fixture {
            ObservedWaterAttachment attachment;
            NativePhysicsWorldCopy world;
            std::array<CopiedNativeBytes, 9> ranges;
            std::optional<BoundNativeWaterToken> delivered;
            unsigned reads = 0;
            unsigned selections = 0;
        } fixture{
            {cold ? NativeWaterAttachmentRole::cold : NativeWaterAttachmentRole::summer,
             image, address, 5, {{0x510028, 3}, 0x520000, 4, 0x530000}},
            {6, {image + 0x70dc2f0, context_slot}, {context, context_bytes},
             {image + 0x71ac260, fallback_slot}, {world, world_bytes}},
            {{{image + 0x5fa4c90, proxy_target}, {image + 0x60df1f8, world_target},
              {cold ? root - 8 : 0, builder_return}, {proxy + 0x1b8, shared_return}, {proxy - 8, world_return},
              {world_output, output}, {proxy_output, output},
              {address, std::span(attachment).first(cold ? 0x1b8 : 0x1c8)}, {entries + 8, output}}},
            std::nullopt,
        };
        const WaterFactoryGatewaySource source{
            &fixture,
            [](void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept -> std::size_t {
                auto& state = *static_cast<Fixture*>(context);
                ++state.reads;
                for (const auto& range : state.ranges) {
                    if (range.address == at && range.bytes.size() == out.size()) {
                        std::ranges::copy(range.bytes, out.begin());
                        return out.size();
                    }
                }
                return 0;
            },
            [](void* context, NativeWaterFactoryAttachmentScope scope) noexcept -> std::optional<ObservedWaterAttachment> {
                auto& state = *static_cast<Fixture*>(context);
                ++state.selections;
                return scope.attachment == state.attachment.address ? std::optional{state.attachment} : std::nullopt;
            },
            [](void* context, std::uint64_t receiver) noexcept -> std::optional<NativeWaterWorldIdentity> {
                const auto& world = static_cast<Fixture*>(context)->world;
                return receiver == world.world.address ? std::optional{NativeWaterWorldIdentity{receiver, world.generation}}
                                                       : std::nullopt;
            },
            [](void* context, const BoundNativeWaterToken& value) noexcept {
                static_cast<Fixture*>(context)->delivered = value;
            },
        };
        WindowsWaterFactoryGatewayBinding binding(image, GetCurrentThreadId(), source);
        const auto target = binding.target();
        require(target.observe != nullptr, "factory snapshot binding was not admitted");
        const auto emit = [&](std::uint32_t rva, std::uint64_t stack, std::array<std::uint64_t, 15> regs) {
            GatewaySnapshot snapshot{};
            snapshot.rip = image + rva;
            snapshot.rsp = stack;
            snapshot.gpr = regs;
            target.observe(&snapshot, target.context);
        };

        std::array<std::uint64_t, 15> root_regs{}, proxy_regs{}, world_regs{}, return_regs{}, store_regs{};
        root_regs[cold ? 2 : 14] = address;
        proxy_regs[0] = image + 0x5fa4c30;
        proxy_regs[2] = image + 0x6e90190;
        proxy_regs[4] = proxy_output - 0xc8;
        world_regs[0] = image + 0x60df198;
        world_regs[2] = world + 0x18;
        world_regs[4] = world_output - 0xe0;
        return_regs[0] = world_output;
        store_regs[0] = cold ? token : entries;
        store_regs[1] = address;
        store_regs[3] = 1;
        store_regs[5] = address + 0x1b8;
        store_regs[6] = token;
        store_regs[14] = address;

        const auto root_site = cold ? water_cold_factory_call : water_summer_factory_call;
        const auto store_site = cold ? water_cold_token_store : water_summer_token_store;
        {
            std::jthread unrelated([&] { emit(root_site, root, root_regs); });
        }
        require(fixture.selections == 0, "a foreign thread reached factory ownership");
        const auto factory = [&] {
            emit(root_site, root, root_regs);
            const auto before = fixture.reads;
            emit(water_factory_proxy_capture, proxy + 8, proxy_regs);
            emit(water_factory_proxy_call, proxy, proxy_regs);
            require(fixture.reads == before, "an unrelated or uninstalled factory frame caused a read");
            emit(water_factory_proxy_capture, proxy, proxy_regs);
            emit(water_factory_world_capture, native_world, world_regs);
            emit(water_factory_world_return, native_world, return_regs);
            emit(water_factory_proxy_return, proxy, proxy_regs);
        };
        factory();
        ++fixture.world.generation;
        emit(store_site, root, store_regs);
        require(!fixture.delivered, "the Windows gateway delivered a token across world replacement");
        factory();
        if (!cold) {
            auto wrong_append = store_regs;
            wrong_append[3] = 0;
            emit(store_site, root, wrong_append);
            require(!fixture.delivered, "the gateway read an earlier Summer append");
            factory();
        }
        emit(store_site, root, store_regs);
        require(fixture.delivered && fixture.delivered->token.token == token
                && fixture.delivered->world_generation == fixture.world.generation,
                "the native register and stack adapters did not deliver the factory token");
        fixture.delivered.reset();
        emit(store_site, root, store_regs);
        require(!fixture.delivered, "a store callback reused the previous factory result");
    }
}

bool catch_factory_store_fault(std::uintptr_t entry, std::uintptr_t& fault) noexcept
{
    __try {
        run_factory_store_fixture(entry, 0, 1, UINT64_MAX);
    } __except (observe_exception(GetExceptionInformation(), EXCEPTION_ACCESS_VIOLATION, fault)) {
        return true;
    }
    return false;
}

void verify_factory_store_order()
{
    constexpr std::array<std::uint8_t, 7> cold{0x48, 0x89, 0x83, 0xb0, 0x01, 0, 0};
    constexpr std::array<std::uint8_t, 7> summer{0x48, 0x89, 0x3c, 0xd0, 0xff, 0x46, 0x08};
    constexpr std::array<std::uint8_t, 1> return_only{0xc3};
    constexpr std::uint64_t token = 0x8b1200002c;
    constexpr std::uint64_t carry_and_zero = 0x41;
    for (const bool is_cold : {true, false}) {
        struct Capture {
            alignas(8) std::array<std::uint8_t, 0x1c8> attachment{};
            std::array<std::uint64_t, 2> entries{13, 0};
            bool cold;
            unsigned callbacks = 0;
            std::uint64_t seen = 0;
            std::uint32_t count = 0;
            std::uint64_t flags = 0;
        } capture{{}, {13, 0}, is_cold};
        const auto entries = reinterpret_cast<std::uintptr_t>(capture.entries.data());
        const std::uint32_t initial_count = 1;
        std::memcpy(capture.attachment.data() + 0x1b8, &entries, sizeof(entries));
        std::memcpy(capture.attachment.data() + 0x1c0, &initial_count, sizeof(initial_count));
        const auto observe = [](const GatewaySnapshot* snapshot, void* context) noexcept {
            auto& state = *static_cast<Capture*>(context);
            ++state.callbacks;
            if (state.cold) {
                std::memcpy(&state.seen, state.attachment.data() + 0x1b0, sizeof(state.seen));
            } else {
                state.seen = state.entries[1];
                std::memcpy(&state.count, state.attachment.data() + 0x1c0, sizeof(state.count));
            }
            state.flags = snapshot->flags;
        };
        const auto& prefix = is_cold ? cold : summer;
        const auto image = pywel::generate_windows_field_gateway(0x140000000, {observe, &capture}, return_only, prefix);
        require(image && image->prefix && image->prefix->begin == 0 && image->prefix->end == prefix.size()
                && image->ranges[0].begin == prefix.size()
                && std::ranges::equal(std::span(image->bytes).first(prefix.size()), prefix),
                "factory store did not precede the gateway snapshot");
        SyntheticGateway memory;
        const auto entry = memory.install(*image);
        const auto flags = run_factory_store_fixture(entry, reinterpret_cast<std::uintptr_t>(capture.attachment.data()),
                                                     token, is_cold ? UINT64_MAX : 1);
        std::uint32_t final_count = 0;
        std::memcpy(&final_count, capture.attachment.data() + 0x1c0, sizeof(final_count));
        require(capture.callbacks == 1 && capture.seen == token && capture.entries[0] == 13
                && (is_cold ? final_count == 1 : capture.count == 2 && final_count == 2)
                && (capture.flags & carry_and_zero) == (is_cold ? carry_and_zero : 1)
                && (flags & carry_and_zero) == (capture.flags & carry_and_zero),
                "the observer ran before its native store, replayed it twice or lost its flags");
        if (is_cold) {
            std::uintptr_t fault = 0;
            require(catch_factory_store_fault(entry, fault) && fault == entry && capture.callbacks == 1,
                    "a faulting store reached the observer or could not unwind through the prefix");
        }
        require(memory.unregister(), "the standalone factory store unwind range could not retire");
    }
    std::cout << "Both native store forms ran before the callback and preserved native flags and fault handling.\n";
}

void verify_wide_vector_preservation()
{
    constexpr auto wide_state = XSTATE_MASK_AVX512;
    if ((GetEnabledXStateFeatures() & wide_state) != wide_state) {
        std::cout << "The standalone OS has no enabled AVX-512 state to test.\n";
        return;
    }
    for (std::size_t i = 0; i < gateway_wide_seed.size(); ++i) {
        gateway_wide_seed[i] = static_cast<std::uint8_t>(i + 1);
        gateway_wide31_seed[i] = static_cast<std::uint8_t>(i + 0x81);
    }
    const std::array<std::uint8_t, 1> replay{0xc3};
    const auto site = reinterpret_cast<std::uintptr_t>(generated_wide_site);
    const auto image = pywel::generate_windows_field_gateway(site, {fixture_wide_observer, nullptr}, replay);
    require(image.has_value(), "could not generate the standalone wide vector fixture");
    SyntheticGateway memory;
    gateway_dynamic_entry = memory.install(*image);
    run_generated_wide();
    gateway_dynamic_entry = 0;
    require(gateway_wide_after == gateway_wide_seed && gateway_wide31_after == gateway_wide31_seed
            && gateway_wide_mask_after == 0xa55a && gateway_x87_after == gateway_x87_seed
            && gateway_x87_value == 1.0f && (gateway_wide_observer_flags & 0x400) == 0
            && (gateway_wide_return_flags & 0x400) != 0 && memory.unregister(),
            "the generated gateway lost extended state or failed to bracket the direction flag");
    std::cout << "The generated gateway preserved ZMM0, ZMM31, K1, x87 state and the direction flag across a clobbering observer.\n";
}

bool standalone_avx_enabled() noexcept
{
    const auto enabled = GetEnabledXStateFeatures();
    const bool avx = IsProcessorFeaturePresent(PF_AVX_INSTRUCTIONS_AVAILABLE) != FALSE
        && (enabled & XSTATE_MASK_AVX) == XSTATE_MASK_AVX;
    PROCESS_MITIGATION_DYNAMIC_CODE_POLICY dynamic{};
    PROCESS_MITIGATION_CONTROL_FLOW_GUARD_POLICY guard{};
    PROCESS_MITIGATION_USER_SHADOW_STACK_POLICY shadow{};
    const auto process = GetCurrentProcess();
    const bool dynamic_known = GetProcessMitigationPolicy(process, ProcessDynamicCodePolicy, &dynamic, sizeof(dynamic));
    const bool guard_known = GetProcessMitigationPolicy(process, ProcessControlFlowGuardPolicy, &guard, sizeof(guard));
    const bool shadow_known = GetProcessMitigationPolicy(process, ProcessUserShadowStackPolicy, &shadow, sizeof(shadow));
    std::cout << "Standalone policy. XState 0x" << std::hex << enabled << std::dec
              << ", XCR0 0x" << std::hex << (avx ? _xgetbv(0) : 0) << std::dec
              << ", dynamic code prohibited " << (dynamic_known ? int(dynamic.ProhibitDynamicCode) : -1)
              << ", CFG " << (guard_known ? int(guard.EnableControlFlowGuard) : -1)
              << ", user shadow stack " << (shadow_known ? int(shadow.EnableUserShadowStack) : -1) << '\n';
    return avx && dynamic_known && !dynamic.ProhibitDynamicCode;
}

void verify_selected_actor_gateway()
{
    constexpr std::uint64_t base = 0x140000000, stack = 0xa83000, actor = 0x420000, user = 0x430000;
    constexpr auto guard = stack + 0xf8;
    static constexpr std::array<std::uint8_t, 5> call_bytes{0xe8, 0x75, 0xb6, 0x34, 0x01};
    static constexpr std::array<std::uint8_t, 5> return_bytes{0x90, 0x80, 0x7d, 0x08, 0x00};
    static constexpr std::array<std::uint8_t, 49> selection_gate{
        0x48, 0x8b, 0x05, 0x74, 0xdf, 0xbd, 0x06, 0x48, 0x8b, 0x50, 0x30, 0x48,
        0x8b, 0x4d, 0x20, 0x48, 0x8b, 0x81, 0xa0, 0x00, 0x00, 0x00, 0x48, 0x39,
        0x42, 0x58, 0x0f, 0x85, 0x03, 0x01, 0x00, 0x00, 0x80, 0xb9, 0x94, 0x00,
        0x00, 0x00, 0x00, 0x0f, 0x84, 0xf6, 0x00, 0x00, 0x00, 0x48, 0x8d, 0x55,
        0xf8,
    };
    constexpr std::array<pywel::WindowsFieldRelayPlacement, 2> placements{{
        {pywel::selected_player_guard_call, base - 0x2000, 1024},
        {pywel::selected_player_guard_return, base - 0x1000, 1024},
    }};
    struct Capture {
        std::array<std::uint8_t, 0x31> guards{};
        std::array<std::uint8_t, 0xa8> actor_bytes{};
        pywel::ObservedNativeSelectedActor selected{};
        unsigned reads = 0;
        unsigned deliveries = 0;
        bool changed_return_site = false;
        bool changed_selection_gate = false;
    } capture;
    const auto put = [](auto& bytes, std::size_t at, std::uint64_t value) {
        std::memcpy(bytes.data() + at, &value, sizeof(value));
    };
    put(capture.guards, 0, base + 0x5900468);
    put(capture.guards, 8, actor);
    capture.guards[0x10] = 1;
    put(capture.guards, 0x20, base + 0x5900448);
    put(capture.guards, 0x28, actor);
    capture.guards[0x30] = 1;
    put(capture.actor_bytes, 0, base + 0x5914848);
    capture.actor_bytes[0x94] = 1;
    put(capture.actor_bytes, 0xa0, user);

    const auto read_code = [](void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept -> std::size_t {
        if (at == base + 0x5e2185 && out.size() == selection_gate.size()) {
            std::ranges::copy(selection_gate, out.begin());
            if (static_cast<Capture*>(context)->changed_selection_gate) {
                out[0] ^= 1;
            }
            return out.size();
        }
        if (out.size() != call_bytes.size()) {
            return 0;
        }
        if (at == base + pywel::selected_player_guard_call) {
            std::ranges::copy(call_bytes, out.begin());
        } else if (at == base + pywel::selected_player_guard_return) {
            std::ranges::copy(return_bytes, out.begin());
            if (static_cast<Capture*>(context)->changed_return_site) {
                out[0] = 0xcc;
            }
        } else {
            return 0;
        }
        return out.size();
    };
    const auto read_guard = [](void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept -> std::size_t {
        auto& state = *static_cast<Capture*>(context);
        ++state.reads;
        if (at == guard && out.size() == state.guards.size()) {
            std::ranges::copy(state.guards, out.begin());
        } else if (at == actor && out.size() == state.actor_bytes.size()) {
            std::ranges::copy(state.actor_bytes, out.begin());
        } else {
            return 0;
        }
        return out.size();
    };
    const auto deliver = [](void* context, pywel::ObservedNativeSelectedActor selected) noexcept {
        auto& state = *static_cast<Capture*>(context);
        state.selected = selected;
        ++state.deliveries;
    };
    pywel::WindowsSelectedActorGatewayBinding binding(base, GetCurrentThreadId(), read_guard, deliver, &capture);
    const auto plan = pywel::plan_windows_selected_actor_relays(placements, binding, read_code, &capture);
    require(plan && capture.reads == 0, "selected actor gateway could not plan the original site pair");
    const auto& [before, after] = *plan;
    std::int32_t displacement = 0;
    std::memcpy(&displacement, before.code.resume.data() + 1, sizeof(displacement));
    require(before.code.site_size == 5 && before.code.resume[0] == 0xe9
                && static_cast<std::int64_t>(before.code.replay + 5) + displacement == 0x14192d830
                && after.code.site == before.code.site + 5 && after.code.site_size == 5
                && after.code.replay_size == 6 && after.code.resume[5] == 0xc3
                && std::ranges::equal(return_bytes, std::span(after.code.resume).first(5)),
            "selected actor gateway changed the native callee, return address or inline replay");
    capture.changed_return_site = true;
    require(!pywel::plan_windows_selected_actor_relays(placements, binding, read_code, &capture),
            "selected actor gateway planned a partial pair after the return instruction changed");
    capture.changed_return_site = false;
    capture.changed_selection_gate = true;
    require(!pywel::plan_windows_selected_actor_relays(placements, binding, read_code, &capture),
            "selected actor gateway admitted a changed selection gate");

    const auto target = binding.target();
    GatewaySnapshot call{}, result{};
    call.rip = before.code.site;
    call.rsp = stack;
    call.gpr[0] = user;
    call.gpr[2] = actor;
    call.gpr[3] = guard;
    result.rip = after.code.site;
    result.rsp = stack;
    result.gpr[0] = guard;
    const auto observe = [&](const GatewaySnapshot* snapshot) { target.observe(snapshot, target.context); };
    observe(&result);
    observe(&call);
    std::jthread foreign([&] { observe(&result); });
    foreign.join();
    require(capture.reads == 0, "an unpaired or foreign return read the actor");
    observe(&result);
    observe(&result);
    require(capture.reads == 2 && capture.deliveries == 1
                && capture.selected.actor == actor && capture.selected.selected_user == user,
            "selected actor callback did not use the captured registers and guarded stack");
    observe(&call);
    observe(nullptr);
    observe(&result);
    require(capture.reads == 2 && capture.deliveries == 1, "selected actor callback reused a lost call");
}

void verify_water_update_gateway()
{
    using namespace pywel;
    constexpr std::uint64_t base = 0x140000000, stack = 0xa10000, physics = 0x500000, owner = 0x600000;
    constexpr auto publisher_stack = stack - 0x280;
    constexpr auto consumer_stack = stack + 0x1a0 - 0x80;
    constexpr auto packet = publisher_stack + 0x68;
    constexpr std::array<WindowsFieldRelayPlacement, water_update_relay_count> placements{{
        {support_movement_call, base - 0x9000, 1024},
        {support_physics_update_call, base - 0x8000, 1024},
        {support_physics_return_capture, base - 0x7000, 1024},
        {support_publisher_capture, base - 0x6000, 1024},
        {support_after_key_store, base - 0x5000, 1024},
        {support_subkey_store, base - 0x4000, 1024},
        {support_primary_key_load, base - 0x3000, 1024},
        {support_primary_key_fallback, base - 0x2000, 1024},
        {support_primary_key_dispatch, base - 0x1000, 1024},
        {support_movement_guard_return, base - 0xa000, 1024},
        {support_scheduled_call, base - 0xc000, 1024},
        {support_scheduled_return, base - 0xb000, 1024},
        {support_contact_call, base - 0xd000, 1024},
        {support_selected_hit, base - 0xe000, 1024},
    }};
    struct Code { std::uint32_t rva; std::uint8_t size; std::array<std::uint8_t, 26> bytes; };
    static constexpr std::array code{
        Code{0xb08784, 5, {0xe8, 0xc7, 0xdc, 0xe5, 0xff}},
        Code{0x9667bb, 5, {0xe8, 0x60, 0xc7, 0x01, 0x03}},
        Code{0x9667c0, 8, {0x4c, 0x8d, 0x9c, 0x24, 0x80, 0x01, 0, 0}},
        Code{0x9667c8, 8, {0x49, 0x8b, 0x5b, 0x20, 0x49, 0x8b, 0x73, 0x28}},
        Code{0x397f710, 9, {0x40, 0x53, 0x55, 0x41, 0x54, 0x48, 0x83, 0xec, 0x40}},
        Code{0x397f719, 7, {0x80, 0xb9, 0xee, 0x02, 0, 0, 0}},
        Code{0x397f9c1, 3, {0x48, 0x89, 0x01}},
        Code{0x397f9c4, 7, {0x48, 0x8b, 0x8b, 0xc0, 0x02, 0, 0}},
        Code{0x397f9cb, 17, {0x8b, 0x87, 0x80, 0, 0, 0, 0x89, 0x81, 0xd0, 1, 0, 0, 0xe9, 0x86, 0, 0, 0}},
        Code{support_subkey_store, 6, {0x89, 0x81, 0xd0, 1, 0, 0}},
        Code{0xb0267f, 9, {0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x60}},
        Code{0xb02754, 7, {0x49, 0x8b, 0x80, 0xc0, 0x02, 0, 0}},
        Code{0xb0275b, 7, {0x4c, 0x8b, 0xb0, 0xc0, 0x01, 0, 0}},
        Code{0xb02762, 6, {0x49, 0x83, 0xfe, 0xff, 0x75, 7}},
        Code{0xb02768, 7, {0x4c, 0x8b, 0xb0, 0xc8, 0x01, 0, 0}},
        Code{0xb0276f, 8, {0x49, 0x8b, 0xd6, 0x48, 0x8d, 0x4c, 0x24, 0x28}},
        Code{0xb0878d, 8, {0x48, 0x8b, 0xcf, 0xe8, 0xdb, 0x9e, 0xff, 0xff}},
        Code{0xb02777, 5, {0xe8, 0x54, 0x02, 0xac, 0xff}},
        Code{0x96645f, 17, {0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0x6c, 0x24, 0x80,
                             0x48, 0x81, 0xec, 0x80, 1, 0, 0}},
        Code{0x9664c1, 12, {0x48, 0x8d, 0x8d, 0xb0, 0, 0, 0, 0xe8, 0x13, 0xdf, 0xa7, 0xff}},
        Code{0x9664cd, 8, {0x90, 0x48, 0x8b, 0x07, 0x48, 0x8b, 0x48, 0x68}},
        Code{0x9993ea, 23, {0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56,
                             0x41, 0x57, 0x48, 0x8d, 0x68, 0xa1, 0x48, 0x81, 0xec, 0xf8, 0, 0, 0}},
        Code{0x9a0703, 5, {0xe8, 0x98, 0, 0, 0}},
        Code{0x9a0738, 5, {0xe8, 0x63, 0, 0, 0}},
        Code{0x9a0833, 5, {0xe9, 0xa8, 0x8b, 0xff, 0xff}},
        Code{0x999460, 7, {0x48, 0x8b, 0x03, 0x48, 0x8b, 0x48, 0x68}},
        Code{0x99946f, 7, {0x48, 0x8b, 0x89, 0xa0, 0x01, 0, 0}},
        Code{0x999476, 5, {0xe8, 0x15, 0xf2, 0x16, 0}},
        Code{0x99947b, 7, {0x48, 0x83, 0xc3, 0x08, 0x48, 0x3b, 0xdf}},
        Code{0xb0869a, 5, {0x57, 0x48, 0x83, 0xec, 0x30}},
        Code{0x397f0db, 5, {0xe8, 0xf0, 0x20, 0x00, 0x00}},
        Code{0x1311bd7, 8, {0x89, 0x83, 0x80, 0x00, 0x00, 0x00, 0x33, 0xc0}},
        Code{0x3982f23, 26, {
              0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56,
              0x41, 0x57, 0x48, 0x8d, 0xa8, 0x08, 0xf9, 0xff, 0xff, 0x48,
              0x81, 0xec, 0xb8, 0x07, 0x00, 0x00}},
        Code{0x3983470, 5, {0xe8, 0xfb, 0x79, 0xff, 0xff}},
        Code{0x397ae73, 24, {
              0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57,
              0x48, 0x8d, 0xa8, 0xa8, 0xf2, 0xff, 0xff, 0x48, 0x81, 0xec,
              0x20, 0x0e, 0x00, 0x00}},
        Code{0x397b017, 5, {0xe8, 0x64, 0x38, 0x00, 0x00}},
        Code{0x397e883, 22, {
              0x55, 0x53, 0x56, 0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d,
              0xa8, 0xc8, 0xfd, 0xff, 0xff, 0x48, 0x81, 0xec, 0x08, 0x03,
              0x00, 0x00}},
        Code{0x397f0d1, 10, {0x48, 0x8d, 0x95, 0xc0, 0x00, 0x00, 0x00, 0x48, 0x8b, 0xcb}},
        Code{0x39812e9, 10, {0x48, 0x83, 0xc4, 0x30, 0x5f, 0xe9, 0x8d, 0x6d, 0x00, 0x00}},
        Code{0x3988085, 24, {
              0x57, 0x48, 0x83, 0xec, 0x70, 0x48, 0x8b, 0xf9, 0x48, 0x8b,
              0xda, 0x48, 0x8b, 0x89, 0xb0, 0x01, 0x00, 0x00, 0x48, 0x8b,
              0x01, 0xff, 0x50, 0x10}},
        Code{0x1311810, 4, {0x48, 0x83, 0xec, 0x38}},
        Code{0x131182c, 5, {0xe8, 0x0f, 0x00, 0x00, 0x00}},
        Code{0x1311854, 26, {
              0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56,
              0x41, 0x57, 0x48, 0x8d, 0xa8, 0x98, 0xf3, 0xff, 0xff, 0x48,
              0x81, 0xec, 0x28, 0x0d, 0x00, 0x00}},
        Code{0x1311a61, 4, {0x4c, 0x8b, 0x75, 0x70}},
        Code{0x1311bc9, 14, {
              0x4a, 0x8b, 0x44, 0x37, 0x40, 0x48, 0x89, 0x43, 0x78, 0x42,
              0x8b, 0x44, 0x37, 0x48}},
    };
    struct Capture {
        WaterUpdateEvent last{};
        std::uint32_t altered_rva = 0;
        std::uint64_t outer_return = base + support_movement_return;
        unsigned deliveries = 0;
        unsigned stack_reads = 0;
        bool short_read = false;
    } capture;
    const auto read = [](void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept -> std::size_t {
        auto& state = *static_cast<Capture*>(context);
        for (const auto& source : code) {
            if (address == base + source.rva && out.size() == source.size) {
                std::copy_n(source.bytes.begin(), source.size, out.begin());
                if (state.altered_rva == source.rva) {
                    out[0] ^= 1;
                }
                return out.size();
            }
        }
        ++state.stack_reads;
        static_assert(stack + 0x198 == consumer_stack + 0x78);
        const auto value = address == stack + 0x198 ? state.outer_return
            : address == publisher_stack + 0x58 ? base + 0x397f112
            : address == stack + 0x1e0 + support_scheduler_frame_bytes ? base + support_scheduler_first_phase_return : 0;
        if (!value || out.size() != sizeof(value) || state.short_read) {
            return 0;
        }
        std::memcpy(out.data(), &value, sizeof(value));
        return out.size();
    };
    const auto deliver = [](void* context, const WaterUpdateEvent& event) noexcept {
        auto& state = *static_cast<Capture*>(context);
        state.last = event;
        ++state.deliveries;
    };

    WindowsWaterUpdateGatewayBinding binding(base, GetCurrentThreadId(), read, deliver, &capture);
    const auto plan = plan_windows_water_update_relays(placements, binding, read, &capture);
    require(plan && capture.stack_reads == 0 && (*plan)[2].code.resume[8] == 0xc3
                && (*plan)[3].code.resume[7] == 0xc3 && (*plan)[4].code.resume[7] == 0xc3
                && (*plan)[5].code.prefix_size == 6 && (*plan)[5].code.resume[0] == 0xc3
                && (*plan)[8].code.resume[0] == 0xe9
                && (*plan)[12].code.resume[0] == 0xe9 && (*plan)[13].code.resume[8] == 0xc3,
            "could not plan the support and consumer capture sites");
    for (const auto rva : {support_physics_update_return, support_publisher_entry,
                           0x397f9c1u, 0x397f9cbu, support_subkey_store, 0xb02762u, 0xb0878du, 0x9664c1u,
                           0x1311854u, 0x1311bc9u, 0x9993eau, 0x9a0703u, 0x9a0738u, 0x9a0833u}) {
        capture.altered_rva = rva;
        require(!plan_windows_water_update_relays(placements, binding, read, &capture),
                "a changed native stack anchor admitted the update plan");
    }

    const auto target = binding.target();
    GatewaySnapshot snapshot{};
    const auto observe = [&](std::uint32_t rva, std::uint64_t at) {
        snapshot.rip = base + rva;
        snapshot.rsp = at;
        target.observe(&snapshot, target.context);
    };
    snapshot.gpr[2] = physics;
    snapshot.gpr[3] = packet;
    observe(support_contact_call, stack);
    const auto* contact = std::get_if<NativeWaterContactCall>(&capture.last);
    require(contact && contact->stack == stack && contact->packet == packet && contact->physics == physics,
            "contact call did not capture RCX and RDX");
    snapshot.gpr[1] = packet;
    snapshot.gpr[13] = 0x450000;
    snapshot.gpr[6] = 0x58;
    snapshot.gpr[0] = 0x100000004;
    observe(support_selected_hit, stack - 0xe30);
    const auto* hit = std::get_if<NativeWaterSelectedHit>(&capture.last);
    require(hit && hit->stack == stack - 0xe30 && hit->packet == packet && hit->entries == 0x450000
                && hit->entry_offset == 0x58 && hit->subkey == 4 && capture.stack_reads == 0,
            "selected hit did not capture RBX, R14, RDI and EAX");
    capture.deliveries = 0;
    snapshot.gpr[12] = 0x430000;
    snapshot.gpr[1] = 0x430020;
    snapshot.gpr[2] = owner;
    observe(support_scheduled_call, stack + 0x1e0);
    const auto* scheduled = std::get_if<NativeWaterSchedulerBoundary>(&capture.last);
    require(scheduled && scheduled->scheduler == 0x430000 && scheduled->actor_slot == 0x430020
                && scheduled->stack == stack + 0x1e0 && scheduled->movement_owner == owner
                && scheduled->phase_return == support_scheduler_first_phase_return,
            "scheduler gateway lost the native actor slot or owner");
    snapshot.gpr[6] = owner;
    observe(support_movement_call, stack + 0x1a0);
    const auto* movement = std::get_if<NativeWaterMovementCall>(&capture.last);
    require(movement && movement->stack == stack + 0x1a0 && movement->movement_owner == owner,
            "movement capture did not use native RDI and RSP");
    snapshot.gpr[0] = stack + 0x1b0;
    snapshot.gpr[5] = physics;
    snapshot.gpr[6] = 0x420068;
    snapshot.gpr[13] = 0x420000;
    observe(support_movement_guard_return, stack);
    const auto* guard = std::get_if<NativeWaterMovementGuardReturn>(&capture.last);
    require(guard && guard->rva == support_movement_guard_return && guard->stack == stack
                && guard->movement == 0x420000 && guard->actor_slot == 0x420068
                && guard->guard == stack + 0x1b0 && guard->physics == physics && capture.stack_reads == 1,
            "movement guard capture lost the protected actor slot, lock or physics registers");
    snapshot.gpr[2] = physics;
    observe(support_physics_update_call, stack);
    const auto* start = std::get_if<NativeWaterPhysicsBoundary>(&capture.last);
    require(start && start->rva == support_physics_update_call && start->stack == stack
                && start->physics == physics && capture.stack_reads == 2,
            "physics call did not verify the native movement caller and incoming RCX");

    snapshot.gpr[3] = packet;
    observe(support_publisher_capture, publisher_stack);
    const auto* publisher = std::get_if<NativeWaterPublisherEntry>(&capture.last);
    require(publisher && publisher->entry.rva == support_publisher_entry
                && publisher->entry.stack == publisher_stack + 0x58 && publisher->entry.physics == physics
                && publisher->packet == packet && publisher->caller_return_rva == 0x397f112,
            "publisher capture lost the incoming registers or native return slot");

    constexpr std::uint64_t record = 0x550000, key_value = 0x320001;
    snapshot.gpr[0] = key_value;
    snapshot.gpr[1] = physics;
    snapshot.gpr[2] = record + 0x1c0;
    snapshot.gpr[6] = packet;
    observe(support_after_key_store, publisher_stack);
    const auto* key = std::get_if<NativeWaterSupportStoreResult>(&capture.last);
    require(key && key->boundary.rva == support_after_key_store && key->boundary.stack == publisher_stack
                && key->boundary.physics == physics && key->packet == packet
                && key->record_register == record + 0x1c0 && key->value == key_value,
            "positive key capture did not preserve RBX, RDI, RCX and RAX");
    constexpr std::uint32_t subkey_value = 0xd2c3b4a5;
    snapshot.gpr[0] = subkey_value;
    snapshot.gpr[2] = record;
    observe(support_subkey_store, publisher_stack);
    const auto* subkey = std::get_if<NativeWaterSupportStoreResult>(&capture.last);
    require(subkey && subkey->boundary.rva == support_after_subkey_store && subkey->boundary.stack == publisher_stack
                && subkey->boundary.physics == physics && subkey->packet == packet
                && subkey->record_register == record && subkey->value == subkey_value,
            "post-store capture lost the actual record or subkey");

    struct ReplayedStore {
        std::array<std::uint8_t, 0x1d4> record{};
        std::uint32_t stored = 0;
        std::uint64_t rax = 0;
        std::uint64_t flags = 0;
        unsigned callbacks = 0;
    } replayed;
    const auto observe_store = [](const GatewaySnapshot* saved, void* context) noexcept {
        auto& observed_store = *static_cast<ReplayedStore*>(context);
        std::memcpy(&observed_store.stored, observed_store.record.data() + 0x1d0, sizeof(observed_store.stored));
        observed_store.rax = saved->gpr[0];
        observed_store.flags = saved->flags;
        ++observed_store.callbacks;
    };
    const auto& subkey_relay = (*plan)[5].code;
    const auto replay_image = generate_windows_field_gateway(subkey_relay.site, {observe_store, &replayed},
        std::span(subkey_relay.resume).first(subkey_relay.replay_size),
        std::span(subkey_relay.original).first(subkey_relay.prefix_size));
    require(replay_image.has_value(), "could not materialize the executable subkey relay");
    SyntheticGateway store_memory;
    const auto entry = store_memory.install(*replay_image);
    const auto flags = run_support_subkey_store_fixture(
        entry, reinterpret_cast<std::uintptr_t>(replayed.record.data()), subkey_value);
    require(replayed.callbacks == 1 && replayed.stored == subkey_value && replayed.rax == subkey_value
                && (replayed.flags & 1) && (flags & 1) && store_memory.unregister(),
            "subkey store did not execute before its callback or changed native flags");

    snapshot.gpr[2] = 0;
    snapshot.gpr[5] = physics;
    observe(support_physics_return_capture, stack);
    const auto* finish = std::get_if<NativeWaterPhysicsBoundary>(&capture.last);
    require(finish && finish->rva == support_physics_return_capture && finish->stack == stack
                && finish->physics == physics && capture.stack_reads == 4,
            "physics return did not use RSI before the native restore");
    capture.outer_return = base + 0xb08795;
    snapshot.gpr[0] = record;
    snapshot.gpr[4] = owner;
    snapshot.gpr[7] = physics;
    observe(support_primary_key_load, consumer_stack);
    const auto* load = std::get_if<NativeWaterPrimaryKeyLoad>(&capture.last);
    require(load && load->rva == support_primary_key_load && load->stack == consumer_stack
                && load->movement_owner == owner && load->physics == physics && load->record == record,
            "primary-load capture lost its owner, physics or record registers");
    observe(support_primary_key_fallback, consumer_stack);
    load = std::get_if<NativeWaterPrimaryKeyLoad>(&capture.last);
    require(load && load->rva == support_primary_key_fallback, "fallback load was not distinct");
    snapshot.gpr[2] = consumer_stack + 0x28;
    snapshot.gpr[3] = key_value;
    snapshot.gpr[13] = key_value;
    observe(support_primary_key_dispatch, consumer_stack);
    const auto* dispatch = std::get_if<NativeWaterPrimaryKeyRead>(&capture.last);
    require(dispatch && dispatch->rva == support_primary_key_dispatch && dispatch->caller_return_rva == 0xb08795
                && dispatch->stack == consumer_stack && dispatch->movement_owner == owner
                && dispatch->physics == physics && dispatch->record == record && dispatch->key == key_value,
            "primary consumer capture lost the actual dispatch key or caller");
    ++snapshot.gpr[13];
    observe(support_primary_key_dispatch, consumer_stack);
    require(std::holds_alternative<std::monostate>(capture.last), "inconsistent dispatch arguments were admitted");

    capture.outer_return = base + support_movement_return + 1;
    observe(support_physics_update_call, stack);
    require(std::holds_alternative<std::monostate>(capture.last), "an unrelated caller supplied a physics update");
    capture.short_read = true;
    observe(support_publisher_capture, publisher_stack);
    require(std::holds_alternative<std::monostate>(capture.last), "short publisher read was not reported as loss");
    capture.short_read = false;
    snapshot.gpr[12] = 0x430000;
    snapshot.gpr[1] = 0x430020;
    observe(support_scheduled_return, stack + 0x1e0);
    scheduled = std::get_if<NativeWaterSchedulerBoundary>(&capture.last);
    require(scheduled && scheduled->rva == support_scheduled_return && scheduled->scheduler == 0x430000
                && scheduled->actor_slot == 0x430020 && scheduled->movement_owner == 0
                && scheduled->phase_return == support_scheduler_first_phase_return,
            "scheduler return did not preserve the original call identity");
    std::jthread foreign([&] { observe(support_physics_return_capture, stack); });
    foreign.join();
    require(capture.deliveries == 15 && capture.stack_reads == 9, "a foreign thread reached the support capture sink");
}

void verify_water_presence_gateway()
{
    using namespace pywel;
    constexpr std::uint64_t base = 0x140000000, stack = 0xa10000;
    constexpr std::array<WindowsFieldRelayPlacement, water_presence_relay_count> placements{{
        {support_presence_entry, base - 0x7000, 1024},
        {support_presence_row, base - 0x2000, 1024},
        {support_presence_return, base - 0x1000, 1024},
    }};
    constexpr std::array<WindowsFieldRelayPlacement, water_active_relay_count> active_placements{{
        {active_shape_predicate_entry, base - 0x6000, 1024},
        {active_shape_predicate_row, base - 0x5000, 1024},
        {active_shape_return_positive, base - 0x4000, 1024},
        {active_shape_return_negative, base - 0x3000, 1024},
    }};
    struct Code { std::uint32_t rva; std::uint8_t size; std::array<std::uint8_t, 17> bytes; };
    static constexpr std::array code{
        Code{0x3ccfef6, 6, {0x4c, 0x8b, 0xca, 0x48, 0x8b, 0xd9}},
        Code{0x3ccff72, 5, {0x44, 0x39, 0x4c, 0x0a, 0x50}},
        Code{0x3ccff6b, 7, {0xf6, 0x44, 0x0a, 0x54, 0x03, 0x74, 0x0f}},
        Code{0x3ccff77, 4, {0x75, 0x08, 0xb0, 0x01}},
        Code{0x3509a9a, 8, {0x49, 0x8b, 0x5b, 0x20, 0x49, 0x8b, 0x73, 0x28}},
        Code{0x3ccfef0, 6, {0x40, 0x53, 0x48, 0x83, 0xec, 0x20}},
        Code{0x3d0c940, 6, {0x40, 0x53, 0x48, 0x83, 0xec, 0x40}},
        Code{0x5c29df, 5, {0x57, 0x48, 0x83, 0xec, 0x30}},
        Code{0x350979f, 17, {0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0x6c, 0x24, 0xc0,
                             0x48, 0x81, 0xec, 0x40, 1, 0, 0}},
        Code{0x3509a92, 8, {0x4c, 0x8d, 0x9c, 0x24, 0x40, 1, 0, 0}},
        Code{0x5c2a25, 5, {0xe8, 0x16, 0x9f, 0x74, 0x03}},
        Code{0x3d0c95a, 3, {0xff, 0x50, 0x70}},
        Code{0x3509872, 3, {0xff, 0x50, 0x70}},
        Code{0x3509875, 5, {0xe9, 0x18, 0x02, 0x00, 0x00}},
        Code{0x3509888, 8, {0xff, 0x50, 0x70, 0xe9, 0x02, 0x02, 0x00, 0x00}},
        Code{0x3509a52, 3, {0xff, 0x50, 0x70}},
        Code{0x3ccff90, 6, {0x40, 0x53, 0x48, 0x83, 0xec, 0x20}},
        Code{0x3ccff96, 6, {0x4c, 0x8b, 0xca, 0x48, 0x8b, 0xd9}},
        Code{0x3cd0016, 8, {0xf6, 0x84, 0x08, 0x8c, 0, 0, 0, 1}},
        Code{0x3cd001e, 4, {0x74, 0x08, 0xb0, 1}},
        Code{0x3cd0008, 14, {
            0xf6, 0x44, 0x08, 0x54, 0x03, 0x74, 0x19, 0x44, 0x39, 0x4c, 0x08, 0x50,
            0x75, 0x12,
        }},
        Code{0x3cbcd60, 14, {
            0x49, 0x8b, 0x14, 0x24, 0x48, 0x8b, 0x06, 0x48, 0x8b, 0x14, 0x13, 0x48,
            0x8b, 0xce,
        }},
        Code{0x3cbcd6e, 3, {0xff, 0x50, 0x78}},
        Code{0x3cbcd71, 8, {0x84, 0xc0, 0x0f, 0x84, 0x14, 0x01, 0, 0}},
        Code{0x3cbcd79, 7, {0x49, 0x8b, 0x14, 0x24, 0x48, 0x8b, 0x06}},
        Code{0x3cbcdd1, 5, {0xe9, 0xbc, 0x00, 0x00, 0x00}},
        Code{0x3cbce8d, 5, {0xc4, 0xc1, 0x78, 0x28, 0xc1}},
        Code{0x3cbce92, 3, {0x49, 0x8b, 0x07}},
    };
    struct Capture {
        WaterUpdateEvent last{};
        std::uint32_t changed_rva = 0;
        unsigned reads = 0;
    } capture;
    const auto read = [](void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept -> std::size_t {
        auto& state = *static_cast<Capture*>(context);
        ++state.reads;
        for (const auto& source : code) {
            if (address == base + source.rva && out.size() == source.size) {
                std::copy_n(source.bytes.begin(), source.size, out.begin());
                if (state.changed_rva == source.rva) {
                    out[0] ^= 1;
                }
                return out.size();
            }
        }
        return 0;
    };
    const auto deliver = [](void* context, const WaterUpdateEvent& event) noexcept {
        static_cast<Capture*>(context)->last = event;
    };
    WindowsWaterUpdateGatewayBinding binding(base, GetCurrentThreadId(), read, deliver, &capture);
    const auto plan = plan_windows_water_presence_relays(placements, binding, read, &capture);
    require(plan && (*plan)[0].code.resume[6] == 0xc3 && (*plan)[1].code.resume[5] == 0xc3
                && (*plan)[2].code.resume[8] == 0xc3,
            "the exact presence gateways did not plan");
    for (const auto rva : {0x350979fu, 0x3509a92u, 0x3509872u, 0x3509888u, 0x3509a52u, 0x3ccff77u}) {
        capture.changed_rva = rva;
        require(!plan_windows_water_presence_relays(placements, binding, read, &capture),
                "a changed presence prologue, call or return anchor was admitted");
    }
    const auto active_plan = plan_windows_water_active_relays(active_placements, binding, read, &capture);
    require(active_plan && (*active_plan)[1].code.resume[8] == 0xc3
                && (*active_plan)[3].code.site + (*active_plan)[3].code.site_size == base + 0x3cbce92
                && (*active_plan)[3].code.resume[5] == 0xc3,
            "the active shape relays overlapped the native shared continuation");
    for (const auto rva : {0x3cbcd60u, 0x3cbcd71u, 0x3cbcdd1u, 0x3cbce92u, 0x3cd0008u}) {
        capture.changed_rva = rva;
        require(!plan_windows_water_active_relays(active_placements, binding, read, &capture),
                "a changed native active argument or branch was admitted");
    }
    const auto prior_reads = capture.reads;
    const auto target = binding.target();
    GatewaySnapshot snapshot{};
    snapshot.rip = base + support_presence_entry;
    snapshot.rsp = stack - 0x220;
    snapshot.gpr[2] = 0x500020;
    snapshot.gpr[3] = 0x12340000;
    target.observe(&snapshot, target.context);
    const auto* entry = std::get_if<NativeWaterSupportPresenceEntry>(&capture.last);
    require(entry && entry->rva == support_presence_entry && entry->stack == snapshot.rsp
                && entry->receiver == 0x500020 && entry->key == 0x12340000,
            "presence entry did not preserve its native receiver and key");
    snapshot.rip = base + support_presence_row;
    snapshot.gpr[1] = 0x500020;
    snapshot.gpr[2] = 0x600000;
    snapshot.gpr[3] = 0x180;
    snapshot.gpr[8] = 0x01000002;
    target.observe(&snapshot, target.context);
    const auto* presence_row = std::get_if<NativeWaterSupportPresenceRow>(&capture.last);
    require(presence_row && presence_row->rva == support_presence_row && presence_row->stack == snapshot.rsp
                && presence_row->receiver == 0x500020 && presence_row->page == 0x600000
                && presence_row->row_offset == 0x180 && presence_row->handle == 0x01000002,
            "presence row did not preserve the game's page, row and packed handle");
    snapshot.rip = base + support_presence_return;
    snapshot.rsp = stack - 0x1f0;
    snapshot.gpr[0] = 0xfeed0001;
    target.observe(&snapshot, target.context);
    const auto* result = std::get_if<NativeWaterSupportPresenceReturn>(&capture.last);
    require(result && result->rva == support_presence_return && result->stack == snapshot.rsp
                && result->al == 1 && capture.reads == prior_reads,
            "presence return did not capture only AL and its stack");
    snapshot.rip = base + active_shape_predicate_entry;
    snapshot.rsp = stack - 0x30;
    snapshot.gpr[2] = 0x500020;
    snapshot.gpr[3] = 0x12340000;
    target.observe(&snapshot, target.context);
    const auto* active_entry = std::get_if<NativeWaterActivePredicateEntry>(&capture.last);
    require(active_entry && active_entry->receiver == 0x500020 && active_entry->token_argument == 0x12340000,
            "active predicate lost the incoming receiver or token");
    snapshot.rip = base + active_shape_predicate_row;
    snapshot.gpr[1] = 0x500020;
    snapshot.gpr[0] = 0x600000;
    snapshot.gpr[2] = 0x180;
    snapshot.gpr[7] = 7;
    snapshot.gpr[8] = 0x10000;
    target.observe(&snapshot, target.context);
    const auto* row = std::get_if<NativeWaterActivePredicateResult>(&capture.last);
    require(row && row->stack == snapshot.rsp && row->receiver == 0x500020 && row->page == 0x600000
                && row->row_offset == 0x180 && row->page_index == 7 && row->handle == 0x10000,
            "active predicate row capture lost the game's computed handle or page");
    snapshot.rip = base + active_shape_return_positive;
    snapshot.rsp = stack;
    snapshot.gpr[5] = 0x500020;
    snapshot.gpr[0] = 1;
    target.observe(&snapshot, target.context);
    const auto* active_return = std::get_if<NativeWaterActiveShapeReturn>(&capture.last);
    require(active_return && active_return->rva == active_shape_return_positive && active_return->stack == stack
                && active_return->receiver == 0x500020 && active_return->al == 1 && capture.reads == prior_reads,
            "active continuation did not capture the native return");

}

void verify_water_diagnostic_bindings()
{
    using namespace pywel;
    constexpr std::uint64_t image = 0x140000000, stack = 0xa20000, actor = 0x420000;
    constexpr std::uint64_t slot = 0x430000, user = 0x440000, owner = 0x450000;
    struct Fixture {
        std::array<std::uint8_t, 0x31> guards{};
        std::array<std::uint8_t, 0xa8> actor_bytes{};
        unsigned reads = 0;
        unsigned copies = 0;
    } fixture;
    const auto put = [](auto& bytes, std::size_t at, std::uint64_t value) {
        std::memcpy(bytes.data() + at, &value, sizeof(value));
    };
    put(fixture.guards, 0, image + 0x5900468);
    put(fixture.guards, 8, actor);
    fixture.guards[0x10] = 1;
    put(fixture.guards, 0x20, image + 0x5900448);
    put(fixture.guards, 0x28, actor);
    fixture.guards[0x30] = 1;
    put(fixture.actor_bytes, 0, image + 0x5914848);
    fixture.actor_bytes[0x94] = 1;
    put(fixture.actor_bytes, 0xa0, user);
    const auto read = [](void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept -> std::size_t {
        auto& data = *static_cast<Fixture*>(context);
        ++data.reads;
        if (at == slot && out.size() == sizeof(std::uint64_t)) {
            constexpr auto actor_pointer = actor;
            std::memcpy(out.data(), &actor_pointer, out.size());
        } else if (at == stack + support_scheduler_frame_bytes && out.size() == sizeof(std::uint64_t)) {
            constexpr auto parent = image + support_scheduler_second_phase_return;
            std::memcpy(out.data(), &parent, out.size());
        } else if (at == stack + 0xf8 && out.size() == data.guards.size()) {
            std::ranges::copy(data.guards, out.begin());
        } else if (at == actor && out.size() == data.actor_bytes.size()) {
            std::ranges::copy(data.actor_bytes, out.begin());
        } else {
            return 0;
        }
        return out.size();
    };
    const auto copies = [](void* context, const WaterUpdateEvent&) noexcept {
        ++static_cast<Fixture*>(context)->copies;
        return WaterDiagnosticCopies{};
    };
    WindowsWaterDiagnosticBindings bindings(image, GetCurrentThreadId(), read, copies, &fixture);
    std::array<WindowsFieldRelayPlacement, water_diagnostic_relay_count> invalid{};
    invalid[0] = {selected_player_guard_call, image - 0x1000, 1024};
    invalid[1] = {selected_player_guard_return, image - 0x800, 1024};
    invalid[2] = {support_movement_call, image - 0xe00, 1024};
    require(!bindings.plan(invalid, read, &fixture) && fixture.reads == 0,
            "a cross-group overlap reached the native-code reader");

    const auto updates = bindings.update_target();
    const auto selection = bindings.selection_target();
    GatewaySnapshot event{};
    event.rip = image + support_scheduled_call;
    event.rsp = stack;
    event.gpr[12] = 0x460000;
    event.gpr[1] = slot;
    event.gpr[2] = owner;
    updates.observe(&event, updates.context);

    GatewaySnapshot selected{};
    selected.rip = image + selected_player_guard_call;
    selected.rsp = stack;
    selected.gpr[0] = user;
    selected.gpr[2] = actor;
    selected.gpr[3] = stack + 0xf8;
    selection.observe(&selected, selection.context);
    selected.rip = image + selected_player_guard_return;
    selected.gpr[0] = stack + 0xf8;
    selection.observe(&selected, selection.context);

    GatewaySnapshot active{};
    active.rip = image + active_shape_return_positive;
    active.rsp = stack - 0x100;
    active.gpr[0] = 1;
    updates.observe(&active, updates.context);
    event.rip = image + support_scheduled_return;
    updates.observe(&event, updates.context);
    const auto own_counts = bindings.counts();
    require(own_counts && own_counts->scheduled == 1 && own_counts->selected_actors == 1
                && own_counts->selected_in_scheduler == 1 && own_counts->active_positive_in_scheduler == 1
                && own_counts->same_call_overlap == 0 && fixture.reads == 5 && fixture.copies == 3,
            "shared bindings failed to report raw observations separately from qualified overlap");
    bool foreign_counts = true;
    std::jthread foreign([&] {
        updates.observe(&active, updates.context);
        foreign_counts = bindings.counts().has_value();
    });
    foreign.join();
    require(!foreign_counts && fixture.copies == 3, "a foreign thread read or updated the diagnostic");
}

void verify_bound_gateway()
{
    constexpr std::uint64_t base = 0x140000000;
    pywel::FieldObserverCallbacks bound_callbacks(std::nullopt, base, GetCurrentThreadId());
    struct Capture {
        std::uint64_t address = 0;
        std::size_t size = 0;
        unsigned reads = 0;
        unsigned frames = 0;
    } capture;
    const auto read = [](void* context, std::uint64_t address, std::span<std::uint8_t> dest) noexcept -> std::size_t {
        auto& state = *static_cast<Capture*>(context);
        state.address = address;
        state.size = dest.size();
        ++state.reads;
        return 0;
    };
    const auto deliver = [](void* context, std::uint64_t, const pywel::CallbackSeasonFrame&) noexcept {
        ++static_cast<Capture*>(context)->frames;
    };
    pywel::WindowsFieldGatewayBinding binding(bound_callbacks, read, deliver, &capture);

    const std::array<std::uint8_t, 1> replay{0xc3};
    const auto image = pywel::generate_windows_field_gateway(base + pywel::native_field_transition_call,
                                                            binding.target(), replay);
    require(image.has_value(), "could not generate the synthetic bound gateway");
    SyntheticGateway memory;
    gateway_dynamic_entry = memory.install(*image);

    std::jthread foreign(run_generated_inline);
    foreign.join();
    require(capture.reads == 0, "a foreign thread reached the owner read through the gateway");
    run_generated_inline();
    require(capture.reads == 1 && capture.address == 0x10d + 0x28 && capture.size == sizeof(std::uint64_t)
            && capture.frames == 0 && gateway_after.rsp == gateway_expected_rsp,
            "the bound gateway did not pass the copied owner context into its reader");

    bound_callbacks.close();
    run_generated_inline();
    gateway_dynamic_entry = 0;
    require(capture.reads == 1 && capture.frames == 0 && !bound_callbacks.can_reclaim(false) && bound_callbacks.can_reclaim(true)
            && memory.unregister(), "a late gateway bypassed closed admission or retirement failed");
}

}  // namespace

int main()
try {
    if (!standalone_avx_enabled()) {
        std::cerr << "The synthetic gateway executable requires OS-enabled AVX and allowed dynamic code.\n";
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
    const pywel::FieldGatewayTarget observer{fixture_observer, &gateway_cookie};
    require(!pywel::generate_windows_field_gateway(0, observer, std::span(oversized).first(1))
            && !pywel::generate_windows_field_gateway(1, {}, std::span(oversized).first(1))
            && !pywel::generate_windows_field_gateway(1, observer, {})
            && !pywel::generate_windows_field_gateway(1, observer, oversized),
            "invalid gateway inputs passed the byte generator");
    verify_generated_gateway(true);
    verify_generated_gateway(false);
    verify_bound_gateway();
    verify_selected_actor_gateway();
    verify_water_update_gateway();
    verify_water_presence_gateway();
    verify_water_diagnostic_bindings();
    verify_exception_delivery();
    verify_factory_store_order();
    verify_water_factory_gateway_binding();
    verify_wide_vector_preservation();
    std::cout << "The generated gateway forwarded copied context only to its live owner." << '\n';
    std::cout << "Static and generated gateways preserved the tested 256-bit vector state and unwound to their native returns.\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
