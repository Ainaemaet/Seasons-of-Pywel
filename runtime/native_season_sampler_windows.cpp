#include "native_season_sampler.hpp"
#include "calendar_profile.hpp"
#include "native_clock.hpp"
#ifdef PYWEL_REGIONAL_SNOW
#include "native_snow_weather.hpp"
#if !defined(PYWEL_NAS_WATER_READER) || defined(PYWEL_FIXED_SEASONS_ONLY)
#error Regional snow requires the registered field clock and the original climate resource.
#endif
#endif
#ifdef PYWEL_NAS_WATER_READER
#include "nas_water_reader_windows.hpp"
#include "nas_water_resources_windows.hpp"
#endif

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <MinHook.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <utility>

namespace pywel {

extern "C" void PywelFieldClockProducer();

namespace {

using Sampler = bool (__fastcall*)(const void* grid, const float* position, float* result);
using ClockProducer = void (__fastcall*)(void* producer, float elapsed);

std::atomic<Sampler> original_sampler = nullptr;
std::atomic<ClockProducer> original_clock_producer = nullptr;
std::atomic<NativeSeasonInstallation> installation = NativeSeasonInstallation::unavailable;
std::atomic<std::uint64_t> sampled_revision = 0;
std::atomic<std::uint32_t> sampled_day = 0;
std::atomic<std::uint64_t> snow_checked_revision = 0;
std::atomic<std::uint64_t> snow_sampled_revision = 0;
std::uint64_t image_base = 0;
std::optional<CalendarSettings> startup_settings;

struct TimedFieldDay {
    RegisteredFieldDay day;
    std::uint64_t updated_ms;
};

std::mutex field_day_mutex;
std::optional<TimedFieldDay> field_day;
// If the owner stops updating, stop consulting its borrowed field identity.
constexpr std::uint64_t field_day_max_age_ms = 500;
#ifdef PYWEL_REGIONAL_SNOW
FieldSnowSession field_snow;
std::atomic<std::uint64_t> snow_texture_hint{};
void observe_field_snow(const TimedFieldDay& frame);
#endif
#ifdef PYWEL_SEASONAL_PRECIPITATION
#ifndef PYWEL_REGIONAL_SNOW
#error Seasonal precipitation requires the registered field clock and weather observer.
#endif
using WeatherAmount = float (__fastcall*)(const void* manager);
using AtmosphereRecord = void (__fastcall*)(const void* slot, float* record);
std::atomic<WeatherAmount> original_rain = nullptr;
std::atomic<WeatherAmount> original_snow = nullptr;
std::atomic<WeatherAmount> original_effect_wind = nullptr;
std::atomic<AtmosphereRecord> original_atmosphere_record = nullptr;
std::atomic<bool> particle_weather_installed = false;
std::atomic<bool> render_weather_installed = false;
std::atomic<bool> storm_fog_installed = false;
thread_local std::optional<ParticleWeather> particle_weather;
thread_local std::optional<ParticleWeather> render_weather;
std::span<const std::uint8_t> region_wind_map;
#endif

std::size_t read_process_bytes(void*, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    SIZE_T read = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             bytes.data(), bytes.size(), &read) ? read : 0;
}

}  // namespace

