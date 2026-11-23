#include "nas_water_assets.hpp"
#include "nas_water_resources_windows.hpp"
#include "nas_water_startup_windows.hpp"
#include "climate_grid.hpp"
#include "native_season_sampler.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <utility>

namespace {

std::vector<std::uint8_t> read(const std::filesystem::path& path)
{
    std::ifstream file{std::filesystem::path(path), std::ios::binary};
    return {std::istreambuf_iterator<char>(file), {}};
}

bool winter = false;
bool requested_winter() noexcept { return winter; }

// Simulated game-owned copies; the directory keys and offsets are read from
// the separate base/DLC archive replay below.
struct FishingScheduleFixture {
    static constexpr std::uint64_t image = 0x140000000, row = 0x80, point = 0x100;
    static constexpr std::uint64_t manager = 0x240, entries = 0x300, cached = 0x600;
    std::array<std::uint8_t, 0x8600> bytes{};
    unsigned directory_reads = 0;
    bool unload_on_second = false;
    std::uint64_t unavailable = 0, interrupt_route = 0;
    bool placement_returned = false, read_released_record = false;
    template<class T> void put(std::size_t offset, T value) {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    }
    FishingScheduleFixture() {
        put(row, std::array<std::uint32_t,3>{0x97669a74,224,55});
        put(row+0x30,std::uint64_t{0x200});
        put(row+0x38,std::array<std::uint32_t,2>{2,2});
        put(0x200,point);
        put(point+0x10,std::uint32_t{0xec28f231});
        put(point+0xa8,std::uint64_t{0x210});
        put(point+0xb0,std::array<std::uint32_t,2>{1,1});
        put(manager+0x20,entries);
        put(manager+0x28,std::array<std::uint32_t,2>{25,25});
    }
    static std::size_t read(void* ctx, std::uint64_t address, std::span<std::uint8_t> out) noexcept {
        auto& f = *static_cast<FishingScheduleFixture*>(ctx);
        if (f.placement_returned && (address < 0x8000 || address >= f.bytes.size())) {
            f.read_released_record = true;
            return 0;
        }
        if (address == f.unavailable || (address == f.interrupt_route && f.directory_reads >= 2)) return 0;
        if (address == image+0x726b278 && out.size() == sizeof(manager)) {
            if (++f.directory_reads == 2 && f.unload_on_second) return 0;
            std::memcpy(out.data(), &manager, sizeof(manager));
        } else {
            if (address >= f.bytes.size() || out.size() > f.bytes.size()-address) return 0;
            std::memcpy(out.data(), f.bytes.data()+address, out.size());
        }
        return out.size();
    }
};

bool check_placement_routes(const pywel::NasWaterResources& catalog, const std::filesystem::path& rows_file)
{
    using namespace pywel;
    FishingScheduleFixture f;
    constexpr std::uint64_t record = 0x680, table = 0x700, directory = 0x900, rows = 0x1000;
    constexpr std::uint32_t key = 0x97669a74u;
    constexpr std::array<float,3> bank{-10076.f,515.86969f,-4408.0786f};
    constexpr NasFishingConditions frozen{Season::winter,IceCover::thick}, thaw{Season::winter,IceCover::open};
    constexpr std::uint64_t success = 0x65432101, blocked = success - 1;
    const NasAnglerPlacementFrame frame{0x8000,0x8600,0x8100,0x8098,0x809c,0x8550};
    f.put(record+0x10,table);
    f.put(table+0x50,rows);
    f.put(table+0x58,std::array<std::uint32_t,2>{60,60});
    f.put(table+0xd0,directory);
    f.put(table+0xd8,std::array<std::uint32_t,2>{60,60});
    f.put(f.entries+24*4,std::array<std::uint32_t,2>{0x75cc7cceu,356});
    f.put(0x210,std::uint32_t{4});
    f.put(frame.activity,std::uint8_t{1});
    f.put(frame.transform+0x1c,bank);
    struct Row { std::uint32_t handle, index, count, rod; };
    std::array<Row,60> source{};
    std::ifstream data(rows_file);
    for (auto& r : source) {
        if (!(data >> r.handle >> r.index >> r.count >> r.rod) || r.handle/4 >= 60 || r.index >= 60) return false;
        const std::array id{key,r.handle,r.index};
        f.put(directory+12*(r.handle/4),id);
        const auto location = rows+0x170*r.index;
        f.put(location,id);
        f.put(location+0x30,std::uint64_t{0x200});
        f.put(location+0x38,std::array{r.count,r.count});
    }
    const auto check = [&](const NasAnglerPlacementFrame& outputs, std::uint64_t original,
                           NasFishingConditions before, NasFishingConditions after, std::uint64_t expected) {
        unsigned calls = 0;
        f.directory_reads=0;
        f.placement_returned=false;
        f.read_released_record=false;
        const auto value = catalog.evaluate_angler_placement(f.image,record,outputs,f.read,&f,
            [&] { ++calls; f.placement_returned=true; return original; },
            [&] { return f.placement_returned ? after : before; });
        return calls==1 && !f.read_released_record && value==expected;
    };
    auto cold = [&](std::uint64_t expected) { return check(frame,success,frozen,frozen,expected); };
    const auto prior = catalog.fishing_events();
    if (prior & (NasWaterResources::placement_rod | NasWaterResources::placement_veto)) return false;
    f.put(record,std::array{key,225u,55u});
    f.put(f.point+0x10,std::uint32_t{0xec28f231});
    if (!check(frame,success,thaw,frozen,success) || catalog.fishing_events()!=prior) return false;
    const auto observed = prior | NasWaterResources::placement_rod;
    if (!check(frame,blocked,frozen,frozen,blocked) || catalog.fishing_events()!=observed
        || !check(frame,success,frozen,thaw,success) || catalog.fishing_events()!=observed
        || !cold(blocked) || catalog.fishing_events()!=(observed | NasWaterResources::placement_veto)) return false;
    for (const auto& r : source) {
        f.put(f.point+0x10,r.rod);
        for (std::uint32_t flag=0; flag<4; ++flag) {
            f.put(record,std::array{key,r.handle|flag,r.index});
            if (!cold(r.rod ? blocked : success)) return false;
        }
    }
    f.put(record,std::array{key,225u,55u}); // Directory slot 56 resolves row 55.
    f.put(f.point+0x10,std::uint32_t{0xec28f231});
    if (!cold(blocked) || !check(frame,success,frozen,thaw,success) || !check(frame,success,thaw,frozen,success)
        || !check(frame,success+1,frozen,frozen,success+1)) return false;
    f.put(record+8,std::uint32_t{56});
    if (!cold(success)) return false;
    f.put(record+8,std::uint32_t{55});
    f.put(directory+12*56+8,std::uint32_t{56});
    if (!cold(success)) return false;
    f.put(directory+12*56+8,std::uint32_t{55});
    f.put(table+0x50,UINT64_MAX-3);
    if (!cold(success)) return false;
    f.put(table+0x50,rows);
    f.put(table+0xd8,std::uint32_t{61}); // Larger than the loaded capacity.
    if (!cold(success)) return false;
    f.put(table+0xd8,std::uint32_t{60});
    f.put(rows+0x170*55,std::array{key,48u,12u}); // Another eligible row, same action.
    if (!cold(success)) return false;
    f.put(rows+0x170*55,std::array{key,224u,55u});
    f.interrupt_route=record;
    if (!cold(success)) return false;
    f.interrupt_route=0;
    f.unavailable=frame.transform+0x1c;
    if (!cold(success)) return false;
    f.unavailable=0;
    f.put(frame.activity,std::uint8_t{5});
    if (!cold(success)) return false;
    f.put(frame.activity,std::uint8_t{1});
    f.put(frame.placed,std::uint8_t{1});
    if (!cold(success)) return false;
    f.put(frame.placed,std::uint8_t{0});
    f.put(frame.transform+0x1c,std::array<float,3>{0,0,0});
    if (!cold(success)) return false;
    f.put(frame.transform+0x1c,bank);
    auto invalid=frame;
    invalid.high=invalid.activity;
    if (!check(invalid,success,frozen,frozen,success)) return false;
    invalid=frame;
    invalid.placed=invalid.selected;
    return cold(blocked) && check(invalid,success,frozen,frozen,success);
}

bool check_resident_fishing(const pywel::NasWaterResources& catalog)
{
    using namespace pywel;
    FishingScheduleFixture f;
    constexpr std::uint64_t actor=0x1000, owner=0x1400, transform=0x1800, pair=0x2000;
    constexpr std::array<float,3> local{-76.f,515.86969f,-408.0786f};
    constexpr std::array<std::int16_t,2> tiles{-10,-4};
    constexpr std::array<float,11> identity{1,1,1,0,0,0,1,0,0,0,0};
    constexpr NasFishingConditions frozen{Season::winter,IceCover::thick};
    constexpr NasFishingConditions open{Season::winter,IceCover::open};
    constexpr std::uint64_t accept=0xcd12345600ull, decline=accept+1;
    f.put(actor,f.image+0x5996708);
    f.put(actor+0x68,owner);
    f.put(owner+0x1a0,transform);
    f.put(transform,f.image+0x59d0b40);
    f.put(transform+8,actor);
    f.put(transform+0xb4,local);
    f.put(transform+0xc0,tiles);
    f.put(transform+0xd0,identity);
    f.put(f.entries+24*4,std::array<std::uint32_t,2>{0x75cc7cceu,356});
    f.put(0x210,std::uint32_t{4});
    const auto check = [&](NasFishingConditions before, NasFishingConditions after,
                           std::uint64_t original, std::uint64_t expected) {
        unsigned calls=0;
        f.directory_reads=0;
        f.placement_returned=false;
        f.read_released_record=false;
        const auto result = catalog.evaluate_resident_angler(f.image,f.row,actor,pair,f.read,&f,
            [&] { ++calls; f.placement_returned=true; return original; },
            [&] { return f.placement_returned ? after : before; });
        return result==expected && calls==1 && !f.read_released_record;
    };
    const auto cold=[&](std::uint64_t expected) { return check(frozen,frozen,accept,expected); };
    if (!check(open,open,accept,accept) || catalog.fishing_events()!=0
        || !check(frozen,frozen,decline,decline) || catalog.fishing_events()!=NasWaterResources::resident_rod
        || !check(frozen,open,accept,accept) || catalog.fishing_events()!=NasWaterResources::resident_rod
        || !cold(decline) || catalog.fishing_events()!=(NasWaterResources::resident_rod | NasWaterResources::resident_veto)
        || !check(open,frozen,accept,accept) || !check(frozen,frozen,accept+2,accept+2)) return false;
    f.put(pair,std::array<std::uint8_t,2>{1,0}); // The next activity on this row.
    if (!cold(accept)) return false;
    f.put(pair,std::array<std::uint8_t,2>{0,1});
    if (!cold(accept)) return false;
    f.put(pair,std::uint16_t{0});
    f.put(transform+8,owner);
    if (!cold(accept)) return false;
    f.put(transform+8,actor);
    f.put(transform+0xd0,0.f);
    if (!cold(accept)) return false;
    f.put(transform+0xd0,identity);
    f.put(transform+0xc0,std::array<std::int16_t,2>{-4,-10});
    if (!cold(accept)) return false;
    f.put(transform+0xc0,tiles);
    f.put(transform+0xb4,std::array<float,3>{-102.173828125f,521.5f,-349.38427734375f});
    constexpr unsigned bank_events = NasWaterResources::resident_rod | NasWaterResources::resident_veto;
    constexpr unsigned route_events = bank_events | NasWaterResources::resident_route_veto;
    if (!check(frozen,open,accept,accept) || catalog.fishing_events()!=bank_events
        || !check(frozen,frozen,decline,decline) || catalog.fishing_events()!=bank_events
        || !cold(decline) || catalog.fishing_events()!=route_events || !check(open,open,accept,accept)) return false;
    f.put(pair,std::array<std::uint8_t,2>{1,0});
    if (!cold(accept)) return false;
    f.put(pair,std::uint16_t{0});
    f.put(transform+0xb4,std::array<float,3>{-102.173828125f,524.5f,-349.38427734375f});
    if (!cold(accept)) return false;
    f.put(transform+0xb4,local);
    f.put(actor,f.image+0x5915278); // The pre-update actor table.
    if (!cold(accept)) return false;
    f.put(actor,f.image+0x5996708);
    f.interrupt_route=owner+0x1a0; // Component disappears during the native row lookup.
    if (!cold(accept)) return false;
    f.interrupt_route=0;
    if (!cold(decline) || catalog.fishing_events()!=route_events) return false;
    f.put(f.row,std::array<std::uint32_t,3>{0x97669a74,28,7});
    f.put(f.row+0x38,std::array<std::uint32_t,2>{1,1});
    f.put(f.point+0x10,std::uint32_t{0x4d4ff8dc});
    return check(frozen,frozen,decline,decline) && catalog.fishing_events()==route_events
        && cold(decline) && catalog.fishing_events()==(route_events | NasWaterResources::resident_rod_only_veto);
}

bool check_loaded_categories(const pywel::NasWaterResources& catalog,
                             const std::filesystem::path& directory)
{
    using namespace pywel;
    FishingScheduleFixture f;
    const auto agrees = [&](bool exclude) {
        const auto assignment = catalog.capture_loaded_angler_assignment(f.image,f.row,f.read,&f);
        constexpr NasFishingConditions cold{Season::winter,IceCover::thick};
        constexpr std::array<float,3> bank{-10076.f,515.86969f,-4408.0786f};
        return assignment.resident_result(0,0,bank,cold,cold)==(exclude ? 1u : 0u)
            && assignment.placement_result(1,{1,{0,0},{0,0}},bank,cold)==(exclude ? 0u : 1u);
    };
    std::ifstream file(directory);
    constexpr std::uint32_t fish = 0x75cc7cce;
    std::uint32_t index, key, offset, total=0, rods=0;
    while (file >> index >> key >> offset) {
        if (index!=total || index>=25) return false;
        const auto entry = f.entries+24*index;
        f.put(entry,std::array{key,offset});
        f.put(0x210,index);
        if (!agrees(key==fish)) return false;
        f.put(entry+8,f.cached);
        f.put(f.cached+8,key);
        if (!agrees(key==fish)) return false;
        if (key==fish) {
            ++rods;
            f.put(f.cached+8,std::uint32_t{0});
            if (!agrees(false)) return false;
            f.put(f.cached+8,key);
            f.put(entry+4,std::uint32_t{302}); // Previous build's rod offset.
            if (!agrees(false)) return false;
            f.put(entry+4,offset);
            f.directory_reads=0;
            f.unload_on_second=true;
            if (!agrees(false)) return false;
            f.unload_on_second=false;
        }
        f.put(entry+8,std::uint64_t{0});
        ++total;
    }
    if (!file.eof() || total!=25 || rods!=1) return false;
    f.put(0x210,total);
    if (!agrees(false)) return false;
    f.put(f.entries+24*9,std::array<std::uint32_t,2>{fish,356});
    f.put(f.entries+24*4,std::array<std::uint32_t,2>{0,0});
    f.put(0x210,std::uint32_t{9});
    if (!agrees(true)) return false;
    f.put(f.point+0xb0,std::uint32_t{2});
    if (!agrees(false)) return false;
    f.put(f.point+0xb0,std::uint32_t{1});
    f.put(f.row+4,std::uint32_t{220});
    return agrees(false);
}

bool check_fishing_verdicts(const pywel::NasWaterResources& catalog, pywel::NasShipyardRow row,
                            const pywel::AnglerSchedulePoint& loaded, bool fishing)
{
    using namespace pywel;
    const auto assignment = catalog.capture_angler_assignment(row, loaded);
    constexpr NasFishingConditions cold{Season::winter, IceCover::thick};
    constexpr NasFishingConditions thaw{Season::winter, IceCover::open};
    constexpr NasFishingConditions spring{Season::spring, IceCover::thick};
    constexpr std::array<float,3> bank{-10076.f,515.86969f,-4408.0786f};
    constexpr AnglerPlacementSelection ordinary{1,{0,0},{0,0}};
    constexpr std::uint64_t allowed_resident = 0x867543bcab329e00ull;
    constexpr std::uint64_t allowed_placement = allowed_resident + 1;
    for (unsigned i = 0; i < row.point_count; ++i) {
        const auto slot = static_cast<std::uint8_t>(i);
        const AnglerPlacementSelection selection{1,{slot,0},{slot,0}};
        const bool block = fishing && slot == 0;
        if (assignment.resident_result(allowed_resident,slot,bank,cold,cold) != (block ? allowed_placement : allowed_resident)
            || assignment.placement_result(allowed_placement,selection,bank,cold) != (block ? allowed_resident : allowed_placement)) {
            return false;
        }
    }
    for (const auto changed : {thaw, spring, NasFishingConditions{}}) {
        if (assignment.resident_result(allowed_resident,0,bank,cold,changed) != allowed_resident
            || assignment.resident_result(allowed_resident,0,bank,changed,cold) != allowed_resident
            || assignment.placement_result(allowed_placement,ordinary,bank,changed) != allowed_placement) return false;
    }
    // The caller branches on AL. The mod only overrides the two verified
    // ordinary verdicts, and preserves every bit in all other results.
    for (const auto original : {allowed_resident + 2, allowed_resident + 255}) {
        if (assignment.resident_result(original,0,bank,cold,cold) != original
            || assignment.placement_result(original,ordinary,bank,cold) != original) return false;
    }
    return assignment.placement_result(allowed_resident,ordinary,bank,cold) == allowed_resident
        && assignment.resident_result(allowed_placement,0,bank,cold,cold) == allowed_placement
        && assignment.placement_result(allowed_placement,{1,{0,0},{1,0}},bank,cold) == allowed_placement;
}

bool check_shipyard(const pywel::NasWaterResources& available, const pywel::NasWaterResources& fallback,
                    const std::filesystem::path& expected_rows)
{
    using namespace pywel;
    std::ifstream file(expected_rows);
    std::array<bool, 60> seen{};
    unsigned tagged = 0;
    constexpr std::array<float,3> bank{-10076.f,515.86969f,-4408.0786f};
    NasShipyardRow row{0x97669a74u,0,0,0};
    std::uint32_t action;
    constexpr std::array<std::uint32_t,1> rod{0x75cc7cceu};
    while (file >> row.handle >> row.index >> row.point_count >> action) {
        if (row.index >= seen.size() || seen[row.index] || !row.point_count || row.point_count > 255) return false;
        seen[row.index] = true;
        const auto points = available.angler_points(row);
        if (!fallback.angler_points(row).empty() || points.size() != (action ? 1u : 0u)) return false;
        AnglerSchedulePoint loaded{row.schedule_key,0,action,rod};
        constexpr std::array<float,3> inland{-10102.173828125f,521.5f,-4349.38427734375f};
        constexpr NasFishingConditions ice{Season::winter,IceCover::thick}, thaw{Season::winter,IceCover::open};
        const auto route = available.capture_angler_assignment(row,loaded);
        const NasShipyardAssignment original_schedule{NasShipyardArchive::build_26776744,row,loaded};
        constexpr std::array<unsigned,7> returning{8,11,12,13,15,16,55};
        const bool local = std::ranges::find(returning,row.index) != returning.end();
        if (route.resident_result(0,0,inland,ice,ice) != (local ? 1u : 0u)
            || route.resident_result(0,1,inland,ice,ice) != 0
            || route.resident_result(0,0,inland,ice,thaw) != 0
            || route.placement_result(1,{1,{0,0},{0,0}},inland,ice) != 1
            || original_schedule.resident_result(0,0,inland,ice,ice) != 0) return false;
        if (row.index == 8) {
            constexpr std::array<float,3> walking{-10099.7998046875f,516.8665771484375f,-4385.13525390625f};
            constexpr std::array<float,3> above{walking[0],walking[1] + 20.0f,walking[2]};
            if (route.resident_result(0,0,walking,ice,ice) != 1
                || route.resident_result(0,1,walking,ice,ice) != 0
                || route.resident_result(0,0,walking,ice,thaw) != 0
                || route.resident_result(0,0,above,ice,ice) != 0
                || original_schedule.resident_result(0,0,walking,ice,ice) != 0) return false;
        }
        if (!check_fishing_verdicts(available,row,loaded,action != 0)
            || !check_fishing_verdicts(fallback,row,loaded,false)) return false;
        if (action) {
            ++tagged;
            if (points.front().action != action) return false;
            auto changed = loaded;
            changed.action ^= 1;
            if (!check_fishing_verdicts(available,row,changed,false)) return false;
            changed = loaded;
            changed.point_type = 6;
            if (!check_fishing_verdicts(available,row,changed,false)) return false;
            loaded.category_keys = {};
            if (!check_fishing_verdicts(available,row,loaded,false)) return false;
        }
        for (unsigned i = 0; i < row.point_count; ++i) {
            const auto slot = static_cast<std::uint8_t>(i);
            const AnglerPlacementSelection selection{1,{slot,0},{slot,0}};
            const bool allowed = !action || slot != 0;
            if (allow_nas_resident_assignment(true,slot,points,bank,Season::winter,IceCover::thick) != allowed
                || allow_nas_angler_placement(true,selection,points,bank,Season::winter,IceCover::thick) != allowed
                || !allow_nas_resident_assignment(true,slot,points,bank,Season::winter,IceCover::open)
                || !allow_nas_angler_placement(true,selection,points,bank,Season::spring,IceCover::thick)) return false;
        }
    }
    return file.eof() && tagged == 22 && std::ranges::all_of(seen, [](bool v){ return v; })
        && available.angler_points({0x97669a74u,220,55,2}).empty()
        && available.angler_points({0x97669a74u,224,55,1}).empty()
        && available.angler_points({0,224,55,2}).empty();
}

bool check_river_restream(const pywel::NasWaterArchiveInputs& inputs, const std::filesystem::path& cache)
{
    using namespace pywel;
    static std::optional<NasWaterStartupIce> selected;
    selected = IceCover::thick;
    const auto catalog = NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo, inputs.prefab,
        inputs.climate, nullptr, IceCover::thick, nullptr, NasShipyardArchive::unavailable,
        {}, nullptr, nullptr, {}, {}, []() noexcept { return selected; });
    const auto files = prepare_nas_water_resource_families(inputs.pami, inputs.meshinfo, inputs.prefab);
    if (!files || !catalog || !catalog->selects_river_on_request() || catalog->authored_fishing_cover()) return false;
    const auto requested = [&](IceCover expected) {
        const auto* root = catalog->resolve("\\LEVELDATA\\HDA\\HDA_55A3878B7A6F005440.PAMI");
        if (catalog->authored_fishing_cover() != expected) return false;
        if (expected == IceCover::open) return root == nullptr;
        const auto& family = (*files)[static_cast<unsigned>(expected)];
        const auto* collision = catalog->resolve(family.meshinfo.path);
        return root && root == catalog->resolve(family.pami.path) && read(root->path) == family.pami.bytes
            && collision && read(collision->path) == family.meshinfo.bytes;
    };
    if (!requested(IceCover::thick)) return false;
    const auto& thick = (*files)[2];
    const auto saved_root = catalog->resolve_index(thick.pami.path);
    if (!saved_root) return false;
    for (auto cover : {IceCover::open, IceCover::thin, IceCover::solid, IceCover::thick}) {
        const auto previous = catalog->authored_fishing_cover();
        selected = cover;
        if (catalog->authored_fishing_cover() != previous
            || !std::string_view(catalog->river_status()).starts_with("Waiting")
            || !requested(cover) || !std::string_view(catalog->river_status()).starts_with("The last")) return false;
        // Complete an older Thick read and its delayed dependencies after each new selection.
        const auto* geometry = catalog->resolve(thick.geometry[0].path);
        const auto* info = catalog->resolve(thick.meshinfo.path);
        if (read(catalog->reader_resource(*saved_root).path) != thick.pami.bytes || !info
            || read(info->path) != thick.meshinfo.bytes || !geometry || geometry->path != thick.geometry[0].source
            || catalog->resolve("leveldata/bin__/hda/hda_55a3878b7a6f005440.meshinfo")
            || catalog->authored_fishing_cover() != cover) return false;
    }
    CalendarSettings settings;
    settings.first_season = Season::winter;
    settings.changeover_days = 0;
    // The original cell is warm enough to remain liquid in calendar Winter.
    const auto winter_day = read_calendar(settings, 1);
    const auto summer_day = read_calendar(settings, 61);
    if (!winter_day || !summer_day) return false;
    selected = *winter_day;
    if (!requested(IceCover::open)) return false;
    settings.fixed_season = Season::winter;
    selected = read_calendar(settings, {});
    if (!requested(IceCover::thick)) return false;
    selected = *summer_day;
    if (!requested(IceCover::open)) return false;
    auto cold = inputs.climate;
    const auto footprint = climate_sample_footprint(nas_water_authored_xz[0], nas_water_authored_xz[1]);
    if (!footprint) return false;
    for (const auto row : footprint->rows) {
        const auto dds_cell = (climate_side - 1 - row / climate_side) * climate_side + row % climate_side;
        cold.at(128 + dds_cell * 4) = 144;
        cold.at(128 + (dds_cell + 1) * 4) = 144;
    }
    const auto cold_river = NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo, inputs.prefab,
        cold, nullptr, IceCover::open, nullptr, NasShipyardArchive::unavailable,
        {}, nullptr, nullptr, {}, {}, []() noexcept { return selected; });
    selected = *winter_day;
    if (!cold_river || !cold_river->resolve(nas_water_original_path)
        || cold_river->authored_fishing_cover() != IceCover::thick) return false;
    selected = *summer_day;
    if (cold_river->resolve(nas_water_original_path) || cold_river->authored_fishing_cover() != IceCover::open) return false;
    selected = IceCover::solid;
    if (!requested(IceCover::solid)) return false;
    selected.reset(); // Missing day or unsupported profile: forward the original.
    if (catalog->resolve("dlc/dlc_01/leveldata/hda/hda_55a3878b7a6f005440.pami")
        || catalog->resolve("leveldata/hda/hda_55a3878b7a6f005440.pami.bak")
        || catalog->authored_fishing_cover() != IceCover::solid || !requested(IceCover::open)) return false;
    std::puts("Nas root replay passed all four ice modes, automatic Winter and Summer, missing day, late Thick dependencies and angler selection.");
    return true;
}

