// Replay the actual host entry points with retained CPU originals. No native
// hooks are published and no real window, graphics device or game is loaded.
#include "almanac_host_windows.hpp"

#include <array>
#include <cstdio>
#include <string_view>

namespace {

using namespace pywel::menu;

AlmanacNativeHookState fixture_state = AlmanacNativeHookState::idle;
AlmanacNativeHookState expected = AlmanacNativeHookState::installed;
AlmanacNativeEntries captured;
unsigned installs = 0;
unsigned sdk_attempts = 0;
std::array<unsigned, 4> calls{};
std::array<std::uint8_t, 0xb0> wrapper{};
std::array<std::uint64_t, 2> fence{7, 8};
bool valid = true;

bool WINAPI create_original(void* receiver)
{
    valid &= receiver == wrapper.data();
    ++calls[0];
    return true;
}

void WINAPI present_original(void* receiver, const void* packet)
{
    valid &= receiver == wrapper.data() && packet == fence.data();
    ++calls[1];
}

bool WINAPI resize_original(void* receiver, std::uint8_t operation)
{
    valid &= receiver == wrapper.data() && operation == 1;
    ++calls[2];
    return false;
}

void WINAPI teardown_original(void* receiver)
{
    valid &= receiver == wrapper.data();
    ++calls[3];
}

}  // namespace

namespace pywel::menu {

AlmanacNativeHookState install_almanac_native_hooks(
    HMODULE plugin, AlmanacNativeEntries callbacks, AlmanacGameBuild) noexcept
{
    ++installs;
    valid &= plugin == GetModuleHandleW(nullptr) && callbacks.create && callbacks.present
        && callbacks.resize && callbacks.teardown;
    captured = callbacks;
    fixture_state = expected;
    return fixture_state;
}

AlmanacNativeHookState almanac_native_hook_state() noexcept { return fixture_state; }
bool install_almanac_chain_publication_hook(AlmanacChainPublication, AlmanacGameBuild) noexcept { return false; }
AlmanacChainPublication almanac_chain_publication_original() noexcept { return {}; }

AlmanacNativeEntries almanac_native_originals() noexcept
{
    return {create_original, present_original, resize_original, teardown_original};
}

bool install_almanac_dxgi_hook(AlmanacDxgiMethod, const void*, AlmanacDxgiEntries) noexcept
{
    ++sdk_attempts;
    return false;
}

AlmanacDxgiEntries almanac_dxgi_originals() noexcept { return {}; }

}  // namespace pywel::menu

int main(int argc, char** argv)
{
    if (argc != 2) {
        return 2;
    }
    const std::string_view mode = argv[1];
    if (mode == "pass-through") {
        expected = AlmanacNativeHookState::pass_through;
    } else if (mode != "unowned") {
        return 2;
    }

    const auto module = GetModuleHandleW(nullptr);
    valid &= start_native_almanac(module) == expected && start_native_almanac(module) == expected
        && installs == 1;
    if (!valid) {
        return 1;
    }
    valid &= captured.create(wrapper.data());
    captured.present(wrapper.data(), fence.data());
    valid &= !captured.resize(wrapper.data(), 1);
    captured.teardown(wrapper.data());
    valid &= calls == std::array{1u, 1u, 1u, 1u} && sdk_attempts == 0;
    std::printf("Actual Almanac host CPU replay (%s): %s\n", argv[1], valid ? "passed" : "failed");
    return valid ? 0 : 1;
}