extern "C" void __fastcall PywelObserveFieldClock(void* producer, float elapsed, const void* owner) noexcept
{
    const auto forward = original_clock_producer.load(std::memory_order_acquire);
    if (!forward) {
        return;
    }
    if (reinterpret_cast<std::uintptr_t>(_ReturnAddress()) != image_base + steam_26776744_field_clock_producer_return) {
        forward(producer, elapsed);
        return;
    }

    const auto incoming_error = GetLastError();
    constexpr auto sites = native_field_clock_sites(NativeFieldClockBuild::steam_26776744);
    // The outer return follows seven saved registers, 0xb0 local bytes and
    // the producer call's original return slot. The assembly entry is a tail.
    constexpr std::uint64_t outer_return_offset = 0xf0;
    std::array<std::uint8_t, 8> outer{};
    const auto slot = reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress());
    const auto address = reinterpret_cast<std::uintptr_t>(owner);
    const auto before = read_process_bytes(nullptr, slot + outer_return_offset, outer) == outer.size()
        && native_bytes::value_at<std::uint64_t>(outer, 0) == image_base + sites.owner_update_return()
        ? copy_steam_26776744_registered_field_day(image_base, address, read_process_bytes, nullptr) : std::nullopt;
    SetLastError(incoming_error);
    forward(producer, elapsed);
    const auto original_error = GetLastError();
    try {
        const auto after = before && before->route.producer == reinterpret_cast<std::uintptr_t>(producer)
            ? copy_steam_26776744_registered_field_day(image_base, address, read_process_bytes, nullptr) : std::nullopt;
        const std::lock_guard lock(field_day_mutex);
        if (before && after && before->route == after->route && before->field_index == after->field_index
            && before->registration == after->registration) {
            field_day = TimedFieldDay{*after, GetTickCount64()};
#ifdef PYWEL_REGIONAL_SNOW
            observe_field_snow(*field_day);
#endif
        } else {
            field_day.reset();
#ifdef PYWEL_REGIONAL_SNOW
            field_snow.clear();
            snow_texture_hint.store(0, std::memory_order_relaxed);
            sample_nas_snow_cadence({}, {}, {}, 0, 0);
#endif
        }
    } catch (...) {
        // Clock observation is optional. The native frame already completed.
    }
    SetLastError(original_error);
}

