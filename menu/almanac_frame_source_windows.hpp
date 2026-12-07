#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi1_5.h>

#include "native_almanac.hpp"

namespace pywel::menu {

using AlmanacNativeCreate = bool (WINAPI*)(void*);
using AlmanacNativeCreateForHwnd = HRESULT (STDMETHODCALLTYPE*)(
    IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
using AlmanacNativeChainQuery = HRESULT (STDMETHODCALLTYPE*)(IUnknown*, REFIID, void**);
using AlmanacNativePresentCall = HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain4*, UINT, UINT);

using AlmanacAdmitNativeChain = bool (*)(void*, const NativeAlmanacFrameCreation&) noexcept;

struct AlmanacNativeCreationOutcome {
    bool native_result = false;
    bool bound = false;
    bool renderer_ready = false;
    const char* binding_failure = nullptr;
};

// The host supplies the qualified caller RVAs and originals, serializes
// creation against retirement, and protects each native lifetime through its
// callback. Run font and retirement maintenance outside the SDK callbacks.
class AlmanacFrameSource {
public:
    AlmanacFrameSource(NativeAlmanac& menu, HWND window, NativeRangeReader read, void* context,
                       AlmanacNativeInterface unwrap = nullptr) noexcept
        : menu_(menu), window_(window), read_(read), context_(context), unwrap_(unwrap) {}

    AlmanacNativeCreationOutcome create_owned(void* wrapper, std::uint64_t generation,
        AlmanacNativeCreate original, void* module, const AlmanacGeometryBytecode& bytecode,
        AlmanacAdmitNativeChain admit = nullptr, void* context = nullptr) noexcept;

    AlmanacNativeCreationOutcome create_from_wrapper(void* wrapper, std::uint64_t generation,
        AlmanacNativeCreate original, void* module, const AlmanacGeometryBytecode& bytecode,
        AlmanacAdmitNativeChain admit, void* context) noexcept;

    HRESULT create_for_hwnd(std::uint32_t return_rva, IDXGIFactory2* factory, IUnknown* queue, HWND window,
        const DXGI_SWAP_CHAIN_DESC1* desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen,
        IDXGIOutput* restrict_output, IDXGISwapChain1** output, AlmanacNativeCreateForHwnd original) noexcept;

    HRESULT query_chain(std::uint32_t return_rva, IUnknown* receiver, REFIID iid,
                        void** output, AlmanacNativeChainQuery original) noexcept;

    HRESULT present(std::uint32_t return_rva, void* wrapper, std::uint64_t generation,
                    IDXGISwapChain4* receiver, UINT interval, UINT flags, AlmanacNativePresentCall original,
                    AlmanacFrameResult* frame = nullptr) noexcept;

private:
    AlmanacNativeCreationOutcome bind(AlmanacNativeCreationOutcome outcome, NativeAlmanacFrameCreation& creation,
        void* module, const AlmanacGeometryBytecode& bytecode, AlmanacAdmitNativeChain admit, void* context) noexcept;
    struct Creation;
    static thread_local Creation* active_creation_;

    NativeAlmanac& menu_;
    HWND window_;
    NativeRangeReader read_;
    void* context_;
    AlmanacNativeInterface unwrap_;
};

}  // namespace pywel::menu
