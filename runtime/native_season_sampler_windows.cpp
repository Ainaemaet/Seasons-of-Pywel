#include "native_season_sampler.hpp"
#include "calendar_profile.hpp"
#include "native_clock.hpp"
#include "nas_diagnostics.hpp"
#ifdef PYWEL_REGIONAL_SNOW
#include "native_snow_weather.hpp"
#include "nas_resident_witness.hpp"
#ifdef PYWEL_TERRAIN_ROUTE
#include "nas_terrain_route.hpp"
#endif
#include "nas_snow_upload_windows.hpp"
#if !defined(PYWEL_NAS_WATER_READER) || defined(PYWEL_FIXED_SEASONS_ONLY)
#error Regional snow requires the registered field clock and the original climate resource.
#endif
#endif
#ifdef PYWEL_NAS_WATER_READER
#include "nas_water_reader_windows.hpp"
#include "nas_water_resources_windows.hpp"
#endif

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <MinHook.h>
#include <intrin.h>

#include <atomic>
#include <bit>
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
AlmanacGameBuild native_build = AlmanacGameBuild::steam_26776744;
std::optional<CalendarSettings> startup_settings;

struct TimedFieldDay {
    RegisteredFieldDay day;
    std::uint64_t updated_ms;
    std::uint32_t frame_thread;
};

std::mutex field_day_mutex;
std::optional<TimedFieldDay> field_day;
std::atomic<std::uint32_t> field_clock_trace{UINT32_MAX};
// If the owner stops updating, stop consulting its borrowed field identity.
constexpr std::uint64_t field_day_max_age_ms = 500;
#ifdef PYWEL_REGIONAL_SNOW
FieldSnowSession field_snow;
std::atomic<std::uint64_t> snow_texture_hint{};
std::atomic<std::uint64_t> manual_texture_hint{};
struct TimedActiveField {
    ActiveClientField field;
    std::uint64_t updated_ms;
};
std::optional<TimedActiveField> manual_field;
bool manual_winter_prepared = false;
#ifdef PYWEL_TERRAIN_ROUTE
std::optional<NasSnowTextureRows> requested_rows;
std::uint64_t next_row_attempt_ms{};
#endif
void observe_field_snow(const TimedFieldDay& frame);
void observe_manual_snow(const std::optional<ActiveClientField>& before,
    std::uint64_t frame_owner, std::uint64_t producer);
#endif
#ifdef PYWEL_SEASONAL_PRECIPITATION
#ifndef PYWEL_REGIONAL_SNOW
#error Seasonal precipitation requires the registered field clock and weather observer.
#endif
using WeatherAmount = float (__fastcall*)(const void* manager);
std::atomic<WeatherAmount> original_rain = nullptr;
std::atomic<WeatherAmount> original_snow = nullptr;
std::atomic<bool> particle_weather_installed = false;
std::atomic<bool> particle_snow_sampled = false;
const PrecipitationEffectSites* particle_sites = nullptr;
thread_local std::optional<ParticleWeather> particle_weather;
#endif

std::size_t read_process_bytes(void*, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    SIZE_T read = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             bytes.data(), bytes.size(), &read) ? read : 0;
}

bool current_field(const TimedFieldDay& frame) noexcept
{
    if (native_build == AlmanacGameBuild::steam_27031466) {
        return is_current_steam_27031466_field(image_base, frame.day, frame.frame_thread, read_process_bytes, nullptr);
    }
    return is_current_steam_26776744_field(image_base, frame.day, read_process_bytes, nullptr);
}

std::optional<RegisteredFieldDay> copy_current_field(std::uint64_t owner, std::uint32_t frame_thread,
                                                   NativeFieldClockGate* gate = nullptr,
                                                   NativeFieldClockDetail* detail = nullptr) noexcept
{
    if (native_build == AlmanacGameBuild::steam_27031466) {
        return copy_steam_27031466_registered_field_day(image_base, owner, frame_thread, read_process_bytes, nullptr, gate, detail);
    }
    return copy_steam_26776744_registered_field_day(image_base, owner, read_process_bytes, nullptr);
}

}  // namespace

