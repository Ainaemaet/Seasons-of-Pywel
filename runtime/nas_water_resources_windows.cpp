#include "nas_water_resources_windows.hpp"
#include "native_season_sampler.hpp"

#include "nas_water_assets.hpp"
#include "climate_grid.hpp"
#include "nas_resident_witness.hpp"
#include "nas_diagnostics.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cmath>
#include <limits>
#include <optional>
#include <type_traits>

#pragma comment(lib, "bcrypt.lib")

namespace pywel {
namespace {
std::uint64_t wardrobe_trace_key(std::string_view name) noexcept
{
    std::uint64_t value=0xcbf29ce484222325ull;
    for(const auto byte:name)value=(value^static_cast<unsigned char>(byte))*0x100000001b3ull;
    return value;
}

struct File {
    HANDLE handle;
    ~File()
    {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
    }
};

struct HashAlgorithm {
    BCRYPT_ALG_HANDLE handle = nullptr;
    ~HashAlgorithm()
    {
        if (handle) {
            BCryptCloseAlgorithmProvider(handle, 0);
        }
    }
};

// Adapted from the project-authored Build 199 immutable loose resource store.
// Include the logical name in the identity so equal files retain distinct
// native read identities.
std::optional<std::wstring> cache_name(std::string_view logical, std::span<const std::uint8_t> bytes)
{
    std::vector<std::uint8_t> identity(logical.begin(), logical.end());
    identity.push_back(0);
    identity.insert(identity.end(), bytes.begin(), bytes.end());

    HashAlgorithm algorithm;
    std::array<std::uint8_t, 32> digest{};
    if (BCryptOpenAlgorithmProvider(&algorithm.handle, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0
        || BCryptHash(algorithm.handle, nullptr, 0, identity.data(), static_cast<ULONG>(identity.size()),
                      digest.data(), static_cast<ULONG>(digest.size())) < 0) {
        return std::nullopt;
    }

    constexpr auto digits = L"0123456789abcdef";
    std::wstring name;
    name.reserve(68);
    for (const auto byte : digest) {
        name.push_back(digits[byte >> 4]);
        name.push_back(digits[byte & 15]);
    }
    name.append(L".bin");
    return name;
}

std::optional<std::string> native_filename(const std::wstring& path)
{
    if (path.empty() || path.size() >= 32767) {
        return std::nullopt;
    }
    const auto code_page = GetACP();
    const DWORD flags = code_page == CP_UTF8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
    BOOL substituted = FALSE;
    BOOL* used_default = code_page == CP_UTF8 ? nullptr : &substituted;
    const int size = WideCharToMultiByte(code_page, flags, path.data(), static_cast<int>(path.size()),
                                         nullptr, 0, nullptr, used_default);
    if (size <= 0 || size > 32767 || substituted) {
        return std::nullopt;
    }
    std::string result(static_cast<std::size_t>(size), '\0');
    if (WideCharToMultiByte(code_page, flags, path.data(), static_cast<int>(path.size()),
                            result.data(), size, nullptr, used_default) != size || substituted) {
        return std::nullopt;
    }
    return result;
}

bool matches_file(const std::filesystem::path& path, std::span<const std::uint8_t> bytes)
{
    const File file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                               OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER size{};
    if (file.handle == INVALID_HANDLE_VALUE || GetFileType(file.handle) != FILE_TYPE_DISK
        || !GetFileInformationByHandle(file.handle, &info)
        || (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
        || !GetFileSizeEx(file.handle, &size) || size.QuadPart != static_cast<LONGLONG>(bytes.size())) {
        return false;
    }

    std::array<std::uint8_t, 8192> copied{};
    while (!bytes.empty()) {
        const auto count = static_cast<DWORD>((std::min)(copied.size(), bytes.size()));
        DWORD got = 0;
        if (!ReadFile(file.handle, copied.data(), count, &got, nullptr) || got != count
            || std::memcmp(copied.data(), bytes.data(), count) != 0) {
            return false;
        }
        bytes = bytes.subspan(count);
    }
    return true;
}

std::optional<NasWaterResolvedResource> materialize(
    const std::filesystem::path& directory, const NasWaterResourcePayload& payload)
{
    const auto name = cache_name(payload.path, payload.bytes);
    if (!name) {
        return std::nullopt;
    }
    const auto destination = directory / *name;
    auto filename = native_filename(destination.native());
    if (!filename) {
        return std::nullopt;
    }

    if (GetFileAttributesW(destination.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) {
            return std::nullopt;
        }
        static std::atomic<unsigned> serial{0};
        const auto temporary = destination.native() + L"." + std::to_wstring(GetCurrentProcessId())
            + L"." + std::to_wstring(GetTickCount64())
            + L"." + std::to_wstring(serial.fetch_add(1, std::memory_order_relaxed)) + L".pending";
        {
            const File file{CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
                                       CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
            DWORD written = 0;
            const auto bytes = static_cast<DWORD>(payload.bytes.size());
            if (file.handle == INVALID_HANDLE_VALUE
                || !WriteFile(file.handle, payload.bytes.data(), bytes, &written, nullptr)
                || written != bytes || !FlushFileBuffers(file.handle)) {
                return std::nullopt;
            }
        }
        if (!matches_file(temporary, payload.bytes)) {
            return std::nullopt;
        }
        if (!MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH)) {
            const DWORD error = GetLastError();
            if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS) {
                return std::nullopt;
            }
            // Another publisher may win the rename. Verify its complete file.
        }
    }

    if (!matches_file(destination, payload.bytes)) {
        return std::nullopt;
    }
    return NasWaterResolvedResource{std::move(*filename), payload.bytes.size(), false};
}

char normalized_resource_char(char c) noexcept
{
    if (c == '\\') {
        return '/';
    }
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

struct ScheduleArray {
    std::uint64_t data;
    std::uint32_t size, capacity;
    bool operator==(const ScheduleArray&) const = default;
};

struct ScheduleCategoryEntry {
    std::uint32_t key, body_offset;
    std::uint64_t cached;
    bool operator==(const ScheduleCategoryEntry&) const = default;
};
static_assert(sizeof(ScheduleArray) == 16 && sizeof(ScheduleCategoryEntry) == 16);

struct ScheduleReader {
    NativeRangeReader reader;
    void* context;

    template<class T>
    bool operator()(std::uint64_t base, std::uint64_t offset, T& out) const noexcept {
        static_assert(std::is_trivially_copyable_v<T>);
        constexpr auto limit = (std::numeric_limits<std::uint64_t>::max)() - sizeof(out);
        return base && offset <= limit && base <= limit - offset
            && reader(context, base + offset, {reinterpret_cast<std::uint8_t*>(&out), sizeof(out)}) == sizeof(out);
    }
};

using ScheduleIdentity = std::array<std::uint32_t, 3>; // Schedule key, packed handle, row index.

struct PlacementRoute {
    ScheduleIdentity selected{}, directory_entry{};
    std::uint64_t table{}, row{};
    ScheduleArray rows{}, directory{};
    bool operator==(const PlacementRoute&) const = default;
};

std::optional<PlacementRoute> read_placement_route(std::uint64_t record, ScheduleReader copy) noexcept
{
    PlacementRoute result;
    if (!copy(record, 0, result.selected) || result.selected[0] != 0x97669a74u
        || !copy(record, 0x10, result.table) || !copy(result.table, 0x50, result.rows)
        || !copy(result.table, 0xd0, result.directory)) return {};
    const auto valid = [](ScheduleArray a) {
        return a.data && a.size && a.size <= a.capacity && a.capacity <= 4096;
    };
    if (!valid(result.rows) || !valid(result.directory) || result.selected[2] >= result.rows.size) return {};

    // The scheduler searches by the upper 30 bits of the handle. The row
    // index comes from the matching directory entry, including for row 55.
    const auto target = result.selected[1] >> 2;
    std::uint32_t begin = 0, end = result.directory.size;
    while (begin < end) {
        const auto mid = begin + (end - begin) / 2;
        auto& entry = result.directory_entry;
        if (!copy(result.directory.data, sizeof(entry) * std::uint64_t{mid}, entry)) return {};
        const auto handle = entry[1] >> 2;
        if (handle < target) begin = mid + 1;
        else if (handle > target) end = mid;
        else {
            if (entry[0] != result.selected[0] || entry[2] != result.selected[2]) return {};
            const auto offset = 0x170ull * entry[2];
            if (result.rows.data > (std::numeric_limits<std::uint64_t>::max)() - offset) return {};
            result.row = result.rows.data + offset;
            return result;
        }
    }
    return {};
}

struct FishingPointSnapshot {
    NasShipyardRow row{};
    ScheduleArray points{}, tags{}, categories{};
    std::uint64_t point = 0, manager = 0;
    std::uint32_t action = 0, category_index = 0;
    ScheduleCategoryEntry entry{};
    bool operator==(const FishingPointSnapshot&) const = default;
};

bool read_category(NasShipyardArchive archive, std::uint64_t image,
    ScheduleReader copy, FishingPointSnapshot& snap) noexcept
{
    const bool current = nas_shipyard_archive_206(archive);
    const auto manager_slot = current ? 0x7410f68 : 0x726b278;
    const auto directory = current ? 0x18 : 0x20;
    if (!copy(image, manager_slot, snap.manager) || !copy(snap.manager, directory, snap.categories)
        || snap.categories.size > snap.categories.capacity || snap.categories.capacity > 4096
        || snap.category_index >= snap.categories.size) return false;

    if (!current) return copy(snap.categories.data, 24ull * snap.category_index, snap.entry);

    // Steam 2.06 reads a 48-byte entry with the archive offset and length
    // after the key and name. ToolFishingRod is in the base body.
    const auto offset = 48ull * snap.category_index;
    std::uint32_t body_size{};
    std::uint8_t source{};
    return copy(snap.categories.data, offset, snap.entry.key)
        && copy(snap.categories.data, offset + 0x10, snap.entry.body_offset)
        && copy(snap.categories.data, offset + 0x14, body_size) && body_size == 70
        && copy(snap.categories.data, offset + 0x18, source) && source == 0
        && copy(snap.categories.data, offset + 0x20, snap.entry.cached);
}

// Read the ordinary first point only. Every eligible point in the qualified
// shipyard source has exactly one category. The original game call may release
// the row, so the whole lookup takes place before control returns to the game.
std::optional<FishingPointSnapshot> read_fishing_point(NasShipyardArchive archive,
    std::uint64_t image, std::uint64_t row, ScheduleReader copy) noexcept
{
    FishingPointSnapshot snap;
    std::array<std::uint32_t, 3> identity{};
    if (!copy(row, 0, identity) || !copy(row, 0x30, snap.points)
        || snap.points.size > snap.points.capacity || snap.points.capacity > 255) return {};
    snap.row = {identity[0], identity[1], identity[2], snap.points.size};
    const auto known = nas_shipyard_fishing_points(archive, snap.row);
    std::uint8_t type{};
    if (known.empty() || !copy(snap.points.data, 0, snap.point)
        || !copy(snap.point, 0x35, type) || type != known.front().point_type
        || !copy(snap.point, 0x10, snap.action) || snap.action != known.front().action
        || !copy(snap.point, 0xa8, snap.tags) || snap.tags.size != 1
        || snap.tags.capacity < 1 || snap.tags.capacity > 256
        || !copy(snap.tags.data, 0, snap.category_index)) return {};

    // The admitted archive fixes the ToolFishingRod body offset. Check the
    // selected entry itself, so another index can still select the same rod.
    if (!read_category(archive, image, copy, snap)
        || snap.entry.key != known.front().category_keys.front()
        || snap.entry.body_offset != nas_shipyard_rod_offset(archive)) return {};
    if (snap.entry.cached) {
        std::uint32_t loaded_key{};
        const auto key_offset = nas_shipyard_archive_206(archive) ? 0 : 8;
        if (!copy(snap.entry.cached, key_offset, loaded_key) || loaded_key != snap.entry.key) return {};
    }
    return snap;
}

NasShipyardAssignment read_assignment(NasShipyardArchive archive, std::uint64_t image,
    std::uint64_t row, ScheduleReader copy, const ScheduleIdentity* expected = nullptr) noexcept
{
    const auto first = read_fishing_point(archive, image, row, copy);
    if (!first) return {};
    const auto& id = first->row;
    if (expected && *expected != ScheduleIdentity{id.schedule_key, id.handle, id.index}) return {};
    if (read_fishing_point(archive, image, row, copy) != first) return {};
    const std::array keys{first->entry.key};
    return {archive, id, {id.schedule_key, 0, first->action, keys}};
}

struct ResidentPosition {
    std::uint64_t owner, transform;
    std::array<float, 3> local;
    std::array<std::int16_t, 2> grid;
    bool operator==(const ResidentPosition&) const = default;
};

bool first_rod_selection(ScheduleReader copy, std::uint64_t selected) noexcept
{
    std::array<std::uint8_t, 2> pair{};
    return copy(selected, 0, pair) && pair == std::array<std::uint8_t, 2>{0, 0};
}

std::optional<ResidentPosition> read_resident_position(NasShipyardArchive archive,
    ScheduleReader copy, std::uint64_t image, std::uint64_t actor, std::uint64_t selected) noexcept
{
    // ClientActor and ClientTransformSyncActorComponent primary tables for
    // each game build. The game returns this packet directly for identity TRS.
    const bool current = nas_shipyard_archive_206(archive);
    const std::uint64_t actor_table = current ? 0x5b241f0 : 0x5996708;
    const std::uint64_t transform_table = current ? 0x5b5f308 : 0x59d0b40;
    if (!image || image > UINT64_MAX-transform_table) return {};
    ResidentPosition p{};
    std::uint64_t type{}, parent{};
    std::array<std::uint32_t, 11> trs{};
    constexpr auto one = std::bit_cast<std::uint32_t>(1.f);
    constexpr std::array<std::uint32_t, 11> identity{one,one,one,0,0,0,one,0,0,0,0};
    if (!first_rod_selection(copy, selected)
        || !copy(actor,0,type) || type != image+actor_table || !copy(actor,0x68,p.owner)
        || !copy(p.owner,0x1a0,p.transform) || !copy(p.transform,0,type) || type != image+transform_table
        || !copy(p.transform,8,parent) || parent != actor || !copy(p.transform,0xd0,trs) || trs != identity
        || !copy(p.transform,0xb4,p.local) || !copy(p.transform,0xc0,p.grid)) return {};
    return p;
}
std::optional<IceCover> cover_at(const std::optional<NasWaterStartupIce>& ice,
                                 std::optional<float> high, const std::array<float, 2>& xz) noexcept
{
    if (!ice) return {};
    if (const auto* mode = std::get_if<IceCover>(&*ice)) {
        return valid_ice_cover(*mode) ? std::optional{*mode} : std::nullopt;
    }
    const auto& season = std::get<SeasonReading>(*ice);
    if (!high || !apply_season_to_day_high(*high, season, xz)) return {};
    return choose_auto_ice(season.season, WaterKind::river, high);
}

bool firm_cover(std::optional<IceCover> mode) noexcept
{
    return mode == IceCover::thick || mode == IceCover::solid;
}
}  // namespace

bool NasAnglerPlacementFrame::valid() const noexcept
{
    // Relative differences avoid wrapping near either end of the address space.
    return low && low <= transform && transform < high && transform - low >= 0x68
        && high - transform > 0x450 && selected == transform - 0x68
        && placed == selected + 4 && activity == transform + 0x450;
}

bool NasWaterResources::resident_selection_matches(
    std::uint64_t selected, NativeRangeReader read, void* context) noexcept
{
    return read && first_rod_selection({read, context}, selected);
}

std::optional<NasAnglerPlacementFrame::Outputs> NasAnglerPlacementFrame::read_outputs(
    NativeRangeReader read, void* context) const noexcept
{
    if (!valid() || !read) return {};
    const ScheduleReader copy{read, context};
    Outputs outputs{};
    auto& selection = outputs.selection;
    if (!copy(activity, 0, selection.activity) || selection.activity != 1
        || !copy(selected, 0, selection.selected) || !copy(placed, 0, selection.placed)
        || !copy(transform, 0x1c, outputs.world)) return {};
    return outputs;
}

NasShipyardAssignment NasWaterResources::capture_loaded_angler_assignment(std::uint64_t image,
    std::uint64_t row, NativeRangeReader reader, void* context) const noexcept
{
    if (shipyard_ == NasShipyardArchive::unavailable || !reader) return {};
    return read_assignment(shipyard_, image, row, {reader, context});
}

NasShipyardAssignment NasWaterResources::capture_angler_placement(std::uint64_t image,
    std::uint64_t record, NativeRangeReader reader, void* context) const noexcept
{
    if (shipyard_ == NasShipyardArchive::unavailable || !reader) return {};
    const ScheduleReader copy{reader, context};
    const auto route = read_placement_route(record, copy);
    if (!route) return {};
    const auto assignment = read_assignment(shipyard_, image, route->row, copy, &route->directory_entry);
    if (read_placement_route(record, copy) != route) return {};
    return assignment;
}

std::optional<NasResidentAngler> NasWaterResources::capture_resident_angler(std::uint64_t image,
    std::uint64_t row, std::uint64_t actor, std::uint64_t selected,
    NativeRangeReader reader, void* context) const noexcept
{
    if (shipyard_ == NasShipyardArchive::unavailable || !reader) return {};
    const ScheduleReader copy{reader, context};
    ScheduleIdentity id{};
    if (!copy(row,0,id) || id[0] != 0x97669a74u) return {};
    const auto position = read_resident_position(shipyard_,copy,image,actor,selected);
    if (!position) return {};
    const auto assignment = read_assignment(shipyard_,image,row,copy,&id);
    if (!assignment.has_fishing_point() || read_resident_position(shipyard_,copy,image,actor,selected) != position) return {};
    auto world = position->local;
    world[0] += 1000.f * position->grid[0];
    world[2] += 1000.f * position->grid[1];
    return NasResidentAngler{assignment,world};
}

#include "regional_water_catalog.inl"

std::unique_ptr<const NasWaterResources> NasWaterResources::prepare(
    const std::filesystem::path& cache_directory,
    std::span<const std::uint8_t> pami, std::span<const std::uint8_t> meshinfo,
    std::span<const std::uint8_t> prefab, std::span<const std::uint8_t> climate,
    bool (*winter_for_texture)() noexcept, NasWaterStartupIce ice, const NasWaterResourcePayload* waterfall,
    NasShipyardArchive shipyard, std::span<const std::uint8_t> wardrobe, WardrobeSeason wardrobe_season,
    const WardrobeExclusions& exclusions, std::vector<std::uint16_t> elevations, NasRiverSelection selection,
    std::span<const NasWaterResourcePayload> resident_curtains,std::span<const std::uint8_t> regional_water,
    std::span<const std::uint8_t> regional_bounds,std::span<const std::uint8_t> regional_companions)
{
    const auto families = prepare_nas_water_resource_families(pami, meshinfo, prefab);
    if (!families || !cache_directory.is_absolute()
        || (!CreateDirectoryW(cache_directory.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)) {
        return nullptr;
    }
    const auto attributes = GetFileAttributesW(cache_directory.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)
        || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        return nullptr;
    }

    std::unique_ptr<NasWaterResources> catalog(new NasWaterResources);
    catalog->shipyard_ = shipyard;
    catalog->elevations_ = std::move(elevations);
    catalog->river_selection_ = selection;
    const auto* automatic_ice_season = std::get_if<SeasonReading>(&ice);
    // The field clock and snow renderer use the original grid even when the
    // game reads its own DDS. Only the optional texture override needs two files.
    if (auto grid = decode_climate_grid(climate)) catalog->climate_grids_[0] = std::move(*grid);
    const auto& stock_grid = catalog->climate_grids_[0];
    catalog->river_authored_high_ = sample_climate_day_high(stock_grid, nas_water_authored_xz[0], nas_water_authored_xz[1]);
    catalog->waterfall_authored_high_ = sample_climate_day_high(stock_grid, nas_waterfall_lip_xz[0], nas_waterfall_lip_xz[1]);
    const auto pool_cover = cover_at(ice, catalog->river_authored_high_, nas_water_authored_xz);
    const int startup_ice_mode = static_cast<int>(pool_cover.value_or(IceCover::open));
    catalog->startup_ice_from_climate_ = automatic_ice_season && pool_cover.has_value();
    const auto lip_cover = waterfall ? cover_at(ice, catalog->waterfall_authored_high_, nas_waterfall_lip_xz) : std::nullopt;
    std::size_t next = 0;
    for (std::size_t variant = 0; variant < families->size(); ++variant) {
        const auto* family = &(*families)[variant];
        auto& donor = catalog->families_[variant];
        donor.mode = static_cast<int>(variant);
        catalog->prefabs_[variant] = family->prefab_path;
        for (const auto* payload : {&family->pami, &family->meshinfo, &family->prefab_binary}) {
            auto file = materialize(cache_directory, *payload);
            if (!file) {
                return nullptr;
            }
            auto& entry = catalog->entries_[next++];
            entry = {payload->path, std::move(*file)};
            if (payload == &family->pami) {
                catalog->river_roots_[variant] = next - 1;
                donor.parent = entry.logical.c_str();
            }
            if (nas_water_ice_mode(startup_ice_mode) && donor.mode == startup_ice_mode) {
                if (payload == &family->pami) catalog->startup_surface_ = &entry;
                if (payload == &family->meshinfo) catalog->startup_collision_ = &entry;
                catalog->startup_ice_mode_ = donor.mode;
            }
        }
        for (const auto& alias : family->geometry) {
            auto& entry = catalog->entries_[next++];
            entry = {alias.path, {std::string(alias.source), 0, true}};
            if (&alias == &family->geometry.front()) {
                donor.child = entry.logical.c_str();
                if (catalog->startup_surface_ && donor.mode == catalog->startup_ice_mode_)
                    catalog->startup_geometry_ = &entry;
            }
        }
    }

    if (winter_for_texture && !stock_grid.empty()) {
        std::vector<std::uint8_t> dds(climate.begin(), climate.end());
        for (unsigned variant = 0; variant < 2; ++variant) {
            // Exact rectangle and first-channel conversion of the player-tested
            // Nas Riverside DDS. Keep all other climate texels and channels.
            if (variant == 1) {
                for (unsigned row = 307; row < 316; ++row) {
                    for (unsigned col = 125; col < 134; ++col) {
                        auto& high = dds[128 + 4 * (row * climate_side + col)];
                        high = static_cast<std::uint8_t>((std::max)(0, int(high) - 102));
                    }
                }
                auto grid = decode_climate_grid(dds);
                if (!grid) break;
                catalog->climate_grids_[1] = std::move(*grid);
            }
            const std::string name = variant ? "pywel/climate/nas-winter.dds" : "pywel/climate/nas-stock.dds";
            auto file = materialize(cache_directory, {name, dds});
            if (!file) break;
            catalog->entries_[next++] = {name, std::move(*file)};
        }
        if (next == entry_count + 2) {
            catalog->winter_for_texture_ = winter_for_texture;
            catalog->populated_ = next;
        }
    }
    if (wardrobe_season && !wardrobe.empty())
        catalog->prepare_wardrobe(cache_directory, wardrobe, wardrobe_season, exclusions);
    catalog->waterfall_flowing_ = waterfall && (lip_cover == IceCover::open || lip_cover == IceCover::thin);
    if (waterfall && waterfall->path == nas_waterfall_effect_path && !waterfall->bytes.empty()
        && (selection || firm_cover(lip_cover))) {
        if (auto file = materialize(cache_directory, *waterfall)) {
            auto& entry = catalog->entries_[catalog->populated_++];
            entry = {waterfall->path, std::move(*file)};
            catalog->startup_waterfall_ = &entry;
        }
    }
    if (waterfall && resident_curtains.size() == nas_curtain_assets.size()) {
        const auto begin = catalog->populated_;
        std::size_t count = 0;
        for (const auto& asset : resident_curtains) {
            const auto& expected = nas_curtain_assets[count];
            if (asset.path != expected.path || asset.bytes.size() != expected.bytes) break;
            auto file = materialize(cache_directory, asset);
            if (!file) break;
            catalog->entries_[begin + count++] = {asset.path, std::move(*file)};
        }
        if (count == nas_curtain_assets.size()) {
            catalog->resident_curtains_begin_ = begin;
            catalog->populated_ += count;
        }
    }
    catalog->regional_startup_ice_=ice;
    if(!regional_water.empty()) {
        const auto started=GetTickCount64();
        const bool ready=catalog->prepare_regional_water(cache_directory,regional_water,regional_bounds,regional_companions);
        const std::array<std::uint64_t,5> values{ready,catalog->regional_bodies_.size(),catalog->regional_files_.size(),
            regional_water.size(),GetTickCount64()-started};
        nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,43,values,0,GetTickCount64(),GetCurrentThreadId());
    }
    return catalog;
}

const water_pami::Family* NasWaterResources::pami_family(int mode) const noexcept
{
    const auto index = static_cast<std::size_t>(mode);
    return index < families_.size() ? &families_[index] : nullptr;
}

std::string_view NasWaterResources::prefab_path(int mode) const noexcept
{
    const auto index = static_cast<std::size_t>(mode);
    return index < prefabs_.size() ? std::string_view(prefabs_[index]) : std::string_view{};
}

bool NasWaterResources::contains(const water_pami::Family& family) const noexcept
{
    const auto* known = pami_family(family.mode);
    return known && family.role == water_pami::Role::WaterSurface && family.parent && family.child
        && std::string_view(family.parent) == known->parent && std::string_view(family.child) == known->child;
}

const NasWaterResolvedResource* NasWaterResources::resolve(std::string_view path) const noexcept
{
    const auto index = resolve_index(path);
    return index ? &reader_resource(*index) : nullptr;
}

void NasWaterResources::prepare_wardrobe(const std::filesystem::path& directory,
    std::span<const std::uint8_t> data, WardrobeSeason season, const WardrobeExclusions& exclusions)
{
    if (data.size() < 12) return;
    const bool has_sources = std::memcmp(data.data(), "PWGAR002", 8) == 0;
    if (!has_sources && std::memcmp(data.data(), "PWGAR001", 8) != 0) return;
    const std::size_t header = has_sources ? 8 : 7;
    const auto count = native_bytes::value_at<std::uint32_t>(data, 8);
    if (!count || count > data.size() / 8 || count > 5000) return;
    data = data.subspan(12);
    std::vector<Garment> files;
    files.reserve(count);
    std::set<std::string_view> excluded_looks;
    std::string_view previous;
    unsigned used = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (data.size() < header) return;
        const auto name_size = native_bytes::value_at<std::uint16_t>(data, 0);
        const unsigned mask = data[2];
        const auto bytes = native_bytes::value_at<std::uint32_t>(data, 3);
        const std::size_t source_size = has_sources ? data[7] : 0;
        data = data.subspan(header);
        if (!name_size || name_size >= 256 || name_size > data.size() || !bytes
            || source_size > data.size() - name_size || bytes > data.size() - name_size - source_size
            || !mask || (mask & ~13u)) return;
        const std::string_view name(reinterpret_cast<const char*>(data.data()), name_size);
        data = data.subspan(name_size);
        const std::string_view source(reinterpret_cast<const char*>(data.data()), source_size);
        if (source_size && (mask != 8 || !northern_wardrobe_source(source))) return;
        data = data.subspan(source_size);
        if (!name.starts_with("character/appearance/3_npc/") || !name.ends_with(".app_xml")
            || previous > name) return;
        if (previous != name) used = 0;
        previous = name;
        if (used & mask) return;
        used |= mask;
        if (!source.empty() && exclusions.contains(source)) {
            excluded_looks.insert(name);
        } else {
            std::string logical(name);
            // A conflicted cache file only prevents this variant from loading.
            // Continue checking the pack and let its other outfits load.
            if (auto file = materialize(directory, {logical, {data.begin(), data.begin() + bytes}})) {
                file->wardrobe_file = true;
                file->wardrobe_key = wardrobe_trace_key(logical);
                files.push_back({{std::move(logical), std::move(*file)}, mask});
            }
        }
        data = data.subspan(bytes);
    }
    if (!data.empty()) return;
    // These autumn variants preserve this exact NPC's garments and add one fitted cloak.
    // A look without that qualified layer falls through to its native clothes.
    if (!excluded_looks.empty()) {
        for (auto& garment : files) {
            if ((garment.seasons & 4u) && excluded_looks.contains(garment.file.logical)) garment.seasons |= 8u;
        }
    }
    wardrobe_ = std::move(files);
    wardrobe_season_ = season;
    const std::array<std::uint64_t,4> wardrobe_values{0,count,wardrobe_.size(),excluded_looks.size()};
    nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,72,wardrobe_values,0,GetTickCount64(),GetCurrentThreadId());
}

