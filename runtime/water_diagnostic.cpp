#include "water_diagnostic.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace pywel {

bool WaterDiagnostic::observe(const WaterUpdateEvent& event, const WaterDiagnosticCopies& copies) noexcept
{
    bound_water_body_.reset();
    const auto completed = counts_.completed_calls;
    std::visit([&](const auto& capture) { on(capture, copies); }, event);
    return completed != counts_.completed_calls;
}

void WaterDiagnostic::selected(ObservedNativeSelectedActor actor) noexcept
{
    bound_water_body_.reset();
    ++counts_.selected_actors;
    if (!call_) {
        return;
    }
    ++counts_.selected_in_scheduler;
    const auto prior = call_->selected;
    if (actor.actor != call_->actor || !actor.selected_user
        || (prior && actor.selected_user != prior->selected_user)) {
        call_->selection_changed = true;
        call_->selected.reset();
        return;
    }
    if (!call_->selection_changed) {
        call_->selected = actor;
    }
}

void WaterDiagnostic::reset_call() noexcept
{
    call_.reset();
    publication_.reset();
    support_.end_scheduler_call();
    active_.report_loss();
}

void WaterDiagnostic::report_loss() noexcept
{
    bound_water_body_.reset();
    if (call_) {
        ++counts_.lost;
    }
    reset_call();
}

std::optional<ObservedNativePlayerWaterBody> WaterDiagnostic::take_bound_water_body() noexcept
{
    return std::exchange(bound_water_body_, std::nullopt);
}

void WaterDiagnostic::on(NativeWaterSchedulerBoundary event, const WaterDiagnosticCopies& copies) noexcept
{
    if (event.rva == support_scheduled_call) {
        if (call_) {
            report_loss();
            return;
        }
        reset_call();
        std::array<std::uint8_t, sizeof(std::uint64_t)> actor_slot{};
        if (!read_ || !event.stack || !event.scheduler || !event.movement_owner || !event.actor_slot
            || event.actor_slot > std::numeric_limits<std::uint64_t>::max() - (actor_slot.size() - 1)
            || read_(context_, event.actor_slot, actor_slot) != actor_slot.size()) {
            return;
        }
        const auto actor = native_bytes::value_at<std::uint64_t>(actor_slot, 0);
        if (actor) {
            call_ = SchedulerCall{event, actor, {}, {}, {}, {}};
            ++counts_.scheduled;
        }
        return;
    }
    if (!call_) {
        return;
    }
    const auto& started = call_->begin;
    if (event.rva != support_scheduled_return || event.stack != started.stack
        || event.scheduler != started.scheduler || event.actor_slot != started.actor_slot
        || event.phase_return != started.phase_return) {
        report_loss();
        return;
    }

    ++counts_.completed_calls;
    const auto& presence = call_->presence;
    if (presence && presence->row) {
        const auto same_row = [&](const std::optional<ObservedNativeWaterActiveCheck>& active) {
            return active && active->receiver == presence->receiver && active->row == presence->row;
        };
        const auto& selected = call_->selected;
        const bool same_actor = selected && selected->actor == presence->guarded_actor;
        const bool same_native_row = std::ranges::any_of(call_->active, same_row);
        counts_.same_call_native_selection += same_actor;
        counts_.same_call_native_row += same_native_row;
        counts_.same_call_native_overlap += same_actor && same_native_row;
        counts_.same_call_completed_record_overlap += same_actor && same_native_row
            && presence->completed_record_verified;
        const auto& guarded_token = call_->guarded_body_token;
        const auto current = same_actor && guarded_token && body_source_.find
            ? body_source_.find(body_source_.context, guarded_token->token.token) : copies.current;
        const bool bound_body = same_actor && guarded_token && current == guarded_token;
        counts_.same_call_bound_body_overlap += bound_body;
        counts_.same_call_bound_record_overlap += bound_body && presence->completed_record_verified;

        if (bound_body && presence->publication && std::ranges::any_of(call_->active, [&](const auto& active) {
                return same_row(active) && active->token == guarded_token;
            })) {
            bound_water_body_ = ObservedNativePlayerWaterBody{
                *selected, *guarded_token, *presence->row, *presence->publication,
            };
        }

        if (presence->support && copies.current) {
            const auto& sample = *presence->support;
            const auto& hit = sample.support.hit;
            if (sample.movement_actor_verified && hit.token == *copies.current) {
                const bool same_selection = same_actor && selected->selected_user == sample.selected_user;
                const bool same_active_row = std::ranges::any_of(call_->active, [&](const auto& active) {
                    return same_row(active) && active->token == hit.token;
                });
                counts_.same_call_selection += same_selection;
                counts_.same_call_active_row += same_active_row;
                counts_.same_call_overlap += same_selection && same_active_row;
            }
        }
    }
    reset_call();
}

