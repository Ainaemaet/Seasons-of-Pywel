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
    bool operator==(const WeatherFrame&) const = default;
};

constexpr PrecipitationEffectSites effects_26776744{
    0x41471b0, 0x4147260,
    {0xe9de21, 0xe9df49, 0xe9df9b, 0xe9e219, 0xe9e6ff},
    {0xe9e0c4, 0xe9e158},
};
constexpr PrecipitationEffectSites effects_27031466{
    0x42b5550, 0x42b5600,
    {0xefdcd1, 0xefddf9, 0xefde4b, 0xefe0c9, 0xefe5af},
    {0xefdf74, 0xefe008},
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

float winter_blanket(const SeasonReading& season, float day_high, std::uint16_t elevation) noexcept {
    if (!std::isfinite(day_high) || day_high >= 3.0f) return 0;
    // Graded dry cover follows the same near-freezing band as snowfall.
    const float cold_cover = std::clamp((3.0f - day_high) / 3.0f, 0.0f, 1.0f);
    if (!season.day || season.previous_season == season.season) return cold_cover;
    const auto& day = *season.day;
    const auto window = std::min({7u, day.changeover_days, day.length / 2});
    const float cover = cold_cover * std::max(0.3f, season.changeover);
    if (!window) return cover;
    const unsigned edge = std::min(day.number, day.length - day.number);
    if (edge >= window) return cover;
    const float line = 1300.0f * (1.0f - static_cast<float>(edge) / window);
    return cover * std::clamp((elevation - line + 100.0f) / 200.0f, 0.0f, 1.0f);
}

std::optional<WeatherFrame> copy_weather(
    const Reader& reader, AlmanacGameBuild build, std::uint64_t image, bool locate,
    std::array<float,2>* xz = nullptr) noexcept {
    const auto world = read_weather_layer(build, image, reader.read, reader.context);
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
            || !is_world_climate_grid(build, image, f.map, reader.read, reader.context, &grid)
            || grid.spacing_x != 80.0f || grid.spacing_z != 80.0f
            || !reader.copy(f.clock, 0xc8, position) || !std::isfinite(position[1])) return {};
        const auto cell = climate_cell_at(position[0], position[2]);
        if (!cell) return {};
        f.cell = *cell;
        if (xz) *xz = {position[0],position[2]};
        f.words = grid.words;
        if (!f.direct) f.altitude = position[1];
    } else if (!f.direct && !reader.copy(f.clock, 0xcc, f.altitude)) return {};
    if (!f.direct && (!reader.copy(f.layers, 0x28, f.atmosphere) || !reader.copy(f.atmosphere, 0x15, retiring) || retiring
        || !reader.copy(f.atmosphere, 0xbc, f.cloud_height))) return {};
    return f;
}

std::optional<WeatherFrame> stable_weather(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context, bool locate,
    std::array<float,2>* xz = nullptr) noexcept {
    const Reader reader{read, context};
    // The 2.06 reader verifies the method as part of its root lookup.
    if (build == AlmanacGameBuild::steam_26776744) {
        std::uint64_t core_getter{};
        if (!image || image > UINT64_MAX - 0x71662e8
            || !reader.copy(image, 0x61a2a88, core_getter) || core_getter != image + 0x7d8060) return {};
    }
    const auto f = copy_weather(reader, build, image, locate);
    if (!f || f != copy_weather(reader, build, image, locate, xz) || !std::isfinite(f->altitude) || !std::isfinite(f->cloud_height)
        || !std::isfinite(f->snow_rain[0]) || !std::isfinite(f->snow_rain[1])) return {};
    return f;
}

LocalPrecipitation precipitation(const WeatherFrame& f) noexcept {
    // The two native getters use the same 50-unit fade above the cloud height.
    const float scale = f.direct ? 1.0f : 1.0f - std::clamp((f.altitude - f.cloud_height) / 50.0f, 0.0f, 1.0f);
    return {std::clamp(f.snow_rain[1] * scale, 0.0f, 1.0f),
            std::clamp(f.snow_rain[0] * scale, 0.0f, 1.0f)};
}

} // namespace

const PrecipitationEffectSites* precipitation_effect_sites(AlmanacGameBuild build) noexcept
{
    if (build == AlmanacGameBuild::steam_26776744) return &effects_26776744;
    if (build == AlmanacGameBuild::steam_27031466) return &effects_27031466;
    return nullptr;
}

