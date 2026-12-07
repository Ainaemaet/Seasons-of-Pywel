#pragma once

#include "almanac_frame_source_windows.hpp"
#include "almanac_native_bridge_windows.hpp"
#include "almanac_game_build.hpp"

#include <string_view>

namespace pywel::menu {

// The second argument is the engine's borrowed two-word fence packet.
using AlmanacNativePresent = void (WINAPI*)(void*, const void*);

struct AlmanacNativeEntries {
    AlmanacNativeCreate create = nullptr;
    AlmanacNativePresent present = nullptr;
    AlmanacNativeResize resize = nullptr;
    AlmanacNativeTeardown teardown = nullptr;
};

enum class AlmanacNativeHookState { idle, installing, refused, pass_through, installed };

// Process-lifetime hooks. Invoke during plugin initialization outside DllMain,
// after the owner source is ready to receive the direct function entries.
// Every detour must forward to its retained original in pass_through.
// A failed publication can leave a subset of the entries redirected.
AlmanacNativeHookState install_almanac_native_hooks(
    HMODULE plugin, AlmanacNativeEntries callbacks,
    AlmanacGameBuild build = AlmanacGameBuild::steam_26480954) noexcept;
AlmanacNativeHookState almanac_native_hook_state() noexcept;
AlmanacNativeEntries almanac_native_originals() noexcept;

// The successful back-buffer setup runs after the wrapper
// publishes its chain and before DXGI window association and HDR selection.
using AlmanacChainPublication = bool (WINAPI*)(void*, void*, void*, UINT, UINT);
constexpr std::uint32_t almanac_chain_publication_return(AlmanacGameBuild build) noexcept
{
    if (build == AlmanacGameBuild::steam_26776744) return 0x4177d58;
    if (build == AlmanacGameBuild::steam_27031466) return 0x42e60f8;
    return 0;
}
bool install_almanac_chain_publication_hook(AlmanacChainPublication callback, AlmanacGameBuild build) noexcept;
AlmanacChainPublication almanac_chain_publication_original() noexcept;

using AlmanacAssociateWindow = HRESULT (STDMETHODCALLTYPE*)(IDXGIFactory2*, HWND, UINT);
using AlmanacSetColorSpace = HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain4*, DXGI_COLOR_SPACE_TYPE);

struct AlmanacDxgiEntries {
    AlmanacNativeCreateForHwnd create_for_hwnd = nullptr;
    AlmanacNativeChainQuery query = nullptr;
    AlmanacNativePresentCall present = nullptr;
    AlmanacNativeResizeBuffers resize_buffers = nullptr;
    AlmanacSetColorSpace set_color_space = nullptr;
    AlmanacAssociateWindow associate_window = nullptr;
};

enum class AlmanacDxgiMethod { create_for_hwnd, query, present, resize_buffers, set_color_space, associate_window };

// A game-local DXGI proxy may publish a slot targeting the game-local
// Streamline interposer. Unrelated cross-image dispatch remains outside the route.
bool matches_almanac_dxgi_interposer(
    std::wstring_view game, std::wstring_view table, std::wstring_view target) noexcept;

// Call only with a live receiver borrowed from its qualified wrapper or SDK
// call. Each method can publish one target for the process. The callback must
// forward off-route calls through the original even during publication.
bool install_almanac_dxgi_hook(AlmanacDxgiMethod method, const void* receiver,
                              AlmanacDxgiEntries callbacks) noexcept;
AlmanacDxgiEntries almanac_dxgi_originals() noexcept;

}  // namespace pywel::menu