void WaterDiagnostic::on(std::monostate, const WaterDiagnosticCopies&) noexcept
{
    report_loss();
}

void WaterDiagnostic::on(NativeWaterMovementCall event, const WaterDiagnosticCopies&) noexcept
{
    if (!call_) {
        return;
    }
    call_->presence.reset();
    call_->guarded_body_token.reset();
    constexpr std::uint64_t movement_stack_frame = 0x40;
    if (event.movement_owner != call_->begin.movement_owner || call_->begin.stack <= movement_stack_frame
        || event.stack != call_->begin.stack - movement_stack_frame || !support_.movement_call(event)) {
        report_loss();
    }
}

void WaterDiagnostic::on(NativeWaterMovementGuardReturn event, const WaterDiagnosticCopies&) noexcept
{
    if (call_ && support_.capture_movement_actor(event, image_, read_, context_)) {
        ++counts_.guarded_actors;
    }
}

void WaterDiagnostic::on(NativeWaterPhysicsBoundary event, const WaterDiagnosticCopies& copies) noexcept
{
    if (!call_) {
        return;
    }
    if (event.rva == support_physics_update_call) {
        call_->presence.reset();
        call_->guarded_body_token.reset();
        support_.begin(event);
        return;
    }
    if (event.rva != support_physics_return_capture && event.rva != support_physics_update_return) {
        report_loss();
        return;
    }
    if (!copies.completion || !copies.current) {
        ++counts_.missing_completion;
        if (copies.copy_completed_record) {
            counts_.native_completed_records += support_.complete_observed_record(event, image_, read_, context_);
        } else {
            support_.complete_without_copies(event);
        }
        publication_.reset();
        return;
    }
    const auto& copy = *copies.completion;
    if (support_.complete(event, copy.physics, copy.record, copy.movement, copy.player,
                          copies.current, copy.active, copy.world)) {
        ++counts_.completed_support;
    }
    publication_.reset();
}

void WaterDiagnostic::on(NativeWaterContactCall event, const WaterDiagnosticCopies&) noexcept
{
    if (call_) {
        support_.contact_call(event, image_, read_, context_);
    }
}

void WaterDiagnostic::on(NativeWaterSelectedHit event, const WaterDiagnosticCopies&) noexcept
{
    if (call_ && support_.capture_selected_hit(event, image_, read_, context_)) {
        ++counts_.selected_worker_hits;
    }
}

void WaterDiagnostic::on(NativeWaterPublisherEntry event, const WaterDiagnosticCopies&) noexcept
{
    if (call_) {
        call_->presence.reset();
        call_->guarded_body_token.reset();
        publication_ = support_.publisher(event);
    }
}

void WaterDiagnostic::on(NativeWaterSupportStoreResult event, const WaterDiagnosticCopies& copies) noexcept
{
    if (!call_ || !publication_) {
        return;
    }
    if (event.boundary.rva == support_after_key_store) {
        support_.capture_key(event);
        return;
    }
    const auto stamp = *std::exchange(publication_, std::nullopt);
    const auto pair = support_.capture_subkey(event);
    if (!pair) {
        return;
    }
    ++counts_.native_store_pairs;
    counts_.selected_hits_published += pair->selected_hit_matched;
    if (!copies.publication || !copies.current) {
        ++counts_.missing_publication;
        return;
    }
    const auto& copy = *copies.publication;
    const auto& started = call_->begin;
    if (copy.player.scheduler_receiver == started.scheduler && copy.player.scheduled_actor.address == started.actor_slot
        && copy.player.movement_owner_receiver == started.movement_owner && copy.player.player.actor.address == call_->actor
        && support_.observe(stamp, *copies.current, copy.active, copy.player, *pair, copy.world)) {
        ++counts_.publications;
    }
}

void WaterDiagnostic::on(NativeWaterPrimaryKeyLoad event, const WaterDiagnosticCopies&) noexcept
{
    if (call_) {
        support_.capture_primary_key_load(event);
    }
}

void WaterDiagnostic::on(NativeWaterPrimaryKeyRead event, const WaterDiagnosticCopies&) noexcept
{
    if (!call_) {
        return;
    }
    const bool dispatch = event.rva == support_primary_key_dispatch;
    if (dispatch) {
        call_->presence.reset();
        call_->guarded_body_token.reset();
    }
    if (support_.confirm_primary_key(event) && dispatch) {
        ++counts_.primary_key_dispatches;
    }
}