namespace {

std::uint32_t current_day(bool wait_for_field)
{
    if (installation.load(std::memory_order_acquire) != NativeSeasonInstallation::fixed_and_automatic) {
        return 0;
    }
    const auto observed = [wait_for_field]() -> std::optional<TimedFieldDay> {
        std::unique_lock lock(field_day_mutex, std::defer_lock);
        if (wait_for_field) lock.lock();
        else if (!lock.try_lock()) return {};
        return field_day;
    }();
    return observed && GetTickCount64() - observed->updated_ms <= field_day_max_age_ms
        && is_current_steam_26776744_field(image_base, observed->day, read_process_bytes, nullptr)
        ? observed->day.day : 0;
}

struct SampleSelection {
    std::uint64_t revision = 0;
    std::optional<CalendarSettings> settings;
    std::uint32_t day = 0;
    std::optional<SeasonReading> reading;
};

const SampleSelection& current_selection(std::optional<std::uint32_t> observed_day = {}, bool wait_for_field = true)
{
    thread_local SampleSelection selection{0, startup_settings, 0,
        startup_settings ? read_calendar(*startup_settings, std::nullopt) : std::nullopt};
    bool changed = false;
    if (const auto saved = calendar_profile_saves().try_read_after(selection.revision)) {
        selection.revision = saved->revision;
        selection.settings = saved->settings;
        changed = true;
    }
    if (!selection.settings) {
        return selection;
    }
    const auto day = selection.settings->fixed_season ? 0 : (observed_day ? *observed_day : current_day(wait_for_field));
    if (changed || day != selection.day) {
        selection.day = day;
        selection.reading = read_calendar(*selection.settings, day ? std::optional<std::int64_t>{day} : std::nullopt);
    }
    return selection;
}

#ifdef PYWEL_SEASONAL_PRECIPITATION
std::optional<ParticleWeather> capture_particle_weather()
{
    const auto* catalog = published_climate_catalog();
    if (!catalog) return {};
    std::optional<TimedFieldDay> field;
    {
        const std::unique_lock lock(field_day_mutex, std::try_to_lock);
        if (!lock || !field_day) return {};
        field = field_day;
    }
    if (GetTickCount64() - field->updated_ms > field_day_max_age_ms
        || !is_current_steam_26776744_field(image_base, field->day, read_process_bytes, nullptr)) return {};
    const auto& selection = current_selection(field->day.day);
    const auto revision = selection.revision;
    if (!selection.reading || revision != calendar_profile_saves().revision()) return {};
    const auto result = read_seasonal_particle_weather(AlmanacGameBuild::steam_26776744, image_base,
        read_process_bytes, nullptr, catalog->stock_climate_grid(), *selection.reading,
        selection.settings->wind_percent, region_wind_map);
    return result && revision == calendar_profile_saves().revision()
        && is_current_steam_26776744_field(image_base, field->day, read_process_bytes, nullptr)
        ? result : std::nullopt;
}

void begin_weather_pass(std::optional<ParticleWeather>& weather) noexcept
{
    const auto error = GetLastError();
    weather.reset();
    try { weather = capture_particle_weather(); } catch (...) {}
    SetLastError(error);
}

float __fastcall sample_particle_rain(const void* manager) noexcept
{
    const auto original = original_rain.load(std::memory_order_acquire);
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    const auto address = reinterpret_cast<std::uintptr_t>(manager);
    if (caller == image_base + steam_26776744_render_rain_return
        && render_weather_installed.load(std::memory_order_acquire)) {
        begin_weather_pass(render_weather);
        return render_weather && render_weather->amounts && render_weather->manager == address
            ? render_weather->amounts->rain : original(manager);
    }
    if (!particle_weather_installed.load(std::memory_order_acquire)
        || !is_weather_effect_query(image_base, caller, PrecipitationChannel::rain)) return original(manager);
    const auto rva = caller - image_base;
    if (rva == steam_26776744_weather_rain_start) {
        // Both channels in one presentation pass use the same weather sample.
        begin_weather_pass(particle_weather);
    }
    const auto weather = rva == steam_26776744_weather_rain_end
        ? std::exchange(particle_weather, std::nullopt) : particle_weather;
    return weather && weather->amounts && weather->manager == address
        ? weather->amounts->rain : original(manager);
}

float __fastcall sample_particle_snow(const void* manager) noexcept
{
    const auto original = original_snow.load(std::memory_order_acquire);
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    return particle_weather_installed.load(std::memory_order_acquire)
        && is_weather_effect_query(image_base, caller, PrecipitationChannel::snow)
        && particle_weather && particle_weather->amounts && particle_weather->manager == reinterpret_cast<std::uintptr_t>(manager)
        ? particle_weather->amounts->snow : original(manager);
}

float __fastcall sample_weather_wind(const void* manager) noexcept
{
    const auto original = original_effect_wind.load(std::memory_order_acquire);
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    const float native = original(manager);
    const auto address = reinterpret_cast<std::uintptr_t>(manager);
    if (caller == image_base + steam_26776744_render_wind_return
        && render_weather_installed.load(std::memory_order_acquire)) {
        const auto adjusted = render_weather && render_weather->manager == address
            ? particle_wind(*render_weather,native,true) : std::nullopt;
        if (!adjusted || !storm_fog_installed.load(std::memory_order_acquire)) render_weather.reset();
        return adjusted.value_or(native);
    }
    // Keep the game's other wind contributors, including effects with an authored floor.
    if (caller == image_base + steam_26776744_heavy_snow_wind_return
        && particle_weather && particle_weather->manager == address) {
        return particle_wind(*particle_weather,native,true).value_or(native);
    }
    return native;
}

void __fastcall sample_atmosphere_record(const void* slot, float* record) noexcept
{
    const auto original = original_atmosphere_record.load(std::memory_order_acquire);
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    original(slot, record);
    if (caller != image_base + steam_26776744_atmosphere_return
        || !storm_fog_installed.load(std::memory_order_acquire)) return;
    const auto weather = std::exchange(render_weather, std::nullopt);
    if (!record || !weather || !weather->fog) return;

    // The caller has just filled its own local atmosphere record.
    auto& output = record[steam_26776744_atmosphere_fog_index];
    const auto error = GetLastError();
    if (const auto density = storm_fog_density(*weather->fog, reinterpret_cast<std::uintptr_t>(slot),
                                               output, read_process_bytes, nullptr)) {
        output = *density;
    }
    SetLastError(error);
}
#endif

#ifdef PYWEL_REGIONAL_SNOW
void observe_field_snow(const TimedFieldDay& frame)
{
    // The field mutex is held. Use this callback's day directly, including for
    // automatic seasons, so the calendar never needs to reacquire the mutex.
    const auto& selection = current_selection(frame.day.day);
    const auto* catalog = published_climate_catalog();
    const auto season = selection.revision == calendar_profile_saves().revision() ? selection.reading : std::nullopt;
    if (catalog && season) catalog->observe_waterfall_season(*season);
    const auto stock = catalog ? catalog->stock_climate_grid() : std::span<const std::uint32_t>{};
#ifdef PYWEL_SEASONAL_PRECIPITATION
    const bool project_precipitation = particle_weather_installed.load(std::memory_order_acquire);
#else
    constexpr bool project_precipitation = false;
#endif
    if (field_snow.update(frame.day, frame.updated_ms, selection.revision,
        season, stock,
        AlmanacGameBuild::steam_26776744, image_base, read_process_bytes, nullptr,
        selection.settings ? selection.settings->snow_pace : SnowPace::normal,
        catalog ? catalog->terrain_elevations() : std::span<const std::uint16_t>{}, project_precipitation)) {
        if (!is_current_steam_26776744_field(image_base, frame.day, read_process_bytes, nullptr))
            field_snow.clear();
        const auto target = field_snow.history() ? read_resident_climate_texture(
            AlmanacGameBuild::steam_26776744, image_base, read_process_bytes, nullptr) : std::nullopt;
        snow_texture_hint.store(target ? target->resource : 0, std::memory_order_relaxed);
        sample_nas_snow_cadence(field_snow.position_sample(), target, field_snow.sample_time(),
            selection.revision, frame.updated_ms);
    }
}

std::optional<float> surface_sample(std::uint64_t map, const WorldClimateGridLayout& grid,
    const SampleSelection& selection, std::span<const std::uint32_t> stock, const float* position,
    float uncooled, float seasonal)
{
    if (!position || grid.spacing_x != 80 || grid.spacing_z != 80) return {};
    std::optional<RegisteredFieldDay> field;
    std::optional<float> sampled;
    {
        const std::lock_guard lock(field_day_mutex);
        if (!field_day) return {};
        sampled = field_snow.snow_sample(map, grid.words, selection.revision, GetTickCount64(), stock,
            position[0], position[1], uncooled, seasonal);
        if (!sampled) return {};
        field = field_day->day;
    }
    return selection.revision == calendar_profile_saves().revision()
        && is_current_steam_26776744_field(image_base, *field, read_process_bytes, nullptr) ? sampled : std::nullopt;
}
#endif

void record_sample(std::atomic<std::uint64_t>& observed, std::uint64_t revision) noexcept
{
    auto previous = observed.load(std::memory_order_relaxed);
    while (previous < revision
        && !observed.compare_exchange_weak(previous, revision, std::memory_order_release, std::memory_order_relaxed)) {
    }
}

bool __fastcall sample_season(const void* grid, const float* position, float* result) noexcept
{
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress()) - image_base;
    // These sites read the temperature for the native snow accumulation
    // update and the nearby snow temperature check, respectively.
    const bool snow_consumer = caller == 0x847030 || caller == 0x414484f
        || caller == 0x41448f0 || caller == 0x4144992;
    const auto forward = original_sampler.load(std::memory_order_acquire);
    if (!forward) {
        return false;
    }
    const bool native_sample = forward(grid, position, result);
    const auto original_error = GetLastError();
    try {
        if (native_sample || snow_consumer) {
            const auto& selection = current_selection();
            const auto revision = selection.revision + 1;
            if (snow_consumer && selection.reading) {
                record_sample(snow_checked_revision, revision);
            }
            const auto map = reinterpret_cast<std::uintptr_t>(grid);
            WorldClimateGridLayout layout{};
            if (native_sample && selection.reading
                && is_steam_26776744_world_climate_grid(image_base, map, read_process_bytes, nullptr, &layout)) {
                float high = result[0];
#ifdef PYWEL_NAS_WATER_READER
                const auto* catalog = published_climate_catalog();
                if (catalog && position) {
                    high = catalog->remove_loaded_cooling(high, position[0], position[1],
                        map, read_process_bytes, nullptr);
                }
#endif
#ifdef PYWEL_REGIONAL_SNOW
                const auto uncooled = high;
#endif
                if (!apply_season_to_day_high(high, *selection.reading,
                    position ? std::optional{std::array{position[0], position[1]}} : std::nullopt)) {
                    SetLastError(original_error);
                    return native_sample;
                }
#ifdef PYWEL_REGIONAL_SNOW
                if (snow_consumer && catalog) {
                    high = surface_sample(map, layout, selection, catalog->stock_climate_grid(),
                                          position, uncooled, high).value_or(high);
                }
#endif
                result[0] = high;
                if (selection.day != 0) {
                    sampled_day.store(selection.day, std::memory_order_release);
                }
                record_sample(sampled_revision, revision);
                if (snow_consumer) {
                    record_sample(snow_sampled_revision, revision);
                }
            }
        }
    } catch (...) {
        // The original sampler already returned a valid result.
    }
    SetLastError(original_error);
    return native_sample;
}

