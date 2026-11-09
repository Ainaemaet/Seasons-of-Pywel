#include "field_relay_windows.hpp"

namespace pywel {

std::optional<WindowsFieldRelayPlan> plan_windows_field_relays(
    std::uint64_t image_base, std::span<const WindowsFieldRelayPlacement> placements,
    std::uint64_t callback, NativeRangeReader read, void* context) noexcept
{
    const auto replay_offset = windows_field_gateway_replay_offset();
    if (placements.size() != field_relay_count || callback == 0 || replay_offset == 0) {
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

    WindowsFieldRelayPlan plan{};
    for (std::size_t i = 0; i < plan.relays_.size(); ++i) {
        const auto& relay = (*code)[i];
        const auto& place = placements[i];
        const auto image = generate_windows_field_gateway(relay.site, callback,
            std::span(relay.resume).first(relay.replay_size));
        if (!image || image->used > place.capacity || image->ranges.back().begin != replay_offset) {
            return std::nullopt;
        }
        plan.relays_[i] = {relay, place.gateway, *image};
    }
    return plan;
}

bool FieldGatewayRegistrations::prepare(const WindowsFieldRelayPlan& plan) noexcept
{
    if (closing_ || registered_ != 0 || !registry_.add || !registry_.remove) {
        return false;
    }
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

bool FieldGatewayRegistrations::retire(bool relay_paths_drained) noexcept
{
    closing_ = true;
    callbacks_.close();
    if (!callbacks_.can_reclaim(relay_paths_drained)) {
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
