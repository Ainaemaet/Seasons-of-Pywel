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
    static constexpr std::uint64_t manager = 0x240, entries = 0x300, cached = 0x7d0;
    const bool current;
    const std::uint64_t manager_slot, actor_table, transform_table;
    std::array<std::uint8_t, 0x8600> bytes{};
    unsigned directory_reads = 0;
    bool unload_on_second = false;
    std::uint64_t unavailable = 0, interrupt_route = 0;
    bool placement_returned = false, read_released_record = false;
    std::uint64_t resident_pair = 0, transition_on_read = 0;
    bool transitioned = false;
    template<class T> void put(std::size_t offset, T value) {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    }
    explicit FishingScheduleFixture(pywel::NasShipyardArchive archive)
        : current(pywel::nas_shipyard_archive_206(archive)),
          manager_slot(current ? 0x7410f68 : 0x726b278),
          actor_table(current ? 0x5b241f0 : 0x5996708),
          transform_table(current ? 0x5b5f308 : 0x59d0b40) {
        put(row, std::array<std::uint32_t,3>{0x97669a74,224,55});
        put(row+0x30,std::uint64_t{0x200});
        put(row+0x38,std::array<std::uint32_t,2>{2,2});
        put(0x200,point);
        put(point+0x10,std::uint32_t{0xec28f231});
        put(point+0xa8,std::uint64_t{0x210});
        put(point+0xb0,std::array<std::uint32_t,2>{1,1});
        const auto directory = manager + (current ? 0x18 : 0x20);
        put(directory,entries);
        put(directory+8,std::array<std::uint32_t,2>{25,25});
    }
    std::uint64_t entry(std::uint32_t index) const {
        return entries + (current ? 48ull : 24ull) * index;
    }
    std::uint64_t offset_address(std::uint32_t index) const {
        return entry(index) + (current ? 0x10 : 4);
    }
    void category(std::uint32_t index, std::uint32_t key, std::uint32_t offset) {
        put(entry(index),key);
        put(offset_address(index),offset);
        if (current) put(entry(index)+0x14,std::uint32_t{70});
    }
    void cache(std::uint32_t index, std::uint64_t address, std::uint32_t loaded_key = 0) {
        put(entry(index)+(current ? 0x20 : 8),address);
        if (address) put(address+(current ? 0 : 8),loaded_key);
    }
    static std::size_t read(void* ctx, std::uint64_t address, std::span<std::uint8_t> out) noexcept {
        auto& f = *static_cast<FishingScheduleFixture*>(ctx);
        if (f.placement_returned && f.transition_on_read && address == f.transition_on_read)
            f.transitioned = true;
        if (f.placement_returned && address != f.resident_pair
            && (address < 0x8000 || address >= f.bytes.size())) {
            f.read_released_record = true;
            return 0;
        }
        if (address == f.unavailable || (address == f.interrupt_route && f.directory_reads >= 2)) return 0;
        if (address == image+f.manager_slot && out.size() == sizeof(manager)) {
            if (++f.directory_reads == 2 && f.unload_on_second) return 0;
            std::memcpy(out.data(), &manager, sizeof(manager));
        } else {
            if (address >= f.bytes.size() || out.size() > f.bytes.size()-address) return 0;
            std::memcpy(out.data(), f.bytes.data()+address, out.size());
        }
        return out.size();
    }
};

