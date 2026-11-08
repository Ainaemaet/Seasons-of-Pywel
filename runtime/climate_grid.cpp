#include "climate_grid.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace pywel {
namespace {

std::uint32_t little_endian_word(const std::uint8_t* bytes)
{
    return std::uint32_t{bytes[0]} | (std::uint32_t{bytes[1]} << 8)
        | (std::uint32_t{bytes[2]} << 16) | (std::uint32_t{bytes[3]} << 24);
}

bool admitted_header(std::span<const std::uint8_t> dds)
{
    constexpr std::array format{32u, 0x41u, 0u, 32u, 0xffu, 0xff00u, 0xff0000u, 0xff000000u};
    constexpr std::array dimensions{124u, 0x2100fu, 512u, 512u, 2048u, 1u, 1u};
    if (dds.size() != climate_dds_bytes || little_endian_word(dds.data()) != 0x20534444u) {
        return false;
    }
    for (std::size_t i = 0; i < dimensions.size(); ++i) {
        if (little_endian_word(dds.data() + 4 + i * 4) != dimensions[i]) {
            return false;
        }
    }
    for (std::size_t i = 0; i < format.size(); ++i) {
        if (little_endian_word(dds.data() + 76 + i * 4) != format[i]) {
            return false;
        }
    }
    for (std::size_t offset = 32; offset < 48; offset += 4) {
        if (little_endian_word(dds.data() + offset) != 0) {
            return false;
        }
    }
    return little_endian_word(dds.data() + 108) == 0x1000u
        && little_endian_word(dds.data() + 112) == 0u;
}

}  // namespace

std::optional<std::vector<std::uint32_t>> decode_climate_grid(std::span<const std::uint8_t> dds)
{
    if (!admitted_header(dds)) {
        return std::nullopt;
    }
    std::vector<std::uint32_t> grid(climate_texels);
    const auto* file_pixel = dds.data() + 128;
    for (std::size_t row = 0; row < climate_side; ++row) {
        const std::size_t grid_row = (climate_side - 1 - row) * climate_side;
        for (std::size_t column = 0; column < climate_side; ++column, file_pixel += 4) {
            grid[grid_row + column] = (std::uint32_t{file_pixel[0]} << 24)
                | (std::uint32_t{file_pixel[1]} << 16)
                | (std::uint32_t{file_pixel[2]} << 8) | std::uint32_t{file_pixel[3]};
        }
    }
    return grid;
}

std::optional<ClimateTransfer> prepare_climate_transfer(
    std::span<const std::uint8_t> baseline,
    std::span<const std::uint8_t> winter,
    const ClimateUploadObservation& upload)
{
    constexpr std::size_t dds_header_bytes = 128;
    constexpr std::size_t row_bytes = climate_side * 4;
    if (upload.asset != "0002/texture/climate_texture_1.dds"
            || upload.format != ClimateUploadFormat::rgba8
            || upload.width != climate_side || upload.height != climate_side
            || upload.depth != 1 || upload.subresource != 0
            || upload.row_pitch < row_bytes || upload.offset > upload.bytes.size()) {
        return std::nullopt;
    }

    const auto available = upload.bytes.size() - upload.offset;
    if (available < row_bytes || upload.row_pitch > (available - row_bytes) / (climate_side - 1)) {
        return std::nullopt;
    }
    if (!admitted_header(baseline) || winter.size() != baseline.size()
            || !std::ranges::equal(baseline.first(dds_header_bytes), winter.first(dds_header_bytes))) {
        return std::nullopt;
    }

    const auto native_pixels = baseline.subspan(dds_header_bytes);
    const auto winter_pixels = winter.subspan(dds_header_bytes);
    for (std::size_t row = 0; row < climate_side; ++row) {
        const auto native_row = native_pixels.subspan(row * row_bytes, row_bytes);
        const auto observed_row = upload.bytes.subspan(upload.offset + row * upload.row_pitch, row_bytes);
        if (!std::ranges::equal(native_row, observed_row)) {
            return std::nullopt;
        }
    }
    for (std::size_t pixel = 0; pixel < native_pixels.size(); pixel += 4) {
        if (winter_pixels[pixel] > native_pixels[pixel]
                || !std::ranges::equal(native_pixels.subspan(pixel + 1, 3),
                                       winter_pixels.subspan(pixel + 1, 3))) {
            return std::nullopt;
        }
    }

    auto grid = decode_climate_grid(winter);
    if (!grid) {
        return std::nullopt;
    }
    return ClimateTransfer{std::move(*grid), {winter_pixels.begin(), winter_pixels.end()}};
}

}  // namespace pywel