bool check_ice(const pywel::NasWaterArchiveInputs& inputs, const std::filesystem::path& cache)
{
    using namespace pywel;
    const auto prepare = [&](NasWaterStartupIce ice, std::span<const std::uint8_t> climate) {
        return NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo, inputs.prefab, climate, nullptr, ice);
    };
    const auto matches = [](const NasWaterResources& catalog, IceCover expected) {
        if (catalog.startup_ice_mode() != static_cast<int>(expected)) return false;
        const auto authored = catalog.authored_fishing_cover();
        if (expected != IceCover::open || catalog.startup_ice_from_climate()) {
            if (authored != expected) return false;
        } else if (authored) return false;
        const auto* surface = catalog.resolve(nas_water_original_path);
        if (expected == IceCover::open) return !surface;
        const auto* family = catalog.pami_family(static_cast<int>(expected));
        return family && surface && surface == catalog.resolve(family->parent);
    };
    for (auto mode : {IceCover::open, IceCover::thin, IceCover::thick, IceCover::solid}) {
        const auto catalog = prepare(mode, {});
        if (!catalog || catalog->startup_ice_from_climate() || !matches(*catalog, mode)) return false;
    }
    CalendarSettings settings;
    for (auto season : {Season::summer, Season::winter}) {
        settings.fixed_season = season;
        const auto calendar = read_calendar(settings, std::nullopt);
        const auto grid = decode_climate_grid(inputs.climate);
        if (!calendar || !grid) return false;
        auto high = sample_climate_day_high(*grid, nas_water_authored_xz[0], nas_water_authored_xz[1]);
        if (!high || !apply_season_to_day_high(*high, *calendar, nas_water_authored_xz)) return false;
        const auto expected = season == Season::winter ? IceCover::thick : IceCover::open;
        const auto catalog = prepare(*calendar, inputs.climate);
        if (!catalog || !catalog->startup_ice_from_climate() || !matches(*catalog, expected)) return false;
        std::printf("Nas seasonal high %.2f C selects %s on the authored resource.\n",
                    static_cast<double>(*high), expected == IceCover::thick ? "Thick" : "open water");
        const auto missing = prepare(*calendar, {});
        if (!missing || missing->startup_ice_from_climate() || !matches(*missing, IceCover::open)) return false;
    }
    settings.fixed_season = Season::winter;
    const auto winter_calendar = read_calendar(settings, std::nullopt);
    if (!winter_calendar) return false;
    for (const auto& [channel, expected] : {std::pair{210, IceCover::thin}, std::pair{160, IceCover::solid}}) {
        auto climate = inputs.climate;
        for (std::size_t i = 128; i < climate.size(); i += 4) {
            climate[i] = static_cast<std::uint8_t>(channel);
        }
        const auto catalog = prepare(*winter_calendar, climate);
        if (!catalog || !catalog->startup_ice_from_climate() || !matches(*catalog, expected)) return false;
    }
    return true;
}