extern "C" void __fastcall PywelObserveFieldClock(void* producer, float elapsed, const void* owner) noexcept
{
    const auto forward = original_clock_producer.load(std::memory_order_acquire);
    if (!forward) {
        return;
    }
    const bool patch_206 = native_build == AlmanacGameBuild::steam_27031466;
    const auto producer_return = patch_206 ? steam_27031466_field_clock_producer_return
                                           : steam_26776744_field_clock_producer_return;
    if (reinterpret_cast<std::uintptr_t>(_ReturnAddress()) != image_base + producer_return) {
        forward(producer, elapsed);
        return;
    }

    const auto incoming_error = GetLastError();
#ifdef PYWEL_REGIONAL_SNOW
    record_nas_resident_witness(NasResidentWitness::field_clock);
#endif
    constexpr auto sites = native_field_clock_sites(NativeFieldClockBuild::steam_26776744);
    // Seven saved registers, each frame's local bytes and the producer return.
    const auto outer_return_offset = patch_206 ? 0x100u : 0xf0u;
    const auto owner_return = patch_206 ? steam_27031466_field_clock_owner_return : sites.owner_update_return();
    const auto frame_thread = GetCurrentThreadId();
    std::array<std::uint8_t, 8> outer{};
    const auto slot = reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress());
    const auto address = reinterpret_cast<std::uintptr_t>(owner);
    const bool outer_read = read_process_bytes(nullptr, slot + outer_return_offset, outer) == outer.size();
    const bool outer_match = outer_read && native_bytes::value_at<std::uint64_t>(outer, 0) == image_base + owner_return;
    NativeFieldClockGate before_gate = NativeFieldClockGate::input, after_gate = NativeFieldClockGate::input;
    NativeFieldClockDetail before_detail{}, after_detail{};
    before_detail.route.frame_owner = after_detail.route.frame_owner = address;
    const auto trace_detail = [&](nas_diagnostics::Kind kind, std::uint16_t code, const NativeFieldClockDetail& d) {
        if (!patch_206) return;
        const std::array<std::uint64_t, 27> values{d.route.frame_owner,d.route.controller,d.route.producer,d.route.wrapper,
            d.route.field,d.phase,d.previous_index,d.index,d.producer_flags,d.registry,d.service,d.slots,d.entry,
            d.registry_count,d.service_thread,d.accepts_other_threads,d.registered,d.day,d.millisecond_of_day,
            d.read_mask,d.fallback,frame_thread,outer_read,outer_match,
            reinterpret_cast<std::uintptr_t>(producer),std::bit_cast<std::uint32_t>(elapsed),calendar_profile_saves().revision()};
        nas_diagnostics::emit(kind,code,values,(1u << 18) | (1u << 25));
    };
#ifdef PYWEL_REGIONAL_SNOW
    const auto active_before = patch_206 && outer_match
        ? copy_steam_27031466_active_field(image_base, address, read_process_bytes, nullptr) : std::nullopt;
#endif
    const auto before = outer_match ? copy_current_field(address, frame_thread, &before_gate, &before_detail) : std::nullopt;
    trace_detail(nas_diagnostics::Kind::field_before,
        !outer_read ? 0x100 : !outer_match ? 0x101 : static_cast<std::uint16_t>(before_gate), before_detail);
    SetLastError(incoming_error);
    forward(producer, elapsed);
    const auto original_error = GetLastError();
    std::uint16_t after_trace_code = 0x201;
    try {
        const auto after = before && before->route.producer == reinterpret_cast<std::uintptr_t>(producer)
            ? copy_current_field(address, frame_thread, &after_gate, &after_detail) : std::nullopt;
        after_trace_code = !before ? 0x200 : before->route.producer != reinterpret_cast<std::uintptr_t>(producer) ? 0x102
            : !after ? static_cast<std::uint16_t>(after_gate)
            : before->route != after->route || before->field_index != after->field_index
                || before->registration != after->registration ? 0x103 : static_cast<std::uint16_t>(after_gate);
        const std::lock_guard lock(field_day_mutex);
#ifdef PYWEL_REGIONAL_SNOW
        if (patch_206) observe_manual_snow(active_before, address, reinterpret_cast<std::uintptr_t>(producer));
#endif
        if (before && after && before->route == after->route && before->field_index == after->field_index
            && before->registration == after->registration) {
            if (patch_206) field_clock_trace.store(0x104, std::memory_order_relaxed);
            field_day = TimedFieldDay{*after, GetTickCount64(), frame_thread};
#ifdef PYWEL_REGIONAL_SNOW
            record_nas_resident_witness(NasResidentWitness::field_registered);
            observe_field_snow(*field_day);
#endif
        } else {
            if (patch_206) {
                const auto trace = !outer_read ? 0x100u : !outer_match ? 0x101u
                    : !before ? static_cast<std::uint32_t>(before_gate)
                    : before->route.producer != reinterpret_cast<std::uintptr_t>(producer) ? 0x102u
                    : !after ? 32u + static_cast<std::uint32_t>(after_gate) : 0x103u;
                field_clock_trace.store(trace, std::memory_order_relaxed);
            }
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
    trace_detail(nas_diagnostics::Kind::field_after, after_trace_code, after_detail);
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
        && current_field(*observed)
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
        || !current_field(*field)) return {};
    const auto& selection = current_selection(field->day.day);
    const auto revision = selection.revision;
    if (!selection.reading || revision != calendar_profile_saves().revision()) return {};
    const auto result = read_seasonal_particle_weather(native_build, image_base,
        read_process_bytes, nullptr, catalog->stock_climate_grid(), *selection.reading);
    return result && revision == calendar_profile_saves().revision()
        && current_field(*field)
        ? result : std::nullopt;
}