bool matches_weather_effects(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) noexcept {
    const auto* sites = precipitation_effect_sites(build);
    if (!sites) return false;
    const bool patch_206 = build == AlmanacGameBuild::steam_27031466;
    const Reader reader{read, context};
    constexpr std::array<std::uint8_t,17> update_entry{
        0x40,0x53,0x48,0x81,0xec,0xc0,0,0,0,0xc5,0xf2,0x58,0x81,0xc8,0,0,0};
    constexpr std::array<std::uint8_t,8> helper_call{0x48,0x8b,0xcb,0xe8,0x0f,0x04,0,0};
    const std::array<std::uint8_t,7> manager_load{
        0x48,0x8b,0x88,static_cast<std::uint8_t>(patch_206 ? 0x48 : 0x70),0x0f,0,0};
    constexpr std::array<std::uint8_t,26> getter_entry{
        0x48,0x8b,0x51,0x60,0x4c,0x8b,0xd1,0x48,0x85,0xd2,0xb9,0x48,0,0,0,0x48,0x8d,0x42,0x20,
        0x48,0x0f,0x44,0xc1,0x41,0x80,0x7a};
    const auto matches = [&](std::uint32_t rva, auto expected) {
        auto observed = expected;
        return reader.copy(image, rva, observed) && observed == expected;
    };
    if (!matches(patch_206 ? 0xefdc00 : 0xe9dd50, update_entry)
        || !matches(patch_206 ? 0xefe169 : 0xe9e2b9, helper_call)
        || !matches(sites->rain_getter, getter_entry) || !matches(sites->snow_getter, getter_entry)
        || !matches(sites->rain_getter + 0x1f, std::array<std::uint8_t,7>{0x4d,0x8d,0x81,0x70,0x01,0,0})
        || !matches(sites->snow_getter + 0x1f, std::array<std::uint8_t,7>{0x4d,0x8d,0x81,0x6c,0x01,0,0}))
        return false;
    const auto match_returns = [&](const auto& returns, std::uint32_t target) {
        return std::ranges::all_of(returns, [&](std::uint32_t rva) {
            std::array<std::uint8_t,5> call{};
            return matches(rva - 12, manager_load) && reader.copy(image, rva - 5, call) && call[0] == 0xe8
                && std::int64_t{rva} + native_bytes::value_at<std::int32_t>(call, 1) == target;
        });
    };
    return match_returns(sites->rain_returns, sites->rain_getter) && match_returns(sites->snow_returns, sites->snow_getter);
}

bool PrecipitationEffectSites::permits(
    std::uint64_t image, std::uint64_t caller, PrecipitationChannel channel) const noexcept {
    if (caller < image) return false;
    const auto rva = caller - image;
    if (channel == PrecipitationChannel::rain) return std::ranges::find(rain_returns, rva) != rain_returns.end();
    return std::ranges::find(snow_returns, rva) != snow_returns.end();
}

std::optional<ParticleWeather> read_seasonal_particle_weather(AlmanacGameBuild build,
    std::uint64_t image, NativeRangeReader read, void* context, std::span<const std::uint32_t> stock,
    const SeasonReading& season) noexcept {
    if (stock.size() != climate_texels) return {};
    std::array<float, 2> xz{};
    const auto f = stable_weather(build, image, read, context, true, &xz);
    if (!f || f->direct) return {};
    auto high = sample_climate_day_high(stock, xz[0], xz[1]);
    if (!high || *high <= 0 || !apply_season_to_day_high(*high, season, xz) || *high > 0) return {};
    const auto amounts = precipitation(*f);
    if (amounts.rain <= 0) return {};
    // Use the stronger of the stock channels to avoid doubling an existing storm.
    return ParticleWeather{f->manager, {0, std::max(amounts.rain, amounts.snow)}};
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
    std::uint32_t settings_rva = 0;
    switch (build) {
    case AlmanacGameBuild::steam_26776744: settings_rva = 0x7245698; break;
    case AlmanacGameBuild::steam_27031466: settings_rva = 0x73eaf78; break;
    default: return {};
    }
    const Reader reader{read, context};
    auto capture = [&]() -> std::optional<SnowRenderTemperatures> {
        std::array<std::uint8_t, 0xf4> words{};
        if (!reader.copy(image, settings_rva, words)) return {};
        using native_bytes::value_at;
        return SnowRenderTemperatures{value_at<float>(words, 0), value_at<float>(words, 0x50),
                                      value_at<float>(words, 0xa0), value_at<float>(words, 0xf0)};
    };
    const auto t = capture();
    return t && t->valid() && t == capture() ? t : std::nullopt;
}

