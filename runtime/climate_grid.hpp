#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace pywel {

inline constexpr std::size_t climate_side = 512;
inline constexpr std::size_t climate_texels = climate_side * climate_side;
inline constexpr std::size_t climate_dds_bytes = 128 + climate_texels * 4;

// The native CPU layout reverses row order and puts file byte 0 in bits 24-31.
std::optional<std::vector<std::uint32_t>> decode_climate_grid(std::span<const std::uint8_t> dds);

}  // namespace pywel
