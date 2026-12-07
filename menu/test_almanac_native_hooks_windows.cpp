#define CINTERFACE
#include "almanac_native_hooks_windows.hpp"
#include "bootstrap_windows.hpp"

#include <MinHook.h>
#include <array>
#include <bit>
#include <cstdio>
#include <string_view>

namespace {

using namespace pywel;
using namespace pywel::menu;

enum class Scenario {
    wrong_image, incomplete_callbacks, create_failure, staging_failure, publication_failure, success, sdk_success, sdk_failure
};
Scenario scenario = Scenario::success;
unsigned initializes = 0, creates = 0, queues = 0, applies = 0, releases = 0, enables = 0, removes = 0;
bool library_shared = false;
bool season_hook_live = false;
bool valid = true;

void* target(std::uintptr_t rva) noexcept
{
    return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) + rva);
}

bool WINAPI create_callback(void*) { return false; }
void WINAPI present_callback(void*, const void*) {}
bool WINAPI resize_callback(void*, std::uint8_t) { return false; }
void WINAPI teardown_callback(void*) {}

unsigned forwarded = 0;
bool WINAPI original_create(void* wrapper) { return wrapper == &valid; }
void WINAPI original_present(void* wrapper, const void* packet)
{
    forwarded += wrapper == &valid && packet == &forwarded;
}
bool WINAPI original_resize(void* wrapper, std::uint8_t operation) { return wrapper == &valid && operation == 1; }
void WINAPI original_teardown(void* wrapper) { forwarded += wrapper == &valid; }

bool retained(AlmanacNativeEntries entries) noexcept
{
    return entries.create == original_create && entries.present == original_present
        && entries.resize == original_resize && entries.teardown == original_teardown;
}

bool empty(AlmanacNativeEntries entries) noexcept
{
    return !entries.create && !entries.present && !entries.resize && !entries.teardown;
}

constexpr std::array<std::uintptr_t, 4> rvas{0x40f5fb0, 0x40f69d0, 0x40f5ad0, 0x40f6780};
constexpr std::array<std::uintptr_t, 4> updated_rvas{0x4173370, 0x4173d90, 0x4172e90, 0x4173b40};
constexpr std::array<std::uintptr_t, 4> current_rvas{0x4177910, 0x4178330, 0x4177430, 0x41780e0};
std::array<std::uintptr_t, 4> expected_rvas = rvas;
pywel::AlmanacGameBuild expected_build = pywel::AlmanacGameBuild::steam_26480954;

HRESULT STDMETHODCALLTYPE create_sdk(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**) { return E_FAIL; }
HRESULT STDMETHODCALLTYPE query_sdk(IUnknown*, REFIID, void**) { return E_FAIL; }
HRESULT STDMETHODCALLTYPE present_sdk(IDXGISwapChain4*, UINT, UINT) { return E_FAIL; }
HRESULT STDMETHODCALLTYPE resize_sdk(IDXGISwapChain4*, UINT, UINT, UINT, DXGI_FORMAT, UINT) { return E_FAIL; }

HRESULT STDMETHODCALLTYPE color_sdk(IDXGISwapChain4*, DXGI_COLOR_SPACE_TYPE) { return E_FAIL; }

HRESULT STDMETHODCALLTYPE associate_sdk(IDXGIFactory2*, HWND, UINT) { return E_FAIL; }

const AlmanacDxgiEntries sdk_detours{create_sdk, query_sdk, present_sdk, resize_sdk, color_sdk, associate_sdk};
std::array<void*, 6> sdk_targets{};

