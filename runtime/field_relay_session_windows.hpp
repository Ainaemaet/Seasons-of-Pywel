#pragma once

#include "field_redirect.hpp"
#include "field_relay_windows.hpp"

namespace pywel {

struct FieldRelayPathDrain {
    void* context;
    // Called after site restoration and instruction synchronization.
    // Prove that no thread can enter or still execute these old relays.
    bool (*confirmed)(void*, std::span<const WindowsFieldRelay>) noexcept;
};

enum class WindowsFieldRelayState { staged, active, retiring, retired };

// One serialized owner per binding. Retain the binding and both backend
// contexts until retire() succeeds, including after a failed installation.
// A live execution barrier and a path-drain provider are separate contracts.
class WindowsFieldRelaySession {
public:
    WindowsFieldRelaySession(const WindowsFieldRelayPlan& plan, WindowsFieldGatewayBinding& binding,
                             FieldGatewayRegistry registry, FieldRedirectBackend sites,
                             FieldRelayPathDrain paths) noexcept;
    WindowsFieldRelaySession(const WindowsFieldRelaySession&) = delete;
    WindowsFieldRelaySession& operator=(const WindowsFieldRelaySession&) = delete;

    bool install() noexcept;
    bool retire() noexcept;
    WindowsFieldRelayState state() const noexcept { return state_; }

private:
    const WindowsFieldRelayPlan plan_;
    WindowsFieldGatewayBinding& binding_;
    FieldGatewayRegistrations registrations_;
    FieldRedirectTransaction redirects_;
    const FieldRelayPathDrain paths_;
    WindowsFieldRelayState state_ = WindowsFieldRelayState::staged;
    bool published_ = false;
};

}  // namespace pywel
