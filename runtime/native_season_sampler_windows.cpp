#include "native_season_sampler.hpp"
#include "calendar_profile.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <MinHook.h>

#include <atomic>

namespace pywel {
namespace {

using Sampler = bool (__fastcall*)(const void* grid, const float* position, float* result);

std::atomic<Sampler> original_sampler = nullptr;
std::atomic<bool> installed = false;
std::atomic<std::uint64_t> sampled_revision = 0;
std::uint64_t image_base = 0;
std::optional<SeasonReading> startup_reading;

std::size_t read_process_bytes(void*, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    SIZE_T read = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             bytes.data(), bytes.size(), &read) ? read : 0;
}

struct SampleSelection {
    std::uint64_t revision = 0;
    std::optional<SeasonReading> reading;
};

const SampleSelection& current_selection()
{
    thread_local SampleSelection selection{0, startup_reading};
    if (const auto saved = calendar_profile_saves().try_read_after(selection.revision)) {
        selection = {saved->revision, read_calendar(saved->settings, std::nullopt)};
    }
    return selection;
}

bool __fastcall sample_season(const void* grid, const float* position, float* result) noexcept
{
    const auto forward = original_sampler.load(std::memory_order_acquire);
    if (!forward || !forward(grid, position, result)) {
        return false;
    }
    const auto original_error = GetLastError();
    try {
        const auto& selection = current_selection();
        if (selection.reading
            && is_steam_26776744_world_climate_grid(image_base, reinterpret_cast<std::uintptr_t>(grid),
                                                    read_process_bytes, nullptr)
            && apply_season_to_day_high(result[0], *selection.reading)) {
            const auto revision = selection.revision + 1;
            auto previous = sampled_revision.load(std::memory_order_relaxed);
            while (previous < revision
                && !sampled_revision.compare_exchange_weak(previous, revision, std::memory_order_release,
                                                           std::memory_order_relaxed)) {
            }
        }
    } catch (...) {
        // The original sampler already returned a valid result.
    }
    SetLastError(original_error);
    return true;
}

}  // namespace

bool install_native_season_sampler(AlmanacGameBuild build, const std::optional<CalendarSettings>& startup) noexcept
{
    if (build != AlmanacGameBuild::steam_26776744 || original_sampler.load(std::memory_order_acquire)) {
        return false;
    }
    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (!matches_steam_26776744_climate_sampler(image, read_process_bytes, nullptr)) {
        return false;
    }
    const auto init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        return false;
    }

    const auto entry = reinterpret_cast<void*>(image + steam_26776744_climate_sampler);
    void* trampoline = nullptr;
    if (MH_CreateHook(entry, reinterpret_cast<void*>(sample_season), &trampoline) != MH_OK) {
        return false;
    }
    if (!trampoline) {
        MH_RemoveHook(entry);
        return false;
    }
    image_base = image;
    startup_reading = startup ? read_calendar(*startup, std::nullopt) : std::nullopt;
    original_sampler.store(reinterpret_cast<Sampler>(trampoline), std::memory_order_release);
    if (MH_EnableHook(entry) != MH_OK) {
        MH_RemoveHook(entry);
        original_sampler.store(nullptr, std::memory_order_release);
        return false;
    }
    installed.store(true, std::memory_order_release);
    return true;
}

NativeSeasonSamplerStatus native_season_sampler_status()
{
    if (!installed.load(std::memory_order_acquire)) {
        return NativeSeasonSamplerStatus::unavailable;
    }
    const auto& selection = current_selection();
    if (!selection.reading) {
        return NativeSeasonSamplerStatus::waiting_for_day;
    }
    return sampled_revision.load(std::memory_order_acquire) == selection.revision + 1
        ? NativeSeasonSamplerStatus::sampled : NativeSeasonSamplerStatus::waiting_for_sample;
}

}  // namespace pywel
