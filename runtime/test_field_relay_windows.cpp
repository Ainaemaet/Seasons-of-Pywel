#include "field_relay_windows.hpp"

#ifdef PYWEL_TEST_WINDOWS_RELAY_SESSION
#include "field_execution_gate.hpp"
#include "field_relay_session_windows.hpp"
#endif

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


#ifdef PYWEL_TEST_WINDOWS_RELAY_SESSION

void verify_execution_gate()
{
    CooperativeFieldExecution execution;
    std::binary_semaphore entered{0};
    std::binary_semaphore finish_observer{0};
    std::binary_semaphore observer_done{0};
    std::binary_semaphore finish_path{0};
    bool nested_entered = false;
    std::jthread worker([&] {
        const auto path = execution.try_enter();
        {
            const auto observer = execution.try_enter();
            nested_entered = path && observer;
            entered.release();
            finish_observer.acquire();
        }
        observer_done.release();
        finish_path.acquire();
    });

    const bool reached = entered.try_acquire_for(std::chrono::seconds(5));
    const bool refused_during_observer = !execution.try_exclude();
    finish_observer.release();
    const bool returned = observer_done.try_acquire_for(std::chrono::seconds(5));
    const bool refused_after_observer = !execution.try_exclude();
    finish_path.release();
    worker.join();
    require(reached && nested_entered && returned && refused_during_observer && refused_after_observer,
            "site exclusion used callback return as proof of full path completion");

    {
        auto exclusion = execution.try_exclude();
        const auto retained = std::move(exclusion);
        bool refused_other_thread = false;
        std::jthread entrant([&] { refused_other_thread = !execution.try_enter(); });
        entrant.join();
        require(retained && !exclusion && !execution.try_exclude() && refused_other_thread,
                "exclusive ownership did not block another path or publisher");
    }

    try {
        const auto path = execution.try_enter();
        require(static_cast<bool>(path), "the gate did not reopen after exclusion");
        throw 1;
    } catch (int) {
        require(static_cast<bool>(execution.try_exclude()), "a C++ exception leaked a cooperative path permit");
    }
}

class DetachedSites {
public:
    DetachedSites(const WindowsFieldRelayPlan& plan, DetachedRegistry& registry,
                  FieldObserverCallbacks& callbacks) noexcept
        : plan_(plan), registry_(registry), callbacks_(callbacks)
    {
        for (std::size_t i = 0; i < bytes_.size(); ++i) {
            bytes_[i] = plan_.relays()[i].code.original;
        }
    }

    FieldRedirectBackend backend() noexcept { return {this, acquire, finish, read, write}; }
    FieldRelayPathDrain paths() noexcept { return {this, confirm_paths}; }

    bool exact(bool redirected) const noexcept
    {
        for (std::size_t i = 0; i < bytes_.size(); ++i) {
            const auto& code = plan_.relays()[i].code;
            if (bytes_[i] != (redirected ? code.redirect : code.original)) {
                return false;
            }
        }
        return true;
    }

    bool held() const noexcept { return exclusion_.has_value(); }

    CooperativeFieldExecution execution;
    bool invalid_order = false;
    bool fail_restore = false;
    bool fail_finish = false;
    bool require_closed_for_restore = false;
    bool paths_drained = false;
    std::size_t fail_redirect = no_failure;
    std::size_t writes = 0;
    std::size_t path_checks = 0;

private:
    std::size_t slot(std::uint64_t address, std::size_t size) const noexcept
    {
        const auto relays = plan_.relays();
        for (std::size_t i = 0; i < relays.size(); ++i) {
            if (relays[i].code.site == address && relays[i].code.site_size == size) {
                return i;
            }
        }
        return relays.size();
    }

    static bool acquire(void* context) noexcept
    {
        auto& host = *static_cast<DetachedSites*>(context);
        if (host.held()) {
            host.invalid_order = true;
            return false;
        }
        auto permit = host.execution.try_exclude();
        if (!permit) {
            return false;
        }
        host.exclusion_.emplace(std::move(permit));
        return true;
    }

