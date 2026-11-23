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

struct WeatherFrame {
    std::uint64_t root{}, core{}, manager{}, layers{}, weather{}, clock{}, atmosphere{};
    std::uint8_t direct{};
    std::array<float, 2> snow_rain{};
    float altitude{}, cloud_height{};
    std::uint64_t map{}, words{};
    std::size_t cell{};
    bool operator==(const WeatherFrame&) const = default;
};

std::optional<WeatherFrame> copy_weather(const Reader& reader, std::uint64_t image, bool locate) noexcept {
    WeatherFrame f{};
    std::uint64_t table{};
    std::uint8_t retiring{};
    if (!reader.copy(image, 0x71662e0, f.root) || !reader.copy(f.root, 0, table)
        || table != image + 0x61a2a28 || !reader.copy(f.root, 0x60, f.core)
        || !reader.copy(f.core, 0xf70, f.manager) || !reader.copy(f.manager, 0x31, f.direct)
        || !reader.copy(f.manager, 0x60, f.layers) || !reader.copy(f.layers, 0x20, f.weather)
        || !reader.copy(f.weather, 0x15, retiring) || retiring
        || !reader.copy(f.weather, 0x16c, f.snow_rain)) return {};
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

} // namespace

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
    field_.reset();
    sample_time_.reset();
    history_.reset();
    ordinal_ = 0;
}

void FieldSnowSession::update(const RegisteredFieldDay& field, std::uint64_t wall_ms, std::uint64_t revision,
    const std::optional<SeasonReading>& season, std::span<const std::uint32_t> stock,
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) {
    if (field_ && (field_->route != field.route || field_->field_index != field.field_index
        || field_->registration != field.registration || wall_ms - last_frame_ms_ > 500
        || field.day < field_->day
        || (field.day == field_->day && field.millisecond_of_day < field_->millisecond_of_day))) clear();
    if (!field_) ++generation_;
    const auto time = FieldClockInstant::from_registered(field, generation_);
    if (!time) { clear(); return; }
    field_ = field;
    last_frame_ms_ = wall_ms;
    // Field identity is checked every frame. Sample the local weather at most
    // four times per wall second unless the saved calendar has just changed.
    if (sample_time_ && wall_ms - last_sample_ms_ < 250 && revision_ == revision) return;
    std::optional<LocalSnowReading> observation;
    if (season && stock.size() == climate_texels) {
        if (const auto f = stable_weather(build, image, read, context, true)) {
            const auto row = f->cell / climate_side, col = f->cell % climate_side;
            // This private route has qualified the temperate Nas patch only.
            if (row >= 196 && row <= 204 && col >= 125 && col <= 133) {
                const std::array center{(static_cast<float>(col) - 255.5f) * 80.0f,
                                        (static_cast<float>(row) - 255.5f) * 80.0f};
                float high = (static_cast<float>(stock[f->cell] >> 24) / 255.0f * 2 - 1) * 50;
                if (apply_season_to_day_high(high, *season, center)) {
                    const auto local = precipitation(*f);
                    observation = LocalSnowReading{f->cell, high, std::max(local.rain, local.snow),
                        f->clock, f->map, f->words, f->weather};
                }
            }
        }
    }
    if (revision_ != revision) ++ordinal_; // Never attribute old weather to a newly selected season.
    revision_ = revision;
    if (!history_ && observation) history_ = RegionalSnow::start(*time, 0);
    if (history_) history_->observe_local(*time, ++ordinal_, observation);
    last_sample_ms_ = wall_ms;
    sample_time_ = time;
}

} // namespace pywel
