#include "bootstrap_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>

#include "calendar_profile_windows.hpp"

#ifdef PYWEL_NAS_WATER_READER
#include "nas_water_startup_windows.hpp"
#ifdef PYWEL_NAS_WATER_DONORS
#include "nas_water_donors_windows.hpp"
#include "nas_water_reader_windows.hpp"
#include "nas_water_resources_windows.hpp"
#endif
#endif

#ifdef PYWEL_NATIVE_ALMANAC
#include "almanac_host_windows.hpp"
#endif
#ifdef PYWEL_LIVE_SEASONS
#include "native_season_sampler.hpp"
#endif

#include <array>
#include <atomic>
#include <cstdio>
#include <string>

namespace {

HMODULE self = nullptr;
constinit std::atomic_flag initialized{};

void record_boot(const std::filesystem::path& directory, const pywel::StartupStatus& status)
{
    char line[1024]{};
    SYSTEMTIME now{};
    GetSystemTime(&now);
    const auto message = pywel::describe_startup(status);
    const int length = std::snprintf(line, sizeof(line),
        "Pywel Climate bootstrap %04u-%02u-%02uT%02u:%02u:%02uZ pid=%lu %s\r\n",
        static_cast<unsigned>(now.wYear), static_cast<unsigned>(now.wMonth), static_cast<unsigned>(now.wDay),
        static_cast<unsigned>(now.wHour), static_cast<unsigned>(now.wMinute), static_cast<unsigned>(now.wSecond),
        GetCurrentProcessId(), message.c_str());
    if (length <= 0 || static_cast<std::size_t>(length) >= sizeof(line)) {
        return;
    }
    const auto path = directory / L"PywelClimate.bootstrap.log";
    const HANDLE log = CreateFileW(path.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                                   nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (log == INVALID_HANDLE_VALUE) {
        return;
    }
    LARGE_INTEGER size{};
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileSizeEx(log, &size) && GetFileInformationByHandle(log, &info)
            && !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            && size.QuadPart <= 64 * 1024 - length) {
        DWORD written = 0;
        WriteFile(log, line, static_cast<DWORD>(length), &written, nullptr);
    }
    CloseHandle(log);
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) noexcept
{
    if (reason == DLL_PROCESS_ATTACH) {
        self = instance;
    }
    return TRUE;
}

// Ultimate ASI Loader invokes this after loading the DLL with its normal
// deferred loading setting. Bootstrap checks bounded disk and main-image ranges.
extern "C" __declspec(dllexport) void InitializeASI() noexcept
{
    if (!self || initialized.test_and_set(std::memory_order_relaxed)) {
        return;
    }
    try {
        const auto host = pywel::module_path(nullptr);
        const auto plugin = pywel::module_path(self);
        if (plugin.has_parent_path()) {
            const auto directory = plugin.parent_path();
            auto status = pywel::inspect_startup(host, directory);
            if (status.climate_capture == pywel::HostStatus::matching_disk_profile) {
                status.climate_image = pywel::inspect_current_climate_image();
            }
            const bool original_build = status.host == pywel::HostStatus::matching_disk_profile;
            if (original_build) {
                status.field_image = pywel::inspect_current_field_image();
            }
            if (original_build || status.updated_almanac_profile) {
                const auto build = status.updated_almanac_profile.value_or(pywel::AlmanacGameBuild::steam_26480954);
                std::array<void*, 16> stack{};
                const auto count = CaptureStackBackTrace(0, static_cast<DWORD>(stack.size()), stack.data(), nullptr);
                const auto captured = std::span(stack).first(count);
                bool qualified_almanac_startup = false;
                status.startup_witness = pywel::describe_current_startup_witness(
                    captured, _ReturnAddress(), &qualified_almanac_startup, build);
#ifdef PYWEL_LIVE_SEASONS
                const auto start_season_sampler = [&] {
                    const auto result = pywel::install_native_season_sampler(build, status.profile.settings);
                    switch (result) {
                    case pywel::NativeSeasonInstallation::unavailable: status.season_sampler_status = "native profile refused"; break;
                    case pywel::NativeSeasonInstallation::fixed: status.season_sampler_status = "fixed seasons enabled"; break;
                    case pywel::NativeSeasonInstallation::fixed_and_automatic:
                        status.season_sampler_status = "fixed and automatic seasons enabled"; break;
                    }
                    return result;
                };
                if (build == pywel::AlmanacGameBuild::steam_26776744 && qualified_almanac_startup) {
                    start_season_sampler();
                }
#endif
#ifdef PYWEL_NAS_WATER_READER
#ifdef PYWEL_NAS_WATER_DONORS
                constexpr bool has_donor_queue = true;
#else
                constexpr bool has_donor_queue = false;
#endif
#if defined(PYWEL_NAS_WATER_DONORS) && defined(PYWEL_NAS_WATER_LIVE) && defined(PYWEL_LIVE_SEASONS) && defined(PYWEL_REGIONAL_SNOW)
                const bool standalone = build == pywel::AlmanacGameBuild::steam_27031466;
#else
                constexpr bool standalone = false;
#endif
                const bool authored_water = standalone || build == pywel::AlmanacGameBuild::steam_26776744;
                if (original_build || authored_water) {
                    bool (*winter_for_texture)() noexcept = nullptr;
                    pywel::WardrobeSeason wardrobe_season;
#ifdef PYWEL_LIVE_SEASONS
                    if (authored_water) {
                        wardrobe_season = {pywel::current_npc_schedule_season,
                            +[]() noexcept { return pywel::calendar_profile_saves().revision(); }};
                    }
                    if (standalone) {
                        // Use the same loose DDS format and exact climate path as
                        // the verified DMM mount. The standalone catalog remains
                        // unpublished until the current sampler and reader are ready.
                        winter_for_texture = pywel::fixed_winter_texture_requested;
                    }
#endif
#if defined(PYWEL_LIVE_SEASONS) && defined(PYWEL_FIXED_SEASONS_ONLY)
                    if (build == pywel::AlmanacGameBuild::steam_26776744
                        && status.season_sampler_status == "fixed seasons enabled") {
                        winter_for_texture = pywel::fixed_winter_texture_requested;
                    }
#endif
                    pywel::NasRiverSelection selection = nullptr;
                    pywel::NasWaterStartupIce startup_ice = pywel::IceCover::open;
#ifdef PYWEL_NAS_WATER_LIVE
                    const auto& saved = status.water_preferences;
#ifdef PYWEL_NAS_WATER_DONORS
                    if (qualified_almanac_startup && authored_water) {
                        if (saved) pywel::request_nas_water_profile(*saved);
                        selection = pywel::nas_river_profile_selection;
                    }
#endif
                    if (authored_water && saved
                        && saved->fixed_level_offset.value_or(0) == 0) {
                        if (saved->fixed_ice) {
                            startup_ice = *saved->fixed_ice;
                        } else if (status.water == pywel::StartupWaterStatus::profile_loaded && status.fixed) {
                            startup_ice = *status.fixed;
                        }
                    }
#endif
                    const auto publication = standalone ? pywel::NasWaterStartupPublication::after_world_hooks
                                                         : pywel::NasWaterStartupPublication::immediate;
                    status.nas_water_status = qualified_almanac_startup && host.has_parent_path()
                        ? pywel::start_nas_water_reader(host.parent_path().parent_path(), has_donor_queue,
                                                      winter_for_texture, startup_ice, wardrobe_season, selection, publication)
                        : "deferred startup route differs";
                } else {
                    status.nas_water_status = "game update requires water requalification";
                }
#endif
#ifdef PYWEL_NATIVE_ALMANAC
                using pywel::menu::AlmanacNativeHookState;
                if (qualified_almanac_startup) {
                    const auto result = pywel::menu::start_native_almanac(self, build);
                    status.almanac_status = result == AlmanacNativeHookState::installed ? "waiting for direct swap chain"
                        : result == AlmanacNativeHookState::pass_through ? "hooks forwarding only" : "hooks refused";
                } else {
                    status.almanac_status = "deferred startup route differs";
                }
#endif
#if defined(PYWEL_NAS_WATER_READER) && defined(PYWEL_NAS_WATER_DONORS)
                if (status.nas_water_status == "paired reader active"
                    || status.nas_water_status == "paired reader waiting for DMM"
                    || status.nas_water_status == "stock reader prepared for world hooks") {
                    const auto& water = status.water_preferences;
                    const bool prepare_solid = water && water->fixed_ice == pywel::IceCover::solid
                        && water->fixed_level_offset.value_or(0) == 0;
#ifdef PYWEL_NAS_WATER_LIVE
                    const bool live_changes = true;
                    if (water && !authored_water) {
                        pywel::request_nas_water_profile(*water);
                    }
#else
                    const bool live_changes = false;
#endif
                    const bool world_ready = pywel::install_nas_water_donors(build, prepare_solid, live_changes);
#ifdef PYWEL_LIVE_SEASONS
                    if (standalone) {
                        if (world_ready && start_season_sampler() == pywel::NativeSeasonInstallation::fixed_and_automatic
                            && pywel::activate_nas_water_reader()) {
                            status.nas_water_status = "paired reader active";
                        } else {
                            status.nas_water_status = pywel::restore_unpublished_nas_water_reader()
                                ? "combined startup refused, stock reader restored"
                                : "combined startup refused, reader forwarding only";
                        }
                    } else
#endif
                    if (!world_ready) {
                        status.nas_water_status = "donor queue refused";
                    }
                    const bool reader_active = status.nas_water_status == "paired reader active";
                    if (reader_active) {
                        const auto* catalog = pywel::published_climate_catalog();
                        if (catalog && catalog->startup_ice_mode()) {
                            status.nas_water_status = "authored Nas River ice selected at startup";
                        } else {
                            status.nas_water_status = live_changes
                                ? "private Nas River controls active" : "paired reader and donor queue active";
                        }
                    }
#ifdef PYWEL_NAS_FISHING
                    if (authored_water && qualified_almanac_startup && (!standalone || (world_ready && reader_active))) {
                        status.fishing_status = pywel::start_nas_fishing_schedule(build)
                            ? "Nas angler schedule active" : "Nas angler schedule unavailable";
                    }
#endif
                }
#endif
            }
            if (status.host != pywel::HostStatus::other_process) {
                record_boot(directory, status);
            }
        }
    } catch (...) {
        // A bootstrap diagnostic must not propagate through the ASI loader.
    }
}