std::uint32_t NasWaterResources::OrderedWaterRequest::start() const noexcept
{
    return ticket_.fetch_add(1u, std::memory_order_relaxed) + 1u;
}

void NasWaterResources::OrderedWaterRequest::publish(std::uint32_t ticket, unsigned selection) const noexcept
{
    auto state = latest_.load(std::memory_order_relaxed);
    for (;;) {
        const auto published = static_cast<std::uint32_t>(state >> 32u);
        const auto distance = ticket - published;
        // Order tickets modulo 2^32 within half of the sequence range.
        if (!distance || distance >= 0x80000000u) return;

        auto observation = static_cast<std::uint32_t>(state);
        if (!state || (observation & selection_mask) != selection)
            observation = ((observation & ~selection_mask) + selection_mask + 1u) | selection;
        const auto update = (std::uint64_t{ticket} << 32u) | observation;
        if (latest_.compare_exchange_weak(state, update, std::memory_order_release, std::memory_order_relaxed)) return;
    }
}

NasWaterResources::OrderedWaterRequest::Observation NasWaterResources::OrderedWaterRequest::observation() const noexcept
{
    const auto state = static_cast<std::uint32_t>(latest_.load(std::memory_order_acquire));
    return {state & selection_mask, state >> 3u};
}

std::optional<std::size_t> NasWaterResources::resolve_index(std::string_view path, Lookup lookup,
                                                           LookupAdmission admitted) const noexcept
{
    const bool requested = lookup == Lookup::request;
    const auto may_route = [&] { return !admitted || admitted(); };
    if (!path.empty() && normalized_resource_char(path.front()) == '/') {
        path.remove_prefix(1);
    }
    const auto matches = [&](std::string_view name) {
        return path.size() == name.size() && std::equal(path.begin(), path.end(), name.begin(),
            [](char supplied, char canonical) { return normalized_resource_char(supplied) == canonical; });
    };
    if(const auto regional=resolve_regional_index(path,lookup,admitted)) return regional;
    if (requested && admitted && path.size() >= nas_ice_shader_prefix.size()
        && std::equal(nas_ice_shader_prefix.begin(), nas_ice_shader_prefix.end(), path.begin(),
            [](char expected, char supplied) { return expected == normalized_resource_char(supplied); })) {
        // These opens always forward their original arguments and stock path.
        // Metadata and opens outside the owned reader do not set this marker.
        const auto tail = path.substr(nas_ice_shader_prefix.size());
        std::array<char, 64> suffix;
        if (tail.size() <= suffix.size()) {
            std::transform(tail.begin(), tail.end(), suffix.begin(), normalized_resource_char);
            const std::string_view key(suffix.data(), tail.size());
            const auto match = std::lower_bound(nas_ice_shader_paths.begin(), nas_ice_shader_paths.end(), key,
                [](const NasIceShaderPath& candidate, std::string_view name) { return candidate.suffix < name; });
            if (match != nas_ice_shader_paths.end() && match->suffix == key && admitted()) {
                const auto index = match - nas_ice_shader_paths.begin();
                ice_shader_opens_.fetch_or(std::uint64_t{1} << index, std::memory_order_relaxed);
            }
        }
        return {};
    }
    constexpr std::string_view prefix = "character/appearance/3_npc/";
    if (wardrobe_season_ && path.size() >= prefix.size() && path.size() < 256
        && std::equal(prefix.begin(), prefix.end(), path.begin(),
            [](char a, char b) { return a == normalized_resource_char(b); })) {
        std::array<char, 256> buffer;
        std::transform(path.begin(), path.end(), buffer.begin(), normalized_resource_char);
        const std::string_view key(buffer.data(), path.size());
        const auto first = std::lower_bound(wardrobe_.begin(), wardrobe_.end(), key,
            [](const Garment& a, std::string_view b) { return a.file.logical < b; });
        const auto trace=[&](std::uint64_t revision,unsigned season,unsigned mask,unsigned outcome) {
            if(requested) {
                const std::array<std::uint64_t,5> values{wardrobe_trace_key(key),revision,season,mask,outcome};
                nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,70,values,0,GetTickCount64(),GetCurrentThreadId());
            }
        };
        if (first == wardrobe_.end() || first->file.logical != key) {trace(0,~0u,0,3);return {};}
        // A Save can commit while the reader is admitting this lookup.
        // Retry once with the new season before forwarding an unstable open.
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            const auto revision = wardrobe_season_.revision();
            const auto season = wardrobe_season_.sample();
            if (!may_route()) {trace(revision,~0u,0,4);return {};}
            if (wardrobe_season_.revision() != revision) continue;
            if (!season || *season > Season::winter) {trace(revision,~0u,0,0);return {};}
            if (*season == Season::summer) {
                if (requested) observe_scene(wardrobe_summer_stock);
                trace(revision,static_cast<unsigned>(*season),2,2);
                return {};
            }
            const unsigned mask = 1u << static_cast<unsigned>(*season);
            for (auto it = first; it != wardrobe_.end() && it->file.logical == key; ++it) {
                if (it->seasons & mask) {
                    if (requested && *season == Season::winter) observe_scene(wardrobe_winter_request);
                    trace(revision,static_cast<unsigned>(*season),it->seasons,1);
                    return populated_ + static_cast<std::size_t>(it - wardrobe_.begin());
                }
            }
            trace(revision,static_cast<unsigned>(*season),mask,5);return {};
        }
        return {};
    }
    if (winter_for_texture_ && matches("texture/climate_texture_1.dds")) {
        const unsigned variant = winter_for_texture_() ? 1 : 0;
        if (!may_route()) return {};
        if (requested) last_climate_.store(static_cast<int>(variant), std::memory_order_relaxed);
        return entry_count + variant;
    }
    // Bind the authored instance to the entire ice family. Its private geometry
    // name resolves to the native mesh with mode-specific collision metadata.
    // Stock geometry and collision names continue to forward normally.
    if (river_selection_ && matches(nas_water_original_path)) {
        const auto ticket = requested ? river_requests_.start() : 0u;
        const auto mode = requested_river_cover();
        if (!may_route()) return {};
        // Falling back to the stock reader without a qualified profile is
        // different from observing an explicit open-water selection.
        if (requested) {
            river_requests_.publish(ticket, mode ? 1u + static_cast<unsigned>(*mode) : 0u);
            if (mode && *mode != IceCover::open)
                startup_requests_.fetch_or(authored_surface, std::memory_order_relaxed);
        }
        if (!mode || *mode == IceCover::open) return {};
        return river_roots_[static_cast<std::size_t>(*mode)];
    }
    if (!river_selection_ && startup_surface_ && matches(nas_water_original_path)) {
        if (!may_route()) return {};
        if (requested) startup_requests_.fetch_or(authored_surface, std::memory_order_relaxed);
        return static_cast<std::size_t>(startup_surface_ - entries_.data());
    }
    if (startup_surface_ && matches("leveldata/bin__/hda/hda_55a3878b7a6f005440.meshinfo")) {
        if (requested && may_route()) startup_requests_.fetch_or(stock_collision, std::memory_order_relaxed);
        return {};
    }
    if (startup_waterfall_ && matches(startup_waterfall_->logical)) {
        const auto ticket = requested ? waterfall_requests_.start() : 0u;
        const bool frozen = !river_selection_ || firm_cover(cover_at(river_selection_(), waterfall_authored_high_, nas_waterfall_lip_xz));
        if (!may_route()) return {};
        if (requested) waterfall_requests_.publish(ticket, frozen ? 2u : 1u);
        if (!frozen) return {};
        if (requested) startup_requests_.fetch_or(waterfall_effect, std::memory_order_relaxed);
        return static_cast<std::size_t>(startup_waterfall_ - entries_.data());
    }
    if (resident_curtains_begin_) {
        for (auto i = resident_curtains_begin_; i < populated_; ++i) {
            if (matches(entries_[i].logical))
                return may_route() ? std::optional{i} : std::nullopt;
        }
    }
    for (const auto& entry : std::span(entries_).first(entry_count)) {
        if (matches(entry.logical)) {
            if (!may_route()) return {};
            if (requested && &entry == startup_geometry_) startup_requests_.fetch_or(geometry, std::memory_order_relaxed);
            if (requested && &entry == startup_collision_) startup_requests_.fetch_or(collision, std::memory_order_relaxed);
            return static_cast<std::size_t>(&entry - entries_.data());
        }
    }
    return {};
}

