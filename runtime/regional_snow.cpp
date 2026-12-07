#include "regional_snow.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace pywel {
namespace {

constexpr std::array<std::uint8_t, 8> magic{'S','N','O','W','M','A','P','1'};
constexpr std::size_t header = 16;
constexpr float storm_threshold = 0.05f;
bool valid_time(double value) { return std::isfinite(value) && value >= 0; }
bool unit(float value) { return value >= 0 && value <= 1; }
bool high(float value) { return value >= -50 && value <= 50; }

struct Rates { double build, keep, melt; };
std::optional<Rates> rates(SnowPace pace) {
    switch (pace) {
    case SnowPace::slow:   return Rates{1.5, 2, 2};
    case SnowPace::normal: return Rates{1, 1, 1};
    case SnowPace::fast:   return Rates{0.7, 0.5, 0.5};
    }
    return {};
}

struct SnowStep {
    double hours, next_dry, settling_hours, build, melt_rate;
    bool storm;

    void update(double& depth, double& cover, float temp) const {
        double depth_change, cover_change;
        if (storm && temp < 3) {
            const double amount = build * (temp < 0 ? 1.0 : 0.5);
            depth_change = amount / 5;
            cover_change = amount / 2;
        } else {
            const double melt = temp > 0 ? hours * std::min(4.0f, temp / 4) : settling_hours * 0.2;
            depth_change = -melt / (10 * melt_rate);
            cover_change = -melt / (24 * melt_rate);
        }
        depth = std::clamp(depth + depth_change, 0.0, 1.0);
        cover = std::clamp(cover + cover_change, 0.0, 1.0);
    }
};

SnowStep for_interval(double hours, double dry, float precipitation, Rates speed) {
    const bool storm = precipitation > storm_threshold;
    const double next_dry = storm ? 0 : dry + hours;
    return {hours, next_dry, storm ? 0 : std::clamp(next_dry - 5 * speed.keep, 0.0, hours),
            hours / speed.build * std::max(0.4f, precipitation), speed.melt, storm};
}

std::uint8_t encode(float fraction) {
    return static_cast<std::uint8_t>(fraction * 255.0f + 0.5f);
}

std::optional<double> snapshot_hour(std::span<const std::uint8_t> map) {
    if (map.size() != header + 2 * climate_texels || !std::equal(magic.begin(), magic.end(), map.begin()))
        return {};
    std::uint64_t raw = 0;
    for (unsigned i = 0; i < 8; ++i) raw |= std::uint64_t{map[8 + i]} << (8 * i);
    const auto hour = std::bit_cast<double>(raw);
    return valid_time(hour) ? std::optional{hour} : std::nullopt;
}

}  // namespace

RegionalSnow::RegionalSnow(double hour, double dry)
    : hour_(hour), dry_(dry), cells_(climate_texels, SnowLayers{}) {}

std::optional<RegionalSnow> RegionalSnow::start(double hour, double dry) {
    if (!valid_time(hour) || !valid_time(dry)) return {};
    return RegionalSnow(hour, dry);
}

std::optional<RegionalSnow> RegionalSnow::restore(std::span<const std::uint8_t> map,
    double expected_hour, double dry_hours) {
    if (snapshot_hour(map) != expected_hour) return {};
    auto history = start(expected_hour, dry_hours);
    if (history) {
        for (std::size_t i = 0; i < climate_texels; ++i)
            history->cells_[i] = {map[header+i] / 255.0f, map[header+climate_texels+i] / 255.0f};
    }
    return history;
}

std::optional<RegionalSnow> RegionalSnow::start(FieldClockInstant time, double dry_hours) {
    auto history = start(time.game_hour(), dry_hours);
    if (history) history->field_time_ = time;
    return history;
}

