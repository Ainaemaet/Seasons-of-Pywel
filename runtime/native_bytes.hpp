#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace pywel {

struct CopiedNativeBytes {
    std::uint64_t address;
    std::span<const std::uint8_t> bytes;
};

// The provider copies into caller-owned storage and returns the byte count.
using NativeRangeReader = std::size_t (*)(void* context, std::uint64_t address,
                                          std::span<std::uint8_t> destination) noexcept;

namespace native_bytes {

inline bool present(CopiedNativeBytes range, std::size_t minimum) noexcept
{
    return range.address != 0 && range.bytes.size() >= minimum;
}

// The decoder must check the extent of the copied range before using this.
template<class T>
T value_at(std::span<const std::uint8_t> bytes, std::size_t offset) noexcept
{
    static_assert(std::endian::native == std::endian::little);
    T value;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

}  // namespace native_bytes
}  // namespace pywel
