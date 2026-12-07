#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi1_5.h>

#include "almanac_resize_source.hpp"

namespace pywel::menu {

// The pinned wrapper reads RCX and DL and returns AL. The teardown consumes
// RCX without a meaningful return value. The DXGI signature is the SDK ABI.
using AlmanacNativeResize = bool (WINAPI*)(void*, std::uint8_t);
using AlmanacNativeTeardown = void (WINAPI*)(void*);
using AlmanacNativeResizeBuffers = HRESULT (STDMETHODCALLTYPE*)(
    IDXGISwapChain4*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

// Typed forwarding only. Does not install hooks or establish native lifetime.
// The host must qualify each original before supplying it and retain the
// owner, this bridge, copied observations and shader data through the call.
class AlmanacNativeBridge {
public:
    explicit AlmanacNativeBridge(AlmanacResizeSource& source) noexcept : source_(source) {}

    AlmanacResizeOutcome resize_owned(const NativeAlmanacResizeBegin& begin,
        void* wrapper, std::uint8_t operation, AlmanacNativeResize original,
        AlmanacResizeRefresh refresh, void* context, void* profile_module,
        const AlmanacGeometryBytecode& bytecode, AlmanacResizePending pending = nullptr) noexcept;

    std::optional<HRESULT> resize_buffers(const NativeAlmanacResizeDispatch& dispatch,
        IDXGISwapChain4* receiver, UINT count, UINT width, UINT height, DXGI_FORMAT format,
        UINT flags, AlmanacNativeResizeBuffers original) noexcept;

    bool teardown_owned(const NativeAlmanacTeardown& teardown, void* wrapper,
        AlmanacNativeTeardown original, void* context, AlmanacResizePending pending = nullptr) noexcept;

private:
    AlmanacResizeSource& source_;
};

}  // namespace pywel::menu
