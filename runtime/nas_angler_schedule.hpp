#pragma once

#include "seasonal_policy.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>

namespace pywel {

enum class AnglerScheduleCheck { resident_candidate, fresh_placement };

struct AnglerSchedulePoint {
    std::uint32_t schedule_key;
    std::uint8_t point_type;
    std::uint32_t action;
    std::span<const std::uint32_t> category_keys;
};

struct AnglerPlacementSelection {
    std::uint8_t activity;
    std::array<std::uint8_t, 2> selected;
    std::array<std::uint8_t, 2> placed;
};

struct NasFishingConditions {
    std::optional<Season> season;
    std::optional<IceCover> pool_ice;
    std::uint64_t calendar_revision = 0;
    std::uint64_t resident_cover_revision = 0;
    std::uint64_t authored_cover_revision = 0;

    bool same_ice_and_revisions(const NasFishingConditions& other) const noexcept {
        return pool_ice == other.pool_ice && calendar_revision == other.calendar_revision
            && resident_cover_revision == other.resident_cover_revision
            && authored_cover_revision == other.authored_cover_revision;
    }

    bool winter_ice() const noexcept {
        return season == Season::winter && pool_ice && valid_ice_cover(*pool_ice)
            && *pool_ice != IceCover::open;
    }
};

namespace detail {
// The game supplies its own eligibility result, the selected point, and the
// actor position (resident) or proposed spawn position (fresh placement).
// The caller supplies the season and cover in effect for this water body.
inline bool allow_nas_angler_assignment(
    bool game_allows, AnglerScheduleCheck check, const AnglerSchedulePoint& point,
    std::array<float, 3> world, std::optional<Season> season, std::optional<IceCover> pool_ice) noexcept
{
    if (!game_allows || !NasFishingConditions{season, pool_ice}.winter_ice() || point.schedule_key != 0x97669a74u
        || point.point_type != 0 || !point.action || point.category_keys.size() > 32
        || std::ranges::find(point.category_keys, 0x75cc7cceu) == point.category_keys.end()) {
        return game_allows;
    }

    // Build 129 used a narrower height window for initial placement.
    double height_limit;
    switch (check) {
    case AnglerScheduleCheck::resident_candidate: height_limit = 20.0; break;
    case AnglerScheduleCheck::fresh_placement: height_limit = 5.0; break;
    default: return game_allows;
    }
    constexpr double surface_y = 514.4114739160775;
    if (!std::isfinite(world[0]) || !std::isfinite(world[1]) || !std::isfinite(world[2])
        || std::abs(world[1] - surface_y) > height_limit) {
        return game_allows;
    }

    // Current shipyard fishing stands in west-to-east order. The lower pool
    // covers a 12 m radius along each consecutive segment, including its ends.
    static constexpr std::array<std::array<float, 2>, 13> banks{{
        {-10100.615234375f, -4416.32763671875f}, {-10099.396484375f, -4415.6328125f},
        {-10097.8330078125f, -4415.84375f}, {-10081.326171875f, -4411.29296875f},
        {-10080.43359375f, -4413.6044921875f}, {-10076.0146484375f, -4408.22265625f},
        {-10075.5615234375f, -4406.869140625f}, {-10056.765625f, -4403.3564453125f},
        {-10055.5107421875f, -4403.998046875f}, {-10050.544921875f, -4402.71728515625f},
        {-10049.23046875f, -4401.86767578125f}, {-10048.0703125f, -4401.36572265625f},
        {-10044.7958984375f, -4400.68505859375f},
    }};
    for (std::size_t i = 0; i < banks.size(); ++i) {
        const auto& bank = banks[i];
        double dx = double(world[0]) - bank[0];
        double dz = double(world[2]) - bank[1];
        // Residents can walk between stands. New spawns use the authored
        // stands themselves and keep the original placement radius.
        if (check == AnglerScheduleCheck::resident_candidate && i > 0) {
            const double sx = double(banks[i - 1][0]) - bank[0];
            const double sz = double(banks[i - 1][1]) - bank[1];
            const double t = std::clamp((dx * sx + dz * sz) / (sx * sx + sz * sz), 0.0, 1.0);
            dx -= t * sx;
            dz -= t * sz;
        }
        if (dx * dx + dz * dz <= 144.0) return false;
    }
    return game_allows;
}
}  // namespace detail

inline bool allow_nas_resident_assignment(
    bool game_allows, std::uint8_t selected, std::span<const AnglerSchedulePoint> points,
    std::array<float, 3> world, std::optional<Season> season, std::optional<IceCover> pool_ice) noexcept
{
    if (!game_allows || points.size() > 255 || selected >= points.size()) return game_allows;
    return detail::allow_nas_angler_assignment(true, AnglerScheduleCheck::resident_candidate,
        points[selected], world, season, pool_ice);
}

// Fresh placement returns a point/child pair twice. Use the selected slot
// only after both outputs agree on an ordinary activity. A failed native
// placement has no usable outputs.
inline bool allow_nas_angler_placement(
    bool game_allows, AnglerPlacementSelection selection, std::span<const AnglerSchedulePoint> points,
    std::array<float, 3> world, std::optional<Season> season, std::optional<IceCover> pool_ice) noexcept
{
    if (!game_allows || selection.activity != 1 || selection.selected != selection.placed
        || selection.selected[1] != 0 || points.size() > 255 || selection.selected[0] >= points.size()) {
        return game_allows;
    }
    return detail::allow_nas_angler_assignment(true, AnglerScheduleCheck::fresh_placement,
        points[selection.selected[0]], world, season, pool_ice);
}

}  // namespace pywel