bool check_dxgi()
{
    using Method = AlmanacDxgiMethod;
    const auto provider = LoadLibraryW(L".\\test-dxgi-provider.dll");
    if (!provider) {
        return false;
    }
    using GetObjects = void (WINAPI*)(IDXGIFactory2**, IUnknown**, IDXGISwapChain4**, IDXGISwapChain4**) noexcept;
    const auto symbol = GetProcAddress(provider, "GetCpuDxgiObjects");
    const auto get_objects = std::bit_cast<GetObjects>(symbol);
    if (!get_objects) {
        return false;
    }
    IDXGIFactory2* factory = nullptr;
    IUnknown* chain1 = nullptr;
    IDXGISwapChain4* chain4 = nullptr;
    IDXGISwapChain4* other_chain = nullptr;
    get_objects(&factory, &chain1, &chain4, &other_chain);
    sdk_targets = {reinterpret_cast<void*>(factory->lpVtbl->CreateSwapChainForHwnd),
        reinterpret_cast<void*>(chain1->lpVtbl->QueryInterface), reinterpret_cast<void*>(chain4->lpVtbl->Present),
        reinterpret_cast<void*>(chain4->lpVtbl->ResizeBuffers), reinterpret_cast<void*>(chain4->lpVtbl->SetColorSpace1),
        reinterpret_cast<void*>(factory->lpVtbl->MakeWindowAssociation)};
    auto mutable_table = *chain4->lpVtbl;
    IDXGISwapChain4 unknown_chain{&mutable_table};
    valid &= !install_almanac_dxgi_hook(Method::present, &unknown_chain, sdk_detours)
        && !install_almanac_dxgi_hook(Method::present, reinterpret_cast<void*>(1), sdk_detours)
        && !install_almanac_dxgi_hook(Method::create_for_hwnd, factory, {}) && creates == 4 && enables == 0;
    const bool success = scenario == Scenario::sdk_success;
    valid &= install_almanac_dxgi_hook(Method::create_for_hwnd, factory, sdk_detours) == success
        && install_almanac_dxgi_hook(Method::create_for_hwnd, factory, sdk_detours) == success
        && creates == 5 && enables == 1;
    const auto observed = almanac_dxgi_originals();
    valid &= observed.create_for_hwnd == factory->lpVtbl->CreateSwapChainForHwnd
        && observed.create_for_hwnd(factory, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) == S_FALSE
        && !observed.query && !observed.present && !observed.resize_buffers && !observed.set_color_space
        && !observed.associate_window;
    if (success) {
        valid &= install_almanac_dxgi_hook(Method::query, chain1, sdk_detours)
            && install_almanac_dxgi_hook(Method::present, chain4, sdk_detours)
            && install_almanac_dxgi_hook(Method::resize_buffers, chain4, sdk_detours)
            && install_almanac_dxgi_hook(Method::set_color_space, chain4, sdk_detours)
            && install_almanac_dxgi_hook(Method::associate_window, factory, sdk_detours)
            && !install_almanac_dxgi_hook(Method::present, other_chain, sdk_detours);
        auto altered = sdk_detours;
        altered.present = [](IDXGISwapChain4*, UINT, UINT) -> HRESULT { return E_NOTIMPL; };
        valid &= !install_almanac_dxgi_hook(Method::present, chain4, altered) && creates == 10 && enables == 6;
        const auto originals = almanac_dxgi_originals();
        valid &= originals.query && originals.present && originals.resize_buffers
            && originals.present(chain4, 2, 0) == DXGI_STATUS_OCCLUDED
            && originals.set_color_space == chain4->lpVtbl->SetColorSpace1
            && originals.set_color_space(chain4, DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) == S_OK
            && originals.set_color_space(chain4, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709) == E_INVALIDARG
            && originals.associate_window == factory->lpVtbl->MakeWindowAssociation
            && originals.associate_window(factory, nullptr, DXGI_MWA_NO_WINDOW_CHANGES) == S_OK
            && originals.associate_window(factory, nullptr, 0) == E_INVALIDARG;
    }
    FreeLibrary(provider);
    // The hook owns its target module until process exit.
    return valid && observed.create_for_hwnd(factory, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) == S_FALSE;
}

}  // namespace

LoadedImageStatus pywel::inspect_current_almanac_image(AlmanacGameBuild build)
{
    valid &= build == expected_build;
    return scenario == Scenario::wrong_image
        ? LoadedImageStatus::different_profile : LoadedImageStatus::matching_profile;
}

