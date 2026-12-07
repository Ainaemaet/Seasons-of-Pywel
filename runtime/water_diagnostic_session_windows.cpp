#include "water_diagnostic_session_windows.hpp"

#include <algorithm>

namespace pywel {

WindowsWaterDiagnosticSession::WindowsWaterDiagnosticSession(
    WindowsWaterDiagnosticBindings& binding,
    std::span<const WindowsFieldRelayPlacement> placements, NativeRangeReader read_code, void* code_context,
    FieldGatewayRegistry registry, FieldRedirectBackend sites, FieldRelayPathDrain paths,
    WindowsWaterFactoryGatewayBinding* factory, std::optional<WindowsWaterFactorySlotBackend> factory_slot) noexcept
    : binding_(binding),
      count_(placements.size() == (factory_slot ? water_transport_slot_relay_count
          : factory ? water_transport_relay_count : water_diagnostic_relay_count) ? placements.size() : 0),
      factory_(factory), factory_slot_(factory_slot), read_code_(read_code), code_context_(code_context),
      registrations_(registry), sites_(sites), paths_(paths)
{
    if (count_) {
        std::ranges::copy(placements, placements_.begin());
    }
}

bool WindowsWaterDiagnosticSession::prepare_plan() noexcept
{
    const auto placements = std::span(placements_).first(count_);
    if (factory_slot_) {
        const auto plan = binding_.plan_transport_with_factory_slot(placements, *factory_, read_code_, code_context_);
        if (!plan) {
            return false;
        }
        if (factory_slot_->slots == WindowsWaterSlotSet::factory_and_scene) {
            scene_route_ = inspect_native_water_scene_registration_route(binding_.image_, read_code_, code_context_);
            if (!scene_route_) {
                return false;
            }
        }
        std::ranges::copy(plan->relays, plan_.begin());
        factory_route_ = plan->route;
        return true;
    }
    if (factory_) {
        const auto plan = binding_.plan_transport(placements, *factory_, read_code_, code_context_);
        if (!plan) {
            return false;
        }
        plan_ = *plan;
        return true;
    }

    const auto plan = binding_.plan(placements, read_code_, code_context_);
    if (!plan) {
        return false;
    }
    std::ranges::copy(*plan, plan_.begin());
    return true;
}

bool WindowsWaterDiagnosticSession::stage_factory_slot(void* context) noexcept
{
    auto& session = *static_cast<WindowsWaterDiagnosticSession*>(context);
    const auto image = session.binding_.image_;
    const auto route = inspect_native_water_world_factory_route(image, session.read_code_, session.code_context_);
    if (!route || route != session.factory_route_) {
        return false;
    }
    std::optional<WindowsWaterSceneSlotSource> scene;
    if (session.scene_route_) {
        const auto scene_route = inspect_native_water_scene_registration_route(image, session.read_code_,
                                                                                session.code_context_);
        if (scene_route != session.scene_route_) {
            return false;
        }
        scene = WindowsWaterSceneSlotSource{*scene_route, session.binding_.lifetime_};
    }
    session.factory_slot_started_ = true;
    const auto& slot = *session.factory_slot_;
    return slot.stage(slot.context, image, *route, *session.factory_, scene);
}

std::span<const WindowsFieldRelay> WindowsWaterDiagnosticSession::relays() const noexcept
{
    return std::span(plan_).first(count_);
}

bool WindowsWaterDiagnosticSession::install() noexcept
{
    if (state_ != WindowsFieldRelayState::staged || !count_ || !paths_.confirmed || !read_code_ || !registrations_.valid()
        || !sites_.acquire || !sites_.finish || !sites_.read || !sites_.write
        || (factory_slot_ && (!factory_ || !factory_slot_->stage || !factory_slot_->open || !factory_slot_->retire))
        || !binding_.claim_session()) {
        return false;
    }

    state_ = WindowsFieldRelayState::retiring;
    if (!prepare_plan() || !registrations_.prepare(relays())) {
        retire();
        return false;
    }

    std::array<FieldRelayCode, water_transport_relay_count> source{};
    std::ranges::transform(relays(), source.begin(), &WindowsFieldRelay::code);
    redirects_.emplace(std::span(source).first(count_), sites_);
    if (!redirects_->install(factory_slot_ ? stage_factory_slot : nullptr, this)) {
        retire();
        return false;
    }

    redirects_live_ = true;
    if (factory_slot_ && !factory_slot_->open(factory_slot_->context)) {
        retire();
        return false;
    }
    binding_.open_session();
    state_ = WindowsFieldRelayState::active;
    return true;
}

bool WindowsWaterDiagnosticSession::retire() noexcept
{
    if (state_ == WindowsFieldRelayState::active || state_ == WindowsFieldRelayState::retiring) {
        state_ = WindowsFieldRelayState::retiring;
        binding_.close_session();
        if (factory_slot_started_) {
            if (!factory_slot_->retire(factory_slot_->context)) {
                return false;
            }
            factory_slot_started_ = false;
        }
        if ((redirects_ && !redirects_->restore())
            || (redirects_live_ && !paths_.confirmed(paths_.context, relays())) || !registrations_.retire()) {
            return false;
        }
        if (factory_ && redirects_live_) {
            factory_->clear_after_drain();
            binding_.lifetime_->report_loss();
        }
    }
    state_ = WindowsFieldRelayState::retired;
    return true;
}

}  // namespace pywel
