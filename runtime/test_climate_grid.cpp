#include "climate_grid.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <iostream>
#include <stdexcept>

namespace {

using Bytes = std::vector<std::uint8_t>;

Bytes read_fixture(const char* path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input || input.tellg() != static_cast<std::streamoff>(pywel::climate_dds_bytes)) {
        throw std::runtime_error("missing or wrong-sized DDS fixture");
    }
    Bytes bytes(pywel::climate_dds_bytes);
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("incomplete DDS fixture");
    }
    return bytes;
}

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void check_fixture(const Bytes& dds)
{
    auto grid = pywel::decode_climate_grid(dds);
    require(grid && grid->size() == pywel::climate_texels, "valid fixture refused");
    for (std::size_t index = 0; index < grid->size(); ++index) {
        const std::size_t row = index / pywel::climate_side;
        const std::size_t column = index % pywel::climate_side;
        const std::size_t offset = 128 + ((511 - row) * 512 + column) * 4;
        auto word = (*grid)[index];
        for (std::size_t channel = 4; channel != 0; --channel, word >>= 8) {
            require((word & 255) == dds[offset + channel - 1], "wrong row or channel order");
        }
    }

    require(!pywel::decode_climate_grid({}), "empty data accepted");
    require(!pywel::decode_climate_grid(std::span(dds).first(dds.size() - 1)), "truncation accepted");
    constexpr std::size_t invalid_offsets[]{12, 28, 32, 84, 92, 112};
    for (const auto offset : invalid_offsets) {
        auto altered = dds;
        altered[offset] ^= 1;
        require(!pywel::decode_climate_grid(altered), "malformed header accepted");
    }
}

void check_day_high()
{
    std::vector<std::uint32_t> grid(pywel::climate_texels);
    const auto set = [&](std::size_t x, std::size_t z, std::uint32_t value) {
        grid[z * pywel::climate_side + x] = (value << 24) | 0xffffffu;
    };
    set(255, 255, 32);
    set(256, 255, 48);
    set(257, 255, 80);
    set(255, 256, 16);
    set(256, 256, 96);
    set(257, 256, 144);
    set(255, 257, 112);
    set(256, 257, 128);
    set(257, 257, 160);
    set(254, 256, 40);

    struct Case { float x, z, expected_byte; };
    constexpr Case cases[]{
        {20.0f, 20.0f, 68.0f},
        {60.0f, 20.0f, 95.0f},
        {20.0f, 60.0f, 88.0f},
        {60.0f, 60.0f, 115.0f},
        {40.0f, 40.0f, 96.0f},
        {-80.0f, 40.0f, 28.0f},
    };
    for (const auto& test : cases) {
        const auto high = pywel::sample_climate_day_high(grid, test.x, test.z);
        const float expected = test.expected_byte * (100.0f / 255.0f) - 50.0f;
        require(high && std::abs(*high - expected) < 0.0001f, "wrong interpolated daily high");
    }
    require(!pywel::sample_climate_day_high({}, 0, 0), "absent grid accepted");
    require(!pywel::sample_climate_day_high(std::span(grid).first(grid.size() - 1), 0, 0),
            "partial grid accepted");
    require(!pywel::sample_climate_day_high(grid, 20400, 0), "positive edge accepted");
    require(!pywel::sample_climate_day_high(grid, 0, -20400), "negative edge accepted");
    require(!pywel::sample_climate_day_high(grid, -20400, 0), "out of bounds X accepted");
    require(!pywel::sample_climate_day_high(grid, 0, 20400), "out of bounds Z accepted");
    require(!pywel::sample_climate_day_high(grid, std::numeric_limits<float>::infinity(), 0),
            "infinite X accepted");
    require(!pywel::sample_climate_day_high(grid, 0, std::numeric_limits<float>::quiet_NaN()),
            "NaN Z accepted");
}

void check_transfer(const Bytes& baseline, const Bytes& winter)
{
    constexpr std::size_t pitch = 2304;
    constexpr std::size_t offset = 512;
    constexpr std::size_t row_bytes = 2048;
    // Omit padding after the last row to exercise the exact accessible limit.
    Bytes staging(offset + pitch * 511 + row_bytes, 0xcd);
    for (std::size_t row = 0; row < 512; ++row) {
        std::copy_n(baseline.data() + 128 + row * row_bytes, row_bytes,
                    staging.data() + offset + row * pitch);
    }
    const pywel::ClimateUploadObservation observation{
        "0002/texture/climate_texture_1.dds", pywel::ClimateUploadFormat::rgba8,
        512, 512, 1, 0, offset, pitch, staging
    };
    const auto original_staging = staging;
    const auto result = pywel::prepare_climate_transfer(baseline, winter, observation);
    require(result.has_value(), "exact climate observation refused");
    require(std::ranges::equal(result->rgba_rows, std::span(winter).subspan(128)),
            "RGBA payload differs from the winter DDS");
    const auto expected = pywel::decode_climate_grid(winter);
    require(expected && result->cpu_words == *expected, "CPU payload differs from the same winter DDS");
    require(staging == original_staging, "native observation was mutated");

    auto rejected = observation;
    rejected.bytes = observation.bytes.first(staging.size() - 1);
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "truncated upload accepted");
    rejected = observation;
    rejected.row_pitch = std::numeric_limits<std::size_t>::max();
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "overflowing row pitch accepted");
    rejected = observation;
    rejected.offset = std::numeric_limits<std::size_t>::max();
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "overflowing offset accepted");
    rejected = observation;
    rejected.height = 256;
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "partial upload accepted");
    rejected = observation;
    rejected.subresource = 1;
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "wrong subresource accepted");
    rejected = observation;
    rejected.format = pywel::ClimateUploadFormat::unknown;
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "unknown layout accepted");
    rejected = observation;
    rejected.asset = "0015/terrain/global/climate_texture_1.dds";
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "wrong asset accepted");

    staging.back() ^= 1;
    require(!pywel::prepare_climate_transfer(baseline, winter, observation), "changed last upload byte accepted");
    staging.back() ^= 1;

    auto edited = winter;
    edited[129] ^= 1;
    require(!pywel::prepare_climate_transfer(baseline, edited, observation), "non-temperature change accepted");
    edited = baseline;
    for (std::size_t at = 128; at < edited.size(); at += 4) {
        if (edited[at] < 255) {
            ++edited[at];
            break;
        }
    }
    require(!pywel::prepare_climate_transfer(baseline, edited, observation), "warmer candidate accepted");
}

}  // namespace

int main(int argc, char** argv)
try {
    if (argc != 3) {
        std::cerr << "usage: test_climate_grid <baseline.dds> <winter.dds>\n";
        return 2;
    }
    const auto baseline = read_fixture(argv[1]);
    const auto winter = read_fixture(argv[2]);
    check_fixture(baseline);
    check_fixture(winter);
    check_transfer(baseline, winter);
    check_day_high();

    const auto control_high = pywel::sample_climate_day_high(*pywel::decode_climate_grid(baseline), -10141, -4437);
    const auto winter_high = pywel::sample_climate_day_high(*pywel::decode_climate_grid(winter), -10141, -4437);
    require(control_high && winter_high, "marked Nas River position refused");
    std::cout << "Verified 524288 native-layout words, 16 malformed DDS checks, "
                 "the paired climate payload, 10 upload or candidate refusals and 14 sampler cases\n"
              << "Nas River daily high in the supplied fixtures: "
              << *control_high << " / " << *winter_high << " C\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