bool check_placement_routes(const pywel::NasWaterResources& catalog, const std::filesystem::path& rows_file,
                            pywel::NasShipyardArchive archive)
{
    using namespace pywel;
    FishingScheduleFixture f{archive};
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
    f.category(4,0x75cc7cceu,nas_shipyard_rod_offset(archive));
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
                           NasFishingConditions before, NasFishingConditions after, std::uint64_t expected,
                           std::uint64_t transition = 0) {
        unsigned calls = 0;
        f.transition_on_read=transition;
        f.transitioned=false;
        f.directory_reads=0;
        f.placement_returned=false;
        f.read_released_record=false;
        const auto value = catalog.evaluate_angler_placement(f.image,record,outputs,f.read,&f,
            [&] { ++calls; f.placement_returned=true; return original; },
            [&] { return f.placement_returned && (!transition || f.transitioned) ? after : before; });
        return calls==1 && !f.read_released_record && (!transition || f.transitioned) && value==expected;
    };
    auto cold = [&](std::uint64_t expected) { return check(frame,success,frozen,frozen,expected); };
    f.put(record,std::array{key,225u,55u});
    f.put(f.point+0x10,std::uint32_t{0xec28f231});
    if (!check(frame,success,frozen,thaw,success) || !check(frame,success,thaw,thaw,success)
        || !check(frame,success+1,frozen,frozen,success+1)
        || (catalog.startup_requests() & NasWaterResources::angler_placement_veto)) return false;
    for (const auto& r : source) {
        f.put(f.point+0x10,r.rod);
        for (std::uint32_t flag=0; flag<4; ++flag) {
            f.put(record,std::array{key,r.handle|flag,r.index});
            if (!cold(r.rod ? blocked : success)) return false;
        }
    }
    if (!(catalog.startup_requests() & NasWaterResources::angler_placement_veto)) {
        std::fputs("A qualified Nas angler placement veto was not recorded.\n",stderr);
        return false;
    }
    std::puts("Qualified Nas angler placement veto recorded independently of native failure or thaw.");
    f.put(record,std::array{key,225u,55u}); // Directory slot 56 resolves row 55.
    f.put(f.point+0x10,std::uint32_t{0xec28f231});
    if (!cold(blocked) || !check(frame,success,frozen,thaw,success) || !check(frame,success,thaw,frozen,success)
        || !check(frame,success+1,frozen,frozen,success+1)) return false;
    if (!check(frame,success,frozen,thaw,success,frame.transform+0x1c)
        || !check(frame,success,frozen,{Season::summer,IceCover::thick},success,frame.placed) || !cold(blocked)) {
        std::fputs("New Nas angler placement vetoed the stock result after thaw or Summer during output copy.\n",stderr);
        return false;
    }
    std::puts("Nas angler placement preserves the stock result after thaw or Summer during output copy.");
    constexpr NasFishingConditions winter_after_save{Season::winter,IceCover::thick,1};
    if (!check(frame,success,frozen,winter_after_save,success)
        || !check(frame,success,frozen,winter_after_save,success,frame.transform+0x1c)
        || !check(frame,success,winter_after_save,winter_after_save,blocked)) {
        std::fputs("Nas angler placement reused a decision across a same-season calendar save.\n",stderr);
        return false;
    }
    std::puts("Nas angler placement preserves its stock verdict across same-season calendar saves.");
    constexpr NasFishingConditions refrozen{Season::winter,IceCover::thick,0,2,0};
    constexpr NasFishingConditions restreamed{Season::winter,IceCover::thick,0,0,2};
    if (!check(frame,success,frozen,refrozen,success,frame.transform+0x1c) || !check(frame,success,frozen,restreamed,success)) {
        std::fputs("Nas angler placement reused a decision across thaw and refreeze.\n",stderr);
        return false;
    }
    std::puts("Nas angler placement preserves its stock verdict across thaw and refreeze.");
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

