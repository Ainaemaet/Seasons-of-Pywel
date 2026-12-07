#include "native_season_sampler.hpp"
#include "native_clock.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <utility>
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

void verify_grid(AlmanacGameBuild build, std::uint32_t table)
{
    constexpr char path[] = "texture/climate_texture_1.dds";
    std::vector<Range> ranges{
        {object, std::vector<std::uint8_t>(0x40)}, {name, std::vector<std::uint8_t>(8)},
        {text, {std::begin(path), std::end(path)}}
    };
    auto& grid = ranges.front();
    put(grid, 0, image + table);
    put(grid, 0x18, storage);
    put(grid, 0x20, std::uint32_t{512 * 512});
    put(grid, 0x28, name);
    put(grid, 0x38, std::uint32_t{512});
    put(grid, 0x3c, std::uint32_t{512});
    put(ranges[1], 0, text);
    const auto matches = [&] { return is_world_climate_grid(build, image, object, read_bytes, &ranges); };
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
    constexpr std::array nas_riverside{-10141.0f, -4437.0f};
    temperature = 26.0f;
    require(apply_season_to_day_high(temperature, *reading, nas_riverside) && temperature == -14.0f,
            "fixed winter did not reach the visible cooling comparison at Nas Riverside");
    temperature = 26.0f;
    require(apply_season_to_day_high(temperature, *reading, std::array{-10440.0f, -4437.0f})
        && temperature == -6.0f, "winter cooling should blend across the edge");
    temperature = 26.0f;
    require(apply_season_to_day_high(temperature, *reading, std::array{-10481.0f, -4437.0f})
        && temperature == 2.0f, "regional winter cooling leaked outside the comparison area");
    temperature = -45.0f;
    require(apply_season_to_day_high(temperature, *reading) && temperature == -50.0f, "winter exceeded native range");
    settings.fixed_season = Season::summer;
    reading = read_calendar(settings, std::nullopt);
    temperature = 20.0f;
    require(reading && apply_season_to_day_high(temperature, *reading, nas_riverside) && temperature == 24.0f,
            "summer did not use a fresh native sample");
    temperature = 60.0f;
    require(!apply_season_to_day_high(temperature, *reading) && temperature == 60.0f,
            "out-of-range native sample changed");
}

void verify_registered_clock()
{
    constexpr ClientFieldOwnerRoute route{0x70001000, 0x70003000, 0x70004000, 0x70005000, 0x70006000};
    constexpr std::uint64_t registry = 0x70007000, slots = 0x70008000, entry = 0x70009000, fallback = 0x7000a000;
    constexpr std::uint16_t index = 4;
    constexpr auto slot_offset = index * 0x18 + 8;
    const auto range = [](std::uint64_t address, std::size_t bytes) {
        return Range{address, std::vector<std::uint8_t>(bytes)};
    };
    std::vector<Range> memory{
        range(route.frame_owner, 0x1270), range(route.controller, 0x24d), range(route.producer, 0x2c),
        range(route.wrapper, 8), range(route.field, 0x2bc), range(registry, 0x2c),
        range(slots, slot_offset + 8), range(entry, 0x6b),
        range(image + 0x7250f30, 8), range(image + 0x71d8af0, 8),
    };
    auto& owner = memory[0];
    auto& controller = memory[1];
    auto& producer = memory[2];
    auto& wrapper = memory[3];
    auto& field = memory[4];
    auto& entries = memory[5];
    auto& registration_slot = memory[6];
    auto& record = memory[7];
    put(owner, 0x11a0, route.producer);
    put(owner, 0x11c0, route.controller);
    put(owner, 0x1268, route.wrapper);
    put(controller, 0x1b0, route.wrapper);
    controller.bytes[0x24c] = 0x18;
    put(producer, 0x18, route.controller);
    put(producer, 0x20, route.wrapper);
    producer.bytes[0x28] = 1;
    put(wrapper, 0, route.field);
    put(field, 0, image + 0x59ce8a8);
    put(field, 0x2ba, index);
    put(entries, 0x20, slots);
    put(entries, 0x28, std::uint32_t{index + 1});
    put(registration_slot, slot_offset, entry);
    put(record, 0x48, std::uint32_t{60});
    record.bytes[0x6a] = 1;
    put(memory[8], 0, registry);
    put(memory[9], 0, fallback);

    const auto day = [&] {
        return copy_steam_26776744_registered_field_day(image, route.frame_owner, read_bytes, &memory);
    };
    const auto autumn = day();
    require(autumn == RegisteredFieldDay{route, entry, index, 60}, "current registered day refused");
    put(record, 0x4c, std::uint32_t{23});
    put(record, 0x50, std::uint32_t{59});
    put(record, 0x54, std::uint32_t{59});
    put(record, 0x58, std::uint32_t{999});
    require(day() == RegisteredFieldDay{route, entry, index, 60, 86399999},
            "registered clock lost the last millisecond before midnight");
    for (std::size_t offset = 0x4c; offset <= 0x58; offset += 4) put(record, offset, std::uint32_t{0});
    const auto autumn_season = read_calendar(CalendarSettings{}, autumn->day);
    require(autumn_season && autumn_season->season == Season::autumn, "completed autumn day did not reach calendar");
    put(record, 0x48, std::uint32_t{61});
    const auto winter = day();
    require(winter == RegisteredFieldDay{route, entry, index, 61}, "advanced registered day refused");
    const auto winter_season = read_calendar(CalendarSettings{}, winter->day);
    float high = 20.0f;
    require(winter_season && winter_season->season == Season::winter
        && apply_season_to_day_high(high, *winter_season) && high == 8.0f,
        "native registered day did not change the automatic season and temperature");

    const auto current = [&] {
        return is_current_steam_26776744_field(image, *winter, read_bytes, &memory);
    };
    require(current(), "fresh field sample lost its registration");
    for (const auto phase : {0x17, 0x19}) {
        controller.bytes[0x24c] = static_cast<std::uint8_t>(phase);
        require(!day() && !current(), "transition or alternate phase lent a day to the climate sampler");
    }
    controller.bytes[0x24c] = 0x18;
    producer.bytes[0x2b] = 1;
    require(!day() && !current(), "paused clock producer supplied a day");
    producer.bytes[0x2b] = 0;
    put(wrapper, 0, route.field + 8);
    require(!day() && !current(), "replacement field reused a day from the old owner");
    put(wrapper, 0, route.field);
    put(registration_slot, slot_offset, fallback);
    require(!day() && !current(), "the registry fallback supplied a day");
    put(registration_slot, slot_offset, entry);
    record.bytes[0x6a] = 0;
    require(!day() && !current(), "an unregistered field supplied a day");
    record.bytes[0x6a] = 1;
    put(entries, 0x28, std::uint32_t{index});
    require(!day() && !current(), "an out-of-bounds registry slot supplied a day");
    put(entries, 0x28, std::uint32_t{index + 1});
    put(record, 0x48, std::uint32_t{0});
    require(!day() && !current(), "an invalid clock supplied a day");
    record.bytes.pop_back();
    require(!day() && !current(), "a partial clock record supplied a day");
}

}  // namespace

