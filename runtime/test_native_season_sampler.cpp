#include "native_season_sampler.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

using namespace pywel;
constexpr std::uint64_t image = 0x140000000;
constexpr std::uint64_t object = 0x60001000, storage = 0x60002000, name = 0x60003000, text = 0x60004000;

struct Range {
    std::uint64_t address;
    std::vector<std::uint8_t> bytes;
};

void require(bool pass, const char* reason)
{
    if (!pass) {
        throw std::runtime_error(reason);
    }
}

std::size_t read_bytes(void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept
{
    const auto& ranges = *static_cast<const std::vector<Range>*>(context);
    for (const auto& range : ranges) {
        if (address >= range.address && address - range.address <= range.bytes.size()) {
            const auto remaining = std::span(range.bytes).subspan(static_cast<std::size_t>(address - range.address));
            if (out.size() <= remaining.size()) {
                std::ranges::copy(remaining.first(out.size()), out.begin());
                return out.size();
            }
        }
    }
    return 0;
}

template<class T>
void put(Range& range, std::size_t offset, T value)
{
    std::memcpy(range.bytes.data() + offset, &value, sizeof(value));
}

void verify_grid()
{
    constexpr char path[] = "texture/climate_texture_1.dds";
    std::vector<Range> ranges{
        {object, std::vector<std::uint8_t>(0x40)}, {name, std::vector<std::uint8_t>(8)},
        {text, {std::begin(path), std::end(path)}}
    };
    auto& grid = ranges.front();
    put(grid, 0, image + steam_26776744_climate_grid_table);
    put(grid, 0x18, storage);
    put(grid, 0x20, std::uint32_t{512 * 512});
    put(grid, 0x28, name);
    put(grid, 0x38, std::uint32_t{512});
    put(grid, 0x3c, std::uint32_t{512});
    put(ranges[1], 0, text);
    const auto matches = [&] { return is_steam_26776744_world_climate_grid(image, object, read_bytes, &ranges); };
    require(matches(), "qualified climate grid refused");
    for (const auto offset : {0, 0x20, 0x28, 0x38, 0x3c}) {
        grid.bytes[static_cast<std::size_t>(offset)] ^= 1;
        require(!matches(), "unqualified grid accepted");
        grid.bytes[static_cast<std::size_t>(offset)] ^= 1;
    }
    ranges.back().bytes.back() = 1;
    require(!matches(), "prefix of another climate map accepted");
    ranges.back().bytes.pop_back();
    require(!matches(), "incomplete climate map name accepted");
}

void verify_season()
{
    CalendarSettings settings;
    settings.fixed_season = Season::winter;
    auto reading = read_calendar(settings, std::nullopt);
    require(reading.has_value(), "fixed winter unavailable");
    float temperature = 20.0f;
    require(apply_season_to_day_high(temperature, *reading) && temperature == -4.0f, "winter did not cool the sample");
    temperature = -45.0f;
    require(apply_season_to_day_high(temperature, *reading) && temperature == -50.0f, "winter exceeded native range");
    settings.fixed_season = Season::summer;
    reading = read_calendar(settings, std::nullopt);
    temperature = 20.0f;
    require(reading && apply_season_to_day_high(temperature, *reading) && temperature == 24.0f,
            "summer did not use a fresh native sample");
    temperature = 60.0f;
    require(!apply_season_to_day_high(temperature, *reading) && temperature == 60.0f,
            "out-of-range native sample changed");
}

}  // namespace

int main(int argc, char** argv)
try {
    require(argc == 2, "pass the climate sampler windows copied from the pinned executable");
    std::ifstream fixture(argv[1], std::ios::binary);
    std::vector<Range> windows;
    for (const auto [rva, size] : std::array<std::pair<std::uint32_t, std::size_t>, 5>{{
        {0x2931bd0, 31}, {0x29321da, 55}, {0x2932317, 33}, {0xdcd2f7a, 16}, {0xd0220a0, 4}
    }}) {
        auto& bytes = windows.emplace_back(Range{image + rva, std::vector<std::uint8_t>(size)}).bytes;
        require(static_cast<bool>(fixture.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))),
                "incomplete sampler windows");
    }
    const auto matches = [&] { return matches_steam_26776744_climate_sampler(image, read_bytes, &windows); };
    require(matches(), "current executable sampler profile refused");
    for (auto& window : windows) {
        for (auto& byte : window.bytes) {
            byte ^= 1;
            require(!matches(), "altered sampler window admitted");
            byte ^= 1;
        }
    }
    verify_grid();
    verify_season();
    std::cout << "Verified current climate sampler profile, world map identity and fixed seasonal temperature changes\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
