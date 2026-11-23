#pragma once

#include "nas_angler_schedule.hpp"

namespace pywel {

enum class NasShipyardArchive { unavailable, build_26776744 };

// Copied identifiers from the selected schedule row. The handle and the row
// index are distinct fields in the shipyard directory.
struct NasShipyardRow {
    std::uint32_t schedule_key;
    std::uint32_t handle;
    std::uint32_t index;
    std::uint32_t point_count;
};

// Returns the eligible row's ordinary fishing point at slot zero. Both
// assignment policies already forward selected slots outside this span.
inline std::span<const AnglerSchedulePoint> nas_shipyard_fishing_points(
    NasShipyardArchive archive, NasShipyardRow row) noexcept
{
    constexpr std::uint32_t shipyard = 0x97669a74u;
    if (archive != NasShipyardArchive::build_26776744 || row.schedule_key != shipyard) return {};

    static constexpr std::array<std::uint32_t, 1> fishing{0x75cc7cceu};
    struct FishingRow {
        std::uint32_t index, handle, count;
        AnglerSchedulePoint point;
        constexpr FishingRow(std::uint32_t i, std::uint32_t h, std::uint32_t n, std::uint32_t action)
            : index(i), handle(h), count(n), point{0x97669a74u, 0, action, fishing} {}
    };
    // All 22 occurrences of the fishing category in the verified base
    // shipyard asset belong to first points. The archive includes 60 rows.
    static constexpr FishingRow rows[]{
        { 0,   0, 2, 0xa081344a}, { 1,   4, 2, 0xec28f231}, { 3,  12, 2, 0xa19b5ed4},
        { 4,  16, 2, 0xa081344a}, { 5,  20, 2, 0xec28f231}, { 7,  28, 1, 0x4d4ff8dc},
        { 8,  32, 2, 0x06ab956a}, { 9,  36, 1, 0x6573fbe9}, {10,  40, 1, 0xdf3b0bf7},
        {11,  44, 2, 0xa081344a}, {12,  48, 2, 0xec28f231}, {13,  52, 2, 0xec28f231},
        {14,  56, 1, 0xdf3b0bf7}, {15,  60, 2, 0x3d97427f}, {16,  64, 2, 0x3d97427f},
        {19,  76, 2, 0xa081344a}, {20,  80, 2, 0x6573fbe9}, {21,  84, 2, 0xa19b5ed4},
        {22,  88, 2, 0xec28f231}, {23,  92, 2, 0xec28f231}, {25, 100, 2, 0xa081344a},
        {55, 224, 2, 0xec28f231},
    };
    for (const auto& entry : rows) {
        if (entry.index == row.index && entry.handle == row.handle && entry.count == row.point_count) {
            return {&entry.point, 1};
        }
    }
    return {};
}

}  // namespace pywel