bool check_waterfall(const pywel::NasWaterArchiveInputs& inputs, const std::filesystem::path& cache,
                     const std::filesystem::path& references)
{
    using namespace pywel;
    if (!inputs.waterfall) return false;
    const auto check = [&](NasWaterStartupIce ice, std::span<const std::uint8_t> climate,
                           const NasWaterfallAssets* assets, IceCover pool, bool frozen) {
        const auto catalog = NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo,
            inputs.prefab, climate, requested_winter, ice, assets);
        if (!catalog || catalog->startup_ice_mode() != static_cast<int>(pool)) return false;
        constexpr std::array<std::wstring_view, 4> milestones{
            L"request the level", L"curtain prefab", L"frozen effect.", L"Both frozen waterfall assets",
        };
        const bool complete = assets && !assets->back().bytes.empty();
        for (std::size_t i = 0; i < nas_waterfall_paths.size(); ++i) {
            if (frozen && catalog->waterfall_status().find(milestones[i]) == std::wstring_view::npos) return false;
            const auto path = nas_waterfall_paths[i];
            const auto* file = catalog->resolve(path);
            if (bool(file) != (i == 0 ? frozen : complete)) return false;
            if (file && (file->native_alias || read(file->path) != read(references / path))) return false;
        }
        if (frozen && catalog->waterfall_status().find(milestones.back()) == std::wstring_view::npos) return false;
        return !catalog->resolve("object/bin__/prefab/fx/cdfx_waterfall_20m_a__waterfall01.prefab")
            && !catalog->resolve("effect/binary__/releasebin/fx_waterfall_20m_a__waterfall1.pae")
            && !catalog->resolve("object/bin__/prefab/fx/fx_water_decal_a__decal2_1_gimmick_effect.prefab")
            && !catalog->resolve("effect/binary__/releasebin/fx_water_decal_a__decal2_1.pae")
            && !catalog->resolve("leveldata/bin__/rootlevel/cd_desert_audio.palevel")
            && !catalog->resolve("leveldata/bin__/rootlevel/aka_waterfall_fx_02.palevel");
    };
    for (const auto mode : {IceCover::open, IceCover::thin, IceCover::thick, IceCover::solid}) {
        if (!check(mode, inputs.climate, &*inputs.waterfall, mode,
                   mode == IceCover::thick || mode == IceCover::solid)) return false;
    }
    auto incomplete = *inputs.waterfall;
    incomplete.back().bytes.clear();
    if (!check(IceCover::thick, {}, &incomplete, IceCover::thick, false)
        || !check(IceCover::thick, {}, nullptr, IceCover::thick, false)) return false;
    CalendarSettings settings;
    settings.fixed_season = Season::winter;
    const auto cold = read_calendar(settings, std::nullopt);
    settings.fixed_season = Season::summer;
    const auto warm = read_calendar(settings, std::nullopt);
    if (!cold || !warm || !check(*cold, {}, &*inputs.waterfall, IceCover::open, false)) return false;
    // At the waterfall lip nearly all of the sample comes from column 128.
    // The receiving pool is farther east. Put a freeze boundary between them
    // and reverse its direction so a shared pool decision fails both cases.
    for (const bool firm_at_lip : {true, false}) {
        auto climate = inputs.climate;
        for (std::size_t texel = 0; texel < climate_texels; ++texel) {
            const bool east = texel % climate_side >= 129;
            climate[128 + 4 * texel] = static_cast<std::uint8_t>(
                firm_at_lip ? (east ? 255 : 190) : (east ? 160 : 210));
        }
        if (!check(*cold, climate, &*inputs.waterfall,
                   firm_at_lip ? IceCover::thin : IceCover::thick, firm_at_lip)) return false;
        // The level can stream between a calendar change and the next field
        // update, including while the calendar has no registered day.
        static std::optional<NasWaterStartupIce> selection;
        const auto streamed = NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo,
            inputs.prefab, climate, nullptr, *cold, &*inputs.waterfall, NasShipyardArchive::unavailable,
            {}, nullptr, [](bool local) noexcept { return local; }, {}, {}, []() noexcept { return selection; });
        if (!streamed) return false;
        const auto expect_level = [&](std::optional<NasWaterStartupIce> choice, bool frozen) {
            selection = choice;
            return bool(streamed->resolve(nas_waterfall_paths[0])) == frozen;
        };
        streamed->observe_waterfall_season(*cold);
        if (!expect_level(*warm, false) || !expect_level(*cold, firm_at_lip)
            || !expect_level({}, false) || !expect_level(IceCover::solid, true)
            || !expect_level(IceCover::thin, false) || !expect_level(IceCover::thick, true)
            || !expect_level(IceCover::open, false)) {
            std::fputs("Waterfall root used an outdated choice between field updates.\n", stderr);
            return false;
        }
        // Start warm, freeze, then forward a new level before the first
        // level's prefab and effect are requested. Its reader stays valid.
        static std::optional<bool> fixed;
        fixed = false;
        const auto catalog = NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo,
            inputs.prefab, climate, nullptr, IceCover::open, &*inputs.waterfall,
            NasShipyardArchive::unavailable, {}, nullptr,
            [](bool local) noexcept { return fixed.value_or(local); });
        if (!catalog || catalog->resolve(nas_waterfall_paths[0])) return false;
        fixed = true;
        if (catalog->waterfall_status().find(L"Waiting") == std::wstring_view::npos) return false;
        const auto index = catalog->resolve_index(nas_waterfall_paths[0]);
        if (!index) return false;
        const auto* first_level = &catalog->reader_resource(*index);
        fixed = false;
        if (catalog->resolve(nas_waterfall_paths[0])
            || catalog->waterfall_status().find(L"flowing version") == std::wstring_view::npos) return false;
        for (const auto path : {nas_waterfall_paths[1], nas_waterfall_paths[2]}) {
            const auto* file = catalog->resolve(path);
            if (!file || read(file->path) != read(references / path)) return false;
        }
        if (read(first_level->path) != read(references / nas_waterfall_paths[0])) return false;
        fixed.reset();
        catalog->observe_waterfall_season(*cold);
        if (bool(catalog->resolve(nas_waterfall_paths[0])) != firm_at_lip) return false;
        catalog->observe_waterfall_season(*warm);
        if (catalog->resolve(nas_waterfall_paths[0])) return false;
        fixed = true;
        if (catalog->resolve(nas_waterfall_paths[0]) != first_level || catalog->resolve(nas_water_original_path))
            return false;
    }
    return true;
}