int main(int argc, char** argv)
try {
    require(argc == 2 || argc == 3, "pass the retained and optional 2.06 sampler windows");
    std::ifstream fixture(argv[1], std::ios::binary);
    const auto verify_windows = [&](auto sites, auto matches_profile) {
        std::vector<Range> windows;
        for (const auto& [rva, size] : sites) {
            auto& bytes = windows.emplace_back(Range{image + rva, std::vector<std::uint8_t>(size)}).bytes;
            require(static_cast<bool>(fixture.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))),
                    "incomplete native windows");
        }
        const auto matches = [&] { return matches_profile(image, read_bytes, &windows); };
        require(matches(), "current executable profile refused");
        for (auto& window : windows) {
            for (auto& byte : window.bytes) {
                byte ^= 1;
                require(!matches(), "altered native window admitted");
                byte ^= 1;
            }
        }
    };
    using Window = std::pair<std::uint32_t, std::size_t>;
    verify_windows(std::array<Window, 5>{{
        {0x2931bd0, 31}, {0x29321da, 55}, {0x2932317, 33}, {0xdcd2f7a, 16}, {0xd0220a0, 4}
    }}, matches_steam_26776744_climate_sampler);
    verify_windows(std::array<Window, 8>{{
        {0xc17ee0, 26}, {0xa602c0, 28}, {0xa602e9, 3}, {0xa60301, 12}, {0xb783a0, 15},
        {0xb783c9, 36}, {0x231be20, 43}, {0x57b5d4, 48}
    }}, matches_steam_26776744_registered_clock);
    if (argc == 3) {
        fixture.close();
        fixture.open(argv[2], std::ios::binary);
        verify_windows(std::array<Window, 7>{{
            {0x2a53ab0, 31}, {0x2a540ba, 55}, {0x2a541f7, 33}, {0x880810, 8},
            {0x42b29fa, 8}, {0x42b2a9b, 8}, {0x42b2b3d, 8}
        }}, matches_steam_27031466_climate_sampler);
        std::cout << "2.06 temperature sampler and snow consumers matched the pinned image and refused changed bytes\n";
    }
    verify_grid(AlmanacGameBuild::steam_26776744, steam_26776744_climate_grid_table);
    verify_grid(AlmanacGameBuild::steam_27031466, steam_27031466_climate_grid_table);
    verify_season();
    verify_registered_clock();
    std::cout << "Verified current climate sampler, registered clock and fixed and automatic temperature changes\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
