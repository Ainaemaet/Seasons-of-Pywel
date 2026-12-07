#include "regional_snow.hpp"
#include "climate_grid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>

namespace {
using namespace pywel;

void check(bool result, const char* reason) {
    if (!result) throw std::runtime_error(reason);
}
void near(float a, float b) { check(std::abs(a-b) < 0.0001f, "snow layer mismatch"); }
std::vector<std::uint8_t> read(const char* path) {
    std::ifstream input(path, std::ios::binary);
    check(input.good(), "missing private fixture");
    return {std::istreambuf_iterator<char>(input), {}};
}

void weather_intervals() {
    auto map = RegionalSnow::start(48, 0).value();
    std::vector<float> temp(climate_texels, -4);
    temp[1] = 1; temp[2] = 3; temp[3] = 20;
    check(map.advance(48, 50, temp, 1), "cold interval rejected");
    near(map.layers()[0].ground_cover, 1); near(map.layers()[0].depth, 0.4f);
    near(map.layers()[1].ground_cover, 0.5f); near(map.layers()[1].depth, 0.2f);
    near(map.layers()[2].ground_cover, 0);
    check(map.advance(50, 53, temp, 1), "storm continuation rejected");
    near(map.layers()[0].depth, 1);
    const auto baseline = map.snapshot();
    temp.back() = std::numeric_limits<float>::quiet_NaN();
    check(!map.advance(53, 54, temp, 1), "bad last sample accepted");
    temp.back() = -4;
    check(!map.advance(52, 54, temp, 1) && !map.advance(53, 49, temp, 1), "stale or reversed interval accepted");
    check(map.advance(53, 53, temp, 0) && baseline == map.snapshot(), "failed or paused interval mutated history");
    auto substeps = map;
    check(map.advance(53, 59, temp, 0), "dry interval rejected");
    check(substeps.advance(53, 57, temp, 0) && substeps.advance(57, 59, temp, 0), "dry split rejected");
    near(map.layers()[0].depth, 0.98f);
    check(substeps.snapshot() == map.snapshot(), "settling depends on tick partition");
    std::fill(temp.begin(), temp.end(), 4.0f);
    check(map.advance(59, 69, temp, 0), "thaw rejected");
    near(map.layers()[0].depth, 0);
    check(map.layers()[0].ground_cover > 0.5f, "shallow cover should outlast deep snow");
    check(map.advance(69, 93, temp, 0), "thaw completion rejected");
    near(map.layers()[0].ground_cover, 0);
}

std::optional<FieldClockInstant> field_sample(
    NativeFieldIdentity field, std::array<std::uint32_t, 8> time, std::uint8_t phase = 0x18) {
    const auto* data = reinterpret_cast<const std::uint8_t*>(time.data());
    return FieldClockInstant::capture({{field, phase}, {field, phase}, field, {data, sizeof(time)}});
}

void field_weather_intervals() {
    constexpr NativeFieldIdentity field{17, 1}, next_field{18, 1};
    const auto time = [&](std::array<std::uint32_t, 8> record) { return field_sample(field, record).value(); };
    const auto late = time({91, 23, 30});
    const auto early = time({92, 0, 30});
    const auto gap = time({92, 6});
    const auto later = time({92, 7});
    check(!field_sample(field, {91, 24}) && !field_sample(field, {91, 12}, 0x17), "invalid clock admitted");
    check(!FieldClockInstant::capture({{field,0x18},{next_field,0x18},field,{}}), "changed field admitted");
    const auto swapped = field_sample(next_field, {92, 0, 30}).value();
    std::vector<float> highs(climate_texels, -4);
    const SnowWeatherInterval wet{highs, 1};
    auto map = RegionalSnow::start(late, 8).value();
    check(map.advance(late, late, std::nullopt) && map.dry_hours() == 8, "paused clock broke dry streak");
    check(map.advance(late, early, wet), "midnight interval refused");
    near(map.layers()[0].depth, 0.2f);
    near(map.layers()[0].ground_cover, 0.5f);
    const auto frozen = map.snapshot();
    check(!map.advance(early, late, wet) && !map.advance(late, early, wet)
          && !map.advance(early, swapped, wet) && !map.advance(swapped, later, wet)
          && !map.advance(early.game_hour(), later.game_hour(), highs, 1), "stale or foreign time admitted");
    const SnowWeatherInterval invalid{highs, -1};
    check(!map.advance(early, gap, invalid) && frozen == map.snapshot(), "failed weather changed history");
    check(map.advance(early, gap, std::nullopt), "weather gap rejected");
    near(map.layers()[0].depth, 0.2f);
    check(map.advance(gap, later, SnowWeatherInterval{highs, 0}) && map.dry_hours() == 1, "invented dry hours");
    near(map.layers()[0].ground_cover, 0.5f);
    const auto travel = time({92, 18});
    check(map.advance(later, travel, std::nullopt) && map.dry_hours() == 0, "dry streak crossed unknown weather");
    check(!RegionalSnow::restore(frozen, late, 0), "snapshot restored to earlier time");
    auto reloaded = RegionalSnow::restore(frozen, swapped, 0).value();
    check(reloaded.snapshot() == frozen && !reloaded.advance(early, gap, wet), "reload reused previous selection");
    auto warm = highs;
    std::fill(warm.begin(), warm.end(), 16.0f);
    check(reloaded.advance(swapped, field_sample(next_field, {92, 4}).value(), SnowWeatherInterval{warm, 0}),
          "post-reload warm interval rejected");
    near(reloaded.layers()[0].depth, 0);
    near(reloaded.layers()[0].ground_cover, 0);
}

void regional_thaw_after_field_weather_and_restore() {
    constexpr NativeFieldIdentity field{17, 1};
    const auto time = [&](unsigned hour, unsigned minute = 0) {
        return field_sample(field, {91, hour, minute}).value();
    };
    constexpr std::size_t warm_bank = 17, cold_bank = 18, path = 19;
    const auto after_storm = time(11);
    auto field_model = RegionalSnow::start(time(10), 0).value();
    std::vector<float> highs(climate_texels, 10);
    highs[warm_bank] = highs[cold_bank] = -4;
    check(field_model.advance(time(10), after_storm, SnowWeatherInterval{highs, 1}),
          "field-wide storm failed");
    const auto stored = field_model.snapshot();
    auto reloaded = RegionalSnow::restore(stored, after_storm, 0).value();
    check(reloaded.snapshot() == stored, "restore changed the stored snow layers");

    const LocalSnowReading outside{path, 10, 0, 1, 2, 3, 4, false};
    const auto regional_high = [&](std::size_t cell) {
        return cell == warm_bank ? 8.0f : std::numeric_limits<float>::quiet_NaN();
    };
    for (auto* snow : {&field_model, &reloaded}) {
        const auto before = snow->layers()[warm_bank];
        const auto cold = snow->layers()[cold_bank];
        check(snow->observe_local(after_storm, 1, outside, SnowPace::normal, regional_high),
              "local thaw could not start after the storm or reload");
        near(snow->layers()[warm_bank].depth, before.depth);
        check(snow->observe_local(time(11, 1), 2, outside, SnowPace::normal, regional_high),
              "qualified warm interval rejected");
        check(std::abs(snow->layers()[warm_bank].depth - (before.depth - 1.0f / 300)) < 0.0001f,
              "off-camera snow did not melt after the field interval or restore");
        near(snow->layers()[warm_bank].ground_cover, before.ground_cover - 1.0f / 720);
        near(snow->layers()[cold_bank].depth, cold.depth);
        near(snow->layers()[cold_bank].ground_cover, cold.ground_cover);
        near(snow->layers()[path].depth, 0);
    }
    std::cout << "Warm off-camera snow melted after field weather and snapshot restore.\n";
}

void dry_thaw_across_snowfall_threshold() {
    constexpr NativeFieldIdentity field{17, 1};
    const auto time = [&](unsigned hour, unsigned minute = 0) {
        return field_sample(field, {91, hour, minute}).value();
    };
    constexpr std::size_t bank = 17;
    auto snow = RegionalSnow::start(time(10), 0).value();
    std::vector<float> highs(climate_texels, 10);
    highs[bank] = -4;
    check(snow.advance(time(10), time(11), SnowWeatherInterval{highs, 1}),
          "snowfall threshold test could not seed the pack");
    const auto initial = snow.layers()[bank];
    auto cooling = snow, wet = snow;
    const LocalSnowReading below{bank, 2, 0.05f, 1, 2, 3, 4};
    const LocalSnowReading above{bank, 4, 0, 1, 2, 3, 4};
    check(snow.observe_local(time(11), 1, below) && snow.observe_local(time(11, 1), 2, above),
          "warm dry interval rejected");
    const float melt = 3.0f / 4 / 60;
    check(std::abs(snow.layers()[bank].depth - (initial.depth - melt / 10)) < 1e-6f
          && std::abs(snow.layers()[bank].ground_cover - (initial.ground_cover - melt / 24)) < 1e-6f,
          "warm dry crossing paused thaw at the snowfall threshold");
    check(cooling.observe_local(time(11), 1, above) && cooling.observe_local(time(11, 1), 2, below),
          "warm dry cooling interval rejected");
    check(cooling.layers()[bank].depth == snow.layers()[bank].depth
          && cooling.layers()[bank].ground_cover == snow.layers()[bank].ground_cover,
          "reverse crossing changed the warm dry thaw rate");

    auto rainy = above;
    rainy.precipitation = 0.5f;
    check(wet.observe_local(time(11), 1, below) && wet.observe_local(time(11, 1), 2, rainy)
          && wet.layers()[bank].depth == initial.depth && wet.layers()[bank].ground_cover == initial.ground_cover,
          "an uncertain wet crossing invented snowfall or melt");
    std::cout << "Dry thaw continued across the snowfall threshold. Wet crossings re-anchored.\n";
}

void melt_without_local_accumulation() {
    constexpr NativeFieldIdentity field{17, 1};
    const auto time = [&](unsigned hour, unsigned minute = 0) {
        return field_sample(field, {91, hour, minute}).value();
    };
    constexpr std::size_t bank = 17, path = 18;
    auto seeded = RegionalSnow::start(time(10), 0).value();
    std::vector<float> highs(climate_texels, 10);
    highs[bank] = -4;
    check(seeded.advance(time(10), time(11), SnowWeatherInterval{highs, 1}),
          "unvisited thaw test could not seed the pack");
    const auto frozen = seeded.snapshot();
    const auto restore = [&] { return RegionalSnow::restore(frozen, time(11), 0).value(); };
    const auto regional_high = [&](std::size_t cell) { return cell == bank ? 8.0f : 10.0f; };
    const auto before = restore().layers()[bank];
    const auto expect = [&](const RegionalSnow& snow) {
        const auto layers = snow.layers()[bank];
        near(layers.depth, before.depth - 1.0f / 300);
        near(layers.ground_cover, before.ground_cover - 1.0f / 720);
    };

    auto outside = restore();
    const LocalSnowReading bank_reading{bank, 8, 0, 1, 2, 3, 4, false};
    check(outside.observe_local(time(11), 1, bank_reading, SnowPace::normal, regional_high)
          && outside.observe_local(time(11, 1), 2, bank_reading, SnowPace::normal, regional_high),
          "warm bank refused observations outside the accumulation area");
    check(outside.layers()[bank].depth < before.depth,
          "standing on a warm bank stopped thaw when local snowfall was disabled");
    expect(outside);

    auto arrived = restore();
    auto path_reading = bank_reading;
    path_reading.cell = path;
    check(arrived.observe_local(time(11), 1, path_reading, SnowPace::normal, regional_high)
          && arrived.observe_local(time(11, 1), 2, bank_reading, SnowPace::normal, regional_high),
          "warm arrival refused observations outside the accumulation area");
    expect(arrived);

    auto observed = restore();
    auto local = bank_reading;
    local.accumulate_here = true;
    check(observed.observe_local(time(11), 1, local, SnowPace::normal, regional_high)
          && observed.observe_local(time(11, 1), 2, local, SnowPace::normal, regional_high),
          "local warm thaw refused observations");
    expect(observed);

    auto cool_bank = bank_reading;
    cool_bank.day_high = 2;
    const auto local_interval = [&](LocalSnowReading first, LocalSnowReading second) {
        auto snow = restore();
        check(snow.observe_local(time(11), 1, first, SnowPace::normal, regional_high)
              && snow.observe_local(time(11, 1), 2, second, SnowPace::normal, regional_high),
              "observed bank interval rejected");
        return snow.layers()[bank];
    };
    for (const auto first : {bank_reading, cool_bank}) {
        const auto thawed = local_interval(first, cool_bank);
        const auto melt = ((first.day_high + cool_bank.day_high) / 2) / (4 * 60);
        check(std::abs(thawed.depth - (before.depth - melt / 10)) < 1e-6f
              && std::abs(thawed.ground_cover - (before.ground_cover - melt / 24)) < 1e-6f,
              "two dry above-freezing readings must melt the observed pack outside accumulation");
    }
    // Two local readings can establish warm rain even when a grid estimate
    // for this cell is unavailable or colder than the observed bank.
    auto rainy_bank = bank_reading;
    rainy_bank.precipitation = 0.5f;
    auto rainy_threshold = rainy_bank;
    rainy_threshold.day_high = 3;
    for (float regional : {std::numeric_limits<float>::quiet_NaN(), 2.0f, 11.0f}) {
        auto raining = restore();
        const auto region = [regional](std::size_t) { return regional; };
        check(raining.observe_local(time(11), 1, rainy_bank, SnowPace::normal, region)
              && raining.observe_local(time(11, 1), 2, rainy_threshold, SnowPace::normal, region),
              "warm rain observations outside the accumulation area refused");
        const float melt = ((rainy_bank.day_high + rainy_threshold.day_high) / 2) / (4 * 60);
        check(std::abs(raining.layers()[bank].depth - (before.depth - melt / 10)) < 1e-6f
              && std::abs(raining.layers()[bank].ground_cover - (before.ground_cover - melt / 24)) < 1e-6f,
              "qualified local rain must thaw the pack once, regardless of the regional estimate");
    }
    auto freezing = cool_bank;
    freezing.day_high = 0;
    auto wet = cool_bank;
    wet.precipitation = 0.5f;
    for (const auto second : {freezing, wet}) {
        const auto kept = local_interval(cool_bank, second);
        near(kept.depth, before.depth);
        near(kept.ground_cover, before.ground_cover);
    }
    std::cout << "Warm saved snow kept melting in rain and dry weather outside local accumulation.\n";
}

void field_weather_short_intervals() {
    constexpr NativeFieldIdentity field{17, 1};
    const auto time = [&](unsigned hour, unsigned millisecond = 0) {
        return field_sample(field, {91, hour, 0, 0, millisecond}).value();
    };
    constexpr std::size_t bank = 17;
    std::vector<float> highs(climate_texels, 20);
    highs[bank] = -4;
    const SnowWeatherInterval storm{highs, 1, SnowPace::slow};
    const SnowWeatherInterval dry{highs, 0, SnowPace::slow};
    auto fine = RegionalSnow::start(time(0), 0).value();
    check(fine.advance(time(0), time(9), storm) && fine.advance(time(9), time(19), dry),
          "short field interval setup failed");
    check(fine.layers()[bank].depth == 1 && fine.layers()[bank].ground_cover == 1,
          "cold pack settled before its dry delay");
    auto coarse = fine;
    check(coarse.advance(time(19), time(19, 64), dry), "coarse cold settling failed");
    for (unsigned ms = 0; ms < 64; ++ms)
        check(fine.advance(time(19, ms), time(19, ms + 1), dry), "fine cold settling failed");
    const auto expected = coarse.layers()[bank];
    const auto actual = fine.layers()[bank];
    check(expected.depth < 1 && expected.ground_cover < 1, "coarse settling did not reduce both layers");
    check(actual.depth == expected.depth && actual.ground_cover == expected.ground_cover,
          "field snow settling depends on tick partition");
}

void private_replay(const char* history_path, const char* caps_path, const char* stock_path, const char* expected_path) {
    const auto saved = read(history_path);
    constexpr double hour = 2202.0117378234863; // retained build 116 map
    auto map = RegionalSnow::restore(saved, hour, 0.92).value();
    check(map.snapshot() == saved, "retained depth or cover changed during import");
    const auto retained_clock = field_sample({77,2}, {91,18,0,42,256}).value();
    auto timed = RegionalSnow::restore(saved, retained_clock, 0.92).value();
    const auto bound = timed.snapshot();
    check(std::equal(saved.begin()+16, saved.end(), bound.begin()+16) && timed.hour() == retained_clock.game_hour(),
          "field restore lost retained layers or used an unrounded clock");
    check(!RegionalSnow::restore(saved, field_sample({77,2}, {91,18,0,42,255}).value(), 0.92),
          "adjacent clock millisecond accepted a retained snapshot");
    check(!RegionalSnow::restore(saved, hour + 1, 0.92), "unrelated save time accepted");
    const auto caps = read(caps_path);
    check(caps.size() == climate_texels, "bad regional cap map");
    const auto original = read(stock_path);
    const auto stock = decode_climate_grid(original).value();
    const auto climate = [&](float shift) {
        std::vector<float> highs;
        highs.reserve(stock.size());
        for (const auto word : stock)
            highs.push_back(std::clamp(float(word >> 24) * (100.0f/255.0f) - 50 + shift, -50.0f, 50.0f));
        return highs;
    };
    // Replay weather with the local native map. Deliberately imposing weather
    // here is an offline experiment rather than a claim about the saved day.
    const auto winter = climate(-22);
    check(map.advance(hour, hour + 5, winter, 1), "winter replay failed");
    std::array<std::size_t, 3> results{}; // shallow only, deep, native/unknown policy
    std::size_t covered_town = 0;
    double deep_before = 0, deep_after = 0;
    for (std::size_t i = 0; i < caps.size(); ++i) {
        const auto view = regional_snow_cover(map.layers()[i], RegionClimate::temperate, winter[i], caps[i]);
        if (!view) { ++results[2]; continue; }
        deep_before += view->depth;
        if (view->depth > 0) ++results[1];
        if (view->ground_cover > 0 && view->depth == 0) ++results[0];
        if (caps[i] == 0) {
            near(view->depth, 0);
            near(view->ground_cover, map.layers()[i].ground_cover);
            covered_town += view->ground_cover > 0;
        }
    }
    check(covered_town && results[0] && results[1] && results[2], "missing town, country or disputed coverage");
    std::vector<RegionClimate> regions(climate_texels, RegionClimate::unknown);
    for (unsigned y = 307; y < 316; ++y)
        for (unsigned x = 125; x < 134; ++x)
            regions[(511-y)*climate_side+x] = RegionClimate::temperate;
    // Historical presentation thresholds for the offline reference. An in-game
    // consumer must supply its current settings independently.
    constexpr SnowRenderTemperatures thresholds{-5, -20, -22, -32};
    const auto rendered = regional_snow_texture(original, map, regions, caps, winter, thresholds).value();
    check(rendered == read(expected_path), "winter display differs from independently computed reference");
    std::size_t different = 0;
    for (std::size_t i = 0; i < original.size(); ++i) {
        if (original[i] == rendered[i]) continue;
        check(i >= 128 && (i - 128) % 4 == 0, "unrelated channel or header changed");
        const auto pixel = (i - 128) / 4;
        check(pixel/512 >= 307 && pixel/512 < 316 && pixel%512 >= 125 && pixel%512 < 134,
              "rendered the wrong world cell");
        ++different;
    }
    check(different > 0, "no visible-channel data changed at Nas");
    check(map.advance(hour + 5, hour + 29, climate(20), 0), "warm replay failed");
    for (std::size_t i = 0; i < caps.size(); ++i) {
        const auto view = regional_snow_cover(map.layers()[i], RegionClimate::temperate, winter[i], caps[i]);
        if (view) deep_after += view->depth;
    }
    check(deep_before > deep_after, "summer did not melt accumulated depth");
    const std::vector<float> warm(climate_texels, 16);
    check(map.advance(hour+29, hour+53, warm, 0), "final thaw rejected");
    check(regional_snow_texture(original, map, regions, caps, winter, thresholds).value() == original,
          "thaw left stale snow in the display texture");
    std::cout << "Retained map round-trip: " << saved.size() << " bytes. After the modeled storm: "
              << covered_town << " covered settlement texels, " << results[1] << " with depth, "
              << results[2] << " disputed texels skipped. Depth sum before/after warm spell: "
              << deep_before << " / " << deep_after << ". Nas display texels changed: " << different
              << "; complete thaw restored exact stock DDS.\n";
}
}

int main(int argc, char** argv) try {
    weather_intervals();
    field_weather_intervals();
    regional_thaw_after_field_weather_and_restore();
    dry_thaw_across_snowfall_threshold();
    melt_without_local_accumulation();
    field_weather_short_intervals();
    for (auto region : {pywel::RegionClimate::arid, pywel::RegionClimate::native_permanent_cold, pywel::RegionClimate::unknown})
        check(!pywel::regional_snow_cover({1, 1}, region, -4, 100), "authored zone overwritten");
    for (std::uint8_t cap : std::array<std::uint8_t, 5>{0,25,50,75,100}) {
        const auto snow = pywel::regional_snow_cover({1,1}, pywel::RegionClimate::temperate,-1,cap).value();
        near(snow.depth, cap/100.0f); near(snow.ground_cover, 1);
    }
    if (argc == 5) private_replay(argv[1], argv[2], argv[3], argv[4]);
    else check(argc == 1, "expected history, cap map, stock climate and reference display");
    std::cout << "Regional snow checks passed.\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