    static bool finish(void* context) noexcept
    {
        auto& host = *static_cast<DetachedSites*>(context);
        if (!host.held()) {
            host.invalid_order = true;
            return false;
        }
        if (host.fail_finish) {
            return false;
        }
        host.published_ |= host.exact(true);
        host.restored_under_exclusion_ = host.published_ && host.exact(false);
        host.exclusion_.reset();
        return true;
    }

    static std::size_t read(void* context, std::uint64_t address, std::span<std::uint8_t> dest) noexcept
    {
        auto& host = *static_cast<DetachedSites*>(context);
        const auto i = host.slot(address, dest.size());
        if (!host.held() || i == no_failure) {
            host.invalid_order = true;
            return 0;
        }
        std::copy_n(host.bytes_[i].begin(), dest.size(), dest.begin());
        return dest.size();
    }

    static bool write(void* context, std::uint64_t address, std::span<const std::uint8_t> bytes) noexcept
    {
        auto& host = *static_cast<DetachedSites*>(context);
        const auto i = host.slot(address, bytes.size());
        if (!host.held() || i == no_failure || host.registry_.registered != field_relay_count) {
            host.invalid_order = true;
            return false;
        }

        const auto& code = host.plan_.relays()[i].code;
        const bool restoring = std::ranges::equal(bytes, std::span(code.original).first(bytes.size()));
        ++host.writes;
        if (restoring && host.require_closed_for_restore && !host.callbacks_.can_reclaim(true)) {
            host.invalid_order = true;
            return false;
        }
        if (restoring && host.fail_restore) {
            return false;
        }
        if (!restoring && i == host.fail_redirect) {
            std::copy_n(bytes.begin(), 3, host.bytes_[i].begin());
            return false;
        }
        std::ranges::copy(bytes, host.bytes_[i].begin());
        return true;
    }

    static bool confirm_paths(void* context, std::span<const WindowsFieldRelay> relays) noexcept
    {
        auto& host = *static_cast<DetachedSites*>(context);
        ++host.path_checks;
        const bool exact_plan = std::ranges::equal(relays, host.plan_.relays(),
            [](const WindowsFieldRelay& a, const WindowsFieldRelay& b) {
                return a.code.site == b.code.site && a.gateway == b.gateway && a.image.used == b.image.used;
            });
        if (!exact_plan || host.held() || !host.restored_under_exclusion_
            || !host.exact(false) || !host.callbacks_.can_reclaim(true)) {
            host.invalid_order = true;
            return false;
        }
        return host.paths_drained;
    }

    const WindowsFieldRelayPlan& plan_;
    DetachedRegistry& registry_;
    FieldObserverCallbacks& callbacks_;
    std::array<std::array<std::uint8_t, 9>, field_relay_count> bytes_{};
    std::optional<CooperativeFieldExecution::Exclusion> exclusion_;
    bool published_ = false;
    bool restored_under_exclusion_ = false;
};