template<class Callback>
bool install_hook(void* entry, void* detour, std::atomic<Callback>& original) noexcept
{
    void* trampoline = nullptr;
    if (MH_CreateHook(entry, detour, &trampoline) != MH_OK) {
        return false;
    }
    if (!trampoline) {
        MH_RemoveHook(entry);
        return false;
    }
    original.store(reinterpret_cast<Callback>(trampoline), std::memory_order_release);
    if (MH_EnableHook(entry) != MH_OK) {
        MH_RemoveHook(entry);
        original.store(nullptr, std::memory_order_release);
        return false;
    }
    return true;
}

#ifdef PYWEL_SEASONAL_PRECIPITATION
void install_seasonal_precipitation(std::uint64_t image) noexcept
{
    if (!matches_steam_26776744_weather_effects(image, read_process_bytes, nullptr)) return;
    auto* rain = reinterpret_cast<void*>(image + steam_26776744_rain_amount);
    auto* snow = reinterpret_cast<void*>(image + steam_26776744_snow_amount);
    if (!install_hook(rain, reinterpret_cast<void*>(sample_particle_rain), original_rain)) return;
    if (!install_hook(snow, reinterpret_cast<void*>(sample_particle_snow), original_snow)) {
        // Until both hooks install, any enabled hook forwards the stock amount.
        MH_DisableHook(rain);
        return;
    }
    particle_weather_installed.store(true, std::memory_order_release);
    if (matches_steam_26776744_heavy_snow_wind(image, read_process_bytes, nullptr)
        && install_hook(reinterpret_cast<void*>(image + steam_26776744_weather_effect_wind),
                        reinterpret_cast<void*>(sample_weather_wind), original_effect_wind)
        && matches_steam_26776744_render_weather(image, read_process_bytes, nullptr)) {
        if (matches_steam_26776744_storm_fog(image, read_process_bytes, nullptr)
            && install_hook(reinterpret_cast<void*>(image + steam_26776744_atmosphere_record),
                            reinterpret_cast<void*>(sample_atmosphere_record), original_atmosphere_record)) {
            storm_fog_installed.store(true, std::memory_order_release);
        }
        render_weather_installed.store(true, std::memory_order_release);
    }
}
#endif

}  // namespace

