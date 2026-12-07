#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace {
bool defer_next_profile_save = false;
PTP_SIMPLE_CALLBACK deferred_profile_callback = nullptr;
void* deferred_profile_context = nullptr;

BOOL WINAPI submit_profile_work(PTP_SIMPLE_CALLBACK callback, PVOID context, PTP_CALLBACK_ENVIRON environment)
{
    if (!defer_next_profile_save) return TrySubmitThreadpoolCallback(callback, context, environment);
    defer_next_profile_save = false;
    if (deferred_profile_callback || environment) return FALSE;
    deferred_profile_callback = callback;
    deferred_profile_context = context;
    return TRUE;
}
}  // namespace

#define TrySubmitThreadpoolCallback submit_profile_work
#include "almanac_profile_save_windows.hpp"
#undef TrySubmitThreadpoolCallback

#include <chrono>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>

#if defined(PYWEL_NAS_WATER_DONORS) && defined(PYWEL_NAS_WATER_LIVE)
namespace pywel {
std::atomic<unsigned> water_requests{0};
WaterPreferences requested_water;
std::mutex water_requests_mutex;
std::atomic<bool> pause_solid_publication, waiting_to_publish_solid;

void request_nas_water_profile(const WaterPreferences& preferences) noexcept
{
    if (preferences.fixed_ice == IceCover::solid && pause_solid_publication.load(std::memory_order_acquire)) {
        waiting_to_publish_solid.store(true, std::memory_order_release);
        pause_solid_publication.wait(true, std::memory_order_acquire);
    }
    const std::lock_guard lock(water_requests_mutex);
    requested_water = preferences;
    water_requests.fetch_add(1, std::memory_order_release);
}
}  // namespace pywel
#endif

namespace {

using namespace pywel;
using namespace pywel::menu;
using SaveStatus = AlmanacProfileSaveStatus;

void require(bool pass, const char* message)
{
    if (!pass) {
        throw std::runtime_error(message);
    }
}

void release_deferred_save()
{
    const auto callback = std::exchange(deferred_profile_callback, nullptr);
    auto* context = std::exchange(deferred_profile_context, nullptr);
    require(callback && TrySubmitThreadpoolCallback(callback, context, nullptr), "could not release the deferred save");
}

SaveStatus wait_for_save(const AlmanacProfileSave& save,
                         std::chrono::milliseconds timeout = std::chrono::seconds(5))
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    auto status = save.status();
    while (status == SaveStatus::pending && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        status = save.status();
    }
    return status;
}

}  // namespace

