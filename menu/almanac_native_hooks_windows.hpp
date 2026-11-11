#pragma once

#include "almanac_native_bridge_windows.hpp"

namespace pywel::menu {

struct AlmanacNativeEntries {
    AlmanacNativeResize resize = nullptr;
    AlmanacNativeTeardown teardown = nullptr;
};

enum class AlmanacNativeHookState { idle, installing, refused, pass_through, installed };

// Process-lifetime hooks. Invoke during plugin initialization outside DllMain,
// after the owner source is ready to receive both direct function entries.
// Both detours must forward to their retained original whenever state is
// pass_through. A failed publication can leave either entry redirected.
AlmanacNativeHookState install_almanac_native_hooks(
    HMODULE plugin, AlmanacNativeEntries callbacks) noexcept;
AlmanacNativeHookState almanac_native_hook_state() noexcept;
AlmanacNativeEntries almanac_native_originals() noexcept;

}  // namespace pywel::menu
