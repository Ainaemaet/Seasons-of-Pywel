#include "native_snow_weather.hpp"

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
    bool operator==(const WeatherFrame&) const = default;
};

std::optional<WeatherFrame> copy_weather(const Reader& reader, std::uint64_t image) noexcept {
    WeatherFrame f{};
    std::uint64_t table{};
    std::uint8_t retiring{};
    if (!reader.copy(image, 0x71662e0, f.root) || !reader.copy(f.root, 0, table)
        || table != image + 0x61a2a28 || !reader.copy(f.root, 0x60, f.core)
        || !reader.copy(f.core, 0xf70, f.manager) || !reader.copy(f.manager, 0x31, f.direct)
        || !reader.copy(f.manager, 0x60, f.layers) || !reader.copy(f.layers, 0x20, f.weather)
        || !reader.copy(f.weather, 0x15, retiring) || retiring
        || !reader.copy(f.weather, 0x16c, f.snow_rain)) return {};
    if (!f.direct && (!reader.copy(f.manager, 0x100, f.clock) || !reader.copy(f.clock, 0xcc, f.altitude)
        || !reader.copy(f.layers, 0x28, f.atmosphere) || !reader.copy(f.atmosphere, 0x15, retiring) || retiring
        || !reader.copy(f.atmosphere, 0xbc, f.cloud_height))) return {};
    return f;
}

} // namespace

std::optional<LocalPrecipitation> read_local_precipitation(
    AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read, void* context) noexcept {
    if (build != AlmanacGameBuild::steam_26776744 || !image || image > UINT64_MAX - 0x71662e8) return {};
    const Reader reader{read, context};
    // The effect component resolves both getters through this root method.
    std::uint64_t core_getter{};
    if (!reader.copy(image, 0x61a2a88, core_getter) || core_getter != image + 0x7d8060) return {};
    const auto f = copy_weather(reader, image);
    if (!f || f != copy_weather(reader, image) || !std::isfinite(f->altitude) || !std::isfinite(f->cloud_height)
        || !std::isfinite(f->snow_rain[0]) || !std::isfinite(f->snow_rain[1])) return {};
    // The two native getters use the same 50-unit fade above the cloud height.
    const float scale = f->direct ? 1.0f : 1.0f - std::clamp((f->altitude - f->cloud_height) / 50.0f, 0.0f, 1.0f);
    return LocalPrecipitation{std::clamp(f->snow_rain[1] * scale, 0.0f, 1.0f),
                              std::clamp(f->snow_rain[0] * scale, 0.0f, 1.0f)};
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

} // namespace pywel
