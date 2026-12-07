// A CPU-only DLL with read-only COM tables and image-backed method entries.
// It provides no real DXGI objects and does not load a graphics runtime.
#define CINTERFACE
#include "almanac_native_hooks_windows.hpp"

namespace {

using namespace pywel::menu;

HRESULT STDMETHODCALLTYPE create(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**)
{
    return S_FALSE;
}

HRESULT STDMETHODCALLTYPE query(IUnknown*, REFIID, void**)
{
    return E_NOINTERFACE;
}

HRESULT STDMETHODCALLTYPE present(IDXGISwapChain4*, UINT interval, UINT)
{
    return interval == 2 ? DXGI_STATUS_OCCLUDED : E_INVALIDARG;
}

HRESULT STDMETHODCALLTYPE resize(IDXGISwapChain4*, UINT, UINT, UINT, DXGI_FORMAT, UINT)
{
    return DXGI_ERROR_INVALID_CALL;
}

HRESULT STDMETHODCALLTYPE color_space(IDXGISwapChain4*, DXGI_COLOR_SPACE_TYPE space)
{
    return space == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ? S_OK : E_INVALIDARG;
}

HRESULT STDMETHODCALLTYPE other_present(IDXGISwapChain4*, UINT, UINT)
{
    return S_OK;
}

HRESULT STDMETHODCALLTYPE associate(IDXGIFactory2*, HWND, UINT flags)
{
    return flags == DXGI_MWA_NO_WINDOW_CHANGES ? S_OK : E_INVALIDARG;
}

constexpr auto factory_vtable = [] {
    IDXGIFactory2Vtbl result{};
    result.CreateSwapChainForHwnd = create;
    result.MakeWindowAssociation = associate;
    return result;
}();
constexpr auto query_vtable = [] {
    IUnknownVtbl result{};
    result.QueryInterface = query;
    return result;
}();
constexpr auto chain_vtable = [] {
    IDXGISwapChain4Vtbl result{};
    result.Present = present;
    result.ResizeBuffers = resize;
    result.SetColorSpace1 = color_space;
    return result;
}();
constexpr auto other_chain_vtable = [] {
    auto result = chain_vtable;
    result.Present = other_present;
    return result;
}();

IDXGIFactory2 factory{const_cast<IDXGIFactory2Vtbl*>(&factory_vtable)};
IUnknown chain1{const_cast<IUnknownVtbl*>(&query_vtable)};
IDXGISwapChain4 chain{const_cast<IDXGISwapChain4Vtbl*>(&chain_vtable)};
IDXGISwapChain4 other_chain{const_cast<IDXGISwapChain4Vtbl*>(&other_chain_vtable)};

}  // namespace

extern "C" __declspec(dllexport) void WINAPI GetCpuDxgiObjects(
    IDXGIFactory2** factory_output, IUnknown** query_output, IDXGISwapChain4** chain_output,
    IDXGISwapChain4** other_output) noexcept
{
    *factory_output = &factory;
    *query_output = &chain1;
    *chain_output = &chain;
    *other_output = &other_chain;
}
