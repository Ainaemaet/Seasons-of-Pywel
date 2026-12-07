#include "water_diagnostic_windows.hpp"

#include <algorithm>
#include <limits>
#include <utility>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace pywel {
namespace {

bool valid_gateway_placements(std::span<const WindowsFieldRelayPlacement> placements) noexcept
{
    constexpr auto max_address = std::numeric_limits<std::uint64_t>::max();
    for (std::size_t i = 0; i < placements.size(); ++i) {
        const auto& place = placements[i];
        if (place.gateway > max_address - place.capacity) {
            return false;
        }
        for (const auto& previous : placements.first(i)) {
            if (place.gateway < previous.gateway + previous.capacity
                && previous.gateway < place.gateway + place.capacity) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace

WindowsWaterDiagnosticBindings::WindowsWaterDiagnosticBindings(
    std::uint64_t image, std::uint32_t thread, NativeRangeReader read,
    WaterDiagnosticCopySource copies, void* context, WindowsWaterLifetimeSource* lifetime,
    WaterDiagnosticBodySink on_bound_body) noexcept
    : image_(image), thread_(thread), admission_(thread ? Admission::open : Admission::dormant),
      read_(read), copies_(copies), context_(context), lifetime_(lifetime), on_bound_body_(on_bound_body),
      diagnostic_(image, read, context, lifetime ? WaterDiagnosticBodySource{
          lifetime,
          [](void* source, std::uint64_t key) noexcept {
              return static_cast<WindowsWaterLifetimeSource*>(source)->factory_candidate(key);
          },
          [](void* source, const BoundNativeWaterToken& token, NativeWaterGuardedBodyReturn event,
             NativeWaterGuardedBodyWorldStorage& storage) noexcept {
              return static_cast<WindowsWaterLifetimeSource*>(source)->copy_guarded_body_world(token, event, storage);
          },
      } : WaterDiagnosticBodySource{}),
      update_(image, thread, read ? read_range : nullptr, deliver_update, this, admit_update),
      selection_(image, thread, read ? read_range : nullptr, deliver_selection, this, admit_selection)
{
}

bool WindowsWaterDiagnosticBindings::claim_session() noexcept
{
    auto expected = Admission::dormant;
    return admission_.compare_exchange_strong(expected, Admission::staged);
}

void WindowsWaterDiagnosticBindings::open_session() noexcept
{
    admission_.store(Admission::open, std::memory_order_release);
}

void WindowsWaterDiagnosticBindings::close_session() noexcept
{
    admission_.store(Admission::closed, std::memory_order_release);
    snapshot_requested_.store(false, std::memory_order_relaxed);
}

bool WindowsWaterDiagnosticBindings::request_count_snapshot() noexcept
{
    if (admission_.load(std::memory_order_acquire) != Admission::open) {
        return false;
    }
    snapshot_requested_.store(true, std::memory_order_release);
    return true;
}

std::optional<WaterDiagnosticCounts> WindowsWaterDiagnosticBindings::take_count_snapshot() noexcept
{
    if (snapshot_busy_.test_and_set(std::memory_order_acquire)) {
        return std::nullopt;
    }
    auto result = std::exchange(snapshot_, std::nullopt);
    snapshot_busy_.clear(std::memory_order_release);
    return result;
}

void WindowsWaterDiagnosticBindings::publish_count_snapshot() noexcept
{
    if (!snapshot_requested_.load(std::memory_order_relaxed)
        || admission_.load(std::memory_order_acquire) != Admission::open
        || snapshot_busy_.test_and_set(std::memory_order_acquire)) {
        return;
    }
    if (snapshot_requested_.exchange(false, std::memory_order_acq_rel)) {
        snapshot_ = diagnostic_.counts();
    }
    snapshot_busy_.clear(std::memory_order_release);
}

bool WindowsWaterDiagnosticBindings::admit_update(
    void* context, std::uint32_t thread, const GatewaySnapshot* event) noexcept
{
    auto& binding = *static_cast<WindowsWaterDiagnosticBindings*>(context);
    if (binding.admission_.load(std::memory_order_acquire) != Admission::open) {
        return false;
    }
    auto owner = binding.thread_.load(std::memory_order_relaxed);
    if (!owner && event && event->rip >= binding.image_ && event->rip - binding.image_ == support_scheduled_call
        && event->rsp && event->gpr[12] && event->gpr[1] && event->gpr[2]
        && read_water_scheduler_phase_return(binding.image_, event->rsp, binding.read_, binding.context_)
        && binding.thread_.compare_exchange_strong(owner, thread, std::memory_order_relaxed)) {
        owner = thread;
    }
    return owner == thread;
}

bool WindowsWaterDiagnosticBindings::admit_selection(
    void* context, std::uint32_t thread, const GatewaySnapshot*) noexcept
{
    const auto& binding = *static_cast<WindowsWaterDiagnosticBindings*>(context);
    return binding.admission_.load(std::memory_order_acquire) == Admission::open
        && binding.thread_.load(std::memory_order_relaxed) == thread;
}

std::size_t WindowsWaterDiagnosticBindings::read_range(
    void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept
{
    const auto& bindings = *static_cast<WindowsWaterDiagnosticBindings*>(context);
    return bindings.read_(bindings.context_, at, out);
}

void WindowsWaterDiagnosticBindings::deliver_update(void* context, const WaterUpdateEvent& event) noexcept
{
    auto& bindings = *static_cast<WindowsWaterDiagnosticBindings*>(context);
    const auto copies = bindings.copies_ ? bindings.copies_(bindings.context_, event) : WaterDiagnosticCopies{};
    if (bindings.diagnostic_.observe(event, copies)) {
        bindings.publish_count_snapshot();
        if (const auto body = bindings.diagnostic_.take_bound_water_body(); body && bindings.on_bound_body_
            && bindings.admission_.load(std::memory_order_acquire) == Admission::open) {
            bindings.on_bound_body_(bindings.context_, *body);
        }
    }
}

void WindowsWaterDiagnosticBindings::deliver_selection(void* context, ObservedNativeSelectedActor actor) noexcept
{
    static_cast<WindowsWaterDiagnosticBindings*>(context)->diagnostic_.selected(actor);
}

WaterSelectedActorObserver WindowsWaterDiagnosticBindings::selection_observer() noexcept
{
    return {this, [](void* context) noexcept {
        return admit_selection(context, GetCurrentThreadId(), nullptr);
    }, [](void* context, ObservedNativeSelectedActor actor) noexcept {
        if (admit_selection(context, GetCurrentThreadId(), nullptr)) {
            deliver_selection(context, actor);
        }
    }};
}

std::optional<WaterDiagnosticCounts> WindowsWaterDiagnosticBindings::counts() const noexcept
{
    if (GetCurrentThreadId() != thread_.load(std::memory_order_relaxed)) {
        return std::nullopt;
    }
    return diagnostic_.counts();
}

std::optional<std::array<WindowsFieldRelay, water_diagnostic_relay_count>> WindowsWaterDiagnosticBindings::plan(
    std::span<const WindowsFieldRelayPlacement> placements, NativeRangeReader read_code, void* code_context) noexcept
{
    if (placements.size() != water_diagnostic_relay_count || !valid_gateway_placements(placements)) {
        return std::nullopt;
    }

    constexpr auto update_begin = selected_actor_relay_count;
    constexpr auto presence_begin = update_begin + water_update_relay_count;
    constexpr auto active_begin = presence_begin + water_presence_relay_count;
    const auto selection = plan_windows_selected_actor_relays(
        placements.first<selected_actor_relay_count>(), selection_, read_code, code_context);
    const auto update = plan_windows_water_update_relays(
        placements.subspan<update_begin, water_update_relay_count>(), update_, read_code, code_context);
    const auto presence = plan_windows_water_presence_relays(
        placements.subspan<presence_begin, water_presence_relay_count>(), update_, read_code, code_context);
    const auto active = plan_windows_water_active_relays(
        placements.subspan<active_begin, water_active_relay_count>(), update_, read_code, code_context);
    const auto body = plan_windows_water_guarded_body_relay(placements.last<1>(), update_, read_code, code_context);
    if (!selection || !update || !presence || !active || !body) {
        return std::nullopt;
    }
    std::array<WindowsFieldRelay, water_diagnostic_relay_count> result{};
    std::ranges::copy(*selection, result.begin());
    std::ranges::copy(*update, result.begin() + update_begin);
    std::ranges::copy(*presence, result.begin() + presence_begin);
    std::ranges::copy(*active, result.begin() + active_begin);
    result.back() = body->front();
    return result;
}

std::optional<std::array<WindowsFieldRelay, water_transport_relay_count>> WindowsWaterDiagnosticBindings::plan_transport(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterFactoryGatewayBinding& factory,
    NativeRangeReader read_code, void* code_context) noexcept
{
    std::array<WindowsFieldRelay, water_transport_relay_count> result{};
    return build_transport(placements, factory, read_code, code_context, result) ? std::optional{result} : std::nullopt;
}

std::optional<WindowsWaterFactorySlotPlan> WindowsWaterDiagnosticBindings::plan_transport_with_factory_slot(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterFactoryGatewayBinding& factory,
    NativeRangeReader read_code, void* code_context) noexcept
{
    const auto route = inspect_native_water_world_factory_route(image_, read_code, code_context);
    if (!route) {
        return std::nullopt;
    }
    WindowsWaterFactorySlotPlan result{{}, *route};
    return build_transport(placements, factory, read_code, code_context, result.relays)
        ? std::optional{result} : std::nullopt;
}

bool WindowsWaterDiagnosticBindings::build_transport(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterFactoryGatewayBinding& factory,
    NativeRangeReader read_code, void* code_context, std::span<WindowsFieldRelay> result) noexcept
{
    if (placements.size() != result.size() || !lifetime_
        || factory.image_ != image_ || factory.source_ != lifetime_->factory_source() || !valid_gateway_placements(placements)) {
        return false;
    }
    constexpr auto factory_begin = water_diagnostic_relay_count + water_lifetime_relay_count;
    const auto diagnostic = plan(placements.first<water_diagnostic_relay_count>(), read_code, code_context);
    const auto lifetime = plan_windows_water_lifetime_relays(image_,
        placements.subspan<water_diagnostic_relay_count, water_lifetime_relay_count>(), lifetime_->target(),
        read_code, code_context);
    if (!diagnostic || !lifetime) {
        return false;
    }

    const auto copy_tokens = [&](const auto& tokens) {
        if (!tokens) {
            return false;
        }
        std::ranges::copy(*tokens, result.begin() + factory_begin);
        return true;
    };
    const auto factory_places = placements.subspan<factory_begin>();
    const auto target = factory.target();
    const bool token_plan = result.size() == water_transport_slot_relay_count
        ? copy_tokens(plan_windows_water_factory_slot_relays(image_, factory_places, target, read_code, code_context))
        : copy_tokens(plan_windows_water_factory_relays(image_, factory_places, target, read_code, code_context));
    if (!token_plan) {
        return false;
    }
    std::ranges::copy(*diagnostic, result.begin());
    std::ranges::copy(*lifetime, result.begin() + water_diagnostic_relay_count);
    for (std::size_t i = 0; i < result.size(); ++i) {
        const auto& site = result[i].code;
        const auto end = site.site + site.site_size;
        for (const auto& previous : result.first(i)) {
            const auto& other = previous.code;
            if (site.site < other.site + other.site_size && other.site < end) {
                return false;
            }
        }
        for (const auto& place : placements) {
            if (site.site < place.gateway + place.capacity && place.gateway < end) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace pywel