bool check_resident_fishing(const pywel::NasWaterResources& catalog, pywel::NasShipyardArchive archive)
{
    using namespace pywel;
    FishingScheduleFixture f{archive};
    constexpr std::uint64_t actor=0x1000, owner=0x1400, transform=0x1800, pair=0x2000;
    constexpr std::array<float,3> local{-76.f,515.86969f,-408.0786f};
    constexpr std::array<std::int16_t,2> tiles{-10,-4};
    constexpr std::array<float,11> identity{1,1,1,0,0,0,1,0,0,0,0};
    constexpr NasFishingConditions frozen{Season::winter,IceCover::thick};
    constexpr NasFishingConditions open{Season::winter,IceCover::open};
    constexpr std::uint64_t accept=0xcd12345600ull, decline=accept+1;
    f.resident_pair=pair;
    f.put(actor,f.image+f.actor_table);
    f.put(actor+0x68,owner);
    f.put(owner+0x1a0,transform);
    f.put(transform,f.image+f.transform_table);
    f.put(transform+8,actor);
    f.put(transform+0xb4,local);
    f.put(transform+0xc0,tiles);
    f.put(transform+0xd0,identity);
    f.category(4,0x75cc7cceu,nas_shipyard_rod_offset(archive));
    f.put(0x210,std::uint32_t{4});
    const auto check = [&](NasFishingConditions before, NasFishingConditions after,
                           std::uint64_t original, std::uint64_t expected,
                           bool change_selection = false, bool thaw_at_selection = false) {
        unsigned calls=0;
        f.transition_on_read=thaw_at_selection ? pair : 0;
        f.transitioned=false;
        f.directory_reads=0;
        f.placement_returned=false;
        f.read_released_record=false;
        const auto result = catalog.evaluate_resident_angler(f.image,f.row,actor,pair,f.read,&f,
            [&] {
                ++calls;
                f.placement_returned=true;
                if (change_selection) f.put(pair,std::array<std::uint8_t,2>{1,0});
                return original;
            },
            [&] { return f.placement_returned && (!thaw_at_selection || f.transitioned) ? after : before; });
        if (change_selection) f.put(pair,std::uint16_t{0});
        return result==expected && calls==1 && !f.read_released_record && (!thaw_at_selection || f.transitioned);
    };
    const auto cold=[&](std::uint64_t expected) { return check(frozen,frozen,accept,expected); };
    constexpr unsigned resident_markers = NasWaterResources::angler_bank_veto | NasWaterResources::angler_route_veto;
    if (!check(open,open,accept,accept) || !check(frozen,open,accept,accept)
        || !check(open,frozen,accept,accept) || !check(frozen,frozen,accept+2,accept+2)
        || !check(frozen,frozen,accept,accept,true) || (catalog.startup_requests() & resident_markers))
        return false;
    if (!cold(decline) || (catalog.startup_requests() & resident_markers) != NasWaterResources::angler_bank_veto) {
        std::fputs("A qualified resident Nas bank veto was not recorded by itself.\n",stderr);
        return false;
    }
    if (!check(frozen,frozen,accept,accept,true) || !check(frozen,open,accept,accept,false,true) || !cold(decline)) {
        std::fputs("Resident Nas angler vetoed the stock result after selection change or late thaw.\n",stderr);
        return false;
    }
    std::puts("Resident Nas angler preserves a changed selection and rechecks thaw after the caller copy.");
    constexpr NasFishingConditions winter_after_save{Season::winter,IceCover::thick,1};
    if (!check(frozen,winter_after_save,accept,accept)
        || !check(frozen,winter_after_save,accept,accept,false,true)
        || !check(winter_after_save,winter_after_save,accept,decline)) {
        std::fputs("Resident Nas angler reused a decision across a same-season calendar save.\n",stderr);
        return false;
    }
    std::puts("Resident Nas angler preserves its stock verdict across same-season calendar saves.");
    constexpr NasFishingConditions refrozen{Season::winter,IceCover::thick,0,2,0};
    constexpr NasFishingConditions restreamed{Season::winter,IceCover::thick,0,0,2};
    if (!check(frozen,refrozen,accept,accept,false,true) || !check(frozen,restreamed,accept,accept)) {
        std::fputs("Resident Nas angler reused a decision across thaw and refreeze.\n",stderr);
        return false;
    }
    std::puts("Resident Nas angler preserves its stock verdict across thaw and refreeze.");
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
    f.put(actor,f.image+(f.current ? 0x5996708 : 0x5915278)); // The pre-update actor table.
    if (!cold(accept)) return false;
    f.put(actor,f.image+f.actor_table);
    f.interrupt_route=owner+0x1a0; // Component disappears during the native row lookup.
    if (!cold(accept)) return false;
    f.interrupt_route=0;
    if (!cold(decline)) return false;
    f.put(f.row,std::array<std::uint32_t,3>{0x97669a74,32,8});
    f.put(f.point+0x10,std::uint32_t{111908202});
    const std::array<float,3> walking{-99.7998046875f,516.8665771484375f,-385.13525390625f};
    f.put(transform+0xb4,walking);
    if (!check(frozen,open,accept,accept) || (catalog.startup_requests() & resident_markers) != NasWaterResources::angler_bank_veto
        || !cold(decline) || (catalog.startup_requests() & resident_markers) != resident_markers) return false;
    std::puts("Resident Nas bank and inland route vetoes recorded separately from forwarded stock decisions.");
    f.put(transform+0xb4,std::array<float,3>{walking[0],walking[1]+20.f,walking[2]});
    return cold(accept);
}