float __fastcall sample_particle_rain(const void* manager) noexcept
{
    const auto original = original_rain.load(std::memory_order_acquire);
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    if (!particle_weather_installed.load(std::memory_order_acquire)
        || !particle_sites->permits(image_base, caller, PrecipitationChannel::rain)) return original(manager);
    const auto rva = caller - image_base;
    if (rva == particle_sites->rain_returns.front()) {
        // Both channels in one presentation pass use the same weather sample.
        const auto error = GetLastError();
        particle_weather.reset();
        try { particle_weather = capture_particle_weather(); } catch (...) {}
        SetLastError(error);
    }
    const auto weather = rva == particle_sites->rain_returns.back()
        ? std::exchange(particle_weather, std::nullopt) : particle_weather;
    return weather && weather->manager == reinterpret_cast<std::uintptr_t>(manager)
        ? weather->amounts.rain : original(manager);
}

float __fastcall sample_particle_snow(const void* manager) noexcept
{
    const auto original = original_snow.load(std::memory_order_acquire);
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    if (!particle_weather_installed.load(std::memory_order_acquire)
        || !particle_sites->permits(image_base, caller, PrecipitationChannel::snow)
        || !particle_weather || particle_weather->manager != reinterpret_cast<std::uintptr_t>(manager))
        return original(manager);
    if (!particle_snow_sampled.load(std::memory_order_relaxed))
        particle_snow_sampled.store(true, std::memory_order_relaxed);
    return particle_weather->amounts.snow;
}
#endif

#ifdef PYWEL_REGIONAL_SNOW
NasTerrainCover fixed_terrain_cover(std::optional<Season> fixed) noexcept
{
    if (fixed == Season::winter) return NasTerrainCover::fixed_winter;
    if (fixed == Season::summer) return NasTerrainCover::fixed_stock;
    return NasTerrainCover::regional;
}

std::optional<NasTerrainCover> requested_terrain_cover(std::uint64_t revision)
{
    if (revision == 0) return fixed_terrain_cover(startup_settings ? startup_settings->fixed_season : std::nullopt);
    const auto saved = calendar_profile_saves().try_read_after(revision - 1);
    return saved && saved->revision == revision
        ? std::optional{fixed_terrain_cover(saved->settings.fixed_season)} : std::nullopt;
}

