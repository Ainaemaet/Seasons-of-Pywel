#include "almanac_native_hooks_windows.hpp"

#include "bootstrap_windows.hpp"
#include <MinHook.h>

#include <atomic>
#include <cstdint>

namespace pywel::menu {
namespace {

constexpr std::uintptr_t resize_rva = 0x40f5ad0;
constexpr std::uintptr_t teardown_rva = 0x40f6780;

constinit std::atomic hook_state{AlmanacNativeHookState::idle};
AlmanacNativeEntries originals;

bool belongs_to_plugin(HMODULE plugin, const void* callback) noexcept
{
    HMODULE owner = nullptr;
    return callback && GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(callback), &owner) && owner == plugin;
}

bool matching_image() noexcept
{
    try {
        return inspect_current_almanac_image() == LoadedImageStatus::matching_profile;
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

AlmanacNativeHookState install_almanac_native_hooks(HMODULE plugin, AlmanacNativeEntries callbacks) noexcept
{
    auto expected = AlmanacNativeHookState::idle;
    if (!hook_state.compare_exchange_strong(expected, AlmanacNativeHookState::installing)) {
        return expected;
    }

    auto* resize = reinterpret_cast<void*>(callbacks.resize);
    auto* teardown = reinterpret_cast<void*>(callbacks.teardown);
    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (!plugin || !image || !belongs_to_plugin(plugin, resize) || !belongs_to_plugin(plugin, teardown)
        || !matching_image()
        || MH_Initialize() != MH_OK) {
        return refuse();
    }

    auto* resize_entry = reinterpret_cast<void*>(image + resize_rva);
    auto* teardown_entry = reinterpret_cast<void*>(image + teardown_rva);
    void* original_resize = nullptr;
    void* original_teardown = nullptr;
    HMODULE pinned = nullptr;
    if (MH_CreateHook(resize_entry, resize, &original_resize) != MH_OK || !original_resize
        || MH_CreateHook(teardown_entry, teardown, &original_teardown) != MH_OK || !original_teardown
        || MH_QueueEnableHook(resize_entry) != MH_OK || MH_QueueEnableHook(teardown_entry) != MH_OK
        || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                              reinterpret_cast<LPCWSTR>(resize), &pinned) || pinned != plugin) {
        // No code has been published. The private MinHook instance owns these
        // allocations and can release them without an in-flight detour.
        MH_Uninitialize();
        return refuse();
    }

    // A detour may enter before ApplyQueued returns, even if it reports a
    // partial failure. Publish both original trampolines and keep them alive.
    originals = {reinterpret_cast<AlmanacNativeResize>(original_resize),
                 reinterpret_cast<AlmanacNativeTeardown>(original_teardown)};
    hook_state.store(AlmanacNativeHookState::pass_through, std::memory_order_release);
    if (MH_ApplyQueued() != MH_OK) {
        return AlmanacNativeHookState::pass_through;
    }
    hook_state.store(AlmanacNativeHookState::installed, std::memory_order_release);
    return AlmanacNativeHookState::installed;
}

}  // namespace pywel::menu
