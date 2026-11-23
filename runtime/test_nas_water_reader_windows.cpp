#include "nas_water_reader_windows.cpp"

#include <bit>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace {

using namespace pywel;

void need(bool value, const char* message)
{
    if (!value) {
        std::fprintf(stderr, "Failed: %s\n", message);
        std::exit(1);
    }
}

std::vector<std::uint8_t> read(const std::filesystem::path& path)
{
    std::ifstream file{path, std::ios::binary};
    return {std::istreambuf_iterator<char>(file), {}};
}

bool tables_match(const wchar_t* path)
{
    const auto file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    const auto mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
    CloseHandle(file);
    if (!mapping) {
        return false;
    }
    const auto* view = static_cast<const std::uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
    CloseHandle(mapping);
    if (!view) {
        return false;
    }

    constexpr std::uintptr_t preferred = 0x140000000;
    const auto& profile = reader_game_profiles.back();
    std::array<std::uintptr_t, 14> base_disk{}, package_disk{};
    std::uintptr_t map_type = 0;
    std::uint32_t descriptor = 0;
    constexpr char expected_type[] = ".?AVBasePackageResourceMap@pa@@";
    std::array<char, sizeof(expected_type)> type_name{};
    const bool copied = copy_native(base_disk.data(), view + profile.base_table, sizeof(base_disk))
        && copy_native(package_disk.data(), view + profile.package_table, sizeof(package_disk))
        && copy_native(&map_type, view + profile.map_table - sizeof(map_type), sizeof(map_type))
        && map_type >= preferred
        && copy_native(&descriptor, view + map_type - preferred + 12, sizeof(descriptor))
        && copy_native(type_name.data(), view + descriptor + 16, type_name.size())
        && std::string_view(type_name.data(), type_name.size()) == std::string_view(expected_type, sizeof(expected_type));
    UnmapViewOfFile(view);
    if (!copied) {
        return false;
    }
    for (std::size_t i = 0; i < base_disk.size(); ++i) {
        if (base_disk[i] != preferred + profile.base[i] || package_disk[i] != preferred + profile.package[i]) {
            return false;
        }
    }
    return true;
}

std::array<std::uintptr_t, 12> wanted{};

