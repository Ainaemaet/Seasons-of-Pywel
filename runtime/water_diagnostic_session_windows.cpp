#include "water_diagnostic_session_windows.hpp"

namespace pywel {

WindowsWaterDiagnosticSession::WindowsWaterDiagnosticSession(
    WindowsWaterDiagnosticBindings& binding,
    const std::array<WindowsFieldRelayPlacement, water_diagnostic_relay_count>& placements,
    NativeRangeReader read_code, void* code_context, FieldGatewayRegistry registry,
    FieldRedirectBackend sites, FieldRelayPathDrain paths) noexcept
    : binding_(binding), placements_(placements), read_code_(read_code), code_context_(code_context),
      registrations_(registry), sites_(sites), paths_(paths)
{}

bool WindowsWaterDiagnosticSession::install() noexcept
{
    if (state_ != WindowsFieldRelayState::staged || !paths_.confirmed || !read_code_ || !registrations_.valid()
        || !sites_.acquire || !sites_.finish || !sites_.read || !sites_.write || !binding_.claim_session()) {
        return false;
    }

    state_ = WindowsFieldRelayState::retiring;
    plan_ = binding_.plan(placements_, read_code_, code_context_);
    if (!plan_ || !registrations_.prepare(*plan_)) {
        retire();
        return false;
    }

    std::array<FieldRelayCode, water_diagnostic_relay_count> source{};
    for (std::size_t i = 0; i < source.size(); ++i) {
        source[i] = (*plan_)[i].code;
    }
    redirects_.emplace(source, sites_);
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
            || (published_ && !paths_.confirmed(paths_.context, *plan_)) || !registrations_.retire()) {
            return false;
        }
    }
    state_ = WindowsFieldRelayState::retired;
    return true;
}

}  // namespace pywel