bool check_loaded_categories(const pywel::NasWaterResources& catalog,
                             const std::filesystem::path& directory, pywel::NasShipyardArchive archive)
{
    using namespace pywel;
    FishingScheduleFixture f{archive};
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
        f.category(index,key,offset);
        f.put(0x210,index);
        if (!agrees(key==fish)) return false;
        f.cache(index,f.cached,key);
        if (!agrees(key==fish)) return false;
        if (key==fish) {
            ++rods;
            f.cache(index,f.cached);
            if (!agrees(false)) return false;
            f.cache(index,f.cached,key);
            f.put(f.offset_address(index),f.current ? std::uint32_t{356} : std::uint32_t{302});
            if (!agrees(false)) return false;
            f.put(f.offset_address(index),offset);
            if (f.current) {
                f.put(f.entry(index)+0x18,std::uint8_t{1});
                if (!agrees(false)) return false;
                f.put(f.entry(index)+0x18,std::uint8_t{0});
                f.put(f.entry(index)+0x14,std::uint32_t{69});
                if (!agrees(false)) return false;
                f.category(index,key,offset);
            }
            f.directory_reads=0;
            f.unload_on_second=true;
            if (!agrees(false)) return false;
            f.unload_on_second=false;
        }
        f.cache(index,0);
        ++total;
    }
    if (!file.eof() || total!=25 || rods!=1) return false;
    f.put(0x210,total);
    if (!agrees(false)) return false;
    f.category(9,fish,nas_shipyard_rod_offset(archive));
    f.category(4,0,0);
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