extern "C" MH_STATUS WINAPI MH_Initialize()
{
    ++initializes;
    return library_shared ? MH_ERROR_ALREADY_INITIALIZED : MH_OK;
}

extern "C" MH_STATUS WINAPI MH_Uninitialize()
{
    ++releases;
    season_hook_live = false;
    return MH_OK;
}

extern "C" MH_STATUS WINAPI MH_CreateHook(void* entry, void* callback, void** original)
{
    const std::array callbacks{reinterpret_cast<void*>(create_callback), reinterpret_cast<void*>(present_callback),
        reinterpret_cast<void*>(resize_callback), reinterpret_cast<void*>(teardown_callback)};
    const std::array originals{reinterpret_cast<void*>(original_create), reinterpret_cast<void*>(original_present),
        reinterpret_cast<void*>(original_resize), reinterpret_cast<void*>(original_teardown)};
    const auto index = creates++;
    if (index >= rvas.size()) {
        const std::array detours{reinterpret_cast<void*>(sdk_detours.create_for_hwnd),
            reinterpret_cast<void*>(sdk_detours.query), reinterpret_cast<void*>(sdk_detours.present),
            reinterpret_cast<void*>(sdk_detours.resize_buffers), reinterpret_cast<void*>(sdk_detours.set_color_space), reinterpret_cast<void*>(sdk_detours.associate_window)};
        const auto method = index - rvas.size();
        if (method >= sdk_targets.size() || !sdk_targets[method]) {
            valid = false;
            return MH_ERROR_ALREADY_CREATED;
        }
        valid &= entry == sdk_targets[method] && callback == detours[method];
        *original = entry;
        return MH_OK;
    }
    valid &= entry == target(expected_rvas[index]) && callback == callbacks[index];
    if (scenario == Scenario::create_failure && index == 2) {
        return MH_ERROR_ALREADY_CREATED;
    }
    *original = originals[index];
    return MH_OK;
}

extern "C" MH_STATUS WINAPI MH_QueueEnableHook(void* entry)
{
    const auto index = queues++;
    valid &= creates == expected_rvas.size() && index < expected_rvas.size() && entry == target(expected_rvas[index]);
    if (scenario == Scenario::staging_failure && index == 3) {
        return MH_ERROR_NOT_CREATED;
    }
    return MH_OK;
}

extern "C" MH_STATUS WINAPI MH_ApplyQueued()
{
    ++applies;
    const auto originals = almanac_native_originals();
    valid &= almanac_native_hook_state() == AlmanacNativeHookState::pass_through && retained(originals);
    if (retained(originals)) {
        valid &= originals.create(&valid) && originals.resize(&valid, 1);
        originals.present(&valid, &forwarded);
        originals.teardown(&valid);
        valid &= forwarded == 2;
    }
    return scenario == Scenario::publication_failure ? MH_ERROR_MEMORY_PROTECT : MH_OK;
}

extern "C" MH_STATUS WINAPI MH_EnableHook(void* target)
{
    const auto index = enables++;
    const auto originals = almanac_dxgi_originals();
    const std::array pointers{reinterpret_cast<void*>(originals.create_for_hwnd),
        reinterpret_cast<void*>(originals.query), reinterpret_cast<void*>(originals.present),
        reinterpret_cast<void*>(originals.resize_buffers), reinterpret_cast<void*>(originals.set_color_space),
        reinterpret_cast<void*>(originals.associate_window)};
    valid &= index < sdk_targets.size() && target == sdk_targets[index] && pointers[index] == target;
    return scenario == Scenario::sdk_failure ? MH_ERROR_MEMORY_PROTECT : MH_OK;
}

extern "C" MH_STATUS WINAPI MH_RemoveHook(void* entry)
{
    const unsigned count = scenario == Scenario::create_failure ? 2u
        : scenario == Scenario::staging_failure ? 4u : 0u;
    valid &= removes < count && entry == target(expected_rvas[count - removes - 1]);
    ++removes;
    return MH_OK;
}

