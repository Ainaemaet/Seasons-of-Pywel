#include "water_diagnostic_session_windows.hpp"

#include <algorithm>

namespace pywel {

WindowsWaterDiagnosticSession::WindowsWaterDiagnosticSession(
    WindowsWaterDiagnosticBindings& binding,
    std::span<const WindowsFieldRelayPlacement> placements, NativeRangeReader read_code, void* code_context,
    FieldGatewayRegistry registry, FieldRedirectBackend sites, FieldRelayPathDrain paths,
    WindowsWaterFactoryGatewayBinding* factory) noexcept
    : binding_(binding),
      count_(placements.size() == (factory ? water_transport_relay_count : water_diagnostic_relay_count)
          ? placements.size() : 0),
      factory_(factory), read_code_(read_code), code_context_(code_context),
      registrations_(registry), sites_(sites), paths_(paths)
{
    if (count_) {
        std::ranges::copy(placements, placements_.begin());
    }
}

bool WindowsWaterDiagnosticSession::prepare_plan() noexcept
{
    const auto placements = std::span(placements_).first(count_);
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

std::span<const WindowsFieldRelay> WindowsWaterDiagnosticSession::relays() const noexcept
{
    return std::span(plan_).first(count_);
}

bool WindowsWaterDiagnosticSession::install() noexcept
{
    if (state_ != WindowsFieldRelayState::staged || !count_ || !paths_.confirmed || !read_code_ || !registrations_.valid()
        || !sites_.acquire || !sites_.finish || !sites_.read || !sites_.write || !binding_.claim_session()) {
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
    if (!redirects_->install()) {
        retire();
        return false;
    }

    published_ = true;
    binding_.open_session();
    state_ = WindowsFieldRelayState::active;
    return true;
}

bool WindowsWaterDiagnosticSession::retire() noexcept
{
    if (state_ == WindowsFieldRelayState::active || state_ == WindowsFieldRelayState::retiring) {
        state_ = WindowsFieldRelayState::retiring;
        binding_.close_session();
        if ((redirects_ && !redirects_->restore())
            || (published_ && !paths_.confirmed(paths_.context, relays())) || !registrations_.retire()) {
            return false;
        }
        if (factory_ && published_) {
            factory_->clear_after_drain();
            binding_.lifetime_->report_loss();
        }
    }
    state_ = WindowsFieldRelayState::retired;
    return true;
}

}  // namespace pywel
