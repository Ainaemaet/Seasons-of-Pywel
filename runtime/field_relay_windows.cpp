#include "field_relay_windows.hpp"
#include "field_context_windows.hpp"

#include <limits>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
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
    return image_ && (thread_ || admit_) && read_ && deliver_ ? FieldGatewayTarget{observe, this} : FieldGatewayTarget{};
}

void WindowsSelectedActorGatewayBinding::observe(const GatewaySnapshot* snapshot, void* context) noexcept
{
    auto& binding = *static_cast<WindowsSelectedActorGatewayBinding*>(context);
    const auto thread = GetCurrentThreadId();
    if (binding.admit_ ? !binding.admit_(binding.context_, thread, snapshot) : thread != binding.thread_) {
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

namespace {

std::optional<std::uint32_t> read_stack_return(std::uint64_t image, std::uint64_t stack, std::uint64_t offset,
                                               NativeRangeReader read, void* context) noexcept
{
    constexpr auto max_address = std::numeric_limits<std::uint64_t>::max();
    std::array<std::uint8_t, sizeof(std::uint64_t)> saved{};
    if (!stack || stack > max_address - offset - (saved.size() - 1)
        || read(context, stack + offset, saved) != saved.size()) {
        return std::nullopt;
    }
    const auto address = native_bytes::value_at<std::uint64_t>(saved, 0);
    if (address <= image || address - image > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(address - image);
}

WaterUpdateEvent copy_water_update_event(const GatewaySnapshot& snapshot, std::uint64_t image,
                                         NativeRangeReader read, void* context) noexcept
{
    if (!snapshot.rsp || snapshot.rip < image) {
        return {};
    }
    switch (snapshot.rip - image) {
    case support_scheduled_call:
    case support_scheduled_return: {
        const auto phase_return = read_water_scheduler_phase_return(image, snapshot.rsp, read, context);
        if (!phase_return) {
            return {};
        }
        const auto rva = static_cast<std::uint32_t>(snapshot.rip - image);
        return NativeWaterSchedulerBoundary{rva, snapshot.rsp, snapshot.gpr[12], snapshot.gpr[1],
                                            rva == support_scheduled_call ? snapshot.gpr[2] : 0, *phase_return};
    }
    case support_movement_call:
        return NativeWaterMovementCall{support_movement_call, snapshot.rsp, snapshot.gpr[6]};
    case support_movement_guard_return:
        return NativeWaterMovementGuardReturn{support_movement_guard_return, snapshot.rsp, snapshot.gpr[13],
                                              snapshot.gpr[6], snapshot.gpr[0], snapshot.gpr[5]};
    case support_physics_update_call:
    case support_physics_return_capture: {
        // The native movement caller's return slot is one word below its RSP.
        const auto caller = read_stack_return(image, snapshot.rsp, support_physics_frame_bytes - 8, read, context);
        if (caller != support_movement_return) {
            return {};
        }
        const auto rva = static_cast<std::uint32_t>(snapshot.rip - image);
        // RCX is the incoming physics receiver; RSI is restored by the replay.
        return NativeWaterPhysicsBoundary{rva, snapshot.rsp,
            snapshot.gpr[rva == support_physics_update_call ? 2 : 5]};
    }
    case support_contact_call:
        return NativeWaterContactCall{support_contact_call, snapshot.rsp, snapshot.gpr[2], snapshot.gpr[3]};
    case support_selected_hit:
        return NativeWaterSelectedHit{support_selected_hit, snapshot.rsp, snapshot.gpr[1],
            snapshot.gpr[13], snapshot.gpr[6], static_cast<std::uint32_t>(snapshot.gpr[0])};
    case support_publisher_capture: {
        const auto caller = read_stack_return(image, snapshot.rsp, support_publisher_frame_bytes, read, context);
        if (!caller) {
            return {};
        }
        return NativeWaterPublisherEntry{
            {support_publisher_entry, snapshot.rsp + support_publisher_frame_bytes, snapshot.gpr[2]},
            *caller, snapshot.gpr[3]
        };
    }
    case support_after_key_store:
        return NativeWaterSupportStoreResult{
            {support_after_key_store, snapshot.rsp, snapshot.gpr[1]},
            snapshot.gpr[6], snapshot.gpr[2], snapshot.gpr[0]
        };
    case support_subkey_tail_capture:
        return NativeWaterSupportStoreTail{
            {support_subkey_tail_capture, snapshot.rsp, snapshot.gpr[1]}, snapshot.gpr[6], snapshot.gpr[2]
        };
    case support_primary_key_load:
    case support_primary_key_fallback:
        return NativeWaterPrimaryKeyLoad{
            static_cast<std::uint32_t>(snapshot.rip - image), snapshot.rsp,
            snapshot.gpr[4], snapshot.gpr[7], snapshot.gpr[0]
        };
    case support_primary_key_dispatch: {
        const auto caller = read_stack_return(image, snapshot.rsp, support_consumer_local_bytes, read, context);
        if (!caller || snapshot.gpr[2] != snapshot.rsp + 0x28 || snapshot.gpr[3] != snapshot.gpr[13]) {
            return {};
        }
        return NativeWaterPrimaryKeyRead{
            support_primary_key_dispatch, *caller, snapshot.rsp, snapshot.gpr[4],
            snapshot.gpr[7], snapshot.gpr[0], snapshot.gpr[3]
        };
    }
    case support_presence_entry:
        return NativeWaterSupportPresenceEntry{support_presence_entry, snapshot.rsp, snapshot.gpr[2], snapshot.gpr[3]};
    case support_presence_row:
        return NativeWaterSupportPresenceRow{support_presence_row, snapshot.rsp, snapshot.gpr[1],
            snapshot.gpr[2], snapshot.gpr[3], static_cast<std::uint32_t>(snapshot.gpr[8])};
    case support_presence_return:
        return NativeWaterSupportPresenceReturn{support_presence_return, snapshot.rsp,
                                                static_cast<std::uint8_t>(snapshot.gpr[0])};
    case guarded_water_body_return:
        // RAX is the native returned row, RBX the lookup token, RSI the TLS block.
        return NativeWaterGuardedBodyReturn{
            guarded_water_body_return, snapshot.rsp, snapshot.gpr[5], snapshot.gpr[1], snapshot.gpr[0]
        };
    case active_shape_predicate_entry:
        return NativeWaterActivePredicateEntry{active_shape_predicate_entry, snapshot.rsp,
                                               snapshot.gpr[2], snapshot.gpr[3]};
    case active_shape_predicate_row:
        return NativeWaterActivePredicateResult{active_shape_predicate_row, snapshot.rsp, snapshot.gpr[1],
            snapshot.gpr[0], snapshot.gpr[2], static_cast<std::uint32_t>(snapshot.gpr[7]),
            static_cast<std::uint32_t>(snapshot.gpr[8])};
    case active_shape_return_positive:
    case active_shape_return_negative:
        return NativeWaterActiveShapeReturn{static_cast<std::uint32_t>(snapshot.rip - image), snapshot.rsp,
                                           snapshot.gpr[5], static_cast<std::uint8_t>(snapshot.gpr[0])};
    default:
        return {};
    }
}

}  // namespace

std::optional<std::uint32_t> read_water_scheduler_phase_return(
    std::uint64_t image, std::uint64_t stack, NativeRangeReader read, void* context) noexcept
{
    if (!read) {
        return std::nullopt;
    }
    const auto parent = read_stack_return(image, stack, support_scheduler_frame_bytes, read, context);
    return parent == support_scheduler_first_phase_return || parent == support_scheduler_second_phase_return
        ? parent : std::nullopt;
}

FieldGatewayTarget WindowsWaterUpdateGatewayBinding::target() noexcept
{
    return image_ && (thread_ || admit_) && read_ && deliver_ ? FieldGatewayTarget{observe, this} : FieldGatewayTarget{};
}

void WindowsWaterUpdateGatewayBinding::observe(const GatewaySnapshot* snapshot, void* context) noexcept
{
    const auto& binding = *static_cast<WindowsWaterUpdateGatewayBinding*>(context);
    const auto thread = GetCurrentThreadId();
    if (binding.admit_ ? binding.admit_(binding.context_, thread, snapshot) : thread == binding.thread_) {
        binding.deliver_(binding.context_, snapshot
            ? copy_water_update_event(*snapshot, binding.image_, binding.read_, binding.context_)
            : WaterUpdateEvent{});
    }
}

std::optional<std::array<WindowsFieldRelay, water_update_relay_count>> plan_windows_water_update_relays(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterUpdateGatewayBinding& binding,
    NativeRangeReader read, void* context) noexcept
{
    return generate_relay_plan(plan_water_update_relays, binding.image(), placements, binding.target(), read, context);
}

std::optional<std::array<WindowsFieldRelay, water_presence_relay_count>> plan_windows_water_presence_relays(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterUpdateGatewayBinding& binding,
    NativeRangeReader read, void* context) noexcept
{
    return generate_relay_plan(plan_water_presence_relays, binding.image(), placements, binding.target(), read, context);
}

std::optional<std::array<WindowsFieldRelay, water_active_relay_count>> plan_windows_water_active_relays(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterUpdateGatewayBinding& binding,
    NativeRangeReader read, void* context) noexcept
{
    return generate_relay_plan(plan_water_active_relays, binding.image(), placements, binding.target(), read, context);
}

std::optional<std::array<WindowsFieldRelay, 1>> plan_windows_water_guarded_body_relay(
    std::span<const WindowsFieldRelayPlacement> placements, WindowsWaterUpdateGatewayBinding& binding,
    NativeRangeReader read, void* context) noexcept
{
    return generate_relay_plan(plan_water_guarded_body_relay, binding.image(), placements,
                               binding.target(), read, context);
}

bool WindowsFieldRelayPlan::matches_binding(const WindowsFieldGatewayBinding& binding) const noexcept
{
    return binding_address_ == reinterpret_cast<std::uintptr_t>(&binding) && lifetime_ == binding.observer_lifetime();
}

bool FieldGatewayRegistrationSet::prepare(std::span<const WindowsFieldRelay> relays) noexcept
{
    if (!valid() || registered_ || relays.empty()) {
        return false;
    }
    for (const auto& relay : relays) {
        if (!registry_.add(registry_.context, registered_, relay)) {
            return false;
        }
        ++registered_;
    }
    return true;
}

bool FieldGatewayRegistrationSet::retire() noexcept
{
    while (registered_) {
        if (!registry_.remove(registry_.context, registered_ - 1)) {
            return false;
        }
        --registered_;
    }
    return true;
}

bool FieldGatewayRegistrations::prepare(const WindowsFieldRelayPlan& plan) noexcept
{
    if (closing_ || owns_binding_ || !plan.matches_binding(binding_) || !registrations_.valid()
        || !binding_.callbacks_.claim_relay_owner()) {
        return false;
    }
    owns_binding_ = true;
    if (!registrations_.prepare(plan.relays())) {
        // No redirect can reach a registration from a failed preparation.
        retire(true);
        return false;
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
    return registrations_.retire();
}

}  // namespace pywel
