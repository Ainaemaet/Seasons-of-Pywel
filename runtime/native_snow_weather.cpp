#include "native_snow_weather.hpp"
#include "native_season_sampler.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <type_traits>

namespace pywel {
namespace {

struct Reader {
    NativeRangeReader read;
    void* context;

    template<class T>
    bool copy(std::uint64_t base, std::uint64_t offset, T& out) const noexcept {
        static_assert(std::is_trivially_copyable_v<T>);
        if (!read || !base || base > std::numeric_limits<std::uint64_t>::max() - offset - sizeof(out)) return false;
        std::span bytes(reinterpret_cast<std::uint8_t*>(&out), sizeof(out));
        return read(context, base + offset, bytes) == bytes.size();
    }
};

struct WeatherFrame : ActiveWeatherLayer {
    std::uint64_t clock{}, atmosphere{};
    std::uint8_t direct{};
    std::array<float, 2> snow_rain{};
    float altitude{}, cloud_height{};
    std::uint64_t map{}, words{};
    std::size_t cell{};
    std::array<float, 2> xz{};
    bool operator==(const WeatherFrame&) const = default;
};

// Rain effects include the component's separately called light-rain helper.
// The route ends at the normal game query. Other consumers use the stock value.
struct EffectQuery {
    std::uint32_t return_rva;
    PrecipitationChannel channel;
};
constexpr std::array effect_queries{
    EffectQuery{steam_26776744_weather_rain_start, PrecipitationChannel::rain},
    EffectQuery{0xe9df49, PrecipitationChannel::rain},
    EffectQuery{0xe9df9b, PrecipitationChannel::rain},
    EffectQuery{0xe9e219, PrecipitationChannel::rain},
    EffectQuery{steam_26776744_weather_rain_end, PrecipitationChannel::rain},
    EffectQuery{0xe9e0c4, PrecipitationChannel::snow},
    EffectQuery{0xe9e158, PrecipitationChannel::snow},
};

// South-first depth caps for the Nas, Hernand Castle, Greymane Camp and Fort Anvil terrain.
// 255 preserves stock terrain in cells outside the qualified footprints.
// Mask SHA-256 7d31b3cc8a8315598656ad8276df28bb36ad0a6c2b740408064b9536e05537dd.
using TerrainRows = NasSnowTextureRows;
constexpr std::array<std::uint8_t, TerrainRows::cells> depth_caps{
    255, 255, 255, 255, 255, 255, 255, 255,  50,  50,  50,  50,  50,  25,   0,   0,   0,
    255, 255, 255,  25,  25,  25,  25,  25,  25,  25,  25,  25,  25,  25,   0,   0,   0,
    255, 255, 255,  25,   0,   0,   0,   0,   0,   0,   0,   0,  25,  25,   0,   0,   0,
    255, 255, 255,  25,   0,   0,   0,   0,   0,   0,   0,   0,  25,  25,  25,  25,  25,
    255, 255, 255,  25,   0,   0,   0,   0,   0,   0,   0,   0,  25,  50,  50,  50,  25,
    255, 255, 255,  25,   0,   0,   0,   0,   0,   0,   0,   0,  25,  50,  50,  50,  50,
     50,  50,  50,  25,   0,   0,   0,   0,   0,   0,   0,   0,  25,  25,  25,  25,  25,
     25,  25,  25,  25,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
     25,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
     25,   0,   0,   0,  25,  25,  25,  25,  25,  25,  25,   0,   0,   0,   0,   0,   0,
     25,   0,   0,   0,   0,   0,   0,   0,  25,  50,  25,   0,   0,   0,   0,   0,   0,
     25,  25,  25,  25,   0,   0,   0,   0,  25,  50,  25,   0,   0,   0,   0,   0,   0,
     50,  50,  50,  25,   0,   0,   0,   0,  25,  50,  25,  25,  25,  25,  25,  25,  25,
     75,  75,  50,  25,  25,  25,  25,  25,  25,  50,  50,  50, 255, 255, 255, 255, 255,
    100,  75,  50,  50,  50,  50,  50,  50,  50,  50,  75,  75, 255, 255, 255, 255, 255,
    100,  75,  75,  75,  75,  75,  75,  75,  75,  75,  75,  75, 255, 255, 255, 255, 255,
    100, 100, 100, 100,  75,  50,  50,  50,  50,  50,  50,  50, 255, 255, 255, 255, 255,
};

std::optional<std::size_t> snow_patch_cell(std::size_t cell) noexcept {
    const auto row = cell / climate_side, col = cell % climate_side;
    if (row < TerrainRows::south || row >= TerrainRows::south + TerrainRows::side
        || col < TerrainRows::left || col >= TerrainRows::left + TerrainRows::side) return {};
    const auto local = (row - TerrainRows::south) * TerrainRows::side + col - TerrainRows::left;
    if (depth_caps[local] > 100) return {};
    return local;
}

float local_seasonal_high(std::uint32_t word, std::size_t cell, const SeasonReading& season) noexcept {
    const std::array center{(static_cast<float>(cell % climate_side) - 255.5f) * 80.0f,
                            (static_cast<float>(cell / climate_side) - 255.5f) * 80.0f};
    float high = (static_cast<float>(word >> 24) / 255.0f * 2 - 1) * 50;
    return apply_season_to_day_high(high, season, center) ? high : std::numeric_limits<float>::quiet_NaN();
}

float winter_blanket(const SeasonReading& season, std::uint16_t elevation) noexcept {
    if (season.season != Season::winter) return 0;
    if (!season.day) return 1;
    const auto& day = *season.day;
    const auto window = std::min({7u, day.changeover_days, day.length / 2});
    const float cover = std::max(0.3f, season.changeover);
    if (!window) return cover;
    const unsigned edge = std::min(day.number, day.length - day.number);
    if (edge >= window) return cover;
    const float line = 1300.0f * (1.0f - static_cast<float>(edge) / window);
    return cover * std::clamp((elevation - line + 100.0f) / 200.0f, 0.0f, 1.0f);
}

std::optional<WeatherFrame> copy_weather(const Reader& reader, std::uint64_t image, bool locate) noexcept {
    const auto world = read_steam_26776744_weather_layer(image, reader.read, reader.context);
    if (!world) return {};
    WeatherFrame f{*world};
    std::uint8_t retiring{};
    if (!reader.copy(f.manager, 0x31, f.direct) || !reader.copy(f.weather, 0x16c, f.snow_rain)) return {};
    if ((locate || !f.direct) && !reader.copy(f.manager, 0x100, f.clock)) return {};
    if (locate) {
        std::uint8_t enabled{};
        std::array<float, 3> position{};
        WorldClimateGridLayout grid{};
        if (!reader.copy(f.weather, 0x128, enabled) || !enabled
            || !reader.copy(f.manager, 0xd8, f.map)
            || !is_steam_26776744_world_climate_grid(image, f.map, reader.read, reader.context, &grid)
            || grid.spacing_x != 80.0f || grid.spacing_z != 80.0f
            || !reader.copy(f.clock, 0xc8, position) || !std::isfinite(position[1])) return {};
        const auto cell = climate_cell_at(position[0], position[2]);
        if (!cell) return {};
        f.cell = *cell;
        f.xz = {position[0], position[2]};
        f.words = grid.words;
        if (!f.direct) f.altitude = position[1];
    } else if (!f.direct && !reader.copy(f.clock, 0xcc, f.altitude)) return {};
    if (!f.direct && (!reader.copy(f.layers, 0x28, f.atmosphere) || !reader.copy(f.atmosphere, 0x15, retiring) || retiring
        || !reader.copy(f.atmosphere, 0xbc, f.cloud_height))) return {};
    return f;
}

std::optional<WeatherFrame> stable_weather(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context, bool locate) noexcept {
    if (build != AlmanacGameBuild::steam_26776744 || !image || image > UINT64_MAX - 0x71662e8) return {};
    const Reader reader{read, context};
    // The effect component resolves both getters through this root method.
    std::uint64_t core_getter{};
    if (!reader.copy(image, 0x61a2a88, core_getter) || core_getter != image + 0x7d8060) return {};
    const auto f = copy_weather(reader, image, locate);
    if (!f || f != copy_weather(reader, image, locate) || !std::isfinite(f->altitude) || !std::isfinite(f->cloud_height)
        || !std::isfinite(f->snow_rain[0]) || !std::isfinite(f->snow_rain[1])) return {};
    return f;
}

LocalPrecipitation precipitation(const WeatherFrame& f) noexcept {
    // The two native getters use the same 50-unit fade above the cloud height.
    const float scale = f.direct ? 1.0f : 1.0f - std::clamp((f.altitude - f.cloud_height) / 50.0f, 0.0f, 1.0f);
    return {std::clamp(f.snow_rain[1] * scale, 0.0f, 1.0f),
            std::clamp(f.snow_rain[0] * scale, 0.0f, 1.0f)};
}

std::optional<LocalPrecipitation> convert_rain_to_snow(
    LocalPrecipitation source, float native_high, float seasonal_high) noexcept {
    if (!(native_high > 0 && seasonal_high <= 0 && source.rain > 0)) return {};
    // Use the stronger of the stock channels to avoid doubling a storm.
    return LocalPrecipitation{0, std::max(source.rain, source.snow)};
}

struct WindInput {
    float authored, boost, fallback;
    bool operator==(const WindInput&) const = default;

