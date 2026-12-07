#pragma once

#include "nas_angler_schedule.hpp"
#include "nas_angler_routes_27031466.hpp"

namespace pywel {

namespace detail {

inline bool on_nas_angler_route(const NasAnglerRoute& route, std::array<float,3> world) noexcept
{
    if (!std::ranges::all_of(world, [](float coordinate) { return std::isfinite(coordinate); })) return false;
    for (const auto leg : {route.outbound, route.returning}) {
        for (std::size_t i = 1; i < leg.size(); ++i) {
            const auto& start = route.waypoints[leg[i - 1]];
            const auto& finish = route.waypoints[leg[i]];
            std::array<double,3> delta{}, segment{};
            double length_squared = 0.0, projection = 0.0;
            for (std::size_t axis = 0; axis < world.size(); ++axis) {
                delta[axis] = double(world[axis]) - start[axis];
                segment[axis] = double(finish[axis]) - start[axis];
                length_squared += segment[axis] * segment[axis];
                projection += delta[axis] * segment[axis];
            }
            const double t = length_squared > 0.0 ? std::clamp(projection / length_squared, 0.0, 1.0) : 0.0;
            double distance_squared = 0.0;
            for (std::size_t axis = 0; axis < world.size(); ++axis) {
                const double distance = delta[axis] - t * segment[axis];
                distance_squared += distance * distance;
            }
            // Keep the two-metre tolerance from the shared inland stop.
            if (distance_squared <= 4.0) return true;
        }
    }
    return false;
}

}  // namespace detail

enum class NasShipyardArchive {
    unavailable, build_26776744, build_26776744_with_paths,
    build_27031466, build_27031466_with_paths,
};

inline constexpr bool nas_shipyard_archive_206(NasShipyardArchive archive) noexcept
{
    return archive == NasShipyardArchive::build_27031466
        || archive == NasShipyardArchive::build_27031466_with_paths;
}

inline constexpr std::uint32_t nas_shipyard_rod_offset(NasShipyardArchive archive) noexcept
{
    return nas_shipyard_archive_206(archive) ? 302 : 356;
}

// Copied identifiers from the selected schedule row. The handle and the row
// index are distinct fields in the shipyard directory.
struct NasShipyardRow {
    std::uint32_t schedule_key;
    std::uint32_t handle;
    std::uint32_t index;
    std::uint32_t point_count;
    bool operator==(const NasShipyardRow&) const = default;
};

// Returns the eligible row's ordinary fishing point at slot zero. Both
// assignment policies already forward selected slots outside this span.
inline std::span<const AnglerSchedulePoint> nas_shipyard_fishing_points(
    NasShipyardArchive archive, NasShipyardRow row) noexcept
{
    constexpr std::uint32_t shipyard = 0x97669a74u;
    if (archive == NasShipyardArchive::unavailable || row.schedule_key != shipyard) return {};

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

// Capture before the game's assignment call. The stored span refers only to
// our immutable archive table. A loaded point changed by another mod passes
// through even if its shipyard row and slot are still the same.
class NasShipyardAssignment {
public:
    NasShipyardAssignment() noexcept = default;
    bool has_fishing_point() const noexcept { return !points_.empty(); }
    NasShipyardAssignment(NasShipyardArchive archive, NasShipyardRow row,
                          const AnglerSchedulePoint& loaded_first) noexcept
    {
        const auto known = nas_shipyard_fishing_points(archive, row);
        if (known.empty()) return;
        const auto& first = known.front();
        if (loaded_first.schedule_key == first.schedule_key && loaded_first.action == first.action
            && loaded_first.point_type == first.point_type
            && std::ranges::equal(loaded_first.category_keys, first.category_keys)) {
            points_ = known;
            // Only the archive-qualified row can use its authored round trip.
            // Other rod rows use a different destination or have no alternate.
            std::span<const detail::NasAnglerRoute> routes;
            if (archive == NasShipyardArchive::build_26776744_with_paths)
                routes = detail::lower_nas_angler_routes;
            else if (archive == NasShipyardArchive::build_27031466_with_paths)
                routes = detail::lower_nas_270_angler_routes;
            const auto route = std::ranges::find(routes, row.index, &detail::NasAnglerRoute::row);
            if (route != routes.end()) route_ = &*route;
        }
    }

    // The resident scheduler returns zero for an available candidate. The
    // actor and point may be released by the native call. Use the copied
    // position, the rechecked selection and the latest local conditions.
    std::uint64_t resident_result(std::uint64_t original, std::uint8_t selected,
                                 std::array<float, 3> position, NasFishingConditions before,
                                 NasFishingConditions after, bool* inland_veto = nullptr) const noexcept
    {
        if (inland_veto) *inland_veto = false;
        if ((original & 0xffu) != 0 || !before.winter_ice() || !after.winter_ice()
            || !before.same_ice_and_revisions(after) || selected >= points_.size())
            return original;
        if (!allow_nas_resident_assignment(true, selected, points_, position, after.season, after.pool_ice))
            return original | 1u;
        // The authored route starts at the bank. Report its veto separately
        // only when the bank rule would have forwarded the decision.
        const bool on_route = route_ && detail::on_nas_angler_route(*route_,position);
        if (inland_veto) *inland_veto = on_route;
        return on_route ? original | 1u : original;
    }

    // Fresh placement returns one on ordinary success. Keep all opaque
    // return bits and the stock failure verdict for an unqualified output.
    std::uint64_t placement_result(std::uint64_t original, AnglerPlacementSelection selection,
                                  std::array<float, 3> position, NasFishingConditions current) const noexcept
    {
        if ((original & 0xffu) != 1 || allow_nas_angler_placement(true, selection, points_, position,
                                                                 current.season, current.pool_ice)) {
            return original;
        }
        return original & ~std::uint64_t{0xff};
    }

private:
    std::span<const AnglerSchedulePoint> points_{};
    const detail::NasAnglerRoute* route_ = nullptr;
};

}  // namespace pywel