#ifdef PYWEL_REGIONAL_SNOW
std::uint64_t nas_snow_texture_hint() noexcept
{
    return snow_texture_hint.load(std::memory_order_relaxed);
}

std::span<const std::uint32_t> nas_snow_stock_grid() noexcept
{
    const auto* catalog = published_climate_catalog();
    return catalog ? catalog->stock_climate_grid() : std::span<const std::uint32_t>{};
}

std::optional<SeasonalFieldWeather> nearby_seasonal_weather() noexcept
{
    if (installation.load(std::memory_order_acquire) != NativeSeasonInstallation::fixed_and_automatic) return {};
    const auto revision = calendar_profile_saves().revision();
    const auto world = read_steam_26776744_weather_layer(image_base, read_process_bytes, nullptr);
    if (!world) return {};
    RegisteredFieldDay day{};
    std::optional<SeasonalFieldWeather> result;
    {
        const std::unique_lock lock(field_day_mutex, std::try_to_lock);
        if (!lock || !field_day) return {};
        result = field_snow.nearby_weather(*world, revision, GetTickCount64());
        if (!result) return {};
        day = field_day->day;
    }
    return is_current_steam_26776744_field(image_base, day, read_process_bytes, nullptr)
        && world == read_steam_26776744_weather_layer(image_base, read_process_bytes, nullptr)
        && revision == calendar_profile_saves().revision() ? result : std::nullopt;
}

std::optional<NasSnowTextureRows> copy_nas_snow_texture_rows(std::uint64_t owned_resource) noexcept
{
    if (!owned_resource || installation.load(std::memory_order_acquire) != NativeSeasonInstallation::fixed_and_automatic)
        return {};
    const auto* catalog = published_climate_catalog();
    if (!catalog) return {};
    const auto revision = calendar_profile_saves().revision();
    const std::unique_lock lock(field_day_mutex, std::try_to_lock);
    if (!lock || !field_day) return {};
    const auto result = field_snow.texture_rows(owned_resource, revision, GetTickCount64(), catalog->stock_climate_grid(),
        AlmanacGameBuild::steam_26776744, image_base, read_process_bytes, nullptr);
    return result && revision == calendar_profile_saves().revision()
        && is_current_steam_26776744_field(image_base, field_day->day, read_process_bytes, nullptr)
        ? result : std::nullopt;
}
#endif

