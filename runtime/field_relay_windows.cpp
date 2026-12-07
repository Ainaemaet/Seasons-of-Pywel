#include "field_relay_windows.hpp"
#include "field_context_windows.hpp"

#include <algorithm>
#include <atomic>
#include <limits>
#include <utility>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace pywel {

// Keep C++ linkage so MSVC /EHsc unwinds the borrowed scope across the thunk.
void pywel_call_native_water_scene(
    void*, void*, std::uint8_t, std::uint8_t, WindowsWaterLifetimeSource::SceneRegistration, std::uint64_t*);
extern "C" const std::uint8_t pywel_water_scene_native_return;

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

template<NativeFieldClockBuild Build>
std::optional<std::array<FieldRelayCode, field_relay_count>> plan_clock_sites(
    std::uint64_t image, std::span<const FieldRelayPlacement> sites,
    NativeRangeReader read, void* context) noexcept
{
    return plan_field_relays(image, sites, read, context, Build);
}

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
            std::span(relay.resume).first(relay.replay_size), std::span(relay.original).first(relay.prefix_size));
        if (!image || image->used > place.capacity || image->ranges.back().begin != replay_offset + relay.prefix_size) {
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
    const auto plan_sites = binding.field_clock_build() == NativeFieldClockBuild::steam_26776744
        ? plan_clock_sites<NativeFieldClockBuild::steam_26776744> : plan_clock_sites<NativeFieldClockBuild::retained>;
    const auto relays = generate_relay_plan(plan_sites, image_base, placements, binding.target(), read, context);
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
    case support_subkey_store:
        return NativeWaterSupportStoreResult{
            {snapshot.rip - image == support_subkey_store ? support_after_subkey_store : support_after_key_store,
             snapshot.rsp, snapshot.gpr[1]},
            snapshot.gpr[6], snapshot.gpr[2], snapshot.gpr[0]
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

namespace {

std::uint64_t next_factory_identity(std::atomic<std::uint64_t>& sequence) noexcept
{
    auto last = sequence.load(std::memory_order_relaxed);
    while (last != std::numeric_limits<std::uint64_t>::max()) {
        if (sequence.compare_exchange_weak(last, last + 1, std::memory_order_relaxed)) {
            return last + 1;
        }
    }
    return 0;
}

std::uint64_t factory_thread_epoch() noexcept
{
    static constinit std::atomic<std::uint64_t> threads{0};
    thread_local const auto epoch = next_factory_identity(threads);
    return epoch;
}

}  // namespace

WindowsWaterFactoryGatewayBinding::WindowsWaterFactoryGatewayBinding(
    std::uint64_t image, std::uint32_t thread, WaterFactoryGatewaySource source) noexcept
    : image_(image), thread_(thread), source_(source), threads_{}
{}

WindowsWaterFactoryGatewayBinding::WindowsWaterFactoryGatewayBinding(
    std::uint64_t image, std::span<ThreadSlot> threads, WaterFactoryGatewaySource source) noexcept
    : image_(image), thread_(0), source_(source), threads_(threads)
{
    for (auto& slot : threads_) {
        clear(slot);
    }
}

FieldGatewayTarget WindowsWaterFactoryGatewayBinding::target() noexcept
{
    return image_ && (thread_ || !threads_.empty()) && source_.read && source_.attachment && source_.world
        && source_.deliver ? FieldGatewayTarget{observe, this} : FieldGatewayTarget{};
}

void WindowsWaterFactoryGatewayBinding::clear(ThreadSlot& slot) noexcept
{
    slot.trace_.reset();
    slot.owner_ = 0;
}

void WindowsWaterFactoryGatewayBinding::clear_after_drain() noexcept
{
    const std::lock_guard lock{mutex_};
    clear(fixed_);
    for (auto& slot : threads_) {
        clear(slot);
    }
}

WindowsWaterFactoryGatewayBinding::ThreadSlot* WindowsWaterFactoryGatewayBinding::find_thread(
    std::uint64_t owner) noexcept
{
    if (thread_) {
        return &fixed_;
    }
    const auto slot = std::ranges::find_if(threads_, [owner](const auto& item) { return item.owner_ == owner; });
    return slot == threads_.end() ? nullptr : &*slot;
}

void WindowsWaterFactoryGatewayBinding::report_loss() noexcept
{
    if (thread_ && GetCurrentThreadId() != thread_) {
        return;
    }
    const auto owner = factory_thread_epoch();
    if (owner) {
        const std::lock_guard lock{mutex_};
        if (auto* slot = find_thread(owner)) {
            clear(*slot);
        }
    }
}

std::uint64_t* WindowsWaterFactoryGatewayBinding::forward_world_factory(
    WorldFactory original, std::uint64_t caller_return, std::uint64_t return_slot,
    void* receiver, std::uint64_t* output, void* descriptor, std::uint64_t requested_token)
{
    const auto stack = match_native_water_world_factory_invocation(
        image_, caller_return, return_slot, reinterpret_cast<std::uintptr_t>(output),
        reinterpret_cast<std::uintptr_t>(descriptor), requested_token);
    const auto owner = stack && (!thread_ || GetCurrentThreadId() == thread_) ? factory_thread_epoch() : 0;
    bool admitted = false;
    if (owner) {
        const std::lock_guard lock{mutex_};
        auto* slot = find_thread(owner);
        if (slot && slot->owner_ == owner && slot->trace_) {
            auto& trace = *slot->trace_;
            if (const auto frame = trace.frame(water_factory_world_call, *stack)) {
                const auto address = reinterpret_cast<std::uintptr_t>(receiver);
                const auto world = address > 0x18 ? source_.world(source_.context, address - 0x18) : std::nullopt;
                std::array<std::uint8_t, 8> caller{};
                if (world && source_.read(source_.context, frame->caller_return, caller) == caller.size()) {
                    admitted = trace.dispatch_world(
                        {water_factory_world_call, *stack, address, image_ + water_factory_world_entry,
                         reinterpret_cast<std::uintptr_t>(output), {frame->caller_return, caller}, {}}, *world);
                }
                if (!admitted) {
                    clear(*slot);
                }
            }
        }
    }

    std::uint64_t* result;
    try {
        result = original(receiver, output, descriptor, requested_token);
    } catch (...) {
        if (admitted) {
            report_loss();
        }
        throw;
    }

    if (admitted) {
        const std::lock_guard lock{mutex_};
        auto* slot = find_thread(owner);
        if (slot && slot->owner_ == owner && slot->trace_) {
            auto& trace = *slot->trace_;
            if (const auto frame = trace.frame(water_factory_world_return, *stack)) {
                std::array<std::uint8_t, 8> token{};
                if (result != output || source_.read(source_.context, frame->output, token) != token.size()
                    || !trace.receive({water_factory_world_return, *stack, reinterpret_cast<std::uintptr_t>(result),
                                       {frame->output, token}})) {
                    clear(*slot);
                }
            }
        }
    }
    return result;
}

void WindowsWaterFactoryGatewayBinding::observe(const GatewaySnapshot* snapshot, void* context) noexcept
{
    auto& binding = *static_cast<WindowsWaterFactoryGatewayBinding*>(context);
    if (binding.thread_ && GetCurrentThreadId() != binding.thread_) {
        return;
    }
    const auto owner = factory_thread_epoch();
    if (!owner) {
        return;
    }

    static constinit std::atomic<std::uint64_t> creations{0};
    std::optional<BoundNativeWaterToken> token;
    {
        const std::lock_guard lock{binding.mutex_};
        token = binding.capture(snapshot, owner);
        if (token) {
            token->token.creation_id = next_factory_identity(creations);
        }
    }
    if (token && token->token.creation_id) {
        binding.source_.deliver(binding.source_.context, *token);
    }
}

std::optional<BoundNativeWaterToken> WindowsWaterFactoryGatewayBinding::capture(
    const GatewaySnapshot* snapshot, std::uint64_t owner) noexcept
{
    auto* slot = find_thread(owner);
    if (!snapshot || !snapshot->rsp || snapshot->rip < image_
        || snapshot->rip - image_ > std::numeric_limits<std::uint32_t>::max()) {
        if (slot) {
            clear(*slot);
        }
        return std::nullopt;
    }
    auto rva = static_cast<std::uint32_t>(snapshot->rip - image_);
    if (rva == water_cold_factory_call || rva == water_cold_alternate_factory_call || rva == water_summer_factory_call) {
        if (!slot) {
            slot = find_thread(0);
        }
        if (!slot) {
            return std::nullopt;
        }
        clear(*slot);
        // Cold passes RCX into its builder. Summer retains the attachment in R15.
        const auto address = snapshot->gpr[rva == water_summer_factory_call ? 14 : 2];
        const auto selected = address ? source_.attachment(source_.context,
            {rva, snapshot->rsp, address, snapshot->gpr[4]}) : std::nullopt;
        if (selected && slot->trace_.emplace(image_).begin(rva, snapshot->rsp, address, *selected)) {
            slot->owner_ = owner;
        } else {
            clear(*slot);
        }
        return std::nullopt;
    }
    if (!slot || slot->owner_ != owner || !slot->trace_) {
        return std::nullopt;
    }

    if (rva == water_factory_proxy_capture) {
        rva = water_factory_proxy_call;
    } else if (rva == water_factory_world_capture) {
        rva = water_factory_world_call;
    } else if (rva == water_summer_token_store) {
        rva = water_summer_count_increment;
    } else if (rva != water_factory_world_return && rva != water_factory_proxy_return
               && rva != water_cold_token_store && rva != water_cold_alternate_token_store) {
        return std::nullopt;
    }
    auto& trace = *slot->trace_;
    const auto frame = trace.frame(rva, snapshot->rsp);
    if (!frame) {
        return std::nullopt;
    }
    if (rva == water_factory_proxy_call || rva == water_factory_world_call) {
        if (!dispatch(trace, *snapshot, rva, *frame)) {
            clear(*slot);
        }
    } else if (rva == water_factory_proxy_return || rva == water_factory_world_return) {
        if (!receive(trace, *snapshot, rva, *frame)) {
            clear(*slot);
        }
    } else {
        const auto token = store(trace, *snapshot, rva, *frame);
        clear(*slot);
        return token;
    }
    return std::nullopt;
}

bool WindowsWaterFactoryGatewayBinding::dispatch(
    NativeWaterFactoryTrace& trace, const GatewaySnapshot& snapshot, std::uint32_t rva,
    NativeWaterFactoryFrame frame) noexcept
{
    const bool world_call = rva == water_factory_world_call;
    const auto rbp_offset = world_call ? std::uint64_t{0xe0} : std::uint64_t{0xc8};
    const auto table = snapshot.gpr[0];
    const auto receiver = snapshot.gpr[2];
    const auto rbp = snapshot.gpr[4];
    if (table != image_ + (world_call ? 0x60df198 : 0x5fa4c30)
        || frame.output <= rbp_offset || rbp != frame.output - rbp_offset) {
        return false;
    }

    std::array<std::uint8_t, 8> method{}, caller{}, builder{};
    const auto read_word = [&](std::uint64_t address, auto& bytes) {
        return source_.read(source_.context, address, bytes) == bytes.size();
    };
    if (!read_word(table + 0x60, method) || !read_word(frame.caller_return, caller)
        || (frame.cold_builder_return && !read_word(frame.cold_builder_return, builder))) {
        return false;
    }
    const NativeWaterFactoryDispatch event{
        rva, snapshot.rsp, receiver, native_bytes::value_at<std::uint64_t>(method, 0), frame.output,
        {frame.caller_return, caller}, {frame.cold_builder_return, builder},
    };
    if (!world_call) {
        return trace.dispatch_proxy(event);
    }
    if (receiver <= 0x18) {
        return false;
    }
    const auto world = source_.world(source_.context, receiver - 0x18);
    return world && trace.dispatch_world(event, *world);
}

bool WindowsWaterFactoryGatewayBinding::receive(
    NativeWaterFactoryTrace& trace, const GatewaySnapshot& snapshot, std::uint32_t rva,
    NativeWaterFactoryFrame frame) noexcept
{
    const auto returned = snapshot.gpr[0];
    if ((rva == water_factory_world_return && returned != frame.output)
        || (rva == water_factory_proxy_return && (frame.output <= 0xc8 || snapshot.gpr[4] != frame.output - 0xc8))) {
        return false;
    }
    std::array<std::uint8_t, 8> token{};
    return source_.read(source_.context, frame.output, token) == token.size()
        && trace.receive({rva, snapshot.rsp, returned, {frame.output, token}});
}

std::optional<BoundNativeWaterToken> WindowsWaterFactoryGatewayBinding::store(
    NativeWaterFactoryTrace& trace, const GatewaySnapshot& snapshot, std::uint32_t rva,
    NativeWaterFactoryFrame frame) noexcept
{
    const bool summer = rva == water_summer_count_increment;
    const auto address = snapshot.gpr[summer ? 14 : 1];
    if (!address || address > std::numeric_limits<std::uint64_t>::max() - 0x1c7) {
        return std::nullopt;
    }
    const auto selected = source_.attachment(source_.context, {rva, snapshot.rsp, address, snapshot.gpr[4]});
    if (!selected || selected->address != address) {
        return std::nullopt;
    }
    const auto world = source_.world(source_.context, frame.world_address);
    if (!world) {
        return std::nullopt;
    }

    std::array<std::uint8_t, 0x1c8> attachment{};
    const auto bytes = std::span(attachment).first(summer ? attachment.size() : 0x1b8);
    if (source_.read(source_.context, address, bytes) != bytes.size()) {
        return std::nullopt;
    }
    std::array<std::uint8_t, 8> entry{};
    CopiedNativeBytes appended{};
    if (summer) {
        const auto entries = native_bytes::value_at<std::uint64_t>(bytes, 0x1b8);
        const auto count = native_bytes::value_at<std::uint32_t>(bytes, 0x1c0);
        const auto capacity = native_bytes::value_at<std::uint32_t>(bytes, 0x1c4);
        if (!entries || !count || count > capacity || snapshot.gpr[5] != address + 0x1b8
            || snapshot.gpr[0] != entries || snapshot.gpr[3] != count - 1) {
            return std::nullopt;
        }
        const auto offset = std::uint64_t{count - 1} * 8;
        if (entries > std::numeric_limits<std::uint64_t>::max() - offset - 7
            || source_.read(source_.context, entries + offset, entry) != entry.size()) {
            return std::nullopt;
        }
        appended = {entries + offset, entry};
    }
    const auto result = snapshot.gpr[summer ? 6 : 0];
    return trace.store(snapshot.rsp, *selected,
        {rva, selected->generation, 0, result, {address, bytes}, appended}, *world);
}

std::optional<std::array<WindowsFieldRelay, water_factory_relay_count>> plan_windows_water_factory_relays(
    std::uint64_t image, std::span<const WindowsFieldRelayPlacement> placements, FieldGatewayTarget target,
    NativeRangeReader read, void* context) noexcept
{
    return generate_relay_plan(plan_water_factory_relays, image, placements, target, read, context);
}

std::optional<std::array<WindowsFieldRelay, water_factory_slot_relay_count>> plan_windows_water_factory_slot_relays(
    std::uint64_t image, std::span<const WindowsFieldRelayPlacement> placements, FieldGatewayTarget target,
    NativeRangeReader read, void* context) noexcept
{
    return generate_relay_plan(plan_water_factory_slot_relays, image, placements, target, read, context);
}

namespace {

struct BorrowedSceneRegistration;
constinit thread_local BorrowedSceneRegistration* current_scene_registration = nullptr;

struct BorrowedSceneRegistration {
    BorrowedSceneRegistration(const void* owner, std::optional<NativeWaterAttachmentRegistration> event) noexcept
        : source(owner), registration(event), previous(std::exchange(current_scene_registration, this))
    {}

    ~BorrowedSceneRegistration() { current_scene_registration = previous; }
    BorrowedSceneRegistration(const BorrowedSceneRegistration&) = delete;
    BorrowedSceneRegistration& operator=(const BorrowedSceneRegistration&) = delete;

    const void* const source;
    const std::optional<NativeWaterAttachmentRegistration> registration;
    BorrowedSceneRegistration* const previous;
    std::uint64_t native_return_slot = 0;
};

std::optional<std::uint64_t> read_scene_registration_mesh(
    const void* source, std::uint64_t image, std::uint64_t return_slot, std::uint64_t scene,
    std::uint64_t attachment, NativeRangeReader read, void* context) noexcept
{
    const auto* active = current_scene_registration;
    if (!active || active->source != source) {
        return read_native_water_mesh_registration_parent(image, return_slot, read, context);
    }
    if (!active->registration || !return_slot || active->native_return_slot != return_slot
        || active->registration->scene != scene || active->registration->attachment != attachment) {
        return std::nullopt;
    }
    std::array<std::uint8_t, 8> address{};
    if (!read || read(context, return_slot, address) != address.size()
        || native_bytes::value_at<std::uint64_t>(address, 0)
            != reinterpret_cast<std::uintptr_t>(&pywel_water_scene_native_return)) {
        return std::nullopt;
    }
    return active->registration->mesh;
}

}  // namespace

FieldGatewayTarget WindowsWaterLifetimeGatewayBinding::target() noexcept
{
    return image_ == 0x140000000 && read_ && deliver_ ? FieldGatewayTarget{observe, this} : FieldGatewayTarget{};
}

void WindowsWaterLifetimeGatewayBinding::observe(const GatewaySnapshot* snapshot, void* context) noexcept
{
    const auto& binding = *static_cast<WindowsWaterLifetimeGatewayBinding*>(context);
    if (!snapshot || !snapshot->rsp || snapshot->rip < binding.image_
        || snapshot->rip - binding.image_ > std::numeric_limits<std::uint32_t>::max()) {
        return;
    }

    const auto& gpr = snapshot->gpr;
    const auto rva = static_cast<std::uint32_t>(snapshot->rip - binding.image_);
    WaterLifetimeGatewayEvent event{rva, GetCurrentThreadId(), snapshot->rsp, gpr[2]};
    switch (rva) {
    case water_world_init_capture:
        // The native prologue retains its entry RSP in R11.
        if (gpr[10] <= snapshot->rsp || gpr[10] - snapshot->rsp != 0x138) {
            return;
        }
        event.rva = water_world_initialize;
        event.stack = gpr[10];
        break;
    case water_world_ready_capture:
        // The executed test must send the native branch directly to AL=1.
        if (gpr[2] || !(snapshot->flags & 0x40)) {
            return;
        }
        event.rva = water_world_initialized;
        event.object = gpr[13];
        break;
    case water_world_teardown_call:
    case water_world_context_delete_call:
    case water_mesh_release_primary:
    case water_mesh_release_companion:
        break;
    case water_pami_construct_capture:
        event.rva = water_pami_constructed;
        event.object = gpr[1];
        break;
    case water_pami_destroy_capture:
        event.rva = water_pami_destroy;
        break;
    case water_scene_owner_release: {
        constexpr std::uint64_t owner_offset = 0x78;
        const auto scene = gpr[6];
        const auto source = gpr[5];
        const auto destination = gpr[1];
        if (!scene || scene > std::numeric_limits<std::uint64_t>::max() - owner_offset - 7
            || destination != scene + owner_offset || gpr[2] != destination || source == destination) {
            return;
        }
        event.rva = water_scene_owner_store;
        event.object = scene;
        event.destination = destination;
        std::array<std::uint8_t, 8> link{};
        if (source && source <= std::numeric_limits<std::uint64_t>::max() - 7
            && binding.read_(binding.context_, source, link) == link.size()) {
            event.link = native_bytes::value_at<std::uint64_t>(link, 0);
        }
        break;
    }
    case water_scene_owner_retained:
        event.object = gpr[6];
        break;
    case water_scene_remove_capture:
        event.rva = water_scene_remove;
        event.object = gpr[3];
        break;
    case water_scene_destroy_capture:
        event.rva = water_scene_destroy;
        break;
    case water_mesh_init_selector_capture:
        if (gpr[2] != gpr[1]) {
            return;
        }
        event.rva = water_mesh_init_selector_return;
        event.object = gpr[1];
        break;
    case water_mesh_update_selector_return:
        event.object = gpr[1];
        break;
    case water_scene_attachment_registration: {
        // The native return word belongs to the Mesh method or the
        // scoped forwarding thunk. Both must reach this retained boundary.
        constexpr std::uint64_t parent_offset = 0x48;
        if (!gpr[1] || gpr[2] != gpr[1] || !gpr[4]
            || snapshot->rsp > std::numeric_limits<std::uint64_t>::max() - parent_offset) {
            return;
        }
        const auto mesh = read_scene_registration_mesh(binding.context_, binding.image_, snapshot->rsp + parent_offset,
                                                       gpr[4], gpr[1], binding.read_, binding.context_);
        if (!mesh) {
            return;
        }
        event.registration_mesh = *mesh;
        event.object = gpr[1];
        event.registration_scene = gpr[4];
        break;
    }
    case water_mesh_destroy_capture:
        event.rva = water_mesh_destroy;
        break;
    case water_cold_cleanup_capture:
        event.rva = water_cold_cleanup;
        break;
    case water_summer_cleanup_capture:
        event.rva = water_summer_cleanup;
        break;
    case water_cold_destroy_capture:
        event.rva = water_cold_destroy;
        break;
    case water_summer_destroy_capture:
        event.rva = water_summer_destroy;
        break;
    default:
        return;
    }
    if (event.object) {
        binding.deliver_(binding.context_, event);
    }
}

WindowsWaterLifetimeSource::WindowsWaterLifetimeSource(std::uint64_t image, AuthoredWaterIdentity target,
    std::span<PamiResourceLifetime> pami_slots, std::span<NativeWaterSceneLifetimeTrace::Slot> scene_slots,
    NativeRangeReader read, void* context, WorldEntry world_entry, WaterFactoryTokenSink factory_sink,
    std::span<std::optional<BoundNativeWaterToken>> candidate_slots) noexcept
    : image_(image), named_(target), world_entry_(world_entry), read_(read), context_(context),
      factory_sink_(factory_sink), candidate_slots_(candidate_slots),
      pami_(image, pami_slots), scenes_(image, scene_slots), world_(image), binding_(image, read_range, deliver, this)
{
    std::ranges::fill(candidate_slots_, std::optional<BoundNativeWaterToken>{});
}

FieldGatewayTarget WindowsWaterLifetimeSource::target() noexcept
{
    return read_ && !named_.pami_path.empty() ? binding_.target() : FieldGatewayTarget{};
}

WaterFactoryGatewaySource WindowsWaterLifetimeSource::factory_source() noexcept
{
    if (!target().observe || (!factory_sink_ && candidate_slots_.empty())) {
        return {};
    }
    return {this, read_range, factory_attachment, factory_world, deliver_factory_token};
}

WaterRemovalRequestObserver WindowsWaterLifetimeSource::removal_observer() noexcept
{
    if (candidate_slots_.empty()) {
        return {};
    }
    return {this, [](void* context, NativeWaterQueuedRemovalRequest request) noexcept {
        if (request.receiver <= 0x18 || request.lane > 1) {
            return;
        }
        auto& source = *static_cast<WindowsWaterLifetimeSource*>(context);
        const std::lock_guard lock{source.mutex_};
        const auto world = source.world_.identity(request.receiver - 0x18);
        if (!world) {
            return;
        }
        for (auto& slot : source.candidate_slots_) {
            if (slot && slot->token.token == request.token && slot->world == world->address
                && slot->world_generation == world->generation) {
                slot.reset();
            }
        }
    }};
}

std::optional<ObservedWaterAttachment> WindowsWaterLifetimeSource::factory_attachment(
    void* context, NativeWaterFactoryAttachmentScope scope) noexcept
{
    return static_cast<WindowsWaterLifetimeSource*>(context)->copy_factory_attachment(scope);
}

std::optional<NativeWaterWorldIdentity> WindowsWaterLifetimeSource::factory_world(
    void* context, std::uint64_t receiver) noexcept
{
    const auto& source = *static_cast<WindowsWaterLifetimeSource*>(context);
    const std::lock_guard lock{source.mutex_};
    return source.world_.identity(receiver);
}

void WindowsWaterLifetimeSource::deliver_factory_token(void* context, const BoundNativeWaterToken& token) noexcept
{
    auto& source = *static_cast<WindowsWaterLifetimeSource*>(context);
    {
        const std::lock_guard lock{source.mutex_};
        if (!source.matches_candidate_lifetime(token)) {
            return;
        }
        source.remember_candidate(token);
    }
    // Only scalar observations leave this callback. A later membership
    // consumer must still qualify the token and the protected World.
    if (source.factory_sink_) {
        source.factory_sink_(source.context_, token);
    }
}

bool WindowsWaterLifetimeSource::matches_candidate_lifetime(const BoundNativeWaterToken& candidate) const noexcept
{
    const auto& attachment = candidate.token.attachment;
    const auto& lifetime = attachment.role == NativeWaterAttachmentRole::cold ? cold_ : summer_;
    return lifetime.observed() == attachment
        && world_.identity(candidate.world) == NativeWaterWorldIdentity{candidate.world, candidate.world_generation};
}

void WindowsWaterLifetimeSource::remember_candidate(const BoundNativeWaterToken& candidate) noexcept
{
    for (auto& slot : candidate_slots_) {
        if (!slot) {
            continue;
        }
        const bool same_attachment = slot->token.attachment == candidate.token.attachment;
        const bool replaced = same_attachment && (candidate.token.attachment.role == NativeWaterAttachmentRole::cold
            || slot->token.token == candidate.token.token);
        if (!matches_candidate_lifetime(*slot)) {
            slot.reset();
        } else if (replaced) {
            if (slot->token.creation_id > candidate.token.creation_id) {
                return;
            }
            slot.reset();
        }
    }

    const auto free = std::ranges::find_if(candidate_slots_, [](const auto& slot) { return !slot; });
    if (free != candidate_slots_.end()) {
        *free = candidate;
        return;
    }

    // A full table cannot represent both owners of a colliding key. Drop
    // any existing match so a subsequent lookup cannot return it as unique.
    for (auto& slot : candidate_slots_) {
        if (slot->token.token == candidate.token.token) {
            slot.reset();
        }
    }
}

std::optional<BoundNativeWaterToken> WindowsWaterLifetimeSource::find_candidate(std::uint64_t key) const noexcept
{
    std::optional<BoundNativeWaterToken> found;
    for (const auto& slot : candidate_slots_) {
        if (slot && slot->token.token == key && matches_candidate_lifetime(*slot)) {
            if (found) {
                return std::nullopt;
            }
            found = slot;
        }
    }
    return found;
}

std::optional<BoundNativeWaterToken> WindowsWaterLifetimeSource::factory_candidate(std::uint64_t key) const noexcept
{
    const std::lock_guard lock{mutex_};
    return find_candidate(key);
}

std::size_t WindowsWaterLifetimeSource::read_range(
    void* context, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    const auto& source = *static_cast<WindowsWaterLifetimeSource*>(context);
    return source.read_(source.context_, address, bytes);
}

void WindowsWaterLifetimeSource::clear_mesh() noexcept
{
    mesh_.reset();
    cold_.report_loss();
    summer_.report_loss();
}

void WindowsWaterLifetimeSource::report_loss() noexcept
{
    const std::lock_guard lock{mutex_};
    pami_.report_loss();
    scenes_.report_loss();
    world_.report_loss();
    clear_mesh();
}

std::optional<ObservedWaterAttachment> WindowsWaterLifetimeSource::observed_attachment(
    NativeWaterAttachmentRole role) const noexcept
{
    const std::lock_guard lock{mutex_};
    return role == NativeWaterAttachmentRole::cold ? cold_.observed() : summer_.observed();
}

std::optional<ObservedWaterAttachment> WindowsWaterLifetimeSource::copy_factory_attachment(
    NativeWaterFactoryAttachmentScope scope) const noexcept
{
    const auto scene_return = read_native_water_factory_scene_return_slot(image_, scope, read_, context_);
    if (!scene_return) {
        return std::nullopt;
    }
    const auto mesh = read_scene_registration_mesh(this, image_, *scene_return, scope.scene, scope.attachment,
                                                   read_, context_);
    if (!mesh) {
        return std::nullopt;
    }
    const NativeWaterAttachmentRegistration registered{water_scene_attachment_registration, *mesh, scope.scene,
                                                        scope.attachment};
    const std::lock_guard lock{mutex_};
    const bool summer = scope.rva == water_summer_factory_call || scope.rva == water_summer_count_increment;
    const auto& lifetime = summer ? summer_ : cold_;
    const auto expected = lifetime.observed();
    if (!expected || expected->address != scope.attachment || expected->source.mesh_address != registered.mesh
        || expected->source.scene_address != registered.scene) {
        return std::nullopt;
    }
    NativeWaterMeshStorage storage;
    auto refreshed = scenes_.capture_registration(registered, pami_, read_, context_, storage);
    if (!refreshed || !matches_named(refreshed->source)) {
        return std::nullopt;
    }
    auto& attachment = summer ? refreshed->summer : refreshed->cold;
    if (!attachment) {
        return std::nullopt;
    }
    attachment->attachment_generation = expected->generation;
    return lifetime.current(refreshed->source, *attachment);
}

std::optional<NativePhysicsWorldCopy> WindowsWaterLifetimeSource::copy_world(
    std::uint64_t receiver, NativeWaterWorldOwnerStorage& storage) const noexcept
{
    const std::lock_guard lock{mutex_};
    return world_.copy_current(receiver, read_, context_, storage);
}

std::optional<NativePhysicsWorldCopy> WindowsWaterLifetimeSource::copy_guarded_body_world(
    const BoundNativeWaterToken& candidate, NativeWaterGuardedBodyReturn event,
    NativeWaterGuardedBodyWorldStorage& storage) const noexcept
{
    if (candidate.token.token != event.token_argument) {
        return std::nullopt;
    }
    const std::lock_guard lock{mutex_};
    if (!matches_candidate_lifetime(candidate)
        || (!candidate_slots_.empty() && find_candidate(event.token_argument) != candidate)) {
        return std::nullopt;
    }
    return world_.copy_guarded_body_world({candidate.world, candidate.world_generation}, event, read_, context_, storage);
}

bool WindowsWaterLifetimeSource::accepts_world_slots(std::uint64_t image) const noexcept
{
    return image && image == image_ && world_entry_ == WorldEntry::typed_initializer && read_;
}

void WindowsWaterLifetimeSource::retire_world_owner(void* owner) noexcept
{
    const std::lock_guard lock{mutex_};
    world_.retire_owner(reinterpret_cast<std::uintptr_t>(owner));
}

void WindowsWaterLifetimeSource::close_world_slots() noexcept
{
    const std::lock_guard lock{mutex_};
    world_slots_closed_ = true;
    world_.report_loss();
}

std::uint8_t WindowsWaterLifetimeSource::forward_world_initializer(
    WorldInitializer original, void* owner, std::uint8_t mode, void** transferred, std::uint64_t argument,
    void* configuration, std::uint64_t sixth, std::uint64_t seventh)
{
    std::byte marker{};
    const NativeWaterWorldInitializerInvocation invocation{
        reinterpret_cast<std::uint64_t>(&marker), reinterpret_cast<std::uint64_t>(owner), GetCurrentThreadId(),
    };
    bool observe = false;
    if (world_entry_ == WorldEntry::typed_initializer && read_) {
        const std::lock_guard lock{mutex_};
        observe = !world_slots_closed_ && world_.begin_initializer(invocation);
    }
    const auto complete = [&](std::uint8_t result) {
        if (observe) {
            const std::lock_guard lock{mutex_};
            world_.complete_initializer(invocation, result, read_, context_);
        }
    };
    try {
        const auto result = original(owner, mode, transferred, argument, configuration, sixth, seventh);
        complete(result);
        return result;
    } catch (...) {
        complete(0);
        throw;
    }
}

void WindowsWaterLifetimeSource::forward_scene_registration(
    SceneRegistration original, std::uint64_t caller, std::uint64_t mesh,
    void* scene, void* attachment, std::uint8_t flag0, std::uint8_t flag1)
{
    BorrowedSceneRegistration scope(this, match_native_water_mesh_scene_call(image_, caller, mesh,
        reinterpret_cast<std::uintptr_t>(scene), reinterpret_cast<std::uintptr_t>(attachment), flag0, flag1));
    pywel_call_native_water_scene(scene, attachment, flag0, flag1, original, &scope.native_return_slot);
}

bool WindowsWaterLifetimeSource::matches_named(const ObservedWaterSource& source) const noexcept
{
    return source.pami_path == named_.pami_path && source.scene_uuid == named_.scene_uuid;
}

void WindowsWaterLifetimeSource::select(NativeWaterMeshSelectorReturn event) noexcept
{
    NativeWaterMeshStorage storage;
    const auto selected = scenes_.capture_selector(event, pami_, read_, context_, storage);
    if (!selected || !matches_named(selected->source)) {
        if (mesh_ && event.mesh == mesh_->mesh_address) {
            clear_mesh();
        }
        return;
    }

    mesh_ = selected->source.lifetime();
    if (selected->cold) {
        cold_.select(selected->source, *selected->cold);
    } else {
        cold_.report_loss();
    }
    if (selected->summer) {
        summer_.select(selected->source, *selected->summer);
    } else {
        summer_.report_loss();
    }
}

void WindowsWaterLifetimeSource::register_attachment(NativeWaterAttachmentRegistration event) noexcept
{
    NativeWaterMeshStorage storage;
    const auto registered = scenes_.capture_registration(event, pami_, read_, context_, storage);
    if (!registered || !matches_named(registered->source)) {
        return;
    }
    const auto lifetime = registered->source.lifetime();
    if (mesh_ != lifetime) {
        clear_mesh();
        mesh_ = lifetime;
    }
    if (registered->cold) {
        cold_.select(registered->source, *registered->cold);
    } else {
        summer_.select(registered->source, *registered->summer);
    }
}

void WindowsWaterLifetimeSource::deliver(void* context, const WaterLifetimeGatewayEvent& event) noexcept
{
    auto& source = *static_cast<WindowsWaterLifetimeSource*>(context);
    const std::lock_guard lock{source.mutex_};
    const auto object = event.object;
    const NativeWaterSceneBoundary scene{event.rva, event.stack, object, event.thread};
    const NativeWaterWorldLifecycleBoundary world{event.rva, event.stack, object, event.thread};
    switch (event.rva) {
    case water_world_initialize:
        if (source.world_entry_ == WorldEntry::inline_relay) {
            source.world_.begin(world);
        }
        break;
    case water_world_initialized:
        if (source.world_entry_ == WorldEntry::inline_relay) {
            source.world_.capture_completed(world, source.read_, source.context_);
        }
        break;
    case water_world_teardown_call:
    case water_world_context_delete_call:
        source.world_.retire(world);
        break;
    case water_pami_constructed:
    case water_pami_destroy:
        if (source.mesh_ && source.mesh_->resource.header > 0x28 && source.mesh_->resource.header - 0x28 == object) {
            source.clear_mesh();
        }
        if (event.rva == water_pami_constructed) {
            source.pami_.capture_constructed(event.rva, object, source.read_, source.context_);
        } else {
            source.pami_.retire(event.rva, object);
        }
        break;
    case water_scene_owner_store:
    case water_scene_remove:
    case water_scene_destroy:
        if (source.mesh_ && source.mesh_->scene_address == object) {
            source.clear_mesh();
        }
        if (event.rva == water_scene_owner_store) {
            source.scenes_.begin(scene, event.destination, event.link);
        } else {
            source.scenes_.retire(scene);
        }
        break;
    case water_scene_owner_retained:
        source.scenes_.capture_retained(scene, source.read_, source.context_);
        break;
    case water_mesh_init_selector_return:
    case water_mesh_update_selector_return:
        source.select({event.rva, object});
        break;
    case water_scene_attachment_registration:
        source.register_attachment({event.rva, event.registration_mesh, event.registration_scene, object});
        break;
    default:
        source.cold_.retire(event.rva, object);
        source.summer_.retire(event.rva, object);
        break;
    }
}

std::optional<std::array<WindowsFieldRelay, water_lifetime_relay_count>> plan_windows_water_lifetime_relays(
    std::uint64_t image, std::span<const WindowsFieldRelayPlacement> placements, FieldGatewayTarget target,
    NativeRangeReader read, void* context) noexcept
{
    return generate_relay_plan(plan_water_lifetime_relays, image, placements, target, read, context);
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
