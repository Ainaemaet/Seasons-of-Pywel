#pragma once

#include "almanac_game_build.hpp"
#include "native_bytes.hpp"
#include "nas_fishing_270_guards.hpp"

#include <array>

namespace pywel {

struct NasFishingSite {
    std::uint32_t entry;
    std::uint32_t call;
    std::array<std::uint8_t, 9> call_bytes;

    constexpr std::uint32_t return_address() const noexcept { return call + 5; }
};

struct NasFishingSites {
    NasFishingSite resident, placement;

    bool match(std::uint64_t image, NativeRangeReader read, void* context = nullptr) const noexcept
    {
        const auto matches = [=](std::uint32_t offset, const auto& expected) {
            auto copy = expected;
            return image && read && image <= UINT64_MAX - offset - copy.size()
                && read(context, image + offset, copy) == copy.size() && copy == expected;
        };
        const auto target_matches = [](const NasFishingSite& site) {
            return site.call_bytes.front() == 0xe8
                && std::int64_t{site.return_address()}
                    + native_bytes::value_at<std::int32_t>(site.call_bytes, 1) == site.entry;
        };
        constexpr std::array<std::uint8_t, 16> resident_start{
            0x48,0x89,0x5c,0x24,8,0x48,0x89,0x74,0x24,0x10,0x48,0x89,0x7c,0x24,0x20,0x4c};
        constexpr std::array<std::uint8_t, 16> placement_start{
            0x48,0x89,0x5c,0x24,8,0x48,0x89,0x74,0x24,0x18,0x48,0x89,0x7c,0x24,0x20,0x55};
        if (resident.entry == 0x1a56160) {
            for (const auto& guard : fishing270_guards) {
                std::array<std::uint8_t,2048> copy{};
                if (guard.size>copy.size() || !image || !read
                    || read(context,image+guard.rva,std::span(copy).first(guard.size))!=guard.size
                    || !std::equal(copy.begin(),copy.begin()+guard.size,guard.bytes)) return false;
            }
        }
        return target_matches(resident) && target_matches(placement)
            && matches(resident.entry, resident_start) && matches(resident.call, resident.call_bytes)
            && matches(placement.entry, placement_start) && matches(placement.call, placement.call_bytes);
    }
};

inline const NasFishingSites* nas_fishing_sites(AlmanacGameBuild build) noexcept
{
    static constexpr NasFishingSites retained{
        {0x19be850,0x19be27c,{0xe8,0xcf,5,0,0,0x84,0xc0,0x0f,0x85}},
        {0x2abae40,0x2ac4064,{0xe8,0xd7,0x6d,0xff,0xff,0x84,0xc0,0x75,0x2a}}};
    static constexpr NasFishingSites current{
        {0x1a56160,0x1a55b8c,{0xe8,0xcf,5,0,0,0x84,0xc0,0x0f,0x85}},
        {0x2be42d0,0x2bed8be,{0xe8,0x0d,0x6a,0xff,0xff,0x84,0xc0,0x75,0x2a}}};
    switch (build) {
    case AlmanacGameBuild::steam_26776744: return &retained;
    case AlmanacGameBuild::steam_27031466: return &current;
    default: return nullptr;
    }
}

}  // namespace pywel