std::optional<IceCover> NasWaterResources::requested_river_cover() const noexcept
{
    return river_selection_ ? cover_at(river_selection_(), river_authored_high_, nas_water_authored_xz) : std::nullopt;
}

const char* NasWaterResources::river_status() const noexcept
{
    const auto desired = requested_river_cover();
    if (!desired) return "Nas uses stock water on its next request until an ice choice at authored height or local climate is available.";
    if (river_requests_.observation().selection != 1u + static_cast<unsigned>(*desired))
        return "Waiting for the game to request the Nas river surface with this setting.";
    switch (*desired) {
    case IceCover::open: return "The last Nas river surface request used open water.";
    case IceCover::thin: return "The last Nas river surface request selected Thin ice with fluid physics.";
    case IceCover::thick: return "The last Nas river surface request selected Thick ice.";
    case IceCover::solid: return "The last Nas river surface request selected Solid ice.";
    }
    return "";
}

std::optional<bool> NasWaterResources::requested_curtain_frozen() const noexcept
{
    if (!river_selection_) return {};
    const auto cover = cover_at(river_selection_(), waterfall_authored_high_, nas_waterfall_lip_xz);
    return cover ? std::optional{firm_cover(cover)} : std::nullopt;
}

std::wstring_view NasWaterResources::waterfall_status() const noexcept
{
    if (river_selection_ && startup_waterfall_) {
        const auto saved = requested_curtain_frozen();
        if (!saved) return L"Waiting for an ice choice at Authored height or a local climate reading.";
        const bool frozen = *saved;
        const auto live = curtain_state_.load(std::memory_order_acquire);
        if (live >= 0) {
            if (live != (frozen ? 2 : 1)) return L"Waiting for the loaded Nas waterfall to change.";
            return frozen ? L"The loaded Nas waterfall selected its frozen curtain."
                          : L"The loaded Nas waterfall selected its flowing curtain.";
        }
        if (waterfall_requests_.observation().selection != (frozen ? 2u : 1u))
            return L"Waiting for the game to request the waterfall effect with this setting.";
        return frozen ? L"The last 20 m curtain request selected the frozen effect."
                      : L"The last 20 m curtain request used the flowing effect.";
    }
    if (waterfall_flowing_) return L"Nas waterfall uses its original flowing effect for this launch.";
    if (!startup_waterfall_) return {};
    const auto requests = startup_requests();
    if (!(requests & waterfall_effect)) return L"Frozen 20 m waterfall effect selected. Waiting for its game request.";
    if (!(requests & waterfall_file)) return L"Waterfall effect requested. Waiting for the frozen file lookup.";
    return L"The game resolved the frozen 20 m waterfall effect file.";
}

