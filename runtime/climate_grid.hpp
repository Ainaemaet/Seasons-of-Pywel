#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace pywel {

inline constexpr std::size_t climate_side = 512;
inline constexpr std::size_t climate_texels = climate_side * climate_side;
inline constexpr std::size_t climate_dds_bytes = 128 + climate_texels * 4;

// The native CPU layout reverses row order and puts file byte 0 in bits 24-31.
std::optional<std::vector<std::uint32_t>> decode_climate_grid(std::span<const std::uint8_t> dds);

// Sample the default 80-unit map using the 2.04.08 CPU sampler geometry.
std::optional<float> sample_climate_day_high(
    std::span<const std::uint32_t> words, float world_x, float world_z) noexcept;

enum class ClimateUploadFormat { unknown, rgba8 };

struct ClimateUploadObservation {
    std::string_view asset;
    ClimateUploadFormat format;
    std::size_t width, height, depth, subresource;
    std::size_t offset, row_pitch;
    std::span<const std::uint8_t> bytes;
};

struct ClimateTransfer {
    std::vector<std::uint32_t> cpu_words;
    std::vector<std::uint8_t> rgba_rows;
};

// The baseline must come from the admitted local archive. The observation
// is an immutable copy of a completed named upload, including row padding.
std::optional<ClimateTransfer> prepare_climate_transfer(
    std::span<const std::uint8_t> baseline,
    std::span<const std::uint8_t> winter,
    const ClimateUploadObservation& upload);

}  // namespace pywel
