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

namespace {

template<std::size_t Count>
std::optional<std::array<WindowsFieldRelay, Count>> generate_relay_plan(
    std::optional<std::array<FieldRelayCode, Count>> (*planner)(
        std::uint64_t, std::span<const FieldRelayPlacement>, NativeRangeReader, void*) noexcept,
    std::uint64_t image_base, std::span<const WindowsFieldRelayPlacement> placements,
    FieldGatewayTarget target, NativeRangeReader read, void* context) noexcept
{
    const auto replay_offset = windows_field_gateway_replay_offset();
    if (placements.size() != Count || !target.observe || replay_offset == 0) {
        return std::nullopt;
    }

    std::array<FieldRelayPlacement, Count> layout{};
    for (std::size_t i = 0; i < layout.size(); ++i) {
        const auto& place = placements[i];
        layout[i] = {place.site_rva, place.gateway, place.capacity, replay_offset};
    }
    const auto code = planner(image_base, layout, read, context);
    if (!code) {
        return std::nullopt;
    }

    std::array<WindowsFieldRelay, Count> plan{};
    for (std::size_t i = 0; i < plan.size(); ++i) {
        const auto& relay = (*code)[i];
        const auto& place = placements[i];
        const auto image = generate_windows_field_gateway(relay.site, target,
            std::span(relay.resume).first(relay.replay_size));
        if (!image || image->used > place.capacity || image->ranges.back().begin != replay_offset) {
            return std::nullopt;
        }
        plan[i] = {relay, place.gateway, *image};
    }
    return plan;
}

}  // namespace

std::optional<WindowsFieldRelayPlan> plan_windows_field_relays(
    std::uint64_t image_base, std::span<const WindowsFieldRelayPlacement> placements,
    WindowsFieldGatewayBinding& binding, NativeRangeReader read, void* context) noexcept
{
    const auto relays = generate_relay_plan(plan_field_relays, image_base, placements, binding.target(), read, context);
    if (!relays) {
        return std::nullopt;
    }
    WindowsFieldRelayPlan plan(binding);
    plan.relays_ = *relays;
    return plan;
}

FieldGatewayTarget WindowsSelectedActorGatewayBinding::target() noexcept
{
    return image_ && thread_ && read_ && deliver_ ? FieldGatewayTarget{observe, this} : FieldGatewayTarget{};
}

void WindowsSelectedActorGatewayBinding::observe(const GatewaySnapshot* snapshot, void* context) noexcept
{
    auto& binding = *static_cast<WindowsSelectedActorGatewayBinding*>(context);
    if (GetCurrentThreadId() != binding.thread_) {
        return;
    }
    const auto rva = snapshot && snapshot->rip >= binding.image_ ? snapshot->rip - binding.image_ : 0;
    if (rva == selected_player_guard_call) {
        // The gateway supplies the original RSP. Its GPR order starts with RAX, RBX, RCX and RDX.
        binding.trace_.begin({selected_player_guard_call, snapshot->rsp,
                              snapshot->gpr[2], snapshot->gpr[0], snapshot->gpr[3]});
    } else if (rva == selected_player_guard_return) {
        const auto actor = binding.trace_.finish(binding.image_,
            {selected_player_guard_return, snapshot->rsp, snapshot->gpr[0]}, binding.read_, binding.context_);
        if (actor) {
            binding.deliver_(binding.context_, *actor);
        }
    } else {
        binding.trace_.report_loss();
    }
}

std::optional<std::array<WindowsFieldRelay, selected_actor_relay_count>> plan_windows_selected_actor_relays(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsSelectedActorGatewayBinding& binding,
    NativeRangeReader read, void* context) noexcept
{
    return generate_relay_plan(plan_selected_actor_relays, binding.image(), placements, binding.target(), read, context);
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