void NasWaterResources::filename_requested(const NasWaterResolvedResource* resource) const noexcept
{
    if(resource && resource->regional_body) {
        const std::array<std::uint64_t,3> values{resource->regional_body,resource->regional_mode,resource->bytes};
        nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,41,values,0,GetTickCount64(),GetCurrentThreadId());
    }
    if (startup_surface_ && resource == &startup_surface_->resource)
        startup_requests_.fetch_or(surface_file, std::memory_order_relaxed);
    if (startup_waterfall_ && resource == &startup_waterfall_->resource)
        startup_requests_.fetch_or(waterfall_file, std::memory_order_relaxed);
    if (winter_for_texture_ && resource == &entries_[entry_count + 1].resource) {
        startup_requests_.fetch_or(winter_climate_filename, std::memory_order_release);
        record_nas_resident_witness(NasResidentWitness::winter_climate_filename);
    }
    if (resource && resource->wardrobe_file) {
        observe_scene(wardrobe_filename);
        const std::array<std::uint64_t,2> values{resource->wardrobe_key,resource->bytes};
        nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,71,values,0,GetTickCount64(),GetCurrentThreadId());
    }
}

float NasWaterResources::remove_loaded_cooling(float high, float x, float z, std::uintptr_t grid,
                                               NativeRangeReader read, void* context) const noexcept
{
    // Package reads can precede or follow a profile save. Identify the map
    // the CPU actually holds before correcting the native sampler.
    if (!winter_for_texture_ || !read || !std::isfinite(high) || x < -10600 || x > -9600
        || z < -4900 || z > -3950) return high;
    const auto footprint = climate_sample_footprint(x, z);
    if (!footprint) return high;
    constexpr std::uintptr_t last = 0x00007fffffff0000;
    std::array<std::uint8_t, 8> bytes{};
    if (grid < 0x10000 || grid > last - 0x20 || read(context, grid + 0x18, bytes) != bytes.size()) return high;
    const auto data = native_bytes::value_at<std::uintptr_t>(bytes, 0);
    if (data < 0x10000 || data > last - climate_dds_bytes) return high;
    std::array<std::uint32_t, 4> observed{}, uncooled{};
    for (std::size_t i = 0; i < footprint->rows.size(); ++i) {
        const auto row = footprint->rows[i];
        if (read(context, data + row * 4, bytes) != bytes.size()) return high;
        for (std::size_t j = 0; j < 2; ++j) {
            const auto actual = native_bytes::value_at<std::uint32_t>(bytes, j * 4);
            observed[i * 2 + j] = actual;
            // Undo our own known substitution. Preserve stock and unrelated edits.
            uncooled[i * 2 + j] = actual == climate_grids_[1][row+j] ? climate_grids_[0][row+j] : actual;
        }
    }
    if (read(context, grid + 0x18, bytes) != bytes.size()
        || native_bytes::value_at<std::uintptr_t>(bytes, 0) != data) return high;
    if (observed == uncooled) return high;
    return std::clamp(high + (footprint->day_high(uncooled) - footprint->day_high(observed)), -50.0f, 50.0f);
}

}  // namespace pywel