bool check_climate(const pywel::NasWaterArchiveInputs& inputs, const std::filesystem::path& cache,
                   const std::vector<std::uint8_t>& stock, const std::vector<std::uint8_t>& cold)
{
    if (inputs.climate != stock) return false;
    const auto catalog = pywel::NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo,
        inputs.prefab, inputs.climate, requested_winter);
    if (!catalog || catalog->entries().size() != pywel::NasWaterResources::entry_count + 2
        || catalog->last_climate_request() != -1 || catalog->resolve("other/climate_texture_1.dds")) return false;
    const auto* first = catalog->resolve("texture/climate_texture_1.dds");
    if (!first || catalog->last_climate_request() != 0 || read(first->path) != stock) return false;
    winter = true;
    const auto* second = catalog->resolve("/TEXTURE\\CLIMATE_TEXTURE_1.DDS");
    if (!second || second == first || catalog->last_climate_request() != 1 || read(second->path) != cold) return false;
    winter = false;
    if (catalog->resolve("texture/climate_texture_1.dds") != first
        || catalog->last_climate_request() != 0 || read(second->path) != cold) return false;

    constexpr float x = -10175.3945f, z = -4408.3726f;
    const auto baseline = pywel::decode_climate_grid(stock);
    if (!baseline || !std::ranges::equal(*baseline, catalog->stock_climate_grid())) return false;
    const auto native = pywel::sample_climate_day_high(*baseline, x, z);
    if (!native) return false;
    for (const auto* bytes : {&stock, &cold}) {
        const auto grid = pywel::decode_climate_grid(*bytes);
        if (!grid) return false;
        const auto high = pywel::sample_climate_day_high(*grid, x, z);
        if (!high || (&cold == bytes && std::abs(*native - *high - 40.0f) > 0.01f)) return false;
        const auto read_grid = [](void*, std::uint64_t address, std::span<std::uint8_t> output) noexcept {
            std::memcpy(output.data(), reinterpret_cast<const void*>(address), output.size());
            return output.size();
        };
        const std::array<std::uintptr_t, 4> descriptor{0, 0, 0, reinterpret_cast<std::uintptr_t>(grid->data())};
        const auto restored = catalog->remove_loaded_cooling(*high, x, z,
            reinterpret_cast<std::uintptr_t>(descriptor.data()), read_grid, nullptr);
        if (std::abs(*native - restored) > 0.01f) return false;
    }
    // Test a bank away from the former central witness. Each of the four
    // contributors may independently hold the stock, Winter or a foreign word.
    constexpr float bank_x = -10345.0f, bank_z = -4605.0f;
    const auto sample = pywel::climate_sample_footprint(bank_x, bank_z);
    const auto winter_grid = pywel::decode_climate_grid(cold);
    if (!sample || !winter_grid) return false;
    const auto [a, b] = sample->rows;
    const std::array ids{a, a+1, b, b+1};
    struct Backing {
        std::array<std::uintptr_t, 4> descriptor;
        unsigned descriptor_reads = 0;
        bool replaced = false;
    };
    const auto read_bank = [](void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept {
        auto& backing = *static_cast<Backing*>(context);
        if (address == reinterpret_cast<std::uintptr_t>(&backing.descriptor[3])
            && ++backing.descriptor_reads == 2 && backing.replaced) {
            std::fill(out.begin(), out.end(), std::uint8_t{0});
        } else {
            std::memcpy(out.data(), reinterpret_cast<const void*>(address), out.size());
        }
        return out.size();
    };
    auto mixed = *baseline;
    auto expected = *baseline;
    for (unsigned mask = 0; mask < 16; ++mask) {
        constexpr auto witness = 200 * pywel::climate_side + 129;
        // The rest of the map may already have loaded the opposite variant.
        std::copy_n((mask & 1 ? *baseline : *winter_grid).data()+witness, 2, mixed.data()+witness);
        for (std::size_t i = 0; i < ids.size(); ++i) {
            const auto cell = ids[i];
            if ((*baseline)[cell] == (*winter_grid)[cell]) return false;
            expected[cell] = (*baseline)[cell];
            mixed[cell] = mask & (1u << i) ? (*winter_grid)[cell] : expected[cell];
            if (i == 2 && !(mask & 4)) {
                expected[cell] ^= 0x03000000u;
                mixed[cell] = expected[cell];
            }
        }
        const auto actual = pywel::sample_climate_day_high(mixed, bank_x, bank_z);
        const auto wanted = pywel::sample_climate_day_high(expected, bank_x, bank_z);
        if (!actual || !wanted) return false;
        for (bool replaced : {false, true}) {
            Backing backing{{0,0,0,reinterpret_cast<std::uintptr_t>(mixed.data())},0,replaced};
            const auto result = catalog->remove_loaded_cooling(*actual + 1.25f, bank_x, bank_z,
                reinterpret_cast<std::uintptr_t>(backing.descriptor.data()), read_bank, &backing);
            if (std::abs(result - (replaced ? *actual : *wanted) - 1.25f) > 0.001f) return false;
        }
    }
    std::puts("Verified 16 mixed Nas climate footprints, original temperatures, unrelated edits and storage replacement.");
    return true;
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc != 6 && argc != 8 && argc != 9 && argc != 10 && argc != 11) {
        std::fputs("Expected the game root, a fresh scratch path, and three reference assets.\n", stderr);
        return 2;
    }

    const std::filesystem::path scratch(argv[2]);
    if (!scratch.is_absolute() || !std::filesystem::create_directory(scratch)) {
        return 2;
    }
    const auto inputs = pywel::load_nas_water_inputs(argv[1]);
    if (!inputs || inputs->pami != read(argv[3]) || inputs->meshinfo != read(argv[4])
        || inputs->prefab != read(argv[5])) {
        std::fputs("The direct archive reader differed from the verified local extraction.\n", stderr);
        return 1;
    }

    // Use the real archive inputs for preparation, but write only to scratch.
    const auto catalog = pywel::NasWaterResources::prepare(scratch / L"cache",
        inputs->pami, inputs->meshinfo, inputs->prefab);
    if (!catalog || catalog->entries().size() != 24) {
        return 1;
    }
    if (argc >= 8) {
        // The clock-enabled build forwards the native DDS and still needs the
        // decoded archive grid for regional snow, including with manual Thick ice.
        const auto field = pywel::NasWaterResources::prepare(scratch / L"cache", inputs->pami,
            inputs->meshinfo, inputs->prefab, inputs->climate, nullptr, pywel::IceCover::thick,
            inputs->waterfall ? &*inputs->waterfall : nullptr, inputs->shipyard, inputs->wardrobe);
        const auto stock = pywel::decode_climate_grid(read(argv[6]));
        if (!field || !stock || stock->size() != pywel::climate_texels
            || !std::ranges::equal(field->stock_climate_grid(), *stock)
            || field->resolve("texture/climate_texture_1.dds")
            || field->last_climate_request() != -1 || !field->resolve(pywel::nas_water_original_path)) {
            std::fprintf(stderr, "Clock-build startup: expected %zu stock climate cells, got %zu.\n",
                         pywel::climate_texels, field ? field->stock_climate_grid().size() : 0);
            return 1;
        }
        std::puts("Clock-build startup supplied all 262144 stock climate cells and forwarded the native DDS with Thick ice.");
        if (!check_ice(*inputs, scratch / L"cache") || !check_river_restream(*inputs, scratch / L"cache")) {
            std::fputs("Nas startup ice selection or authored resource routing differed.\n", stderr);
            return 1;
        }
        if (!check_climate(*inputs, scratch / L"cache", read(argv[6]), read(argv[7]))) {
            std::fputs("Climate archive, stock/Winter resource selection or CPU cooling differed.\n", stderr);
            return 1;
        }
        std::puts("Current archive, stock/Winter/stock lookups, captured file bytes and CPU temperature restoration passed.");
    }
    if (argc >= 9) {
        if (!check_waterfall(*inputs, scratch / L"cache", argv[8])) {
            std::fputs("Placed waterfall eligibility, source bytes or headwater selection differed.\n", stderr);
            return 1;
        }
        std::puts("Verified waterfall restreams between field updates, unavailable day, four ice states, delayed dependencies, stable handles and opposing headwater/pool climates.");
    }
    if (argc >= 10) {
        const auto shipyard = pywel::NasWaterResources::prepare(scratch / L"cache",
            inputs->pami, inputs->meshinfo, inputs->prefab, inputs->climate, requested_winter,
            pywel::IceCover::thick, &*inputs->waterfall, inputs->shipyard);
        if (!shipyard || !check_shipyard(*shipyard, *catalog, argv[9])) {
            std::fputs("Shipyard archive identity, assignment or stock fallback differed.\n", stderr);
            return 1;
        }
        std::puts("Verified 60 current shipyard rows, 22 ordinary rod points, alternate assignments, frozen/thaw decisions and missing source fallback.");
        std::puts("Verified resident and placement return polarity, concurrent thaw, opaque return bits and loaded schedule overrides.");
        if (argc == 11) {
            if (!check_resident_fishing(*shipyard)) {
                std::fputs("Resident angler ownership, bank position or freeze/thaw verdict differed.\n",stderr);
                return 1;
            }
            std::puts("Verified resident fishing at the Nas bank, alternate activity, stale actor and return on thaw. Inland route and rod-only vetoes set distinct events.");
            std::puts("Seven lower Nas rod schedules decline the rod at their shared inland stop during ice. An outbound route point also declines it. Thaw, alternative activity and fresh placement forward.");
            if (!check_placement_routes(*shipyard,argv[9])) {
                std::fputs("Resolved shipyard row or proposed fishing placement differed.\n",stderr);
                return 1;
            }
            std::puts("Verified 60 shipyard placement routes with four handle flags, native call count, bank transforms and thaw.");
            if (!check_loaded_categories(*shipyard, argv[10])) {
                std::fputs("Loaded shipyard category or native fallback differed.\n", stderr);
                return 1;
            }
            std::puts("Verified all 25 schedule categories, cached and cold rod identity, reordered categories and lookup interruption.");
        }
    }

    const auto wrong = scratch / L"changed-index";
    std::filesystem::create_directories(wrong / L"0000");
    {
        std::ofstream index(wrong / L"0000" / L"0.pamt", std::ios::binary);
        index.seekp(5292534);
        index.put('\0');
        if (!index) {
            return 2;
        }
    }
    if (pywel::load_nas_water_inputs(wrong) || pywel::load_nas_water_inputs(scratch / L"missing")
        || pywel::load_nas_water_inputs(L".")
        || pywel::start_nas_water_reader(wrong) != "local archives refused"
        || std::filesystem::exists(wrong / L"PywelClimateRuntimeCache")) {
        std::fputs("A changed, missing or unqualified archive was admitted.\n", stderr);
        return 1;
    }
    std::puts("Verified exact direct archive reads and decryption, 24 prepared resources and invalid input refusal.");
    return 0;
}
