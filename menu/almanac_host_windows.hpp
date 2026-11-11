#pragma once

#include "almanac_native_hooks_windows.hpp"

namespace pywel::menu {

// The caller verifies the host on disk and runs outside DllMain. Shader
// bytecode is embedded in the same module that owns the detours.
AlmanacNativeHookState start_native_almanac(HMODULE plugin) noexcept;

}  // namespace pywel::menu