std::optional<RegionalSnow> RegionalSnow::restore(std::span<const std::uint8_t> map,
    FieldClockInstant time, double dry_hours) {
    const auto saved = snapshot_hour(map);
    // The legacy writer stored a floating-point hour. Compare at the native
    // clock's millisecond precision, then use the observed clock as the cursor.
    if (!saved || std::abs(*saved - time.game_hour()) > 1.0 / 3600000.0
        || static_cast<std::uint64_t>(std::llround(*saved * 3600000.0)) != time.milliseconds()) return {};
    auto history = restore(map, *saved, dry_hours);
    if (history) {
        history->hour_ = time.game_hour();
        history->field_time_ = time;
        for (std::size_t i = 0; i < history->cells_.size(); ++i) {
            const auto& snow = history->cells_[i];
            if (snow.depth || snow.ground_cover)
                history->local_snow_.emplace(i, PreciseLayers{snow.depth, snow.ground_cover});
        }
    }
    return history;
}

std::vector<std::uint8_t> RegionalSnow::snapshot() const {
    std::vector<std::uint8_t> bytes(header + 2 * climate_texels);
    std::copy(magic.begin(), magic.end(), bytes.begin());
    const auto raw = std::bit_cast<std::uint64_t>(hour_);
    for (unsigned i = 0; i < 8; ++i) bytes[8+i] = static_cast<std::uint8_t>(raw >> (8*i));
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        bytes[header+i] = encode(cells_[i].depth);
        bytes[header+climate_texels+i] = encode(cells_[i].ground_cover);
    }
    return bytes;
}

bool RegionalSnow::advance(double from, double to, std::span<const float> highs,
    float precipitation, SnowPace pace) {
    if (field_time_ || from != hour_ || !valid_time(to) || to < from) return false;
    return apply(to, to - from, highs, precipitation, pace);
}

bool RegionalSnow::advance(FieldClockInstant from, FieldClockInstant to, std::optional<SnowWeatherInterval> weather) {
    if (field_time_ != from || to.field() != from.field() || to.milliseconds() < from.milliseconds()) return false;
    if (to == from) {
        if (!weather) last_local_.reset();
        return true;
    }
    if (weather) {
        const double hours = static_cast<double>(to.milliseconds() - from.milliseconds()) / 3600000.0;
        if (!apply(to.game_hour(), hours, weather->local_highs, weather->precipitation, weather->pace)) return false;
    } else {
        dry_ = 0;
        hour_ = to.game_hour();
    }
    last_local_.reset();
    last_ordinal_ = 0;
    field_time_ = to;
    return true;
}

bool RegionalSnow::apply(double to, double hours, std::span<const float> highs, float precipitation, SnowPace pace) {
    const auto speed = rates(pace);
    if (!unit(precipitation) || !speed
        || highs.size() != cells_.size() || !std::all_of(highs.begin(), highs.end(), high)) return false;
    if (hours == 0) return true;
    const auto step = for_interval(hours, dry_, precipitation, *speed);
    if (!valid_time(step.next_dry)) return false;
    // A field-wide interval can leave snow outside the most recently visited
    // cells. Carry those cells forward into subsequent local weather updates.
    auto next = field_time_ ? cells_ : std::vector<SnowLayers>{};
    auto cells = field_time_ ? std::span(next) : std::span(cells_);
    decltype(local_snow_) local;
    for (std::size_t i = 0; i < highs.size(); ++i) {
        PreciseLayers pack{cells[i].depth, cells[i].ground_cover};
        if (field_time_) {
            // The display layers round after each sample. Apply the next
            // interval to the same precise pack used by local updates.
            const auto previous = local_snow_.find(i);
            if (previous != local_snow_.end()) pack = previous->second;
        }
        step.update(pack.depth, pack.cover, highs[i]);
        cells[i] = {static_cast<float>(pack.depth), static_cast<float>(pack.cover)};
        if (field_time_ && (pack.depth != 0 || pack.cover != 0)) local.emplace(i, pack);
    }
    if (field_time_) {
        cells_.swap(next);
        local_snow_.swap(local);
    }
    dry_ = step.next_dry;
    hour_ = to;
    return true;
}

