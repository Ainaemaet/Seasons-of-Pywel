#include "field_relay_windows.hpp"
#include "field_context_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace pywel {

FieldGatewayTarget WindowsFieldGatewayBinding::target() noexcept
{
    return read_ && deliver_ && observer_lifetime() != 0 ? FieldGatewayTarget{observe, this} : FieldGatewayTarget{};
}

void WindowsFieldGatewayBinding::observe(const GatewaySnapshot* snapshot, void* context) noexcept
{
    auto& binding = *static_cast<WindowsFieldGatewayBinding*>(context);
    const auto copy = snapshot ? copy_windows_field_context(*snapshot) : std::nullopt;
    if (!copy) {
        binding.callbacks_.report_loss();
        return;
    }

    const auto thread = GetCurrentThreadId();
    if (const auto frame = binding.callbacks_.observe(thread, *copy, binding.read_, binding.context_)) {
        binding.deliver_(binding.context_, thread, *frame);
    }
}

std::optional<WindowsFieldRelayPlan> plan_windows_field_relays(
    std::uint64_t image_base, std::span<const WindowsFieldRelayPlacement> placements,
    WindowsFieldGatewayBinding& binding, NativeRangeReader read, void* context) noexcept
{
    const auto replay_offset = windows_field_gateway_replay_offset();
    const auto target = binding.target();
    if (placements.size() != field_relay_count || !target.observe || replay_offset == 0) {
        return std::nullopt;
    }

    std::array<FieldRelayPlacement, field_relay_count> layout{};
    for (std::size_t i = 0; i < layout.size(); ++i) {
        const auto& place = placements[i];
        layout[i] = {place.site_rva, place.gateway, place.capacity, replay_offset};
    }
    const auto code = plan_field_relays(image_base, layout, read, context);
    if (!code) {
        return std::nullopt;
    }

    WindowsFieldRelayPlan plan(binding);
    for (std::size_t i = 0; i < plan.relays_.size(); ++i) {
        const auto& relay = (*code)[i];
        const auto& place = placements[i];
        const auto image = generate_windows_field_gateway(relay.site, target,
            std::span(relay.resume).first(relay.replay_size));
        if (!image || image->used > place.capacity || image->ranges.back().begin != replay_offset) {
            return std::nullopt;
        }
        plan.relays_[i] = {relay, place.gateway, *image};
    }
    return plan;
}

bool WindowsFieldRelayPlan::matches_binding(const WindowsFieldGatewayBinding& binding) const noexcept
{
    return binding_address_ == reinterpret_cast<std::uintptr_t>(&binding) && lifetime_ == binding.observer_lifetime();
}

bool FieldGatewayRegistrations::prepare(const WindowsFieldRelayPlan& plan) noexcept
{
    if (closing_ || owns_binding_ || !plan.matches_binding(binding_) || !registry_.add || !registry_.remove
        || !binding_.callbacks_.claim_relay_owner()) {
        return false;
    }
    owns_binding_ = true;
    for (const auto& relay : plan.relays()) {
        if (!registry_.add(registry_.context, registered_, relay)) {
            // No redirect can reach a registration from a failed preparation.
            retire(true);
            return false;
        }
        ++registered_;
    }
    return true;
}

void FieldGatewayRegistrations::close_admission() noexcept
{
    closing_ = true;
    if (owns_binding_) {
        binding_.callbacks_.close();
    }
}

bool FieldGatewayRegistrations::retire(bool relay_paths_drained) noexcept
{
    close_admission();
    if (!owns_binding_) {
        return true;
    }
    if (!binding_.callbacks_.can_reclaim(relay_paths_drained)) {
        return false;
    }
    while (registered_ != 0) {
        if (!registry_.remove(registry_.context, registered_ - 1)) {
            return false;
        }
        --registered_;
    }
    return true;
}

}  // namespace pywel