    float speed(float multiplier) const noexcept {
        return std::max(std::clamp(authored*multiplier+boost, 0.0f, 60.0f), fallback);
    }
};

std::optional<WindInput> read_wind(const Reader& reader, std::uint64_t image, const WeatherFrame& frame,
                                 bool regional) noexcept {
    const auto read = [&]() -> std::optional<WindInput> {
        std::uint64_t table{};
        float fallback_scale = 0;
        std::array<std::uint8_t,0x78> values{};
        if (!reader.copy(frame.weather, 0, table) || table != image + 0x61378d0
            || !reader.copy(frame.weather, 0x138, values)
            || (regional && !reader.copy(frame.manager, 0x100218, fallback_scale))) return {};
        const float wind = native_bytes::value_at<float>(values,0);
        const float boost = native_bytes::value_at<float>(values,0x74);
        const float fallback = regional ? native_bytes::value_at<float>(values,0x24)*fallback_scale : 0;
        if (!(wind >= 0 && wind <= 60) || !std::isfinite(boost) || !std::isfinite(fallback)) return {};
        return WindInput{wind,boost,fallback};
    };
    const auto input = read();
    return input && input == read() && copy_weather(reader, image, true) == frame ? input : std::nullopt;
}

std::optional<StormFog> storm_fog(const Reader& reader, const WeatherFrame& frame, float wind) noexcept {
    // This density occurs in the stock non-boss WeatherCloudiness preset.
    constexpr float overcast_density = 0.007f;
    float density{}, confirm{};
    if (!reader.copy(frame.atmosphere, 0x9c, density) || !(density >= 0 && density < overcast_density)
        || !reader.copy(frame.atmosphere, 0x9c, confirm) || confirm != density) return {};
    const float weight = std::clamp((wind-20.0f)/30.0f, 0.0f, 1.0f);
    return StormFog{frame.layers+0x28, frame.atmosphere, density, std::lerp(density, overcast_density, weight)};
}

} // namespace

bool matches_steam_26776744_weather_effects(std::uint64_t image, NativeRangeReader read, void* context) noexcept {
    const Reader reader{read, context};
    constexpr std::array<std::uint8_t,17> update_entry{
        0x40,0x53,0x48,0x81,0xec,0xc0,0,0,0,0xc5,0xf2,0x58,0x81,0xc8,0,0,0};
    constexpr std::array<std::uint8_t,8> helper_call{0x48,0x8b,0xcb,0xe8,0x0f,0x04,0,0};
    constexpr std::array<std::uint8_t,7> manager_load{0x48,0x8b,0x88,0x70,0x0f,0,0};
    constexpr std::array<std::uint8_t,26> getter_entry{
        0x48,0x8b,0x51,0x60,0x4c,0x8b,0xd1,0x48,0x85,0xd2,0xb9,0x48,0,0,0,0x48,0x8d,0x42,0x20,
        0x48,0x0f,0x44,0xc1,0x41,0x80,0x7a};
    const auto matches = [&](std::uint32_t rva, auto expected) {
        auto observed = expected;
        return reader.copy(image, rva, observed) && observed == expected;
    };
    if (!matches(0xe9dd50, update_entry) || !matches(0xe9e2b9, helper_call)
        || !matches(steam_26776744_rain_amount, getter_entry) || !matches(steam_26776744_snow_amount, getter_entry))
        return false;
    return std::ranges::all_of(effect_queries, [&](const EffectQuery& query) {
        std::array<std::uint8_t,5> call{};
        const auto target = query.channel == PrecipitationChannel::rain
            ? steam_26776744_rain_amount : steam_26776744_snow_amount;
        return matches(query.return_rva-12, manager_load) && reader.copy(image, query.return_rva-5, call)
            && call[0] == 0xe8 && native_bytes::value_at<std::int32_t>(call,1)
                == static_cast<std::int32_t>(target-query.return_rva);
    });
}

bool is_weather_effect_query(std::uint64_t image, std::uint64_t caller, PrecipitationChannel channel) noexcept {
    if (caller < image) return false;
    return std::ranges::any_of(effect_queries, [&](const EffectQuery& query) {
        return query.channel == channel && query.return_rva == caller-image;
    });
}

bool matches_steam_26776744_heavy_snow_wind(std::uint64_t image, NativeRangeReader read, void* context) noexcept {
    const Reader reader{read, context};
    constexpr std::array<std::uint8_t,23> wind_entry{
        0x48,0x8b,0x41,0x60,0x41,0xb8,0x48,0,0,0,0x48,0x85,0xc0,0x41,0xb9,0x60,0x01,0,0,0x48,0x8d,0x50,0x20};
    constexpr std::array<std::uint8_t,26> wind_inputs{
        0x49,0x8d,0x90,0xac,0x01,0,0,0x48,0x0f,0x44,0xd0,0x49,0x8d,0x80,0x38,0x01,0,0,0x49,0x0f,0x44,0xc1,
        0x80,0x79,0x31,0};
    constexpr std::array<std::uint8_t,12> snow_consumer{
        0x48,0x8b,0x88,0x70,0x0f,0,0,0xe8,0x9b,0x91,0x2a,0x03};
    constexpr std::array<std::uint8_t,40> ambient_fallback{
        0xc5,0xfa,0x5f,0xd1,0x4d,0x85,0xc0,0x49,0x8d,0x80,0x5c,0x01,0,0,0xba,0x84,0x01,0,0,0x48,0x0f,0x44,0xc2,
        0xc5,0xfa,0x10,0,0xc5,0xfa,0x59,0x89,0x18,0x02,0x10,0,0xc5,0xea,0x5f,0xc1,0xc3};
    const auto matches = [&](std::uint32_t rva, auto expected) {
        auto observed = expected;
        return reader.copy(image, rva, observed) && observed == expected;
    };
    return matches(steam_26776744_weather_effect_wind, wind_entry)
        && matches(0x4147336, wind_inputs) && matches(0x414736b, ambient_fallback)
        && matches(steam_26776744_heavy_snow_wind_return-12, snow_consumer)
        && matches(0x61c4340, 60.0f) && matches(0x61c42a8, 20.0f) && matches(0x61c42e8, 30.0f);
}

bool matches_steam_26776744_render_weather(std::uint64_t image, NativeRangeReader read, void* context) noexcept {
    const Reader reader{read, context};
    // Rain and wind occupy the first two floats of one render weather record.
    constexpr std::array<std::uint8_t,22> record_inputs{
        0xe8,0xf0,0x6a,0,0,0x48,0x8b,0xcf,0xc5,0xfa,0x11,0x03,0xe8,0x44,0x6c,0,0,0xc5,0xfa,0x11,0x43,0x04};
    constexpr std::array<std::uint8_t,4> local_record{0x4c,0x8d,0x45,0xd0};
    constexpr std::array<std::uint8_t,5> record_call{0xe8,0x3c,0xf3,0xff,0xff};
    constexpr std::array<std::uint8_t,5> record_load{0xc5,0xfc,0x10,0x45,0xd0};
    constexpr std::array<std::uint8_t,17> record_publish{
        0x48,0x8b,0x83,0x20,0x02,0x10,0,0x89,0x4d,0xc0,0x48,0x8b,0x08,0xc5,0xfc,0x11,0x01};
    const auto matches = [&](std::uint32_t rva, auto expected) {
        auto observed = expected;
        return reader.copy(image, rva, observed) && observed == expected;
    };
    return matches(steam_26776744_render_rain_return-5, record_inputs)
        && matches(0x4141327, local_record) && matches(0x414135f, record_call)
        && matches(0x41417e3, record_load) && matches(0x414181f, record_publish);
}

bool matches_steam_26776744_storm_fog(std::uint64_t image, NativeRangeReader read, void* context) noexcept {
    const Reader reader{read, context};
    constexpr std::array<std::uint8_t,16> record_entry{
        0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83,0xec,0x20,0x48,0x8b,0x01,0x48,0x8b,0xd9};
    constexpr std::array<std::uint8_t,5> record_call{0xe8,0xec,0xf5,0xff,0xff};
    constexpr std::array<std::uint8_t,7> fog_input{0x48,0x8d,0x88,0x9c,0,0,0};
    constexpr std::array<std::uint8_t,5> fog_output{0x8b,0x01,0x89,0x47,0x5c};
    const auto matches = [&](std::uint32_t rva, auto expected) {
        auto observed = expected;
        return reader.copy(image, rva, observed) && observed == expected;
    };
    return matches(steam_26776744_atmosphere_record, record_entry)
        && matches(steam_26776744_atmosphere_return-5, record_call)
        && matches(0x4140c02, fog_input) && matches(0x4140c15, fog_output);
}

std::optional<float> storm_fog_density(const StormFog& fog, std::uint64_t slot, float native_density,
    NativeRangeReader read, void* context) noexcept {
    if (slot != fog.atmosphere_slot || native_density != fog.stock) return {};
    const Reader reader{read, context};
    std::uint64_t atmosphere{};
    std::uint8_t retiring{};
    if (!reader.copy(slot, 0, atmosphere) || atmosphere != fog.atmosphere
        || !reader.copy(atmosphere, 0x15, retiring) || retiring) return {};
    return fog.density;
}

unsigned local_wind_percent(const RegionalWind& wind, std::uint8_t membership) noexcept {
    unsigned percent = 100;
    const auto apply = [&](WindRegion region) {
        if (const auto override = wind[static_cast<std::size_t>(region)]; override && *override <= max_wind_percent)
            percent = *override;
    };
    apply(WindRegion::everywhere);
    const auto province = membership & 7u;
    if (province > static_cast<unsigned>(WindRegion::crimson_desert) || (membership & 0xc0u)) return percent;
    if (province) apply(static_cast<WindRegion>(province));
    if (membership & 8u) apply(WindRegion::mountains);
    if (membership & 16u) apply(WindRegion::desert);
    if (membership & 32u) apply(WindRegion::settlements);
    return percent;
}

std::optional<float> particle_wind(const ParticleWeather& weather, float native_wind, bool storm) noexcept {
    float steady = native_wind;
    if (weather.regional_wind) {
        if (std::abs(native_wind-weather.regional_wind->stock) > 0.001f || !std::isfinite(native_wind))
            return {};
        steady = weather.regional_wind->regional;
    }
    return storm && weather.heavy_snow_wind ? std::max(steady,*weather.heavy_snow_wind) : steady;
}

std::optional<ParticleWeather> read_seasonal_particle_weather(AlmanacGameBuild build,
    std::uint64_t image, NativeRangeReader read, void* context, std::span<const std::uint32_t> stock,
    const SeasonReading& season, const RegionalWind& wind_settings, std::span<const std::uint8_t> regions) noexcept {
    if (stock.size() != climate_texels) return {};
    const auto f = stable_weather(build, image, read, context, true);
    if (!f || f->direct) return {};
    auto high = sample_climate_day_high(stock, f->xz[0], f->xz[1]);
    if (!high) return {};
    const float native_high = *high;
    if (!apply_season_to_day_high(*high, season, f->xz)) return {};
    const auto source = precipitation(*f);
    const auto replacement = convert_rain_to_snow(source, native_high, *high);
    const auto amounts = replacement.value_or(source);
    const Reader reader{read, context};
    const auto percent = local_wind_percent(wind_settings, regions.size() == climate_texels ? regions[f->cell] : 0);
    const bool strong_snow = *high <= 0 && amounts.snow >= 0.85f;
    const auto climate_wind = (strong_snow || percent != 100) ? read_wind(reader,image,*f,percent != 100) : std::nullopt;
    std::optional<float> wind;
    std::optional<WindProjection> regional;
    if (climate_wind) {
        const float multiplier = static_cast<float>(percent) / 100;
        const float scaled = climate_wind->speed(multiplier);
        if (percent != 100) regional = WindProjection{climate_wind->speed(1), scaled};
        const float storm_speed = climate_wind->speed(2*multiplier);
        if (strong_snow && storm_speed > scaled && storm_speed > 20) wind = storm_speed;
    }
    if (!replacement && !wind && !regional) return {};
    return ParticleWeather{f->manager, replacement,
        wind, wind ? storm_fog(reader, *f, *wind) : std::nullopt, regional};
}

std::optional<LocalPrecipitation> read_local_precipitation(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) noexcept {
    const auto f = stable_weather(build, image, read, context, false);
    return f ? std::optional{precipitation(*f)} : std::nullopt;
}

std::optional<LocalSnowReading> read_local_snow_weather(AlmanacGameBuild build, std::uint64_t image,
    NativeRangeReader read, void* context, std::span<const float> local_highs) noexcept {
    if (local_highs.size() != climate_texels) return {};
    const auto f = stable_weather(build, image, read, context, true);
    if (!f) return {};
    const float high = local_highs[f->cell];
    if (!(high >= -50 && high <= 50)) return {};
    const auto amounts = precipitation(*f);
    return LocalSnowReading{f->cell, high, std::max(amounts.rain, amounts.snow), f->clock, f->map, f->words, f->weather};
}

std::optional<SnowRenderTemperatures> read_snow_render_temperatures(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) noexcept {
    if (build != AlmanacGameBuild::steam_26776744) return {};
    const Reader reader{read, context};
    auto capture = [&]() -> std::optional<SnowRenderTemperatures> {
        std::array<std::uint8_t, 0xf4> words{};
        if (!reader.copy(image, 0x7245698, words)) return {};
        using native_bytes::value_at;
        return SnowRenderTemperatures{value_at<float>(words, 0), value_at<float>(words, 0x50),
                                      value_at<float>(words, 0xa0), value_at<float>(words, 0xf0)};
    };
    const auto t = capture();
    return t && t->valid() && t == capture() ? t : std::nullopt;
}

void FieldSnowSession::clear() noexcept {
    position_.reset();
    camera_xz_.reset();
    weather_.reset();
    field_.reset();
    sample_time_.reset();
    history_.reset();
    ordinal_ = 0;
    observed_.reset();
    ground_valid_.reset();
    blanket_.reset();
    // Keep the terrain restoration footprint across resets. A replacement
    // field can reuse the texture without uploading the original pixels again.
    display_map_ = display_words_ = 0;
}

bool FieldSnowSession::update(const RegisteredFieldDay& field, std::uint64_t wall_ms, std::uint64_t revision,
    const std::optional<SeasonReading>& season, std::span<const std::uint32_t> stock,
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context, SnowPace pace,
    std::span<const std::uint16_t> elevations, bool seasonal_precipitation) {
    if (field_ && (field_->route != field.route || field_->field_index != field.field_index
        || field_->registration != field.registration || wall_ms - last_frame_ms_ > 500
        || field.day < field_->day
        || (field.day == field_->day && field.millisecond_of_day < field_->millisecond_of_day))) clear();
    if (!field_) ++generation_;
    const auto time = FieldClockInstant::from_registered(field, generation_);
    if (!time) { clear(); return true; }
    field_ = field;
    last_frame_ms_ = wall_ms;
    // Field identity is checked every frame. Sample the local weather at most
    // four times per wall second unless the saved calendar has just changed.
    if (sample_time_ && wall_ms - last_sample_ms_ < 250 && revision_ == revision) return false;
    std::optional<LocalSnowReading> observation;
    position_.reset();
    camera_xz_.reset();
    weather_.reset();
    ground_valid_.reset();
    display_map_ = display_words_ = 0;
    std::optional<WeatherFrame> f;
    if (season && stock.size() == climate_texels) {
        f = stable_weather(build, image, read, context, true);
        if (f) {
            const auto native_high = sample_climate_day_high(stock, f->xz[0], f->xz[1]);
            auto high = native_high;
            if (high && apply_season_to_day_high(*high, *season, f->xz)) {
                const auto local = precipitation(*f);
                const auto projected = seasonal_precipitation && !f->direct
                    ? convert_rain_to_snow(local, *native_high, *high) : std::nullopt;
                weather_ = SeasonalFieldWeather{projected.value_or(local), *high, {}, projected.has_value()};
                weather_world_ = *f;
                observation = LocalSnowReading{f->cell, *high, std::max(local.rain, local.snow),
                    f->clock, f->map, f->words, f->weather, snow_patch_cell(f->cell).has_value()};
            }
        }
    }
    if (revision_ != revision) ++ordinal_; // Never attribute old weather to a newly selected season.
    revision_ = revision;
    const bool terrain_known = elevations.size() == climate_texels;
    const bool local_snow = observation && observation->accumulate_here;
    if (!history_ && f && (local_snow || restoration_footprint_.any() || (terrain_known && season->season == Season::winter)))
        history_ = RegionalSnow::start(*time, 0);
    const auto regional_high = [&](std::size_t cell) { return local_seasonal_high(stock[cell], cell, *season); };
    if (history_ && history_->observe_local(*time, ++ordinal_, observation, pace, regional_high) && f && season
        && std::isfinite(season->temperature_shift_c)) {
        if (local_snow) observed_.set(*snow_patch_cell(observation->cell));
        if (const auto thresholds = read_snow_render_temperatures(build, image, read, context)) {
            blanket_.reset();
            for (std::size_t i = 0; i < display_.size(); ++i) {
                if (depth_caps[i] > 100) continue;
                const auto cell = (TerrainRows::south + i / TerrainRows::side) * climate_side
                    + TerrainRows::left + i % TerrainRows::side;
                const float baseline = terrain_known ? winter_blanket(*season, elevations[cell]) : 0;
                if (baseline > 0) {
                    blanket_.set(i);
                    restoration_footprint_.set(i);
                }
                if (!observed_[i] && !restoration_footprint_[i]) continue;
                auto layers = regional_snow_cover(history_->layers()[cell], RegionClimate::temperate,
                    season->season == Season::winter, local_seasonal_high(stock[cell], cell, *season), depth_caps[i]);
                if (!layers) continue;
                // Baseline winter cover follows the calendar. Only actual snowfall feeds the weather history.
                layers->ground_cover = std::max(layers->ground_cover, baseline);
                ground_[i] = {static_cast<std::uint8_t>(layers->ground_cover * 255 + 0.5f),
                              static_cast<std::uint8_t>(layers->depth * 255 + 0.5f)};
                ground_valid_.set(i, observed_[i] || blanket_[i]);
                const auto stock_red = static_cast<std::uint8_t>(stock[cell] >> 24);
                display_[i] = snow_display_channel(stock_red, *layers, *thresholds);
                if (display_[i] != stock_red) restoration_footprint_.set(i);
            }
            display_map_ = f->map;
            display_words_ = f->words;
            display_world_ = *f;
            if (local_snow) camera_xz_ = f->xz;
            if (local_snow && f->cell / climate_side >= 196 && f->cell / climate_side <= 204
                && f->cell % climate_side >= 125 && f->cell % climate_side <= 133)
                position_ = NasSnowPosition{*f,f->map,f->words,f->cell,f->xz,display_[*snow_patch_cell(f->cell)]};
        }
    }
    last_sample_ms_ = wall_ms;
    sample_time_ = time;
    return true;
}

std::optional<SeasonalGroundSnow> FieldSnowSession::ground_at(const ActiveWeatherLayer& world, std::uint64_t map,
    std::uint64_t words, std::uint64_t revision, std::uint64_t wall_ms, float x, float z) const noexcept {
    if (!map || map != display_map_ || !words || words != display_words_ || world != display_world_
        || revision != revision_ || wall_ms - last_sample_ms_ > 500) return {};
    const auto cell = climate_cell_at(x, z);
    if (!cell) return {};
    const auto local = snow_patch_cell(*cell);
    if (!local || !ground_valid_[*local]) return {};
    return ground_[*local];
}

std::optional<SeasonalGroundSnow> FieldSnowSession::nearby_ground(std::uint64_t revision,
    std::uint64_t wall_ms) const noexcept {
    if (!camera_xz_) return {};
    return ground_at(display_world_, display_map_, display_words_, revision, wall_ms, (*camera_xz_)[0], (*camera_xz_)[1]);
}

std::optional<SeasonalFieldWeather> FieldSnowSession::nearby_weather(const ActiveWeatherLayer& world,
    std::uint64_t revision, std::uint64_t wall_ms) const noexcept {
    if (!weather_ || world != weather_world_ || revision != revision_ || wall_ms - last_sample_ms_ > 500) return {};
    auto result = *weather_;
    result.ground = nearby_ground(revision, wall_ms);
    return result;
}

std::optional<float> FieldSnowSession::snow_sample(std::uint64_t map, std::uint64_t words, std::uint64_t revision,
    std::uint64_t wall_ms, std::span<const std::uint32_t> stock, float x, float z,
    float uncooled, float seasonal) const noexcept {
    if (!map || display_map_ != map || !words || display_words_ != words || revision != revision_
        || wall_ms - last_sample_ms_ > 500 || stock.size() != climate_texels
        || !std::isfinite(uncooled) || !std::isfinite(seasonal)) return {};
    const auto footprint = climate_sample_footprint(x, z);
    if (!footprint) return {};
    std::array<float,4> correction{};
    bool observed = false;
    for (std::size_t i = 0; i < correction.size(); ++i) {
        const auto cell = footprint->rows[i/2] + i%2;
        const auto local = snow_patch_cell(cell);
        if (local && (observed_[*local] || blanket_[*local])) {
            correction[i] = (static_cast<float>(display_[*local]) - static_cast<float>(stock[cell] >> 24)) * (100.0f / 255.0f);
            observed = true;
        } else {
            correction[i] = seasonal - uncooled;
        }
    }
    if (!observed) return {};
    return std::clamp(uncooled + footprint->interpolate(correction), -50.0f, 50.0f);
}

std::optional<NasSnowTextureRows> FieldSnowSession::texture_rows(std::uint64_t owned_resource, std::uint64_t revision,
    std::uint64_t wall_ms, std::span<const std::uint32_t> stock, AlmanacGameBuild build,
    std::uint64_t image, NativeRangeReader read, void* context) const noexcept {
    if (!owned_resource || !display_map_ || !display_words_ || revision != revision_
        || wall_ms - last_sample_ms_ > 500 || stock.size() != climate_texels
        || (observed_.none() && restoration_footprint_.none())) return {};
    const auto target = read_resident_climate_texture(build,image,read,context);
    if (!target || target->resource != owned_resource || target->world != display_world_) return {};
    const auto weather = stable_weather(build,image,read,context,true);
    if (!weather || target->world != *weather
        || weather->map != display_map_ || weather->words != display_words_) return {};
    NasSnowTextureRows rows{};
    for (std::size_t i = 0; i < rows.rgba.size(); ++i) {
        if (!observed_[i] && !restoration_footprint_[i]) continue;
        const auto col = i % rows.side;
        const auto output = (rows.side - 1 - i / rows.side) * rows.side + col;
        const auto file_row = rows.top + output / rows.side;
        const auto word = stock[(climate_side-1-file_row)*climate_side + rows.left + col];
        rows.covered.set(output);
        rows.rgba[output] = {display_[i], static_cast<std::uint8_t>(word>>16),
                             static_cast<std::uint8_t>(word>>8), static_cast<std::uint8_t>(word)};
    }
    return read_resident_climate_texture(build,image,read,context) == target ? std::optional{rows} : std::nullopt;
}

} // namespace pywel