bool RegionalSnow::observe_local(FieldClockInstant time, std::uint64_t ordinal,
    std::optional<LocalSnowReading> reading, SnowPace pace,
    const std::function<float(std::size_t)>& regional_high) {
    if (!field_time_ || time.field() != field_time_->field() || time.milliseconds() < field_time_->milliseconds()
        || ordinal == 0 || ordinal <= last_ordinal_) return false;
    const auto speed = rates(pace);
    if (!speed) return false;
    if (reading && (reading->cell >= cells_.size() || !high(reading->day_high) || !unit(reading->precipitation)
        || !reading->clock || !reading->climate_map || !reading->words || !reading->weather_layer)) reading.reset();
    const auto elapsed = time.milliseconds() - field_time_->milliseconds();
    // One game minute is the maximum interval estimated from two readings.
    // Longer gaps (including rest or fast travel) start a fresh observation.
    const bool continuous_field = reading && last_local_ && ordinal - last_ordinal_ == 1 && elapsed <= 60000
        && reading->clock == last_local_->clock
        && reading->climate_map == last_local_->climate_map && reading->words == last_local_->words
        && reading->weather_layer == last_local_->weather_layer && pace == last_pace_;
    // Both observations imply melt throughout a dry interval above freezing,
    // even if the temperature crosses the cutoff for accumulating snowfall.
    const bool dry_thaw = continuous_field && reading->day_high > 0 && last_local_->day_high > 0
        && reading->precipitation <= storm_threshold && last_local_->precipitation <= storm_threshold;
    const bool warm_thaw = continuous_field && reading->day_high >= 3 && last_local_->day_high >= 3;
    const bool same_snowfall_rules = continuous_field
        && (reading->day_high < 3) == (last_local_->day_high < 3)
        && (reading->day_high < 0) == (last_local_->day_high < 0)
        && (reading->day_high >= 3
            || (reading->precipitation > storm_threshold) == (last_local_->precipitation > storm_threshold));
    // Both endpoints can establish local melt outside the snowfall area.
    // Above the snowfall cutoff, rain and dry weather use the same melt rate.
    const bool contiguous = continuous_field && reading->cell == last_local_->cell
        && (dry_thaw || warm_thaw
            || (reading->accumulate_here && last_local_->accumulate_here && same_snowfall_rules));
    const double hours = static_cast<double>(elapsed) / 3600000.0;
    if (continuous_field && elapsed && regional_high &&
        time.milliseconds()/86400000 == field_time_->milliseconds()/86400000) {
        const auto warm_step = for_interval(hours, 0, 0, *speed);
        for (auto it = local_snow_.begin(); it != local_snow_.end();) {
            auto current = it++;
            const auto cell = current->first;
            // A complete local interval already handles this cell. Otherwise
            // let the regional high melt existing snow where both endpoints
            // permit it, even where local snowfall cannot accumulate.
            if (contiguous && cell == reading->cell) continue;
            float temp = regional_high(cell);
            if (!high(temp) || temp < 3) continue;
            // A bank and its cell center can have different highs. Across a
            // boundary, apply only the warmth supported by both readings.
            if (cell == reading->cell) temp = std::min(temp, reading->day_high);
            if (cell == last_local_->cell) temp = std::min(temp, last_local_->day_high);
            if (temp < 3) continue;
            auto& pack = current->second;
            warm_step.update(pack.depth, pack.cover, temp);
            cells_[cell] = {static_cast<float>(pack.depth), static_cast<float>(pack.cover)};
            if (pack.depth == 0 && pack.cover == 0) local_snow_.erase(current);
        }
    }
    if (!contiguous) local_dry_ = 0;
    else if (elapsed != 0) {
        const float amount = (reading->precipitation + last_local_->precipitation) * 0.5f;
        const auto step = for_interval(hours, local_dry_, amount, *speed);
        const float mean_high = (reading->day_high + last_local_->day_high) * 0.5f;
        const auto cell = reading->cell;
        const auto previous = cells_[cell];
        if (previous.depth || previous.ground_cover || (step.storm && mean_high < 3)) {
            auto& pack = local_snow_.try_emplace(cell, PreciseLayers{previous.depth,previous.ground_cover}).first->second;
            step.update(pack.depth, pack.cover, mean_high);
            cells_[cell] = {static_cast<float>(pack.depth), static_cast<float>(pack.cover)};
            if (pack.depth == 0 && pack.cover == 0) local_snow_.erase(cell);
        }
        local_dry_ = step.next_dry;
    }
    if (elapsed != 0) dry_ = 0; // A local reading cannot extend a field-wide dry spell.
    field_time_ = time;
    hour_ = time.game_hour();
    last_local_ = reading;
    last_pace_ = pace;
    last_ordinal_ = ordinal;
    return true;
}