void verify_session(std::span<const FieldRelayPlacement> placements, NativeRangeReader read, void* context)
{
    {
        DetachedRegistry registry;
        FieldObserverCallbacks callbacks(std::nullopt, image_base, 1);
        WindowsFieldGatewayBinding binding(callbacks, unused_reader, unused_sink, nullptr);
        const auto plan = build_plan(registry, placements, binding, read, context);
        DetachedSites sites(plan, registry, callbacks);
        WindowsFieldRelaySession unqualified(plan, binding, registry.callbacks(), sites.backend(), {});
        require(!unqualified.install() && unqualified.retire() && sites.writes == 0 && registry.added == 0,
                "a session without path qualification touched registrations or sites");

        WindowsFieldRelaySession owner(plan, binding, registry.callbacks(), sites.backend(), sites.paths());
        require(owner.install() && owner.state() == WindowsFieldRelayState::active && sites.exact(true)
                && registry.registered == field_relay_count && sites.writes == field_relay_count && !sites.held(),
                "the complete session did not register unwind before redirecting sites");
        WindowsFieldRelaySession second(plan, binding, registry.callbacks(), sites.backend(), sites.paths());
        require(!second.install() && second.retire() && !callbacks.can_reclaim(true)
                && registry.added == field_relay_count && owner.state() == WindowsFieldRelayState::active,
                "a second session changed the active observer lifetime");

        {
            const auto path = sites.execution.try_enter();
            require(path && !owner.retire() && sites.exact(true) && !sites.held()
                    && sites.writes == field_relay_count && sites.path_checks == 0
                    && registry.registered == field_relay_count,
                    "a retained native-style path did not prevent site restoration");
        }
        sites.require_closed_for_restore = true;
        sites.fail_restore = true;
        require(!owner.retire() && owner.state() == WindowsFieldRelayState::retiring
                && callbacks.can_reclaim(true) && sites.held() && sites.path_checks == 0
                && registry.registered == field_relay_count,
                "failed restoration did not close callbacks and retain the barrier and registrations");
        sites.fail_restore = false;
        sites.fail_finish = true;
        require(!owner.retire() && sites.exact(false) && sites.held() && !sites.execution.try_enter()
                && sites.path_checks == 0 && registry.registered == field_relay_count,
                "failed synchronization released the execution permit or admitted old paths");
        sites.fail_finish = false;
        require(!owner.retire() && sites.exact(false) && !sites.held() && sites.path_checks == 1
                && registry.registered == field_relay_count,
                "restored sites incorrectly allowed reclamation before path drain");
        sites.paths_drained = true;
        registry.fail_remove = 8;
        require(!owner.retire() && registry.registered == 9 && sites.path_checks == 2 && sites.exact(false),
                "a failed unwind removal lost the registered prefix or changed restored sites");
        registry.fail_remove = no_failure;
        const auto restored_path = sites.execution.try_enter();
        require(restored_path && owner.retire() && owner.retire() && owner.state() == WindowsFieldRelayState::retired
                && registry.registered == 0 && sites.path_checks == 3 && !sites.invalid_order && !owner.install(),
                "final retirement did not drain or could reopen the closed observer");
    }
    {
        DetachedRegistry registry;
        FieldObserverCallbacks callbacks(std::nullopt, image_base, 1);
        WindowsFieldGatewayBinding binding(callbacks, unused_reader, unused_sink, nullptr);
        const auto plan = build_plan(registry, placements, binding, read, context);
        DetachedSites sites(plan, registry, callbacks);
        WindowsFieldRelaySession owner(plan, binding, registry.callbacks(), sites.backend(), sites.paths());
        sites.fail_redirect = 2;
        sites.fail_restore = true;
        require(!owner.install() && owner.state() == WindowsFieldRelayState::retiring
                && callbacks.can_reclaim(true) && sites.held() && !sites.exact(false) && !owner.retire()
                && registry.registered == field_relay_count && sites.path_checks == 0,
                "failed partial installation released exclusion or registrations before restoring sites");
        sites.fail_restore = false;
        require(owner.retire() && owner.state() == WindowsFieldRelayState::retired && sites.exact(false)
                && !sites.held() && sites.path_checks == 0 && registry.registered == 0 && !sites.invalid_order,
                "a failed installation that never published could not be retired after rollback");
    }
    {
        DetachedRegistry registry;
        FieldObserverCallbacks callbacks(std::nullopt, image_base, 1);
        WindowsFieldGatewayBinding binding(callbacks, unused_reader, unused_sink, nullptr);
        const auto plan = build_plan(registry, placements, binding, read, context);
        DetachedSites sites(plan, registry, callbacks);
        WindowsFieldRelaySession owner(plan, binding, registry.callbacks(), sites.backend(), sites.paths());
        registry.fail_add = 4;
        registry.fail_remove = 1;
        require(!owner.install() && registry.registered == 2 && sites.writes == 0 && !owner.retire(),
                "failed registration changed source bytes or lost its retained prefix");
        registry.fail_remove = no_failure;
        require(owner.retire() && registry.registered == 0 && sites.exact(false) && sites.path_checks == 0,
                "failed registration could not retire without publishing source redirects");
    }
    std::cout << "Verified complete detached relay ownership and ordered, retryable retirement\n";
}
#endif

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
#ifdef PYWEL_TEST_WINDOWS_RELAY_SESSION
    verify_execution_gate();
    verify_session(placements, read, context);
#endif
    std::cout << "Verified all twelve Windows gateway images, registration rollback and callback/path drain\n";
}