void WaterDiagnostic::on(NativeWaterSupportPresenceEntry event, const WaterDiagnosticCopies&) noexcept
{
    if (call_) {
        support_.capture_presence_entry(event, image_, read_, context_);
    }
}

void WaterDiagnostic::on(NativeWaterSupportPresenceRow event, const WaterDiagnosticCopies&) noexcept
{
    if (call_) {
        support_.capture_presence_row(event);
    }
}

void WaterDiagnostic::on(NativeWaterSupportPresenceReturn event, const WaterDiagnosticCopies& copies) noexcept
{
    if (call_) {
        const auto present = support_.capture_presence_return(event, copies.current, read_, context_);
        if (present) {
            call_->presence = present;
            counts_.native_present_rows += present->present;
            counts_.native_absent_results += !present->present;
            counts_.matching_presence += present->present && present->support.has_value();
        }
    }
}

void WaterDiagnostic::on(NativeWaterGuardedBodyReturn event, const WaterDiagnosticCopies& copies) noexcept
{
    // Scheduler to movement (0x40), movement to consumer (0x80), and
    // consumer to the guarded lookup (0x220).
    constexpr std::uint64_t guarded_body_frame_distance = 0x40 + 0x80 + 0x220;
    if (!call_ || call_->begin.stack <= guarded_body_frame_distance
        || event.stack != call_->begin.stack - guarded_body_frame_distance
        || !call_->presence || !call_->presence->row
        || call_->presence->key != event.token_argument || call_->presence->row->body != event.body) {
        return;
    }

    call_->guarded_body_token.reset();
    const auto& presence = *call_->presence;
    auto current = copies.current;
    if (!current && body_source_.find && body_source_.copy_world) {
        current = body_source_.find(body_source_.context, event.token_argument);
    }
    if (!current || presence.receiver <= 0x20 || presence.receiver - 0x20 != current->world) {
        return;
    }

    NativeWaterGuardedBodyWorldStorage storage;
    std::optional<NativePhysicsWorldCopy> protected_world;
    const auto* world = copies.guarded_body_world;
    if (!world && body_source_.copy_world) {
        protected_world = body_source_.copy_world(body_source_.context, *current, event, storage);
        world = protected_world ? &*protected_world : nullptr;
    }
    if (!world) {
        return;
    }

    const auto& token = presence.support ? presence.support->support.hit.token : *current;
    const auto membership = capture_guarded_native_water_body(
        token, current, *world, event, presence.row->handle, read_, context_);
    if (membership) {
        ++counts_.guarded_body_checks;
        const bool active = *membership == NativeWaterMembership::active;
        if (active) {
            call_->guarded_body_token = token;
        }
        record_active_check({presence.receiver, presence.key, active ? presence.row : std::nullopt, token});
    }
}

void WaterDiagnostic::on(NativeWaterActivePredicateEntry event, const WaterDiagnosticCopies& copies) noexcept
{
    if (copies.current) {
        active_.begin_shape(event, *copies.current, read_, context_);
    } else if (call_ && event.stack < call_->begin.stack) {
        active_.begin_shape(event, image_, read_, context_);
    }
}

void WaterDiagnostic::on(NativeWaterActivePredicateResult event, const WaterDiagnosticCopies&) noexcept
{
    active_.capture_shape_row(event);
}

void WaterDiagnostic::on(NativeWaterActiveShapeReturn event, const WaterDiagnosticCopies& copies) noexcept
{
    const auto check = active_.finish_shape_check(event, copies.current);
    if (call_) {
        counts_.active_positive_in_scheduler += event.rva == active_shape_return_positive && event.al == 1;
    }
    if (check) {
        record_active_check(*check);
    }
}

void WaterDiagnostic::record_active_check(const ObservedNativeWaterActiveCheck& check) noexcept
{
    counts_.native_active_rows += check.row.has_value();
    counts_.active_rows += check.row && check.token;
    if (!call_) {
        return;
    }

    auto& active = call_->active;
    auto slot = std::ranges::find_if(active, [&](const auto& previous) {
        return previous && previous->receiver == check.receiver && previous->key == check.key;
    });
    if (!check.row) {
        if (slot != active.end()) {
            slot->reset();
        }
        return;
    }
    if (slot == active.end()) {
        slot = std::ranges::find_if(active, [](const auto& previous) { return !previous; });
    }
    if (slot == active.end()) {
        ++counts_.active_row_overflow;
    } else {
        *slot = check;
    }
}

}  // namespace pywel