std::optional<SnowLayers> regional_snow_cover(SnowLayers pack, RegionClimate region,
    float winter_reference_high_c, std::uint8_t cap) noexcept {
    if (region != RegionClimate::temperate || !unit(pack.depth) || !unit(pack.ground_cover)
        || !high(winter_reference_high_c) || cap > 100) return {};
    const float depth = winter_reference_high_c < 6 * pack.depth
        ? pack.depth * cap / 100.0f : 0.0f;
    return SnowLayers{depth, pack.ground_cover};
}

bool SnowRenderTemperatures::valid() const noexcept {
    return high(cover_start) && high(cover_full) && high(depth_start) && high(depth_full)
        && depth_full < depth_start && depth_start <= cover_full && cover_full < cover_start;
}

std::uint8_t snow_display_channel(std::uint8_t stock, SnowLayers layers, SnowRenderTemperatures t) noexcept {
    const bool deep = layers.depth > 1.0f / 255;
    if (!deep && layers.ground_cover == 0) return stock;
    const float target = deep
        ? std::lerp(t.depth_start, t.depth_full, layers.depth) - 0.5f
        : std::lerp(t.cover_start, t.cover_full, layers.ground_cover);
    auto encoded = encode(std::clamp((target + 50.0f) / 100.0f, 0.0f, 1.0f));
    if (!deep) {
        // Rounding a shallow cell down must not put it below the start of depth.
        const auto shallow_floor = static_cast<std::uint8_t>(std::ceil((t.depth_start + 50.0) * 255.0 / 100.0));
        encoded = std::max(shallow_floor, encoded);
    }
    return std::min(stock, encoded);
}

std::optional<std::vector<std::uint8_t>> regional_snow_texture(
    std::span<const std::uint8_t> stock, const RegionalSnow& history,
    std::span<const RegionClimate> regions, std::span<const std::uint8_t> limits,
    std::span<const float> reference, SnowRenderTemperatures t) {
    if (history.layers().size() != climate_texels || regions.size() != climate_texels
        || limits.size() != climate_texels || reference.size() != climate_texels
        || !t.valid() || !valid_climate_dds(stock)) return {};
    std::vector<std::uint8_t> dds(stock.begin(), stock.end());
    for (std::size_t i = 0; i < climate_texels; ++i) {
        const auto snow = regional_snow_cover(history.layers()[i], regions[i], reference[i], limits[i]);
        if (!snow) continue;
        const std::size_t row = climate_side - 1 - i / climate_side;
        auto& display = dds[128 + 4 * (row * climate_side + i % climate_side)];
        display = snow_display_channel(display, *snow, t);
    }
    return dds;
}

std::optional<ClimateTransfer> RegionalSnow::prepare_transfer(FieldClockInstant time,
    std::span<const std::uint8_t> stock, const ClimateUploadObservation& original,
    std::span<const RegionClimate> regions, std::span<const std::uint8_t> limits,
    std::span<const float> reference, SnowRenderTemperatures thresholds) const {
    if (field_time_ != time) return {};
    const auto dds = regional_snow_texture(stock, *this, regions, limits, reference, thresholds);
    if (!dds) return {};
    return prepare_climate_transfer(stock, *dds, original);
}
}  // namespace pywel