bool check_ice(const pywel::NasWaterArchiveInputs& inputs, const std::filesystem::path& cache)
{
    using namespace pywel;
    const auto prepare = [&](NasWaterStartupIce ice, std::span<const std::uint8_t> climate) {
        return NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo, inputs.prefab, climate, nullptr, ice);
    };
    const auto matches = [](const NasWaterResources& catalog, IceCover expected) {
        if (catalog.startup_ice_mode() != static_cast<int>(expected)) return false;
        const auto authored = catalog.authored_fishing_cover().cover;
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

bool check_live_water(const pywel::NasWaterArchiveInputs& inputs, const std::filesystem::path& cache)
{
    using namespace pywel;
    using Lookup = NasWaterResources::Lookup;
    static std::optional<NasWaterStartupIce> profile;
    static void (*while_selecting)() = nullptr;
    const auto select = +[]() noexcept {
        const auto selected = profile;
        if (while_selecting) while_selecting();
        return selected;
    };
    if (!inputs.waterfall) return false;
    auto catalog = NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo, inputs.prefab, inputs.climate,
        nullptr, IceCover::open, &*inputs.waterfall, inputs.shipyard, {}, {}, {}, {}, select, inputs.resident_curtains);
    if (!catalog || !catalog->selects_river_on_request() || !catalog->has_resident_curtains()) return false;
    if (inputs.resident_curtains.size() != nas_curtain_assets.size()) return false;
    const auto incomplete = NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo, inputs.prefab, inputs.climate,
        nullptr, IceCover::open, &*inputs.waterfall, inputs.shipyard, {}, {}, {}, {}, select,
        std::span{inputs.resident_curtains}.first(3));
    auto wrong_last = inputs.resident_curtains;
    wrong_last.back().path += ".unrelated";
    const auto partial = NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo, inputs.prefab, inputs.climate,
        nullptr, IceCover::open, &*inputs.waterfall, inputs.shipyard, {}, {}, {}, {}, select, wrong_last);
    if (!incomplete || incomplete->has_resident_curtains() || !partial
        || partial->has_resident_curtains() || !partial->selects_river_on_request()) return false;
    std::array<const NasWaterResolvedResource*, nas_curtain_assets.size()> paired{};
    for (std::size_t i = 0; i < paired.size(); ++i) {
        const auto key = nas_curtain_assets[i].path;
        paired[i] = catalog->resolve(key);
        if (!paired[i] || paired[i]->native_alias || incomplete->resolve(key) || partial->resolve(key)
            || read(paired[i]->path) != inputs.resident_curtains[i].bytes
            || catalog->resolve_index(key, Lookup::request, +[]() noexcept { return false; })) return false;
    }
    if (paired[1]->path == paired[3]->path) return false;
    const auto* cold_file = static_cast<const NasWaterResolvedResource*>(nullptr);
    for (const auto mode : {IceCover::thick, IceCover::open, IceCover::thin, IceCover::solid, IceCover::open}) {
        profile = mode;
        for (std::size_t i = 0; i < paired.size(); ++i) {
            if (catalog->resolve(nas_curtain_assets[i].path) != paired[i]) return false;
        }
        const auto previous = catalog->authored_fishing_cover();
        const auto probe = catalog->resolve_index(nas_water_original_path, Lookup::metadata);
        if (previous != catalog->authored_fishing_cover() || probe.has_value() != (mode != IceCover::open)) return false;
        const auto opened = catalog->resolve_index(nas_water_original_path);
        if (opened != probe || catalog->authored_fishing_cover().cover != mode) return false;
        if (opened && &catalog->reader_resource(*opened) != catalog->resolve(catalog->pami_family(static_cast<int>(mode))->parent))
            return false;
        const auto* curtain = catalog->resolve(nas_waterfall_effect_path);
        if (bool(curtain) != (mode == IceCover::thick || mode == IceCover::solid)) return false;
        if (curtain) cold_file = curtain;
        if (!cold_file || read(cold_file->path) != inputs.waterfall->bytes) return false;
    }
    profile = IceCover::thick;
    if (!catalog->resolve(nas_water_original_path)) return false;
    const auto first_thick = catalog->authored_fishing_cover();
    if (first_thick.cover != IceCover::thick || !first_thick.revision
        || !catalog->resolve(nas_water_original_path) || catalog->authored_fishing_cover() != first_thick) return false;
    profile = IceCover::open;
    if (catalog->resolve(nas_water_original_path)
        || catalog->authored_fishing_cover() != NasRiverCoverObservation{IceCover::open, first_thick.revision + 1u})
        return false;
    profile = IceCover::thick;
    if (!catalog->resolve(nas_water_original_path)
        || catalog->authored_fishing_cover() != NasRiverCoverObservation{IceCover::thick, first_thick.revision + 2u})
        return false;

    NasResidentRiverCover resident;
    constexpr water_pami::Phase queue_phase{0x1000,1,17,true};
    const auto absent_revision = resident.observation().revision;
    resident.set_phase(queue_phase);
    const auto initial_revision = absent_revision + 1u;
    if (resident.observation() != NasRiverCoverObservation{std::nullopt, initial_revision}) return false;
    resident.publish(queue_phase, IceCover::thick);
    resident.publish(queue_phase, IceCover::thick);
    if (resident.observation() != NasRiverCoverObservation{IceCover::thick, initial_revision + 1u}) return false;
    resident.publish(queue_phase, IceCover::open);
    if (resident.observation() != NasRiverCoverObservation{IceCover::open, initial_revision + 2u}) return false;
    resident.publish(queue_phase, IceCover::thick);
    if (resident.observation() != NasRiverCoverObservation{IceCover::thick, initial_revision + 3u}) return false;
    resident.publish(queue_phase, std::nullopt);
    resident.publish(queue_phase, std::nullopt);
    if (resident.observation() != NasRiverCoverObservation{std::nullopt, initial_revision + 4u}) return false;
    resident.publish(queue_phase, IceCover::thick);
    if (resident.observation() != NasRiverCoverObservation{IceCover::thick, initial_revision + 5u}) return false;
    std::puts("Nas startup and resident cover revisions distinguish repeated freezes and temporary loss.");
    std::puts("Both private curtain prefabs and exact flowing/frozen effect files stayed available across five saves.");
    profile = IceCover::thick;
    static const NasWaterResources* reentrant;
    reentrant = catalog.get();
    while_selecting = +[] {
        while_selecting = nullptr;
        profile = IceCover::open;
        reentrant->resolve(nas_water_original_path);
    };
    if (!catalog->resolve(nas_water_original_path) || catalog->authored_fishing_cover().cover != IceCover::open)
        return false;
    profile = IceCover::solid;
    while_selecting = +[] {
        while_selecting = nullptr;
        profile = IceCover::open;
        reentrant->resolve(nas_waterfall_effect_path);
    };
    if (!catalog->resolve(nas_waterfall_effect_path) || !catalog->waterfall_status().starts_with(L"The last 20 m curtain request used the flowing"))
        return false;
    for (const auto season : {Season::winter, Season::summer}) {
        CalendarSettings settings;
        settings.fixed_season = season;
        const auto reading = read_calendar(settings, {});
        if (!reading) return false;
        profile = *reading;
        const bool expect_ice = season == Season::winter;
        if (bool(catalog->resolve(nas_water_original_path)) != expect_ice
            || bool(catalog->resolve(nas_waterfall_effect_path)) != expect_ice) return false;
    }
    profile = IceCover::thick;
    if (catalog->resolve_index(nas_water_original_path, Lookup::request, +[]() noexcept { return false; })
        || catalog->authored_fishing_cover().cover != IceCover::open) return false;

    // The last stock request was flowing, but the resident capture has since
    // settled on frozen. Losing climate or Authored height is an unknown request.
    catalog->observe_curtain_state(2);
    profile.reset();
    if (!catalog->waterfall_status().starts_with(L"Waiting for an ice choice at Authored height")) {
        std::fputs("An unavailable waterfall choice reused the old flowing archive receipt.\n", stderr);
        return false;
    }
    profile = IceCover::open;
    if (!catalog->waterfall_status().starts_with(L"Waiting for the loaded Nas waterfall to change")) return false;
    profile = IceCover::thick;
    if (!catalog->waterfall_status().starts_with(L"The loaded Nas waterfall selected its frozen curtain")) return false;
    std::puts("Nas waterfall status kept an unavailable choice pending and distinguished a qualified live change.");
    catalog->observe_curtain_state(-1);
    profile.reset();
    return !catalog->resolve(nas_water_original_path) && !catalog->resolve(nas_waterfall_effect_path)
        && !catalog->authored_fishing_cover().cover;
}

