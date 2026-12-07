#pragma once

#include "almanac_native_hooks_windows.hpp"
#include <string_view>

namespace pywel::menu {

// The caller verifies the host on disk and runs outside DllMain. Shader
// bytecode is embedded in the same module that owns the detours.
AlmanacNativeHookState start_native_almanac(
    HMODULE plugin, AlmanacGameBuild build = AlmanacGameBuild::steam_26480954) noexcept;
void report_almanac_draw_failure(const char* step, std::int32_t result) noexcept;
enum class AlmanacStatusArea { calendar, waterfall, river };
// Receives the exact text supplied to the book's canvas, after its final override.
void report_almanac_status(AlmanacStatusArea area, std::wstring_view text) noexcept;

#ifdef PYWEL_ALMANAC_HOST_REPLAY
// Only the two observations that require a real game or window are supplied
// by the CPU fixture. The host still runs its normal ownership and forwarding.
void set_almanac_host_replay_probes(DWORD (*window_thread)(HWND) noexcept,
                                    std::uint32_t (*caller_rva)() noexcept) noexcept;
#endif

}  // namespace pywel::menu
