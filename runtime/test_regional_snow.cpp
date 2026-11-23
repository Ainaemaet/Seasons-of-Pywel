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

void private_replay(const char* history_path, const char* caps_path, const char* stock_path, const char* expected_path) {
    const auto saved = read(history_path);
    constexpr double hour = 2202.0117378234863; // retained build 116 map
    auto map = RegionalSnow::restore(saved, hour, 0.92).value();
    check(map.snapshot() == saved, "retained depth or cover changed during import");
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
        const auto view = regional_snow_cover(map.layers()[i], RegionClimate::temperate, true, winter[i], caps[i]);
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
    const auto rendered = regional_snow_texture(original, map, regions, caps, winter, true, thresholds).value();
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
        const auto view = regional_snow_cover(map.layers()[i], RegionClimate::temperate, true, winter[i], caps[i]);
        if (view) deep_after += view->depth;
    }
    check(deep_before > deep_after, "summer did not melt accumulated depth");
    const std::vector<float> warm(climate_texels, 16);
    check(map.advance(hour+29, hour+53, warm, 0), "final thaw rejected");
    check(regional_snow_texture(original, map, regions, caps, winter, false, thresholds).value() == original,
          "thaw left stale snow in the display texture");
    std::cout << "Retained map round-trip: " << saved.size() << " bytes. After the modeled storm: "
              << covered_town << " covered settlement texels, " << results[1] << " with depth, "
              << results[2] << " disputed texels skipped. Depth sum before/after warm spell: "
              << deep_before << " / " << deep_after << ". Nas display texels changed: " << different
              << "; complete thaw restored exact stock DDS.\n";
}
}

int main(int argc, char** argv) {
    weather_intervals();
    for (auto region : {pywel::RegionClimate::arid, pywel::RegionClimate::native_permanent_cold, pywel::RegionClimate::unknown})
        check(!pywel::regional_snow_cover({1, 1}, region, true, -4, 100), "authored zone overwritten");
    for (std::uint8_t cap : std::array<std::uint8_t, 5>{0,25,50,75,100}) {
        const auto snow = pywel::regional_snow_cover({1,1}, pywel::RegionClimate::temperate,true,-1,cap).value();
        near(snow.depth, cap/100.0f); near(snow.ground_cover, 1);
    }
    if (argc == 5) private_replay(argv[1], argv[2], argv[3], argv[4]);
    else check(argc == 1, "expected history, cap map, stock climate and reference display");
    std::cout << "Regional snow checks passed.\n";
}
