#include "native_season_sampler.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string_view>

namespace pywel {
namespace {

constexpr std::string_view climate_path = "texture/climate_texture_1.dds";
constexpr std::uint32_t grid_side = 512;

struct ClimateLayout {
    std::uint32_t grid_table, root_global, root_table, core_getter;
    std::uint32_t layers_table, primary_weather_table, weather_table, reference_table, graphics_table;
    std::uint16_t manager;
};

constexpr ClimateLayout climate_26776744{
    steam_26776744_climate_grid_table, 0x71662e0, 0x61a2a28, 0x7d8060,
    0x6139228, 0x61399f8, 0x61378d0, 0x60763e8, 0x61b4bc8, 0xf70
};
constexpr ClimateLayout climate_27031466{
    steam_27031466_climate_grid_table, 0x730a228, 0x632e2d8, 0x8105d0,
    0x62c6f98, 0x62c4958, 0x62c4950, 0x6202778, 0x6340108, 0xf48
};

constexpr const ClimateLayout* climate_layout(AlmanacGameBuild build) noexcept
{
    if (build == AlmanacGameBuild::steam_26776744) return &climate_26776744;
    if (build == AlmanacGameBuild::steam_27031466) return &climate_27031466;
    return nullptr;
}

bool copy(NativeRangeReader read, void* context, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    return read && address && address <= std::numeric_limits<std::uint64_t>::max() - bytes.size()
        && read(context, address, bytes) == bytes.size();
}

std::optional<std::uint64_t> named_path(std::uint64_t name, NativeRangeReader read, void* context) noexcept
{
    std::array<std::uint8_t, 8> string{};
    std::array<std::uint8_t, climate_path.size() + 1> path{};
    if (!copy(read, context, name, string)) return {};
    const auto text = native_bytes::value_at<std::uint64_t>(string, 0);
    if (!copy(read, context, text, path) || path.back() != 0
        || !std::ranges::equal(climate_path, std::span(path).first(climate_path.size()))) return {};
    return text;
}

std::uint64_t pointer_at(NativeRangeReader read, void* context, std::uint64_t base, std::uint32_t offset) noexcept
{
    std::array<std::uint8_t, 8> bytes{};
    if (!base || base > UINT64_MAX - offset || !copy(read, context, base + offset, bytes)) return 0;
    return native_bytes::value_at<std::uint64_t>(bytes, 0);
}

}  // namespace

bool matches_steam_26776744_climate_sampler(std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    constexpr auto entry = std::to_array<std::uint8_t>({
        0x40, 0x55, 0x56, 0x57, 0x48, 0x8d, 0x6c, 0x24, 0xe0, 0x48, 0x81, 0xec, 0x20, 0x01, 0, 0,
        0x48, 0x8b, 0x79, 0x18, 0x49, 0x8b, 0xf0, 0x4c, 0x8b, 0xc1, 0x48, 0x85, 0xff, 0x75, 0x19
    });
    constexpr auto high = std::to_array<std::uint8_t>({
        0xc5, 0xc2, 0x58, 0xcf, 0xc5, 0xf2, 0x5c, 0x15, 0x7a, 0x1c, 0x89, 0x03, 0xc5, 0xea, 0x59, 0x15,
        0x3a, 0x21, 0x89, 0x03, 0xc5, 0xea, 0x5d, 0x25, 0x32, 0x21, 0x89, 0x03, 0xc5, 0xfa, 0x10, 0x0d,
        0x8a, 0x26, 0x89, 0x03, 0xc5, 0xfa, 0x10, 0x54, 0x24, 0x64, 0xc5, 0xfa, 0x10, 0x7d, 0x58, 0xc5,
        0xf2, 0x5f, 0xcc, 0xc5, 0xfa, 0x11, 0x0e
    });
    constexpr auto finish = std::to_array<std::uint8_t>({
        0xb0, 0x01, 0x4c, 0x8b, 0xb4, 0x24, 0x18, 0x01, 0, 0, 0xc4, 0xc1, 0x7a, 0x5d, 0xcd, 0xc5,
        0x78, 0x28, 0xac, 0x24, 0x90, 0, 0, 0, 0xc5, 0x82, 0x5f, 0xc9, 0xc5, 0xfa, 0x11, 0x4e, 0x0c
    });
    if (!image || image > std::numeric_limits<std::uint64_t>::max() - 0xdcd2f8d) {
        return false;
    }
    const auto matches = [&](std::uint32_t rva, const auto& pattern) {
        std::array<std::uint8_t, high.size()> bytes{};
        const auto window = std::span(bytes).first(pattern.size());
        return copy(read, context, image + rva, window) && std::ranges::equal(window, pattern);
    };
    return matches(steam_26776744_climate_sampler, entry)
        && matches(0x29321da, high)
        && matches(0x2932317, finish)
        && matches(0xdcd2f7a, std::to_array<std::uint8_t>({
            0x8b, 0x35, 0x20, 0xf1, 0x34, 0xff, 0x81, 0xee, 0xfc, 0xf7, 0xff, 0xff, 0x48, 0x8d, 0x0c, 0x37
        }))
        && matches(0xd0220a0, std::to_array<std::uint8_t>({0x24, 0xf8, 0xff, 0xff}));
}

bool matches_steam_27031466_climate_sampler(std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    if (!image || image > UINT64_MAX - 0x42b2c35) return false;
    const auto matches = [&](std::uint32_t at, const auto& expected) {
        std::array<std::uint8_t, 56> bytes{};
        const auto window = std::span(bytes).first(expected.size());
        return copy(read, context, image + at, window) && std::ranges::equal(window, expected);
    };
    return matches(steam_27031466_climate_sampler, std::to_array<std::uint8_t>({0x40,0x55,0x56,0x57,0x48,0x8d,0x6c,0x24,0xe0,0x48,0x81,0xec,0x20,0x1,0x0,0x0,0x48,0x8b,0x79,0x18,0x49,0x8b,0xf0,0x4c,0x8b,0xc1,0x48,0x85,0xff,0x75,0x19})) && matches(0x2a540ba, std::to_array<std::uint8_t>({0xc5,0xc2,0x58,0xcf,0xc5,0xf2,0x5c,0x15,0xa6,0xb2,0x8f,0x3,0xc5,0xea,0x59,0x15,0x62,0xb7,0x8f,0x3,0xc5,0xea,0x5d,0x25,0x5a,0xb7,0x8f,0x3,0xc5,0xfa,0x10,0xd,0xb2,0xbc,0x8f,0x3,0xc5,0xfa,0x10,0x54,0x24,0x64,0xc5,0xfa,0x10,0x7d,0x58,0xc5,0xf2,0x5f,0xcc,0xc5,0xfa,0x11,0xe})) && matches(0x2a541f7, std::to_array<std::uint8_t>({0xb0,0x1,0x4c,0x8b,0xb4,0x24,0x18,0x1,0x0,0x0,0xc4,0xc1,0x7a,0x5d,0xcd,0xc5,0x78,0x28,0xac,0x24,0x90,0x0,0x0,0x0,0xc5,0x82,0x5f,0xc9,0xc5,0xfa,0x11,0x4e,0xc})) && matches(0x880810, std::to_array<std::uint8_t>({0xe8,0x9b,0x32,0x1d,0x2,0xf,0xb6,0xc0}))
        && matches(0x42b29fa, std::to_array<std::uint8_t>({0xe8,0xb1,0x10,0x7a,0xfe,0x84,0xc0,0x75}))
        && matches(0x42b2a9b, std::to_array<std::uint8_t>({0xe8,0x10,0x10,0x7a,0xfe,0x84,0xc0,0x75}))
        && matches(0x42b2b3d, std::to_array<std::uint8_t>({0xe8,0x6e,0xf,0x7a,0xfe,0x84,0xc0,0x75}));
}

bool is_world_climate_grid(
    AlmanacGameBuild build, std::uint64_t image, std::uint64_t grid, NativeRangeReader read, void* context,
    WorldClimateGridLayout* layout) noexcept
{
    using native_bytes::value_at;
    std::array<std::uint8_t, 0x40> object{};
    const auto profile = climate_layout(build);
    if (!profile || !image || image > UINT64_MAX - profile->grid_table
        || !copy(read, context, grid, object)
        || value_at<std::uint64_t>(object, 0) != image + profile->grid_table
        || value_at<std::uint64_t>(object, 0x18) == 0
        || value_at<std::uint32_t>(object, 0x20) != grid_side * grid_side
        || value_at<std::uint32_t>(object, 0x38) != grid_side
        || value_at<std::uint32_t>(object, 0x3c) != grid_side) {
        return false;
    }

    const bool named = named_path(value_at<std::uint64_t>(object, 0x28), read, context).has_value();
    if (named && layout) {
        *layout = {value_at<std::uint64_t>(object, 0x18), value_at<float>(object, 0x30), value_at<float>(object, 0x34)};
    }
    return named;
}

bool is_steam_26776744_world_climate_grid(
    std::uint64_t image, std::uint64_t grid, NativeRangeReader read, void* context,
    WorldClimateGridLayout* layout) noexcept
{
    return is_world_climate_grid(AlmanacGameBuild::steam_26776744, image, grid, read, context, layout);
}

std::optional<ActiveWeatherLayer> read_weather_layer(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    const auto profile = climate_layout(build);
    if (!profile || !image || image > UINT64_MAX - profile->root_global - 8) return {};
    if (build == AlmanacGameBuild::steam_27031466
        && pointer_at(read, context, image, profile->root_table + 0x60) != image + profile->core_getter) return {};
    ActiveWeatherLayer world;
    world.root = pointer_at(read, context, image, profile->root_global);
    if (pointer_at(read, context, world.root, 0) != image + profile->root_table) return {};
    world.core = pointer_at(read, context, world.root, 0x60);
    world.manager = pointer_at(read, context, world.core, profile->manager);
    world.layers = pointer_at(read, context, world.manager, 0x60);
    world.weather = pointer_at(read, context, world.layers, 0x20);
    std::array<std::uint8_t, 1> retiring{};
    if (!world.weather || world.weather > UINT64_MAX - 0x15
        || !copy(read, context, world.weather + 0x15, retiring) || retiring[0]) return {};
    return world;
}

std::optional<ResidentClimateTexture> read_resident_climate_texture(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    using native_bytes::value_at;
    const auto profile = climate_layout(build);
    if (!profile) return {};
    const auto capture = [&]() -> std::optional<ResidentClimateTexture> {
        const auto world = read_weather_layer(build, image, read, context);
        if (!world || world->weather < 0x28 || world->weather > UINT64_MAX - 0x18
            || pointer_at(read, context, world->layers, 0) != image + profile->layers_table
            || pointer_at(read, context, world->weather - 0x28, 0) != image + profile->primary_weather_table
            || pointer_at(read, context, world->weather, 0) != image + profile->weather_table) return {};
        // The active weather interface starts at instance+0x28. The constructor
        // places the named climate_texture_1 reference at instance+0x40.
        std::array<std::uint8_t, 0x38> ref{}, owner{};
        std::array<std::uint8_t, 0x108> graphics{};
        if (!copy(read, context, world->weather + 0x18, ref)
            || value_at<std::uint64_t>(ref,0) != image + profile->reference_table) return {};
        const auto name = value_at<std::uint64_t>(ref,0x28);
        const auto text = named_path(name,read,context);
        const auto outer = value_at<std::uint64_t>(ref,0x30);
        if (!text || !copy(read,context,outer,owner)) return {};
        const auto inner = value_at<std::uint64_t>(owner,0x30);
        if (!copy(read,context,inner,graphics) || value_at<std::uint64_t>(graphics,0) != image + profile->graphics_table
            || value_at<std::uint64_t>(graphics,0x10) != outer || !graphics[0xae]) return {};
        const auto resource = value_at<std::uint64_t>(graphics,0x100);
        if (!resource) return {};
        return ResidentClimateTexture{*world,name,*text,outer,inner,resource};
    };
    const auto first = capture();
    return first && first == capture() ? first : std::nullopt;
}

bool apply_season_to_day_high(float& native_high, const SeasonReading& calendar,
                             std::optional<std::array<float, 2>> world_position_xz) noexcept
{
    if (!std::isfinite(native_high) || native_high < -50.0f || native_high > 50.0f
        || !std::isfinite(calendar.temperature_shift_c)) {
        return false;
    }
    float shift = calendar.temperature_shift_c;
    if (!calendar.day && calendar.season == Season::winter && world_position_xz) {
        const auto [x, z] = *world_position_xz;
        if (std::isfinite(x) && std::isfinite(z)) {
            // The independently verified Nas Riverside cooling comparison used
            // a 9x9 patch of 80-unit texels. Use the same cooling in its interior
            // and blend the outer texel back into the general Winter setting.
            const float distance = std::min({x + 10480.0f, -9760.0f - x, z + 4800.0f, -4080.0f - z});
            const float weight = std::clamp(distance / 80.0f, 0.0f, 1.0f);
            shift = std::lerp(shift, -40.0f, weight);
        }
    }
    native_high = std::clamp(native_high + shift, -50.0f, 50.0f);
    return true;
}

}  // namespace pywel