void observe_manual_snow(const std::optional<ActiveClientField>& before,
    std::uint64_t frame_owner, std::uint64_t producer)
{
    // The producer callback and field mutex are the same as for regional snow.
    // A forced visual refresh only needs that owner, never a registered time.
    const auto revision = calendar_profile_saves().revision();
    const auto cover = requested_terrain_cover(revision);
    if (before && before->route.producer == producer && cover
        && (*cover != NasTerrainCover::regional || manual_winter_prepared)
        && before == copy_steam_27031466_active_field(image_base, frame_owner, read_process_bytes, nullptr)) {
        manual_field = TimedActiveField{*before, GetTickCount64()};
        const auto target = read_resident_climate_texture(native_build, image_base, read_process_bytes, nullptr);
        manual_texture_hint.store(target ? target->resource : 0, std::memory_order_relaxed);
#ifdef PYWEL_TERRAIN_ROUTE
        if (requested_rows && (!target || requested_rows->stamp.texture != *target
            || requested_rows->stamp.field != before->route || requested_rows->stamp.field_index != before->index
            || requested_rows->stamp.revision != revision || requested_rows->stamp.cover != *cover
            || !requested_rows->stamp.grid_is_current(native_build,image_base,read_process_bytes,nullptr))) {
            requested_rows.reset();
            next_row_attempt_ms=0;
        }
        const auto now=GetTickCount64();
        if (target && !requested_rows && *cover!=NasTerrainCover::regional && now>=next_row_attempt_ms) {
            next_row_attempt_ms=now+250;
            requested_rows=read_nas_fixed_snow_rows(target->resource,*before,revision,nas_snow_stock_grid(),
                *cover,image_base,read_process_bytes,nullptr);
        }
        request_nas_refresh(requested_rows ? &requested_rows->stamp : nullptr);
        trace_terrain_field(target ? &*target : nullptr,&*before,revision,
            requested_rows ? static_cast<unsigned>(requested_rows->covered.count()) : 0,static_cast<unsigned>(*cover));
#endif
        if (target) record_nas_resident_witness(NasResidentWitness::manual_snow_owner);
    } else {
#ifdef PYWEL_TERRAIN_ROUTE
        requested_rows.reset();
        request_nas_refresh(nullptr);
        trace_terrain_field(nullptr,nullptr,revision,0,cover ? static_cast<unsigned>(*cover) : UINT_MAX);
#endif
        manual_field.reset();
        manual_texture_hint.store(0, std::memory_order_relaxed);
    }
}

bool current_manual_field(const TimedActiveField& frame) noexcept
{
    return GetTickCount64() - frame.updated_ms <= field_day_max_age_ms
        && copy_steam_27031466_active_field(image_base, frame.field.route.frame_owner,
            read_process_bytes, nullptr) == frame.field;
}

