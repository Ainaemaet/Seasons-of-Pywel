#define CINTERFACE
#include "almanac_native_hooks_windows.hpp"

#include "bootstrap_windows.hpp"
#include <MinHook.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <type_traits>

namespace pywel::menu {
namespace {

constexpr std::array<std::uintptr_t, 4> wrapper_rvas{0x40f5fb0, 0x40f69d0, 0x40f5ad0, 0x40f6780};

constinit std::atomic hook_state{AlmanacNativeHookState::idle};
AlmanacNativeEntries originals;
HMODULE callback_module = nullptr;
constinit std::atomic<AlmanacChainPublication> chain_publication_original{nullptr};

struct DxgiHook {
    void* target = nullptr;
    void* detour = nullptr;
    std::atomic<void*> original{nullptr};
    bool installed = false;
};
std::mutex dxgi_mutex;
std::array<DxgiHook, 6> dxgi_hooks;
constexpr std::array dxgi_slots{offsetof(IDXGIFactory2Vtbl, CreateSwapChainForHwnd),
    offsetof(IUnknownVtbl, QueryInterface), offsetof(IDXGISwapChain4Vtbl, Present),
    offsetof(IDXGISwapChain4Vtbl, ResizeBuffers), offsetof(IDXGISwapChain4Vtbl, SetColorSpace1),
    offsetof(IDXGIFactory2Vtbl, MakeWindowAssociation)};

template<class Pointer>
bool copy_pointer(const void* location, Pointer& pointer) noexcept
{
    SIZE_T bytes = 0;
    return ReadProcessMemory(GetCurrentProcess(), location, &pointer, sizeof(pointer), &bytes)
        && bytes == sizeof(pointer);
}

HMODULE image_region(const void* address, DWORD protection) noexcept
{
    MEMORY_BASIC_INFORMATION region{};
    if (!address || VirtualQuery(address, &region, sizeof(region)) != sizeof(region)
        || region.State != MEM_COMMIT || region.Type != MEM_IMAGE || (region.Protect & PAGE_GUARD)
        || !(region.Protect & protection)) {
        return nullptr;
    }
    return static_cast<HMODULE>(region.AllocationBase);
}

template<std::size_t Size>
std::wstring_view module_path(HMODULE module, std::array<wchar_t, Size>& buffer) noexcept
{
    const auto size = GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
    return size && size < buffer.size() ? std::wstring_view{buffer.data(), size} : std::wstring_view{};
}

bool game_dxgi_interposer(HMODULE table, HMODULE target) noexcept
{
    std::array<wchar_t, 1024> game_name{}, table_name{}, target_name{};
    return matches_almanac_dxgi_interposer(module_path(nullptr, game_name), module_path(table, table_name),
                                           module_path(target, target_name));
}

void* dxgi_target(const void* receiver, std::size_t slot) noexcept
{
    std::uintptr_t table = 0;
    void* target = nullptr;
    if (!receiver || !copy_pointer(receiver, table) || table > UINTPTR_MAX - slot) {
        return nullptr;
    }
    const auto* member = reinterpret_cast<const void*>(table + slot);
    const auto table_module = image_region(member, PAGE_READONLY | PAGE_EXECUTE_READ);
    if (!table_module || table_module == callback_module || table_module == GetModuleHandleW(nullptr)
        || !copy_pointer(member, target)) {
        return nullptr;
    }
    const auto target_module = image_region(target, PAGE_EXECUTE | PAGE_EXECUTE_READ);
    if (!target_module || (target_module != table_module && !game_dxgi_interposer(table_module, target_module))) {
        return nullptr;
    }
    return target;
}


bool belongs_to_plugin(HMODULE plugin, const void* callback) noexcept
{
    HMODULE owner = nullptr;
    return callback && GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(callback), &owner) && owner == plugin;
}

bool matching_image(AlmanacGameBuild build) noexcept
{
    try {
        return inspect_current_almanac_image(build) == LoadedImageStatus::matching_profile;
    } catch (...) {
        return false;
    }
}

AlmanacNativeHookState refuse() noexcept
{
    hook_state.store(AlmanacNativeHookState::refused, std::memory_order_release);
    return AlmanacNativeHookState::refused;
}

}  // namespace