int main(int argc, char** argv)
{
    using State = AlmanacNativeHookState;
    constexpr std::wstring_view game = LR"(H:\Game\bin64\CrimsonDesert.exe)";
    constexpr std::wstring_view proxy = LR"(H:\Game\bin64\dxgi.dll)";
    constexpr std::wstring_view interposer = LR"(h:\game\BIN64\SL.INTERPOSER.DLL)";
    if (!matches_almanac_dxgi_interposer(game, proxy, interposer)
        || matches_almanac_dxgi_interposer(game, interposer, proxy)
        || matches_almanac_dxgi_interposer(game, LR"(C:\Windows\System32\dxgi.dll)", interposer)
        || matches_almanac_dxgi_interposer(game, proxy, LR"(H:\Game\other\sl.interposer.dll)")
        || matches_almanac_dxgi_interposer(game, proxy, LR"(H:\Game\bin64\sl.interposer.dll.extra)")
        || matches_almanac_dxgi_interposer(L"CrimsonDesert.exe", proxy, interposer)) {
        return 3;
    }
    if (argc != 2) {
        return 2;
    }
    const std::string_view mode = argv[1];
    if (mode == "image") {
        scenario = Scenario::wrong_image;
    } else if (mode == "incomplete") {
        scenario = Scenario::incomplete_callbacks;
    } else if (mode == "stage") {
        scenario = Scenario::staging_failure;
    } else if (mode == "publish") {
        scenario = Scenario::publication_failure;
    } else if (mode == "sdk") {
        scenario = Scenario::sdk_success;
    } else if (mode == "sdk-failure") {
        scenario = Scenario::sdk_failure;
    } else if (mode == "updated") {
        expected_build = pywel::AlmanacGameBuild::steam_26636972;
        expected_rvas = updated_rvas;
    } else if (mode == "current" || mode == "shared" || mode == "shared-stage" || mode == "shared-create") {
        expected_build = pywel::AlmanacGameBuild::steam_26776744;
        expected_rvas = current_rvas;
        library_shared = season_hook_live = mode != "current";
        if (mode == "shared-stage") {
            scenario = Scenario::staging_failure;
        } else if (mode == "shared-create") {
            scenario = Scenario::create_failure;
        }
    } else if (mode != "success") {
        return 2;
    }

    const auto module = GetModuleHandleW(nullptr);
    const AlmanacNativeEntries callbacks{create_callback,
        scenario == Scenario::incomplete_callbacks ? nullptr : present_callback, resize_callback, teardown_callback};
    valid &= almanac_native_hook_state() == State::idle && empty(almanac_native_originals());
    const auto state = install_almanac_native_hooks(module, callbacks, expected_build);
    valid &= state == almanac_native_hook_state()
        && install_almanac_native_hooks(module, callbacks, expected_build) == state;
    const auto originals = almanac_native_originals();
    valid &= releases == 0 && season_hook_live == library_shared;
    if (scenario == Scenario::wrong_image || scenario == Scenario::incomplete_callbacks) {
        valid &= state == State::refused && initializes == 0 && creates == 0
            && queues == 0 && applies == 0 && removes == 0 && empty(originals);
    } else if (scenario == Scenario::create_failure) {
        valid &= state == State::refused && initializes == 1 && creates == 3
            && queues == 0 && applies == 0 && removes == 2 && empty(originals);
    } else if (scenario == Scenario::staging_failure) {
        valid &= state == State::refused && initializes == 1 && creates == 4
            && queues == 4 && applies == 0 && removes == 4 && empty(originals);
    } else {
        valid &= state == (scenario == Scenario::publication_failure ? State::pass_through : State::installed)
            && initializes == 1 && creates == 4 && queues == 4 && applies == 1 && removes == 0
            && retained(originals);
    }

    if (scenario == Scenario::sdk_success || scenario == Scenario::sdk_failure) {
        valid &= check_dxgi();
    }

    std::printf("Direct hook installer CPU replay (%s): %s\n", argv[1], valid ? "passed" : "failed");
    return valid ? 0 : 1;
}