void observe_field_snow(const TimedFieldDay& frame)
{
    // The field mutex is held. Use this callback's day directly, including for
    // automatic seasons, so the calendar never needs to reacquire the mutex.
    const auto& selection = current_selection(frame.day.day);
    const auto* catalog = published_climate_catalog();
    const auto stock = catalog ? catalog->stock_climate_grid() : std::span<const std::uint32_t>{};
    if (field_snow.update(frame.day, frame.updated_ms, selection.revision,
        selection.revision == calendar_profile_saves().revision() ? selection.reading : std::nullopt, stock,
        native_build, image_base, read_process_bytes, nullptr,
        selection.settings ? selection.settings->snow_pace : SnowPace::normal,
        catalog ? catalog->terrain_elevations() : std::span<const std::uint16_t>{})) {
        if (!current_field(frame))
            field_snow.clear();
        const bool has_history = field_snow.history() != nullptr;
        if (has_history) record_nas_resident_witness(NasResidentWitness::snow_history);
        const auto target = has_history ? read_resident_climate_texture(
            native_build, image_base, read_process_bytes, nullptr) : std::nullopt;
        if (target) record_nas_resident_witness(NasResidentWitness::snow_texture);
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
    std::optional<TimedFieldDay> field;
    std::optional<float> sampled;
    {
        const std::lock_guard lock(field_day_mutex);
        if (!field_day) return {};
        sampled = field_snow.snow_sample(map, grid.words, selection.revision, GetTickCount64(), stock,
            position[0], position[1], uncooled, seasonal);
        if (!sampled) return {};
        field = field_day;
    }
    return selection.revision == calendar_profile_saves().revision()
        && current_field(*field) ? sampled : std::nullopt;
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
    const bool snow_consumer = native_build == AlmanacGameBuild::steam_27031466
        ? caller == 0x880815 || caller == 0x42b29ff || caller == 0x42b2aa0 || caller == 0x42b2b42
        : caller == 0x847030 || caller == 0x414484f || caller == 0x41448f0 || caller == 0x4144992;
    const auto forward = original_sampler.load(std::memory_order_acquire);
    if (!forward) {
        return false;
    }
    const bool native_sample = forward(grid, position, result);
    const auto original_error = GetLastError();
    if (native_build == AlmanacGameBuild::steam_27031466
        && (installation.load(std::memory_order_acquire) != NativeSeasonInstallation::fixed_and_automatic
#ifdef PYWEL_NAS_WATER_READER
            || !published_climate_catalog()
#endif
        )) return native_sample;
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
                && is_world_climate_grid(native_build, image_base, map, read_process_bytes, nullptr, &layout)) {
                float high = result[0];
#ifdef PYWEL_NAS_WATER_READER
                const auto* catalog = published_climate_catalog();
                if (catalog && position) {
                    const auto stock_high = catalog->remove_loaded_cooling(high, position[0], position[1],
                        map, read_process_bytes, nullptr);
                    high = stock_high;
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
    const auto* sites = precipitation_effect_sites(native_build);
    if (!sites || !matches_weather_effects(native_build, image, read_process_bytes, nullptr)) return;
    auto* rain = reinterpret_cast<void*>(image + sites->rain_getter);
    auto* snow = reinterpret_cast<void*>(image + sites->snow_getter);
    if (!install_hook(rain, reinterpret_cast<void*>(sample_particle_rain), original_rain)) return;
    if (!install_hook(snow, reinterpret_cast<void*>(sample_particle_snow), original_snow)) {
        // Until both hooks install, any enabled hook forwards the stock amount.
        MH_DisableHook(rain);
        return;
    }
    particle_sites = sites;
    particle_weather_installed.store(true, std::memory_order_release);
}
#endif

}  // namespace

#ifdef PYWEL_SEASONAL_PRECIPITATION
bool seasonal_precipitation_active() noexcept
{
    return particle_weather_installed.load(std::memory_order_acquire);
}

bool seasonal_snow_effect_sampled() noexcept
{
    return particle_snow_sampled.load(std::memory_order_relaxed);
}
#endif

#ifdef PYWEL_REGIONAL_SNOW
std::uint64_t nas_snow_texture_hint() noexcept
{
    const auto manual = manual_texture_hint.load(std::memory_order_relaxed);
    if (manual) return manual;
    return snow_texture_hint.load(std::memory_order_relaxed);
}

std::span<const std::uint32_t> nas_snow_stock_grid() noexcept
{
    const auto* catalog = published_climate_catalog();
    return catalog ? catalog->stock_climate_grid() : std::span<const std::uint32_t>{};
}

std::optional<SeasonalGroundSnow> nearby_seasonal_ground() noexcept
{
    const auto revision = calendar_profile_saves().revision();
    TimedFieldDay frame{};
    std::optional<SeasonalGroundSnow> result;
    {
        const std::unique_lock lock(field_day_mutex, std::try_to_lock);
        if (!lock || !field_day) return {};
        result = field_snow.nearby_ground(revision, GetTickCount64());
        if (!result) return {};
        frame = *field_day;
    }
    return current_field(frame)
        && revision == calendar_profile_saves().revision() ? result : std::nullopt;
}

#ifdef PYWEL_TERRAIN_ROUTE
std::optional<NasSnowTextureRows> copy_requested_nas_rows(std::uint64_t resource) noexcept {
    const std::unique_lock lock(field_day_mutex,std::try_to_lock);
    if(!lock || !requested_rows || requested_rows->stamp.texture.resource!=resource ||
       requested_rows->stamp.revision!=calendar_profile_saves().revision()) return {};
    return requested_rows;
}
#endif
bool nas_snow_texture_is_current(const NasSnowTextureStamp& stamp) noexcept
{
    const auto revision = calendar_profile_saves().revision();
    if (!stamp.texture.resource || revision != stamp.revision) return false;
    if (stamp.cover != NasTerrainCover::regional) {
        const std::unique_lock lock(field_day_mutex, std::try_to_lock);
        if (!lock || !manual_field || native_build != AlmanacGameBuild::steam_27031466
            || stamp.field != manual_field->field.route || stamp.field_index != manual_field->field.index)
            return false;
        if (stamp.registration && (!field_day || !stamp.matches(stamp.texture, field_day->day, revision)
            || !field_snow.owns_texture_rows(stamp) || !current_field(*field_day))) return false;
        const auto cover = requested_terrain_cover(revision);
        return cover && (*cover == stamp.cover || (*cover == NasTerrainCover::regional
                && manual_winter_prepared && stamp.cover == NasTerrainCover::fixed_stock))
            && read_resident_climate_texture(native_build, image_base, read_process_bytes, nullptr) == stamp.texture
            && stamp.grid_is_current(native_build, image_base, read_process_bytes, nullptr)
            && current_manual_field(*manual_field)
            && calendar_profile_saves().revision() == revision;
    }
    TimedFieldDay field{};
    {
        const std::unique_lock lock(field_day_mutex, std::try_to_lock);
        if (!lock || !field_day || !field_snow.owns_texture_rows(stamp)) return false;
        field = *field_day;
    }
    const auto current = read_resident_climate_texture(
        native_build, image_base, read_process_bytes, nullptr);
    if (!current || !stamp.matches(*current, field.day, revision)
        || !current_field(field)
        || !stamp.grid_is_current(native_build, image_base, read_process_bytes, nullptr)) return false;
    // Clock updates may publish new rows while those native owners are checked.
    const std::unique_lock lock(field_day_mutex, std::try_to_lock);
    return lock && field_day && field_snow.owns_texture_rows(stamp)
        && calendar_profile_saves().revision() == revision;
}

std::optional<NasSnowTextureRows> copy_nas_snow_texture_rows(std::uint64_t owned_resource) noexcept
{
    if (!owned_resource || installation.load(std::memory_order_acquire) != NativeSeasonInstallation::fixed_and_automatic)
        return {};
    const auto* catalog = published_climate_catalog();
    if (!catalog) return {};
    const auto revision = calendar_profile_saves().revision();
    const std::unique_lock lock(field_day_mutex, std::try_to_lock);
    if (!lock) return {};
    const auto stock = catalog->stock_climate_grid();
    const bool live_fixed = native_build == AlmanacGameBuild::steam_27031466;
    const auto cover = live_fixed ? requested_terrain_cover(revision)
                                 : std::optional{NasTerrainCover::regional};
    if (!cover) return {};
    auto regional = field_day ? field_snow.texture_rows(owned_resource, revision, GetTickCount64(), stock,
        native_build, image_base, read_process_bytes, nullptr) : std::nullopt;
    if (regional && !current_field(*field_day)) regional.reset();
    if (revision != calendar_profile_saves().revision()) return {};
    if (*cover == NasTerrainCover::regional && regional) {
        // Returning to the regional model must clear any fixed cells it
        // doesn't cover, while preserving the pack already tracked there.
        if (live_fixed && manual_winter_prepared)
            fill_nas_fixed_snow_rows(*regional, stock, NasTerrainCover::regional);
        return regional;
    }
    if (!live_fixed || (*cover == NasTerrainCover::regional && !manual_winter_prepared) || !manual_field
        || !current_manual_field(*manual_field)) return {};
    auto rows = read_nas_fixed_snow_rows(owned_resource, manual_field->field, revision, stock,
        *cover == NasTerrainCover::regional ? NasTerrainCover::fixed_stock : *cover,
        image_base, read_process_bytes, nullptr);
    if (!rows || revision != calendar_profile_saves().revision()) return {};
    if (regional && regional->stamp.texture == rows->stamp.texture
        && regional->stamp.field == rows->stamp.field && regional->stamp.field_index == rows->stamp.field_index
        && regional->stamp.climate_map == rows->stamp.climate_map
        && regional->stamp.climate_words == rows->stamp.climate_words) {
        // Preserve regional cover outside the small manual Nas rectangle.
        const auto extra = regional->covered & ~rows->covered;
        for (std::size_t i = 0; i < rows->rgba.size(); ++i) {
            if (extra[i]) rows->rgba[i] = regional->rgba[i];
        }
        if (extra.any()) {
            rows->covered |= extra;
            rows->stamp.registration = regional->stamp.registration;
            rows->stamp.terrain_revision = regional->stamp.terrain_revision;
        }
    }
    if (rows->stamp.cover == NasTerrainCover::fixed_winter) manual_winter_prepared = true;
    record_nas_resident_witness(NasResidentWitness::manual_snow_rows);
    return rows;
}
#endif

NativeSeasonInstallation install_native_season_sampler(
    AlmanacGameBuild build, const std::optional<CalendarSettings>& startup) noexcept
{
    using Installed = NativeSeasonInstallation;
    const bool patch_206 = build == AlmanacGameBuild::steam_27031466;
    if ((!patch_206 && build != AlmanacGameBuild::steam_26776744) || original_sampler.load(std::memory_order_acquire)) {
        return Installed::unavailable;
    }
    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto match_sampler = patch_206 ? matches_steam_27031466_climate_sampler : matches_steam_26776744_climate_sampler;
    if (!match_sampler(image, read_process_bytes, nullptr)) {
        return Installed::unavailable;
    }
#ifndef PYWEL_FIXED_SEASONS_ONLY
    const auto match_clock = patch_206 ? matches_steam_27031466_registered_clock : matches_steam_26776744_registered_clock;
    const bool clock_matches = match_clock(image, read_process_bytes, nullptr);
    if (patch_206 && !clock_matches) return Installed::unavailable;
#else
    if (patch_206) return Installed::unavailable;
#endif
    const auto init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
        return Installed::unavailable;
    }

    image_base = image;
    native_build = build;
    startup_settings = startup;
    const auto sampler = patch_206 ? steam_27031466_climate_sampler : steam_26776744_climate_sampler;
    const auto sampler_entry = reinterpret_cast<void*>(image + sampler);
    if (!install_hook(sampler_entry, reinterpret_cast<void*>(sample_season), original_sampler)) {
        return Installed::unavailable;
    }
#ifdef PYWEL_FIXED_SEASONS_ONLY
    constexpr bool clock = false;
#else
    const auto producer = patch_206 ? steam_27031466_field_clock_producer : steam_26776744_field_clock_producer;
    const bool clock = clock_matches
        && install_hook(reinterpret_cast<void*>(image + producer),
                        reinterpret_cast<void*>(PywelFieldClockProducer), original_clock_producer);
#endif
    if (patch_206 && !clock) {
        MH_DisableHook(sampler_entry);
        return Installed::unavailable;
    }
#ifdef PYWEL_TERRAIN_ROUTE
    if (patch_206 && clock) install_terrain_observers(image);
#endif
    const auto result = clock ? Installed::fixed_and_automatic : Installed::fixed;
    installation.store(result, std::memory_order_release);
#ifdef PYWEL_SEASONAL_PRECIPITATION
    if (clock) install_seasonal_precipitation(image);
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

const char* native_field_clock_status() noexcept
{
    constexpr std::array before{
        "Field clock before: input",
        "Field clock before: owner route",
        "Field clock before: ordinary terminal phase",
        "Field clock before: selected field index",
        "Field clock before: active producer",
        "Field clock before: registry/thread ownership",
        "Field clock before: time record read",
        "Field clock before: registered time flag",
        "Field clock before: time record confirmation",
        "Field clock before: registry slot confirmation",
        "Field clock before: time decode",
        "Field clock before: owner confirmation",
        "Field clock before: producer confirmation",
        "Field clock before: ready",
    };
    constexpr std::array after{
        "Field clock after: input",
        "Field clock after: owner route",
        "Field clock after: ordinary terminal phase",
        "Field clock after: selected field index",
        "Field clock after: active producer",
        "Field clock after: registry/thread ownership",
        "Field clock after: time record read",
        "Field clock after: registered time flag",
        "Field clock after: time record confirmation",
        "Field clock after: registry slot confirmation",
        "Field clock after: time decode",
        "Field clock after: owner confirmation",
        "Field clock after: producer confirmation",
        "Field clock after: ready",
    };
    const auto trace = field_clock_trace.load(std::memory_order_relaxed);
    if (trace < before.size()) return before[trace];
    if (trace >= 32 && trace - 32 < after.size()) return after[trace - 32];
    switch (trace) {
    case 0x100: return "Field clock: outer return slot unreadable";
    case 0x101: return "Field clock: outer caller return did not match";
    case 0x102: return "Field clock: admitted route has a different producer";
    case 0x103: return "Field clock: owner/index/registration changed across producer update";
    case 0x104: return "Field clock: registered owner and time stable across producer update";
    default: return "Field clock: no qualified producer observation yet";
    }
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
#ifdef PYWEL_REGIONAL_SNOW
    const auto terrain = current_nas_snow_copy();
    if (terrain && terrain->revision == selection.revision) {
        return {Status::terrain_copy_recorded, selection.day, selection.reading->season};
    }
    if (native_build == AlmanacGameBuild::steam_27031466 && selection.settings
        && fixed_terrain_cover(selection.settings->fixed_season) != NasTerrainCover::regional)
        return {Status::waiting_for_terrain, 0, selection.reading->season};
#endif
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