bool check_waterfall(const pywel::NasWaterArchiveInputs& inputs, const std::filesystem::path& cache,
                     const std::filesystem::path& references)
{
    using namespace pywel;
    if (!inputs.waterfall) return false;
    const auto check = [&](NasWaterStartupIce ice, std::span<const std::uint8_t> climate,
                           const NasWaterResourcePayload* asset, IceCover pool, bool frozen) {
        const auto catalog = NasWaterResources::prepare(cache, inputs.pami, inputs.meshinfo,
            inputs.prefab, climate, requested_winter, ice, asset);
        if (!catalog || catalog->startup_ice_mode() != static_cast<int>(pool)) return false;
        if (frozen && !catalog->waterfall_status().starts_with(L"Frozen 20 m waterfall effect selected")) return false;
        const auto* file = catalog->resolve(nas_waterfall_effect_path);
        if (bool(file) != frozen) return false;
        if (file) {
            if (file->native_alias || read(file->path) != read(references / nas_waterfall_effect_path)
                || !(catalog->startup_requests() & NasWaterResources::waterfall_effect)
                || (catalog->startup_requests() & NasWaterResources::waterfall_file)) return false;
            catalog->filename_requested(file);
            if (!catalog->waterfall_status().starts_with(L"The game resolved")) return false;
        }
        return !catalog->resolve("object/bin__/prefab/fx/cdfx_waterfall_20m_a__waterfall01.prefab")
            && !catalog->resolve("object/bin__/prefab/fx/fx_water_decal_a__decal2_1_gimmick_effect.prefab")
            && !catalog->resolve("effect/binary__/releasebin/fx_water_decal_a__decal2_1.pae")
            && !catalog->resolve("leveldata/bin__/rootlevel/cd_desert_audio.palevel")
            && !catalog->resolve("leveldata/bin__/rootlevel/aka_waterfall_fx_01.palevel")
            && !catalog->resolve("effect/binary__/releasebin/fx_waterfall_20m_a__waterfall2.pae");
    };
    for (const auto mode : {IceCover::open, IceCover::thin, IceCover::thick, IceCover::solid}) {
        if (!check(mode, inputs.climate, &*inputs.waterfall, mode,
                   mode == IceCover::thick || mode == IceCover::solid)) return false;
    }
    auto incomplete = *inputs.waterfall;
    incomplete.bytes.clear();
    if (!check(IceCover::thick, {}, &incomplete, IceCover::thick, false)
        || !check(IceCover::thick, {}, nullptr, IceCover::thick, false)) return false;
    CalendarSettings settings;
    settings.fixed_season = Season::winter;
    const auto cold = read_calendar(settings, std::nullopt);
    if (!cold || !check(*cold, {}, &*inputs.waterfall, IceCover::open, false)) return false;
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
    catalog->filename_requested(first);
    if (catalog->winter_climate_file_requested()) return false;
    winter = true;
    const auto* second = catalog->resolve("/TEXTURE\\CLIMATE_TEXTURE_1.DDS");
    if (!second || second == first || catalog->last_climate_request() != 1 || read(second->path) != cold) return false;
    if (catalog->winter_climate_file_requested()) return false;
    catalog->filename_requested(second);
    winter = false;
    if (catalog->resolve("texture/climate_texture_1.dds") != first
        || catalog->last_climate_request() != 0 || read(second->path) != cold
        || !catalog->winter_climate_file_requested()) return false;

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
        if (!check_ice(*inputs, scratch / L"cache")) {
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
            std::fputs("Stock waterfall effect eligibility, source bytes or headwater selection differed.\n", stderr);
            return 1;
        }
        std::puts("Verified the frozen stock effect route, four manual ice states, headwater gradients and stock level/prefab forwarding.");
        if (!check_live_water(*inputs, scratch / L"cache")) {
            std::fputs("Live river and curtain request selection differed.\n", stderr);
            return 1;
        }
        std::puts("Verified four river modes, Winter and Summer, old handles, metadata and out-of-order curtain and river opens in one session.");
    }
    if (argc >= 10) {
        if (inputs->shipyard != pywel::NasShipyardArchive::build_26776744_with_paths
            && inputs->shipyard != pywel::NasShipyardArchive::build_27031466_with_paths) {
            std::fputs("The current shipyard companion path was not qualified.\n", stderr);
            return 1;
        }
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
            const auto resident_ok = check_resident_fishing(*shipyard,inputs->shipyard);
            const auto placement_ok = check_placement_routes(*shipyard,argv[9],inputs->shipyard);
            if (!resident_ok || !placement_ok) {
                std::fputs("Current Nas resident or placement schedule checks failed.\n",stderr);
                return 1;
            }
            std::puts("Verified resident fishing at the Nas bank, alternate activity, stale actor, and return on thaw.");
            std::puts("Verified archive-qualified outbound route, thaw and upper-floor forwarding through the resident callback.");
            std::puts("Verified 60 shipyard placement routes with four handle flags, native call count, bank transforms and thaw.");
            if (!check_loaded_categories(*shipyard, argv[10], inputs->shipyard)) {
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