void check_dmm_publication()
{
    using Progress = NasWaterReaderProgress;
    constexpr std::uintptr_t game_base = 0x140000000;
    constexpr std::uintptr_t dmm_base = 0x180000000;
    const auto& game = reader_game_profiles.back();
    const auto& dmm = reader_dmm_profiles.back();
    std::array<void*, 14> methods{};
    std::array<std::uintptr_t, reader_slots.size()> saved{};
    for (std::size_t i = 0; i < reader_slots.size(); ++i) {
        const auto slot = reader_slots[i];
        saved[i] = game_base + game.package[slot];
        methods[slot] = reinterpret_cast<void*>(saved[i]);
    }
    const auto read_saved = [](void* context, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept -> std::size_t {
        const auto& forwards = *static_cast<decltype(saved)*>(context);
        const auto& sites = reader_dmm_profiles.back().saved_methods;
        const auto it = std::ranges::find(sites, address - dmm_base);
        if (it == sites.end() || bytes.size() != sizeof(std::uintptr_t)) {
            return 0;
        }
        const auto value = forwards[static_cast<std::size_t>(it - sites.begin())];
        std::memcpy(bytes.data(), &value, sizeof(value));
        return sizeof(value);
    };
    const auto check = [&](std::uintptr_t module) {
        return check_dmm_reader(game, game_base, methods, module, read_saved, &saved);
    };
    need(check(0) == Progress::waiting_for_dmm, "do not publish on native slots before DMM loads");
    for (std::size_t i = 0; i < reader_slots.size(); ++i) {
        need(check(dmm_base) == Progress::waiting_for_dmm, "wait for the entire DMM publication");
        methods[reader_slots[i]] = reinterpret_cast<void*>(dmm_base + dmm.methods[i]);
    }
    need(check(dmm_base) == Progress::ready, "admit exact DMM methods with game-owned fallbacks");
    saved.back() = reinterpret_cast<std::uintptr_t>(PywelNasWaterReaderSlot13);
    need(check(dmm_base) == Progress::refused, "refuse fallback recursion through a Pywel hook");
    methods[reader_slots.front()] = reinterpret_cast<void*>(PywelNasWaterReaderSlot2);
    need(check(dmm_base) == Progress::refused, "refuse unrelated published method");
}

std::uintptr_t forward(std::uintptr_t a, std::uintptr_t b, std::uintptr_t c, std::uintptr_t d,
                       std::uintptr_t e, std::uintptr_t f, std::uintptr_t g, std::uintptr_t h,
                       std::uintptr_t i, std::uintptr_t j, std::uintptr_t k, std::uintptr_t l)
{
    need(std::array{a, b, c, d, e, f, g, h, i, j, k, l} == wanted, "ABI integer/stack arguments");
    return 0x123456789abcdef0;
}

double floats(std::uintptr_t a, double b, std::uintptr_t c, double d, std::uintptr_t e, double f)
{
    need(a == 1 && b == 2.25 && c == 3 && d == 4.5 && e == 5 && f == 6.75, "ABI XMM and stack arguments");
    return 99.25;
}

void call(void(*method)(), std::uintptr_t a, std::uintptr_t b, std::uintptr_t c, std::uintptr_t d)
{
    const auto result = std::bit_cast<decltype(&forward)>(method)(a, b, c, d, 5, 6, 7, 8, 9, 10, 11, 12);
    need(result == 0x123456789abcdef0, "ABI return");
}

#pragma section(".pywnas", read)
__declspec(allocate(".pywnas")) constinit const std::array<decltype(&forward), 9> fixture_slots{
    forward, forward, forward, forward, forward, forward, forward, forward, forward,
};

struct FileHandle {
    std::array<std::uintptr_t, 4> padding{};
    Worker* worker;
};

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc < 6 || argc > 8) {
        return 2;
    }
    check_dmm_publication();
    need(tables_match(argv[1]), "exact non-executing native image tables");
    const auto pami = read(argv[3]);
    const auto meshinfo = read(argv[4]);
    const auto prefab = read(argv[5]);
    const auto climate = argc >= 7 ? read(argv[6]) : std::vector<std::uint8_t>{};
    NasWaterfallAssets waterfall;
    if (argc == 8) {
        for (std::size_t i = 0; i < waterfall.size(); ++i) {
            waterfall[i].path = nas_waterfall_paths[i];
            waterfall[i].bytes = read(std::filesystem::path(argv[7]) / nas_waterfall_paths[i]);
            need(!waterfall[i].bytes.empty(), "private waterfall fixture");
        }
    }
    static bool winter = false;
    const auto liquid = NasWaterResources::prepare(argv[2], pami, meshinfo, prefab);
    need(liquid && !liquid->resolve(nas_water_original_path) && !liquid->startup_requests(),
         "Off on restart forwards the original river path");
    static IceCover draft = IceCover::thick;
    const auto changing = NasWaterResources::prepare(argv[2], pami, meshinfo, prefab, climate,
        nullptr, draft, nullptr, NasShipyardArchive::unavailable, {}, nullptr, nullptr, {}, {},
        []() noexcept -> std::optional<NasWaterStartupIce> { return draft; });
    need(changing && prepare_readers(*changing), "prepare immutable readers for all Nas surfaces");
    NativeText root_name{nas_water_original_path, sizeof(nas_water_original_path) - 1};
    NativeText* root_ref = &root_name;
    const auto root_path = reinterpret_cast<std::uintptr_t>(&root_ref);
    auto* original_thick = lookup(root_path);
    need(original_thick != nullptr, "first original request selects Thick");
    FileHandle old_handle{{}, &original_thick->worker};
    draft = IceCover::open;
    need(!lookup(root_path), "next original request forwards Off");
    draft = IceCover::thin;
    const auto* thin = lookup(root_path);
    need(thin && thin != original_thick && thin->map.asset == changing->resolve(changing->pami_family(1)->parent),
         "next original request selects the independent Thin reader");
    need(owner(reinterpret_cast<std::uintptr_t>(&old_handle)) == &original_thick->worker
         && original_thick->map.asset == changing->resolve(changing->pami_family(2)->parent)
         && changing->authored_fishing_cover() == IceCover::thin,
         "late Thick handle retains its file while the current angler rule follows the Thin request");
    std::puts("Thick reader handle retained its original file across Off and Thin surface requests.");
    const auto catalog_fixture = NasWaterResources::prepare(argv[2], pami, meshinfo, prefab, climate,
        []() noexcept { return winter; }, IceCover::thick, argc == 8 ? &waterfall : nullptr);
    need(bool(catalog_fixture), "prepared exact catalog");
    need(!install_nas_water_reader(*catalog_fixture), "no installation in another executable");
    need(prepare_readers(*catalog_fixture), "prepare actual immutable reader handles");
    previous.fill(reinterpret_cast<void*>(forward));
    base_methods.fill(reinterpret_cast<void*>(forward));

    const auto& owned = catalog_fixture->entries().front();
    NativeText input{owned.logical.c_str(), static_cast<std::uint32_t>(owned.logical.size())};
    NativeText* reference = &input;
    const auto path = reinterpret_cast<std::uintptr_t>(&reference);
    wanted = {1, 2, path, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    call(PywelNasWaterReaderSlot2, 1, 2, path, 4);
    need(!activate_nas_water_reader(), "activation requires installed table");

    const std::array hooks{PywelNasWaterReaderSlot2, PywelNasWaterReaderSlot3, PywelNasWaterReaderSlot4,
        PywelNasWaterReaderSlot5, PywelNasWaterReaderSlot6, PywelNasWaterReaderSlot10, PywelNasWaterReaderSlot11,
        PywelNasWaterReaderSlot12, PywelNasWaterReaderSlot13};
    const auto fixture_image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    for (std::size_t i = 0; i < hooks.size(); ++i) {
        published_slots[i] = {reinterpret_cast<std::uintptr_t>(&fixture_slots[i]),
                             reinterpret_cast<void*>(forward), reinterpret_cast<void*>(hooks[i]), fixture_image};
    }
    auto foreign = published_slots;
    foreign.front().original_image += 0x1000;
    WindowsImageDispatchSlots wrong_owner(fixture_image, foreign);
    need(!wrong_owner.install() && !wrong_owner.needs_restore(), "reject incorrect prior module");

    WindowsImageDispatchSlots transaction(fixture_image, published_slots);
    need(transaction.install() && transaction.needs_restore(), "nine-slot owner transaction");
    installed = true;
    need(activate_nas_water_reader(), "activate only after complete table install");

    wanted[0] = reinterpret_cast<std::uintptr_t>(&readers[0].worker);
    SetLastError(8123);
    call(PywelNasWaterReaderSlot2, 1, 2, path, 4);
    need(GetLastError() == 8123, "last-error preservation");
    call(PywelNasWaterReaderSlot13, 1, 2, path, 4);

    constexpr char natural[] = "\\LEVELDATA\\HDA\\HDA_55A3878B7A6F005440.PAMI";
    const auto* thick = catalog_fixture->pami_family(2);
    need(thick && !catalog_fixture->startup_requests(), "Thick selected, no authored request yet");
    need(!catalog_fixture->resolve("dlc/dlc_01/leveldata/hda/hda_55a3878b7a6f005440.pami")
        && !catalog_fixture->resolve("leveldata/hda/hda_55a3878b7a6f005440.pami.bak"),
         "DLC and prefix matches forward");
    input = {natural, sizeof(natural) - 1};
    auto* authored = lookup(path);
    need(authored && authored->map.asset == catalog_fixture->resolve(thick->parent)
        && catalog_fixture->startup_requests() == NasWaterResources::authored_surface,
        "the actual reader binds the authored request to the Thick material");
    wanted[0] = reinterpret_cast<std::uintptr_t>(&authored->worker);
    call(PywelNasWaterReaderSlot13, 1, 2, path, 4);
    const auto surface = read(authored->map.asset->path);
    const std::string xml(surface.begin(), surface.end());
    need(xml.find(thick->child) != std::string::npos, "served material links the private mesh");
    const auto* geometry = catalog_fixture->resolve(thick->child);
    need(geometry && geometry->native_alias && geometry->path == "leveldata/hda/hda_55a3878b7a6f005440.pam",
         "ice uses the original shaped river mesh");
    const std::string child = thick->child;
    const auto info_name = "pywel/bin__/" + child.substr(6, child.size() - 6 - 4) + ".meshinfo";
    const auto* firm = catalog_fixture->resolve(info_name);
    need(firm && !firm->native_alias && read(firm->path) != meshinfo && catalog_fixture->startup_requests() == 7,
         "private collision lookup for the authored mesh uses the firm payload");
    need(!catalog_fixture->resolve("leveldata/bin__/hda/hda_55a3878b7a6f005440.meshinfo"),
         "independent stock meshinfo requests still forward");
    NativeText* physical_ice = nullptr;
    need(filename(&authored->map, nullptr, &physical_ice) && physical_ice == &authored->map.name
         && (catalog_fixture->startup_requests() & NasWaterResources::surface_file)
         && (catalog_fixture->startup_requests() & NasWaterResources::stock_collision),
         "physical file resolution and stock collision lookup remain distinguishable after exit");
    std::puts("Verified authored Thick route, native mesh, private collision, DLC isolation and Off forwarding.");

    if (argc == 8) need(catalog_fixture->entries().size() == NasWaterResources::entry_count + 2 + waterfall.size(),
                        "all private waterfall handles populated");
    for (const auto& entry : catalog_fixture->entries()) {
        // The two private climate files are only reachable via the native DDS name.
        if (entry.logical.starts_with("pywel/climate/")) continue;
        input = {entry.logical.c_str(), static_cast<std::uint32_t>(entry.logical.size())};
        auto* reader = lookup(path);
        need(reader && reader->map.asset == &entry.resource, "exact resolved asset binding");
        wanted[0] = entry.resource.native_alias ? 1 : reinterpret_cast<std::uintptr_t>(&reader->worker);
        wanted[2] = entry.resource.native_alias ? reinterpret_cast<std::uintptr_t>(&reader->map.name_ref) : path;
        call(PywelNasWaterReaderSlot13, 1, 2, path, 4);
        if (!entry.resource.native_alias) {
            std::uint64_t count = 0;
            NativeText* physical = nullptr;
            need(size_of(&reader->map, nullptr, &count) && count == entry.resource.bytes
                 && filename(&reader->map, nullptr, &physical) && physical->data == entry.resource.path.c_str()
                 && !no_identifier(&reader->map, nullptr, &count) && count == UINT64_MAX,
                 "native loose reader size, path and identifier");
        }
    }

    if (argc == 8) std::puts("Verified placed level, private prefab and release PAE through the compiled reader.");
    if (argc >= 7) {
        constexpr char climate_name[] = "texture/climate_texture_1.dds";
        input = {climate_name, sizeof(climate_name) - 1};
        for (const auto cold : {true, false}) {
            winter = cold;
            auto* selected = lookup(path);
            const auto index = NasWaterResources::entry_count + (cold ? 1 : 0);
            need(selected == &readers[index], "climate request must select the saved season");
            wanted[0] = reinterpret_cast<std::uintptr_t>(&selected->worker);
            wanted[2] = path;
            call(PywelNasWaterReaderSlot13, 1, 2, path, 4);
            FileHandle opened{{}, &selected->worker};
            winter = !cold;
            need(owner(reinterpret_cast<std::uintptr_t>(&opened)) == &selected->worker,
                "a saved season change must preserve the file chosen by an existing handle");
        }
        std::puts("Verified both climate routes through the compiled reader and per-open file ownership.");
    }
    FileHandle handle{{}, &readers[0].worker};
    const auto handle_value = reinterpret_cast<std::uintptr_t>(&handle);
    wanted = {reinterpret_cast<std::uintptr_t>(&readers[0].worker), handle_value, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    for (const auto read_slot : {PywelNasWaterReaderSlot3, PywelNasWaterReaderSlot4,
                                 PywelNasWaterReaderSlot5, PywelNasWaterReaderSlot6}) {
        call(read_slot, 1, handle_value, 3, 4);
    }
    wanted[1] = 2;
    wanted[2] = reinterpret_cast<std::uintptr_t>(&handle_value);
    call(PywelNasWaterReaderSlot12, 1, 2, reinterpret_cast<std::uintptr_t>(&handle_value), 4);

    input.length = 1024;
    wanted = {1, 2, path, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    call(PywelNasWaterReaderSlot13, 1, 2, path, 4);
    previous[10] = reinterpret_cast<void*>(floats);
    need(std::bit_cast<decltype(&floats)>(&PywelNasWaterReaderSlot10)(1, 2.25, 3, 4.5, 5, 6.75) == 99.25,
         "forwarded floating point result");

    active.store(false, std::memory_order_release);
    need(transaction.restore() && !transaction.needs_restore(), "nine-slot restore");
    std::puts("Verified the pinned native reader tables, all 24 catalog routes, Windows ABI, activation and slot rollback.");
}
