#include "almanac_native_hooks_windows.hpp"
#include "bootstrap_windows.hpp"

#include <MinHook.h>
#include <cstdio>
#include <string_view>

namespace {

using namespace pywel;
using namespace pywel::menu;

enum class Scenario { wrong_image, staging_failure, publication_failure, success };
Scenario scenario = Scenario::success;
unsigned initializes = 0, creates = 0, queues = 0, applies = 0, releases = 0;
bool valid = true;

void* target(std::uintptr_t rva) noexcept
{
    return reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) + rva);
}

bool WINAPI resize_callback(void*, std::uint8_t) { return false; }
void WINAPI teardown_callback(void*) {}
bool WINAPI original_resize(void*, std::uint8_t operation) { return operation == 1; }
void WINAPI original_teardown(void*) {}

}  // namespace

LoadedImageStatus pywel::inspect_current_almanac_image()
{
    return scenario == Scenario::wrong_image
        ? LoadedImageStatus::different_profile : LoadedImageStatus::matching_profile;
}

extern "C" MH_STATUS WINAPI MH_Initialize()
{
    ++initializes;
    return MH_OK;
}

extern "C" MH_STATUS WINAPI MH_Uninitialize()
{
    ++releases;
    valid &= !almanac_native_originals().resize && !almanac_native_originals().teardown;
    return MH_OK;
}

extern "C" MH_STATUS WINAPI MH_CreateHook(void* entry, void* callback, void** original)
{
    ++creates;
    const bool resize = creates == 1;
    valid &= creates <= 2 && entry == target(resize ? 0x40f5ad0 : 0x40f6780)
        && callback == (resize ? reinterpret_cast<void*>(resize_callback)
                               : reinterpret_cast<void*>(teardown_callback));
    *original = resize ? reinterpret_cast<void*>(original_resize)
                       : reinterpret_cast<void*>(original_teardown);
    return MH_OK;
}

extern "C" MH_STATUS WINAPI MH_QueueEnableHook(void* entry)
{
    ++queues;
    valid &= queues <= 2 && entry == target(queues == 1 ? 0x40f5ad0 : 0x40f6780);
    if (scenario == Scenario::staging_failure && queues == 2) {
        return MH_ERROR_NOT_CREATED;
    }
    return MH_OK;
}

extern "C" MH_STATUS WINAPI MH_ApplyQueued()
{
    ++applies;
    const auto originals = almanac_native_originals();
    valid &= almanac_native_hook_state() == AlmanacNativeHookState::pass_through
        && originals.resize == original_resize && originals.teardown == original_teardown;
    return scenario == Scenario::publication_failure ? MH_ERROR_MEMORY_PROTECT : MH_OK;
}

int main(int argc, char** argv)
{
    using State = AlmanacNativeHookState;
    if (argc != 2) {
        return 2;
    }
    const std::string_view mode = argv[1];
    if (mode == "image") {
        scenario = Scenario::wrong_image;
    } else if (mode == "stage") {
        scenario = Scenario::staging_failure;
    } else if (mode == "publish") {
        scenario = Scenario::publication_failure;
    } else if (mode != "success") {
        return 2;
    }

    const auto module = GetModuleHandleW(nullptr);
    const AlmanacNativeEntries callbacks{resize_callback, teardown_callback};
    valid &= almanac_native_hook_state() == State::idle && !almanac_native_originals().resize;
    const auto state = install_almanac_native_hooks(module, callbacks);
    valid &= state == almanac_native_hook_state()
        && install_almanac_native_hooks(module, callbacks) == state;
    const auto originals = almanac_native_originals();
    if (scenario == Scenario::wrong_image) {
        valid &= state == State::refused && initializes == 0 && creates == 0
            && queues == 0 && applies == 0 && releases == 0 && !originals.resize && !originals.teardown;
    } else if (scenario == Scenario::staging_failure) {
        valid &= state == State::refused && initializes == 1 && creates == 2
            && queues == 2 && applies == 0 && releases == 1 && !originals.resize && !originals.teardown;
    } else {
        valid &= state == (scenario == Scenario::success ? State::installed : State::pass_through)
            && initializes == 1 && creates == 2 && queues == 2 && applies == 1 && releases == 0
            && originals.resize == original_resize && originals.teardown == original_teardown;
    }

    std::printf("Direct hook installer CPU replay (%s): %s\n", argv[1], valid ? "passed" : "failed");
    return valid ? 0 : 1;
}
