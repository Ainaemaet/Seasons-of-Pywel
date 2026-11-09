#include "field_relay_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <iostream>
#include <semaphore>
#include <stdexcept>
#include <thread>

namespace {

using namespace pywel;

constexpr std::uint64_t image_base = 0x140000000;
constexpr std::uint32_t page_bytes = 0x1000;
constexpr std::size_t no_failure = field_relay_count;

void require(bool pass, const char* message)
{
    if (!pass) {
        throw std::runtime_error(message);
    }
}

class DetachedRegistry {
public:
    DetachedRegistry()
    {
        for (std::uint64_t address = 0x160000000; address < 0x180000000; address += 0x1000000) {
            memory_ = VirtualAlloc(reinterpret_cast<void*>(address), field_relay_count * page_bytes,
                                   MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            if (memory_) {
                break;
            }
        }
        require(memory_ != nullptr, "could not reserve detached near gateway pages");
    }

    DetachedRegistry(const DetachedRegistry&) = delete;
    DetachedRegistry& operator=(const DetachedRegistry&) = delete;

    ~DetachedRegistry()
    {
        if (registered != 0) {
            std::terminate();
        }
        VirtualFree(memory_, 0, MEM_RELEASE);
    }

    std::uint64_t address(std::size_t slot) const noexcept
    {
        return reinterpret_cast<std::uintptr_t>(memory_) + slot * page_bytes;
    }

    FieldGatewayRegistry callbacks() noexcept { return {this, add, remove}; }

    bool contains(std::size_t slot, std::uint32_t offset = 0) const noexcept
    {
        DWORD64 base = 0;
        return RtlLookupFunctionEntry(address(slot) + offset, &base, nullptr) != nullptr
            && base == address(slot);
    }

    std::size_t fail_add = no_failure;
    std::size_t fail_remove = no_failure;
    std::size_t added = 0;
    std::size_t registered = 0;

private:
    static bool add(void* context, std::size_t slot, const WindowsFieldRelay& relay) noexcept
    {
        auto& host = *static_cast<DetachedRegistry*>(context);
        if (slot != host.registered || relay.gateway != host.address(slot) || slot == host.fail_add) {
            return false;
        }
        auto* page = reinterpret_cast<void*>(relay.gateway);
        std::memcpy(page, relay.image.bytes.data(), relay.image.used);
        DWORD previous = 0;
        if (!VirtualProtect(page, page_bytes, PAGE_EXECUTE_READ, &previous)
            || !FlushInstructionCache(GetCurrentProcess(), page, relay.image.used)) {
            return false;
        }

        auto& functions = host.functions_[slot];
        for (std::size_t i = 0; i < functions.size(); ++i) {
            const auto range = relay.image.ranges[i];
            functions[i] = {range.begin, range.end, range.unwind};
        }
        if (!RtlAddFunctionTable(functions.data(), static_cast<DWORD>(functions.size()), relay.gateway)) {
            return false;
        }
        ++host.registered;
        ++host.added;
        return true;
    }

    static bool remove(void* context, std::size_t slot) noexcept
    {
        auto& host = *static_cast<DetachedRegistry*>(context);
        if (host.registered != slot + 1 || slot == host.fail_remove
            || !RtlDeleteFunctionTable(host.functions_[slot].data())) {
            return false;
        }
        --host.registered;
        return true;
    }

    void* memory_ = nullptr;
    std::array<std::array<RUNTIME_FUNCTION, 3>, field_relay_count> functions_{};
};

std::size_t unused_reader(void*, std::uint64_t, std::span<std::uint8_t>) noexcept { return 0; }
void unused_sink(void*, std::uint64_t, const CallbackSeasonFrame&) noexcept {}

WindowsFieldRelayPlan build_plan(const DetachedRegistry& host, std::span<const FieldRelayPlacement> placements,
                                  WindowsFieldGatewayBinding& binding, NativeRangeReader read, void* context)
{
    std::array<WindowsFieldRelayPlacement, field_relay_count> layout{};
    for (std::size_t i = 0; i < layout.size(); ++i) {
        layout[i] = {placements[i].site_rva, host.address(i), page_bytes};
    }

    const auto plan = plan_windows_field_relays(image_base, layout, binding, read, context);
    require(plan.has_value(), "could not compose the exact twelve relay images");
    const auto relays = plan->relays();
    for (std::size_t i = 0; i < relays.size(); ++i) {
        const auto& relay = relays[i];
        const auto& tail = relay.image.ranges.back();
        require(relay.code.site == image_base + placements[i].site_rva
                && relay.gateway == host.address(i) && relay.code.replay == relay.gateway + tail.begin
                && tail.end - tail.begin == relay.code.replay_size
                && std::ranges::equal(std::span(relay.image.bytes).subspan(tail.begin, relay.code.replay_size),
                                      std::span(relay.code.resume).first(relay.code.replay_size)),
                "generated bytes do not match the planned replay address or contents");
    }
    // Leave room for the replay and refuse the complete plan if its unwind bytes do not fit.
    const auto tail_end = relays.back().image.ranges.back().end;
    layout.back().capacity = tail_end;
    require(!plan_windows_field_relays(image_base, layout, binding, read, context),
            "incomplete gateway capacity produced a plan");
    layout.back().capacity = page_bytes;
    FieldObserverCallbacks unbound(std::nullopt, image_base, 1);
    WindowsFieldGatewayBinding invalid(unbound, unused_reader, nullptr, nullptr);
    require(!plan_windows_field_relays(image_base, layout, invalid, read, context),
            "a binding without a frame sink produced a plan");
    return *plan;
}

void verify_retirement(DetachedRegistry& host, const WindowsFieldRelayPlan& plan,
                       WindowsFieldGatewayBinding& binding, FieldObserverCallbacks& callbacks)
{
    constexpr std::uint64_t frame_thread = 1;
    FieldObserverCallbacks other_callbacks(std::nullopt, image_base, frame_thread);
    WindowsFieldGatewayBinding other(other_callbacks, unused_reader, unused_sink, nullptr);
    FieldGatewayRegistrations mismatched(other, host.callbacks());
    require(!mismatched.prepare(plan) && host.added == 0,
            "a plan was registered under the wrong callback lifetime");
    FieldGatewayRegistrations registrations(binding, host.callbacks());
    require(!registrations.unwind_ready() && registrations.prepare(plan) && registrations.unwind_ready(),
            "registration was not ready only after all twelve gateways");
    require(!registrations.prepare(plan) && registrations.unwind_ready(), "duplicate preparation changed live metadata");
    for (std::size_t i = 0; i < field_relay_count; ++i) {
        const auto& relay = plan.relays()[i];
        require(std::memcmp(reinterpret_cast<const void*>(host.address(i)), relay.image.bytes.data(),
                            relay.image.used) == 0,
                "the sealed gateway differs from its plan");
        for (const auto& range : relay.image.ranges) {
            require(host.contains(i, range.begin), "Windows did not find a sealed gateway's unwind range");
        }
    }

    struct BlockingRead {
        std::binary_semaphore entered{0};
        std::binary_semaphore resume{0};
    } block;
    const auto pause_read = [](void* context, std::uint64_t, std::span<std::uint8_t>) noexcept -> std::size_t {
        auto& read = *static_cast<BlockingRead*>(context);
        read.entered.release();
        read.resume.acquire();
        return 0;
    };
    CopiedFieldContext copied{};
    copied.rip = image_base + native_field_transition_call;
    copied.rsp = 0x10000;
    copied.r13 = 0x20000;
    copied.rcx = 0x30000;
    std::jthread owner([&] { callbacks.observe(frame_thread, copied, pause_read, &block); });
    const bool entered = block.entered.try_acquire_for(std::chrono::seconds(5));
    const bool held_by_callback = !registrations.retire(true) && host.registered == field_relay_count;
    block.resume.release();
    owner.join();
    const bool held_by_paths = !registrations.retire(false) && host.registered == field_relay_count;
    const bool drained = registrations.retire(true);
    require(entered && held_by_callback && held_by_paths && drained && !registrations.unwind_ready()
            && host.registered == 0 && !registrations.prepare(plan),
            "retirement crossed the callback or relay-path drain boundary");
    for (std::size_t i = 0; i < field_relay_count; ++i) {
        require(!host.contains(i), "retired gateway still has a Windows function table");
    }
}

}  // namespace

void verify_windows_relay_registrations(std::span<const pywel::FieldRelayPlacement> placements,
                                       pywel::NativeRangeReader read, void* context)
{
    {
        DetachedRegistry host;
        FieldObserverCallbacks callbacks(std::nullopt, image_base, 1);
        WindowsFieldGatewayBinding binding(callbacks, unused_reader, unused_sink, nullptr);
        const auto plan = build_plan(host, placements, binding, read, context);
        verify_retirement(host, plan, binding, callbacks);
    }

    {
        DetachedRegistry host;
        FieldObserverCallbacks before(std::nullopt, image_base, 1);
        FieldObserverCallbacks after(std::nullopt, image_base, 1);
        std::optional<WindowsFieldGatewayBinding> reused(std::in_place, before, unused_reader, unused_sink, nullptr);
        const auto plan = build_plan(host, placements, *reused, read, context);
        reused.emplace(after, unused_reader, unused_sink, nullptr);
        FieldGatewayRegistrations registrations(*reused, host.callbacks());
        require(!registrations.prepare(plan) && host.added == 0,
                "a reused binding address admitted a plan from a previous observer lifetime");
    }

    for (std::size_t failed = 0; failed < field_relay_count; ++failed) {
        DetachedRegistry host;
        FieldObserverCallbacks callbacks(std::nullopt, image_base, 1);
        WindowsFieldGatewayBinding binding(callbacks, unused_reader, unused_sink, nullptr);
        const auto plan = build_plan(host, placements, binding, read, context);
        host.fail_add = failed;
        // Fail partway through the reverse rollback, then retry the retained prefix.
        host.fail_remove = failed > 1 ? failed - 2 : no_failure;
        FieldGatewayRegistrations registrations(binding, host.callbacks());
        const bool prepared = registrations.prepare(plan);
        const auto retained = failed > 1 ? failed - 1 : 0;
        const bool rolled_back = !prepared && !registrations.unwind_ready() && host.added == failed
            && host.registered == retained && !registrations.prepare(plan);
        bool lookup_matches = true;
        for (std::size_t i = 0; i < field_relay_count; ++i) {
            lookup_matches &= host.contains(i) == (i < retained);
        }
        host.fail_remove = no_failure;
        const bool drained = registrations.retire(true);
        require(rolled_back && lookup_matches && drained && host.registered == 0,
                "registration failure did not roll back or retain its exact retry prefix");
    }
    std::cout << "Verified all twelve Windows gateway images, registration rollback and callback/path drain\n";
}
