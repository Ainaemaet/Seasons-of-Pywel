#include "nas_angler_schedule.hpp"

#include <fstream>
#include <iostream>
#include <limits>

using namespace pywel;

namespace {
constexpr std::array<std::uint32_t, 1> fishing{0x75cc7cce};
constexpr AnglerSchedulePoint rod{0x97669a74, 0, 0x4d4ff8dc, fishing};
constexpr AnglerSchedulePoint evening{0x97669a74, 6, 0, {}};
constexpr std::array row{rod, evening};
constexpr std::array<float, 3> bank{-10076.f, 515.86969f, -4408.0786f};
constexpr AnglerPlacementSelection ordinary{1, {0, 0}, {0, 0}};

bool controls()
{
    const auto allowed = [](auto point, std::optional<Season> season, std::optional<IceCover> ice) {
        return allow_nas_resident_assignment(true, 0, std::span(&point,1), bank, season, ice);
    };
    for (const auto ice : {IceCover::thin, IceCover::thick, IceCover::solid}) {
        if (allowed(rod, Season::winter, ice)
            || !allowed(evening, Season::winter, ice)
            || !allowed(rod, Season::spring, ice) || !allowed(rod, Season::summer, ice)
            || !allowed(rod, Season::autumn, ice)) return false;
    }
    auto other = rod;
    other.schedule_key++;
    if (!allowed(other, Season::winter, IceCover::thick) || !allowed(rod, {}, IceCover::thick)
        || !allowed(rod, Season::winter, {}) || !allowed(rod, Season::winter, IceCover::open)
        || !allowed(rod, Season::winter, static_cast<IceCover>(99))
        || allow_nas_resident_assignment(false, 0, row, bank, Season::spring, IceCover::open)
        || !allow_nas_resident_assignment(true, 255, row, bank, Season::winter, IceCover::solid)
        || !allow_nas_resident_assignment(true, 2, row, bank, Season::winter, IceCover::solid)) return false;
    other = rod;
    other.point_type = 6;
    if (!allowed(other, Season::winter, IceCover::thick)) return false;
    other = rod;
    other.category_keys = {};
    if (!allowed(other, Season::winter, IceCover::thick)) return false;
    other = rod;
    other.action = 0;
    if (!allowed(other, Season::winter, IceCover::thick)) return false;

    const auto fresh = [](AnglerPlacementSelection selected, std::array<float,3> pos) {
        return allow_nas_angler_placement(true, selected, row, pos, Season::winter, IceCover::solid);
    };
    if (fresh(ordinary, bank) || !fresh({1,{1,0},{1,0}}, bank) || !fresh({0,{0,0},{0,0}}, bank)
        || !fresh({1,{0,0},{1,0}}, bank) || !fresh({1,{0,1},{0,1}}, bank)
        || !fresh({1,{8,0},{8,0}}, bank) || !fresh({1,{255,255},{255,255}}, bank)
        || allow_nas_angler_placement(false, ordinary, row, bank, Season::winter, IceCover::thick)) return false;
    auto pos = bank;
    pos[1] = 523.f;
    if (!fresh(ordinary, pos)
        || allow_nas_resident_assignment(true, 0, row, pos, Season::winter, IceCover::thick)) return false;
    pos[1] = 540.f;
    if (!allow_nas_resident_assignment(true, 0, row, pos, Season::winter, IceCover::thick)) return false;
    for (unsigned i = 0; i < 3; ++i) {
        pos = bank;
        pos[i] = std::numeric_limits<float>::quiet_NaN();
        if (!fresh(ordinary, pos)) return false;
    }
    return true;
}

bool between_fishing_stands()
{
    // Sample both sides of the two longest intervals between rod stands.
    // Each position is over the lower pool and outside every placement disk.
    constexpr std::array<std::array<float, 3>, 4> positions{{
        {-10064.05f, 515.f, -4416.42f}, {-10068.28f, 515.f, -4393.81f},
        {-10086.52f, 515.f, -4424.65f}, {-10092.64f, 515.f, -4402.48f},
    }};
    for (const auto& pos : positions) {
        if (allow_nas_resident_assignment(true, 0, row, pos, Season::winter, IceCover::thick)
            || !allow_nas_resident_assignment(true, 1, row, pos, Season::winter, IceCover::thick)
            || !allow_nas_angler_placement(true, ordinary, row, pos, Season::winter, IceCover::thick)
            || !allow_nas_resident_assignment(true, 0, row, pos, Season::winter, IceCover::open)
            || !allow_nas_resident_assignment(true, 0, row, pos, Season::spring, IceCover::open)) return false;
    }
    for (auto pos : {std::array{-10068.f, 515.f, -4390.f}, std::array{-10114.f, 515.f, -4416.f},
                     std::array{-10030.f, 515.f, -4401.f}, std::array{-10064.05f, 540.f, -4416.42f}}) {
        if (!allow_nas_resident_assignment(true, 0, row, pos, Season::winter, IceCover::thick)) return false;
    }
    return true;
}

// Optional rows from the current shipyard archive and independently qualified
// positions. Keys and tags are decoded values, never process addresses.
bool replay(const char* path)
{
    std::ifstream input(path);
    unsigned count;
    if (!(input >> count) || count == 0) return false;
    for (unsigned i = 0; i < count; ++i) {
        std::uint32_t schedule, action, tag;
        unsigned type, allow;
        std::array<float,3> pos;
        if (!(input >> schedule >> type >> action >> tag >> pos[0] >> pos[1] >> pos[2] >> allow)
            || type > 255 || allow > 1) return false;
        const std::array tags{tag};
        const AnglerSchedulePoint point{schedule, static_cast<std::uint8_t>(type), action,
                                        tag ? std::span<const std::uint32_t>(tags) : std::span<const std::uint32_t>{}};
        const bool expected = allow != 0;
        if (allow_nas_resident_assignment(true, 0, std::span(&point,1), pos, Season::winter, IceCover::thick) != expected
            || allow_nas_angler_placement(true, ordinary, std::span(&point,1), pos, Season::winter, IceCover::thick) != expected
            || !allow_nas_angler_placement(true, ordinary, std::span(&point,1), pos, Season::spring, IceCover::open)) {
            std::cerr << "Unexpected decision in archive case " << i << '\n';
            return false;
        }
    }
    input >> std::ws;
    if (!input.eof()) return false;
    std::cout << count << " archive and position combinations passed.\n";
    return true;
}
}  // namespace

int main(int argc, char** argv)
{
    if (!controls() || argc > 2 || (argc == 2 && !replay(argv[1]))) return 1;
    if (!between_fishing_stands()) {
        std::cerr << "Unexpected resident or placement decision between lower-pool fishing stands.\n";
        return 1;
    }
    std::cout << "Resident bank intervals, fresh placement, native alternate points and thaw passed.\n";
    std::cout << "Fishing eligibility, fresh placement, thaw and native fallback controls passed.\n";
}