int wmain(int argc, wchar_t** argv)
try {
    const auto module = GetModuleHandleW(nullptr);
    const auto directory = module_path(module).parent_path();
    require(argc == 2 && std::filesystem::equivalent(argv[1], directory),
            "run the fixture from its explicit scratch directory");
    const auto calendar_path = directory / calendar_profile_filename;
    const auto water_path = directory / water_profile_filename;
    require(!std::filesystem::exists(calendar_path) && !std::filesystem::exists(water_path),
            "the fixture requires fresh profile paths");

    AlmanacProfileSave calendar;
    AlmanacProfileSave water;
    require(calendar_profile_saves().fixed_winter_or(true) && !calendar_profile_saves().fixed_winter_or(false),
            "texture selection must follow the startup calendar until the first save");
    CalendarSettings winter;
    winter.fixed_season = Season::winter;
    winter.snow_pace = SnowPace::slow;
    winter.season_days = {27, 35, 23, 45};
    const WaterPreferences inland{IceCover::thick, -1.25};
    calendar.save(module, winter);
    water.save(module, inland);
    require(wait_for_save(calendar) == SaveStatus::saved && wait_for_save(water) == SaveStatus::saved,
            "the two confirmed drafts were not saved");
    require(read_calendar_profile_file(directory).profile.settings == winter, "saved calendar did not round-trip");
    require(read_water_profile_file(directory).preferences == inland, "saved water did not round-trip");
    const auto saved_winter = calendar_profile_saves().try_read_after(0);
    require(calendar_profile_saves().fixed_winter_or(false), "a successful Winter save must select the cold texture");
    require(saved_winter && saved_winter->settings == winter, "confirmed calendar was not delivered");

#if defined(PYWEL_NAS_WATER_DONORS) && defined(PYWEL_NAS_WATER_LIVE)
    const WaterPreferences solid{IceCover::solid, std::nullopt};
    const WaterPreferences off{IceCover::open, std::nullopt};
    require(water_requests.load(std::memory_order_acquire) == 1 && requested_water == inland,
            "successful water save must publish once and calendar must not publish");
    {
        const auto locked = CreateFileW(water_path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        require(locked != INVALID_HANDLE_VALUE, "could not lock the existing water profile");
        water.save(module, solid);
        const auto result = wait_for_save(water);
        CloseHandle(locked);
        require(result == SaveStatus::failed && water_requests.load(std::memory_order_acquire) == 1,
                "a failed Solid save must not send a live command");
    }
    water.save(module, solid);
    require(wait_for_save(water) == SaveStatus::saved && water_requests.load(std::memory_order_acquire) == 2
        && requested_water == solid, "the saved Solid choice must publish exactly once");
    water.save(module, off);
    require(wait_for_save(water) == SaveStatus::saved && water_requests.load(std::memory_order_acquire) == 3
        && requested_water == off, "the saved Off choice must publish exactly once");
    water.save(module, inland);
    require(wait_for_save(water) == SaveStatus::saved && water_requests.load(std::memory_order_acquire) == 4,
            "restoring the saved fixture profile must publish once");
#endif

    auto invalid = winter;
    invalid.season_days[0] = max_calendar_season_days + 1;
    calendar.save(module, invalid);
    require(calendar.status() == SaveStatus::invalid && read_calendar_profile_file(directory).profile.settings == winter,
            "an invalid draft replaced the valid calendar");

    auto spring = winter;
    spring.fixed_season = Season::spring;
    spring.snow_pace = SnowPace::fast;
    {
        struct ReadLock {
            HANDLE handle;
            ~ReadLock() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
        } lock{CreateFileW(calendar_path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
        require(lock.handle != INVALID_HANDLE_VALUE, "could not lock the existing profile");
        calendar.save(module, spring);
        require(wait_for_save(calendar) == SaveStatus::failed, "save did not report the sharing failure");
        require(read_calendar_profile_file(directory).profile.settings == winter, "failed save changed the old profile");
        require(!calendar_profile_saves().try_read_after(saved_winter->revision),
                "failed calendar save delivered a live edit");
    }
    calendar.save(module, spring);
    require(wait_for_save(calendar) == SaveStatus::saved, "retry did not replace the existing profile");
    require(!calendar_profile_saves().fixed_winter_or(true), "a successful Spring save must select the stock texture");
    require(read_calendar_profile_file(directory).profile.settings == spring, "replacement calendar did not round-trip");
    const auto saved_spring = calendar_profile_saves().try_read_after(saved_winter->revision);
    require(saved_spring && saved_spring->settings == spring
        && !calendar_profile_saves().try_read_after(saved_spring->revision), "replacement calendar was not delivered");
    require(read_water_profile_file(directory).preferences == inland, "calendar save changed the water profile");

    AlmanacProfileSave competing;
    auto autumn = winter;
    autumn.fixed_season = Season::autumn;
    defer_next_profile_save = true;
    calendar.save(module, winter);
    competing.save(module, autumn);
    require(wait_for_save(competing) == SaveStatus::saved && calendar.status() == SaveStatus::pending,
            "the later calendar save could not overtake the older queued callback");
    release_deferred_save();
    require(wait_for_save(calendar) == SaveStatus::superseded, "older calendar callback did not report superseded");
    const auto latest = calendar_profile_saves().try_read_after(saved_spring->revision);
    require(latest && latest->revision == saved_spring->revision + 1 && latest->settings == autumn
        && read_calendar_profile_file(directory).profile.settings == autumn,
        "an older queued calendar save overwrote a newer committed selection");

#if defined(PYWEL_NAS_WATER_DONORS) && defined(PYWEL_NAS_WATER_LIVE)
    {
        struct PauseSolid {
            PauseSolid() { pause_solid_publication.store(true, std::memory_order_release); }
            ~PauseSolid() {
                pause_solid_publication.store(false, std::memory_order_release);
                pause_solid_publication.notify_all();
            }
        } pause;
        water.save(module, solid);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!waiting_to_publish_solid.load(std::memory_order_acquire)
               && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        require(waiting_to_publish_solid.load(std::memory_order_acquire),
                "Solid save did not reach its publication step");
        competing.save(module, off);
        // Give the second worker time to replace and publish before Solid resumes.
        wait_for_save(competing, std::chrono::seconds(2));
    }
    require(wait_for_save(water) == SaveStatus::saved && wait_for_save(competing) == SaveStatus::saved,
            "overlapping water saves failed");
    require(read_water_profile_file(directory).preferences == off && requested_water == off
        && water_requests.load(std::memory_order_acquire) == 6,
        "overlapping water saves left a different live choice than the file");
    std::cout << "Overlapping water saves kept the live choice equal to the profile on disk.\n";

    defer_next_profile_save = true;
    water.save(module, solid);
    competing.save(module, off);
    require(wait_for_save(competing) == SaveStatus::saved && water.status() == SaveStatus::pending,
            "the later water save could not overtake the older queued callback");
    release_deferred_save();
    require(wait_for_save(water) == SaveStatus::superseded, "older water callback did not report superseded");
    require(read_water_profile_file(directory).preferences == off && requested_water == off
        && water_requests.load(std::memory_order_acquire) == 7,
        "an older queued water save overwrote a newer committed selection");
#endif
    // A later request that cannot replace the file leaves the older queued
    // request eligible to become the newest successful commit.
    defer_next_profile_save = true;
    calendar.save(module, spring);
    const auto locked = CreateFileW(calendar_path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    require(locked != INVALID_HANDLE_VALUE, "could not lock the calendar for the failed-newer fixture");
    competing.save(module, winter);
    const auto blocked = wait_for_save(competing);
    CloseHandle(locked);
    require(blocked == SaveStatus::failed, "the fixture failed to reject the newer calendar replacement");
    release_deferred_save();
    require(wait_for_save(calendar) == SaveStatus::saved && read_calendar_profile_file(directory).profile.settings == spring,
            "a failed newer save discarded an older still-eligible request");
    std::cout << "Later successful calendar and water saves survived delayed older callbacks. A failed later save left the older request eligible.\n";
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        require(entry.path().extension() != L".tmp", "a save left a temporary file");
    }
    std::cout << "Verified worker profile saves, read-back, validation, sharing failure and retry\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
