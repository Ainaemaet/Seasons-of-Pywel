#include "field_relay_session_windows.hpp"

namespace pywel {
namespace {

auto source_plan(const WindowsFieldRelayPlan& plan) noexcept
{
    std::array<FieldRelayCode, field_relay_count> result{};
    const auto relays = plan.relays();
    for (std::size_t i = 0; i < result.size(); ++i) {
        result[i] = relays[i].code;
    }
    return result;
}

}  // namespace

WindowsFieldRelaySession::WindowsFieldRelaySession(
    const WindowsFieldRelayPlan& plan, WindowsFieldGatewayBinding& binding, FieldGatewayRegistry registry,
    FieldRedirectBackend sites, FieldRelayPathDrain paths) noexcept
    : plan_(plan), binding_(binding), registrations_(binding, registry), redirects_(source_plan(plan_), sites),
      paths_(paths)
{}

bool WindowsFieldRelaySession::install() noexcept
{
    if (state_ != WindowsFieldRelayState::staged || !paths_.confirmed || !plan_.matches_binding(binding_)) {
        return false;
    }

    state_ = WindowsFieldRelayState::retiring;
    if (!registrations_.prepare(plan_) || !redirects_.install()) {
        registrations_.close_admission();
        return false;
    }

    published_ = true;
    state_ = WindowsFieldRelayState::active;
    return true;
}

bool WindowsFieldRelaySession::retire() noexcept
{
    if (state_ == WindowsFieldRelayState::active || state_ == WindowsFieldRelayState::retiring) {
        state_ = WindowsFieldRelayState::retiring;
        registrations_.close_admission();
        if (!redirects_.restore()) {
            return false;
        }

        // A failed install never released execution with partial redirects.
        const bool drained = !published_ || paths_.confirmed(paths_.context, plan_.relays());
        if (!registrations_.retire(drained)) {
            return false;
        }
    }

    state_ = WindowsFieldRelayState::retired;
    return true;
}

}  // namespace pywel