NativeSeasonInstallation install_native_season_sampler(
    AlmanacGameBuild build, const std::optional<CalendarSettings>& startup,
    std::span<const std::uint8_t> wind_regions) noexcept
{
    using Installed = NativeSeasonInstallation;
    if (build != AlmanacGameBuild::steam_26776744 || original_sampler.load(std::memory_order_acquire)) {
        return Installed::unavailable;
    }
    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (!matches_steam_26776744_climate_sampler(image, read_process_bytes, nullptr)) {
        return Installed::unavailable;
    }
    const auto init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        return Installed::unavailable;
    }

    image_base = image;
    startup_settings = startup;
    if (!install_hook(reinterpret_cast<void*>(image + steam_26776744_climate_sampler),
                      reinterpret_cast<void*>(sample_season), original_sampler)) {
        return Installed::unavailable;
    }
#ifdef PYWEL_FIXED_SEASONS_ONLY
    constexpr bool clock = false;
#else
    const bool clock = matches_steam_26776744_registered_clock(image, read_process_bytes, nullptr)
        && install_hook(reinterpret_cast<void*>(image + steam_26776744_field_clock_producer),
                        reinterpret_cast<void*>(PywelFieldClockProducer), original_clock_producer);
#endif
    const auto result = clock ? Installed::fixed_and_automatic : Installed::fixed;
    installation.store(result, std::memory_order_release);
#ifdef PYWEL_SEASONAL_PRECIPITATION
    region_wind_map = wind_regions;
    if (clock) install_seasonal_precipitation(image);
#else
    (void)wind_regions;
#endif
    return result;
}

bool fixed_winter_texture_requested() noexcept
{
    return calendar_profile_saves().fixed_winter_or(startup_settings && startup_settings->fixed_season == Season::winter);
}

std::optional<Season> current_npc_schedule_season() noexcept
{
    if (installation.load(std::memory_order_acquire) == NativeSeasonInstallation::unavailable) return {};
    try {
        const auto& selected = current_selection();
        // A concurrent profile save can make try_read_after temporarily miss
        // the new settings. Allow the normal schedule during that interval.
        if (selected.reading && selected.revision == calendar_profile_saves().revision()) {
            return selected.reading->season;
        }
    } catch (...) {
        // Field clock and calendar state are optional to an NPC decision.
    }
    return {};
}

std::optional<SeasonReading> current_water_resource_season() noexcept
{
    if (installation.load(std::memory_order_acquire) == NativeSeasonInstallation::unavailable) return {};
    try {
        const auto& selected = current_selection({}, false);
        if (selected.revision == calendar_profile_saves().revision()) return selected.reading;
    } catch (...) {
        // A resource request without a current calendar can use the game's water.
    }
    return {};
}

int last_nas_climate_texture_request() noexcept
{
#ifdef PYWEL_NAS_WATER_READER
    if (const auto* catalog = published_climate_catalog()) return catalog->last_climate_request();
#endif
    return -1;
}

NativeSeasonObservation observe_native_season()
{
    using Status = NativeSeasonSamplerStatus;
    const auto installed = installation.load(std::memory_order_acquire);
    if (installed == NativeSeasonInstallation::unavailable) {
        return {Status::unavailable};
    }
    const auto& selection = current_selection();
    if (!selection.reading) {
        return {installed == NativeSeasonInstallation::fixed ? Status::clock_unavailable : Status::waiting_for_day};
    }
    const auto revision = selection.revision + 1;
    if (selection.day == 0) {
        if (snow_sampled_revision.load(std::memory_order_acquire) == revision) {
            return {Status::snow_sampled, 0, selection.reading->season};
        }
        if (snow_checked_revision.load(std::memory_order_acquire) == revision) {
            return {Status::snow_sample_refused, 0, selection.reading->season};
        }
    }
    const bool sampled = sampled_revision.load(std::memory_order_acquire) == revision
        && (selection.day == 0 || sampled_day.load(std::memory_order_acquire) == selection.day);
    return {sampled ? Status::sampled : Status::waiting_for_sample, selection.day, selection.reading->season};
}

}  // namespace pywel