void FieldSnowSession::clear() noexcept {
    if (display_map_) ++terrain_revision_;
    position_.reset();
    camera_xz_.reset();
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
    std::span<const std::uint16_t> elevations) {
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
    const auto previous_map = display_map_;
    const auto previous_words = display_words_;
    const auto previous_display = display_;
    const auto previous_coverage = observed_ | restoration_footprint_;
    std::optional<LocalSnowReading> observation;
    position_.reset();
    camera_xz_.reset();
    std::array<float,2> xz{};
    ground_valid_.reset();
    display_map_ = display_words_ = 0;
    std::optional<WeatherFrame> f;
    if (season && stock.size() == climate_texels) {
        f = stable_weather(build, image, read, context, true, &xz);
        if (f) {
            auto high = sample_climate_day_high(stock, xz[0], xz[1]);
            if (high && apply_season_to_day_high(*high, *season, xz)) {
                const auto local = precipitation(*f);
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
            // Current weather changes the pack. Use a fixed Winter reference
            // for the area's depth limit so changing seasons cannot erase it.
            const SeasonReading winter_reference{
                Season::winter, Season::winter, std::nullopt, 1.0f, winter_temperature_shift_c};
            blanket_.reset();
            for (std::size_t i = 0; i < display_.size(); ++i) {
                if (depth_caps[i] > 100) continue;
                const auto cell = (TerrainRows::south + i / TerrainRows::side) * climate_side
                    + TerrainRows::left + i % TerrainRows::side;
                const float baseline = terrain_known && season->season == Season::winter
                    ? winter_blanket(*season, regional_high(cell), elevations[cell]) : 0;
                if (baseline > 0) {
                    blanket_.set(i);
                    restoration_footprint_.set(i);
                }
                if (!observed_[i] && !restoration_footprint_[i]) continue;
                auto layers = regional_snow_cover(history_->layers()[cell], RegionClimate::temperate,
                    local_seasonal_high(stock[cell], cell, winter_reference), depth_caps[i]);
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
            if (local_snow) camera_xz_ = xz;
            if (local_snow && f->cell / climate_side >= 196 && f->cell / climate_side <= 204
                && f->cell % climate_side >= 125 && f->cell % climate_side <= 133)
                position_ = NasSnowPosition{*f,f->map,f->words,f->cell,xz,display_[*snow_patch_cell(f->cell)]};
        }
    }
    if (previous_map != display_map_ || previous_words != display_words_
        || previous_display != display_ || previous_coverage != (observed_ | restoration_footprint_))
        ++terrain_revision_;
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

bool NasSnowTextureStamp::grid_is_current(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) const noexcept {
    // The weather layer may keep its GPU texture while replacing the named CPU grid.
    if (!texture.world.manager || !climate_map || !climate_words) return false;
    const Reader reader{read,context};
    std::uint64_t map{};
    WorldClimateGridLayout layout{};
    return reader.copy(texture.world.manager,0xd8,map) && map == climate_map
        && is_world_climate_grid(build,image,map,read,context,&layout)
        && layout.words == climate_words && layout.spacing_x == 80.0f && layout.spacing_z == 80.0f
        && reader.copy(texture.world.manager,0xd8,map) && map == climate_map;
}

void fill_nas_fixed_snow_rows(NasSnowTextureRows& rows,
    std::span<const std::uint32_t> stock, NasTerrainCover cover) noexcept
{
    if (stock.size() != climate_texels) return;
    for (std::size_t y = 307; y < 316; ++y) {
        for (std::size_t x = 125; x < 134; ++x) {
            const auto i = (y - rows.top) * rows.side + x - rows.left;
            if (cover == NasTerrainCover::regional && rows.covered[i]) continue;
            const auto word = stock[(climate_side - 1 - y) * climate_side + x];
            const auto high = static_cast<std::uint8_t>(word >> 24);
            rows.rgba[i] = {cover == NasTerrainCover::fixed_winter
                ? static_cast<std::uint8_t>(std::max(0, int(high) - 102)) : high,
                static_cast<std::uint8_t>(word >> 16), static_cast<std::uint8_t>(word >> 8),
                static_cast<std::uint8_t>(word)};
            rows.covered.set(i);
        }
    }
}

std::optional<NasSnowTextureRows> read_nas_fixed_snow_rows(
    std::uint64_t owned_resource, const ActiveClientField& field, std::uint64_t revision,
    std::span<const std::uint32_t> stock, NasTerrainCover cover,
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    constexpr auto build = AlmanacGameBuild::steam_27031466;
    if (!owned_resource || cover == NasTerrainCover::regional || stock.size() != climate_texels) return {};
    const auto texture = read_resident_climate_texture(build, image, read, context);
    if (!texture || texture->resource != owned_resource) return {};
    const Reader reader{read, context};
    WorldClimateGridLayout grid{};
    std::uint64_t map{};
    if (!reader.copy(texture->world.manager, 0xd8, map)
        || !is_world_climate_grid(build, image, map, read, context, &grid)) return {};
    NasSnowTextureRows rows{};
    rows.stamp = {*texture, field.route, 0, field.index, revision,
                  map, grid.words, 0, cover};
    std::uint64_t camera{};
    std::array<float, 3> position{};
    if (reader.copy(texture->world.manager, 0x100, camera) && reader.copy(camera, 0xc8, position)) {
        if (const auto cell = climate_cell_at(position[0], position[2])) {
            const auto row = climate_side - 1 - *cell / climate_side, col = *cell % climate_side;
            if (row >= rows.top && row < rows.top + rows.side
                && col >= rows.left && col < rows.left + rows.side)
                rows.player_cell = (row - rows.top) * rows.side + col - rows.left;
        }
    }
    fill_nas_fixed_snow_rows(rows, stock, cover);
    return read_resident_climate_texture(build, image, read, context) == texture
        && rows.stamp.grid_is_current(build, image, read, context)
        && copy_steam_27031466_active_field(image, field.route.frame_owner, read, context) == field
        ? std::optional{rows} : std::nullopt;
}

std::optional<NasSnowTextureRows> FieldSnowSession::texture_rows(std::uint64_t owned_resource, std::uint64_t revision,
    std::uint64_t wall_ms, std::span<const std::uint32_t> stock, AlmanacGameBuild build,
    std::uint64_t image, NativeRangeReader read, void* context) const noexcept {
    if (!owned_resource || !field_ || !display_map_ || !display_words_ || revision != revision_
        || wall_ms - last_sample_ms_ > 500 || stock.size() != climate_texels
        || (observed_.none() && restoration_footprint_.none())) return {};
    const auto target = read_resident_climate_texture(build,image,read,context);
    if (!target || target->resource != owned_resource || target->world != display_world_) return {};
    const auto weather = stable_weather(build,image,read,context,true);
    if (!weather || target->world != *weather
        || weather->map != display_map_ || weather->words != display_words_) return {};
    NasSnowTextureRows rows{};
    rows.stamp = {*target, field_->route, field_->registration, field_->field_index, revision,
        display_map_, display_words_, terrain_revision_};
    const auto to_file_cell = [](std::size_t cell) noexcept {
        constexpr auto side = NasSnowTextureRows::side;
        return (side - 1 - cell / side) * side + cell % side;
    };
    if (position_) {
        if (const auto cell = snow_patch_cell(position_->cell)) {
            rows.player_cell = to_file_cell(*cell);
        }
    }
    for (std::size_t i = 0; i < rows.rgba.size(); ++i) {
        if (!observed_[i] && !restoration_footprint_[i]) continue;
        const auto col = i % rows.side;
        const auto output = to_file_cell(i);
        const auto file_row = rows.top + output / rows.side;
        const auto word = stock[(climate_side-1-file_row)*climate_side + rows.left + col];
        rows.covered.set(output);
        rows.rgba[output] = {display_[i], static_cast<std::uint8_t>(word>>16),
                             static_cast<std::uint8_t>(word>>8), static_cast<std::uint8_t>(word)};
    }
    return read_resident_climate_texture(build,image,read,context) == target
        && rows.stamp.grid_is_current(build,image,read,context) ? std::optional{rows} : std::nullopt;
}

} // namespace pywel
