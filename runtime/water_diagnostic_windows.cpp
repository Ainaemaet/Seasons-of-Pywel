#include "water_diagnostic_windows.hpp"

#include <algorithm>
#include <limits>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace pywel {

WindowsWaterDiagnosticBindings::WindowsWaterDiagnosticBindings(
    std::uint64_t image, std::uint32_t thread, NativeRangeReader read,
    WaterDiagnosticCopySource copies, void* context) noexcept
    : thread_(thread), read_(read), copies_(copies), context_(context),
      diagnostic_(image, read, context),
      update_(image, thread, read ? read_range : nullptr, deliver_update, this),
      selection_(image, thread, read ? read_range : nullptr, deliver_selection, this)
{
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
    bindings.diagnostic_.observe(event, copies);
}

void WindowsWaterDiagnosticBindings::deliver_selection(void* context, ObservedNativeSelectedActor actor) noexcept
{
    static_cast<WindowsWaterDiagnosticBindings*>(context)->diagnostic_.selected(actor);
}

std::optional<WaterDiagnosticCounts> WindowsWaterDiagnosticBindings::counts() const noexcept
{
    if (GetCurrentThreadId() != thread_) {
        return std::nullopt;
    }
    return diagnostic_.counts();
}

std::optional<std::array<WindowsFieldRelay, water_diagnostic_relay_count>> WindowsWaterDiagnosticBindings::plan(
    std::span<const WindowsFieldRelayPlacement> placements, NativeRangeReader read_code, void* code_context) noexcept
{
    if (placements.size() != water_diagnostic_relay_count) {
        return std::nullopt;
    }
    constexpr auto max_address = std::numeric_limits<std::uint64_t>::max();
    for (std::size_t i = 0; i < placements.size(); ++i) {
        const auto& place = placements[i];
        if (place.gateway > max_address - place.capacity) {
            return std::nullopt;
        }
        for (const auto& previous : placements.first(i)) {
            if (place.gateway < previous.gateway + previous.capacity
                && previous.gateway < place.gateway + place.capacity) {
                return std::nullopt;
            }
        }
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
    if (!selection || !update || !presence || !active) {
        return std::nullopt;
    }
    std::array<WindowsFieldRelay, water_diagnostic_relay_count> result{};
    std::ranges::copy(*selection, result.begin());
    std::ranges::copy(*update, result.begin() + update_begin);
    std::ranges::copy(*presence, result.begin() + presence_begin);
    std::ranges::copy(*active, result.begin() + active_begin);
    return result;
}

}  // namespace pywel