bool matches_almanac_dxgi_interposer(
    std::wstring_view game, std::wstring_view table, std::wstring_view target) noexcept
{
    const auto last_separator = game.find_last_of(L"\\/");
    if (last_separator == std::wstring_view::npos || last_separator >= 1023) {
        return false;
    }
    const auto directory = game.substr(0, last_separator + 1);
    const auto equal = [](std::wstring_view left, std::wstring_view right) noexcept {
        return left.size() == right.size() && left.size() <= 1024
            && CompareStringOrdinal(left.data(), static_cast<int>(left.size()),
                right.data(), static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
    };
    const auto local = [&](std::wstring_view path, std::wstring_view filename) noexcept {
        return path.size() == directory.size() + filename.size()
            && equal(path.substr(0, directory.size()), directory)
            && equal(path.substr(directory.size()), filename);
    };
    return local(table, L"dxgi.dll") && local(target, L"sl.interposer.dll");
}

AlmanacNativeHookState almanac_native_hook_state() noexcept
{
    return hook_state.load(std::memory_order_acquire);
}

AlmanacNativeEntries almanac_native_originals() noexcept
{
    const auto state = almanac_native_hook_state();
    if (state == AlmanacNativeHookState::pass_through || state == AlmanacNativeHookState::installed) {
        return originals;
    }
    return {};
}

AlmanacNativeHookState install_almanac_native_hooks(
    HMODULE plugin, AlmanacNativeEntries callbacks, AlmanacGameBuild build) noexcept
{
    auto expected = AlmanacNativeHookState::idle;
    if (!hook_state.compare_exchange_strong(expected, AlmanacNativeHookState::installing)) {
        return expected;
    }

    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const std::array detours{reinterpret_cast<void*>(callbacks.create), reinterpret_cast<void*>(callbacks.present),
        reinterpret_cast<void*>(callbacks.resize), reinterpret_cast<void*>(callbacks.teardown)};
    if (!plugin || !image || !matching_image(build)) {
        return refuse();
    }
    for (auto* callback : detours) {
        if (!belongs_to_plugin(plugin, callback)) {
            return refuse();
        }
    }
    const auto init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        return refuse();
    }

    std::array<void*, wrapper_rvas.size()> entries{};
    std::array<void*, wrapper_rvas.size()> trampolines{};
    std::size_t created = 0;
    const auto discard = [&] {
        // These detours are still disabled. Other subsystems may already have live hooks.
        while (created != 0) {
            MH_RemoveHook(entries[--created]);
        }
        return refuse();
    };
    for (std::size_t index = 0; index < entries.size(); ++index) {
        entries[index] = reinterpret_cast<void*>(image + wrapper_rvas[index] + almanac_render_shift(build));
        if (MH_CreateHook(entries[index], detours[index], &trampolines[index]) != MH_OK) {
            return discard();
        }
        ++created;
        if (!trampolines[index]) {
            return discard();
        }
    }
    for (auto* entry : entries) {
        if (MH_QueueEnableHook(entry) != MH_OK) {
            return discard();
        }
    }
    HMODULE pinned = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(detours.front()), &pinned) || pinned != plugin) {
        return discard();
    }

    // An entry can run before ApplyQueued returns. Keep every original alive
    // even if a later entry in the same publication fails.
    callback_module = pinned;
    originals = {reinterpret_cast<AlmanacNativeCreate>(trampolines[0]),
                 reinterpret_cast<AlmanacNativePresent>(trampolines[1]),
                 reinterpret_cast<AlmanacNativeResize>(trampolines[2]),
                 reinterpret_cast<AlmanacNativeTeardown>(trampolines[3])};
    hook_state.store(AlmanacNativeHookState::pass_through, std::memory_order_release);
    if (MH_ApplyQueued() != MH_OK) {
        return AlmanacNativeHookState::pass_through;
    }
    hook_state.store(AlmanacNativeHookState::installed, std::memory_order_release);
    return AlmanacNativeHookState::installed;
}

bool install_almanac_chain_publication_hook(AlmanacChainPublication callback, AlmanacGameBuild build) noexcept
{
    const auto return_rva = almanac_chain_publication_return(build);
    if (!return_rva || almanac_native_hook_state() != AlmanacNativeHookState::installed
        || !belongs_to_plugin(callback_module, reinterpret_cast<void*>(callback))) return false;
    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto entry = build == AlmanacGameBuild::steam_27031466 ? 0x3d8ad60u : 0x3c2ab80u;
    const auto call = return_rva - 5;
    constexpr std::array<std::uint8_t, 15> prologue{0x48,0x89,0x5c,0x24,0x20,0x48,0x89,0x4c,
                                                    0x24,0x8,0x55,0x56,0x57,0x41,0x54};
    const auto dispatch = build == AlmanacGameBuild::steam_27031466
        ? std::array<std::uint8_t, 9>{0xe8, 0x78, 0x4c, 0xaa, 0xff, 0x84, 0xc0, 0x75, 0xc}
        : std::array<std::uint8_t, 9>{0xe8, 0x28, 0x2e, 0xab, 0xff, 0x84, 0xc0, 0x75, 0xc};
    const auto matches = [&](std::uint32_t rva, const auto& expected) {
        std::remove_cvref_t<decltype(expected)> observed{};
        return copy_pointer(reinterpret_cast<const void*>(image + rva), observed) && observed == expected;
    };
    if (!image || !matches(entry, prologue) || !matches(call, dispatch)) return false;

    auto* const target = reinterpret_cast<void*>(image + entry);
    void* original = nullptr;
    if (MH_CreateHook(target, reinterpret_cast<void*>(callback), &original) != MH_OK) return false;
    if (!original) {
        MH_RemoveHook(target);
        return false;
    }
    chain_publication_original.store(reinterpret_cast<AlmanacChainPublication>(original), std::memory_order_release);
    return MH_EnableHook(target) == MH_OK;
}

AlmanacChainPublication almanac_chain_publication_original() noexcept
{
    return chain_publication_original.load(std::memory_order_acquire);
}

bool install_almanac_dxgi_hook(AlmanacDxgiMethod method, const void* receiver,
                              AlmanacDxgiEntries callbacks) noexcept
{
    const auto index = static_cast<std::size_t>(method);
    if (almanac_native_hook_state() != AlmanacNativeHookState::installed || index >= dxgi_slots.size()) {
        return false;
    }
    const std::array detours{reinterpret_cast<void*>(callbacks.create_for_hwnd), reinterpret_cast<void*>(callbacks.query),
        reinterpret_cast<void*>(callbacks.present), reinterpret_cast<void*>(callbacks.resize_buffers),
        reinterpret_cast<void*>(callbacks.set_color_space), reinterpret_cast<void*>(callbacks.associate_window)};
    auto* const detour = detours[index];
    auto* const target = dxgi_target(receiver, dxgi_slots[index]);
    if (!target || !belongs_to_plugin(callback_module, detour)) {
        return false;
    }

    const std::lock_guard lock{dxgi_mutex};
    auto& hook = dxgi_hooks[index];
    if (hook.target) {
        return hook.target == target && hook.detour == detour && hook.installed;
    }
    for (const auto& other : dxgi_hooks) {
        if (other.target == target) {
            return false;
        }
    }
    void* original = nullptr;
    if (MH_CreateHook(target, detour, &original) != MH_OK) {
        return false;
    }
    HMODULE owner = nullptr;
    if (!original || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(target), &owner)) {
        MH_RemoveHook(target);
        return false;
    }
    hook.target = target;
    hook.detour = detour;
    hook.original.store(original, std::memory_order_release);
    hook.installed = MH_EnableHook(target) == MH_OK;
    return hook.installed;
}

AlmanacDxgiEntries almanac_dxgi_originals() noexcept
{
    return {reinterpret_cast<AlmanacNativeCreateForHwnd>(dxgi_hooks[0].original.load(std::memory_order_acquire)),
            reinterpret_cast<AlmanacNativeChainQuery>(dxgi_hooks[1].original.load(std::memory_order_acquire)),
            reinterpret_cast<AlmanacNativePresentCall>(dxgi_hooks[2].original.load(std::memory_order_acquire)),
            reinterpret_cast<AlmanacNativeResizeBuffers>(dxgi_hooks[3].original.load(std::memory_order_acquire)),
            reinterpret_cast<AlmanacSetColorSpace>(dxgi_hooks[4].original.load(std::memory_order_acquire)),
            reinterpret_cast<AlmanacAssociateWindow>(dxgi_hooks[5].original.load(std::memory_order_acquire))};
}

}  // namespace pywel::menu
