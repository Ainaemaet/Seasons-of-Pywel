#include "nas_water_reader_windows.cpp"
#include "nas_fishing_sites.hpp"
#include "native_nas_curtain_creation.hpp"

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

bool tables_match(const wchar_t* path, const ReaderGameProfile& profile)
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
    NativeWorkerTable base_disk{}, package_disk{};
    std::uintptr_t map_type = 0;
    std::uint32_t descriptor = 0;
    constexpr char expected_type[] = ".?AVBasePackageResourceMap@pa@@";
    std::array<char, sizeof(expected_type)> type_name{};
    const bool copied = copy_native(base_disk.data(), view + profile.base_table - sizeof(void*), profile.worker_table_bytes())
        && copy_native(package_disk.data(), view + profile.package_table - sizeof(void*), profile.worker_table_bytes())
        && copy_native(&map_type, view + profile.map_table - sizeof(map_type), sizeof(map_type))
        && map_type >= preferred
        && copy_native(&descriptor, view + map_type - preferred + 12, sizeof(descriptor))
        && copy_native(type_name.data(), view + descriptor + 16, type_name.size())
        && std::string_view(type_name.data(), type_name.size()) == std::string_view(expected_type, sizeof(expected_type));
    const auto mapped_image = +[](void* view, std::uint64_t at, std::span<std::uint8_t> out) noexcept -> std::size_t {
        if (at < preferred) return 0;
        return copy_native(out.data(), static_cast<const std::uint8_t*>(view) + (at - preferred), out.size()) ? out.size() : 0;
    };
    auto* context = const_cast<std::uint8_t*>(view);
    const auto build = profile.extended_tables()
        ? AlmanacGameBuild::steam_27031466 : AlmanacGameBuild::steam_26776744;
    const auto* fishing = nas_fishing_sites(build);
    const auto stock_base = logical_worker_methods(profile, base_disk);
    const auto stock_package = logical_worker_methods(profile, package_disk);
    bool ok = copied && fishing && fishing->match(preferred, mapped_image, context)
        && matches_stock_methods(stock_base, profile.base, preferred)
        && matches_stock_methods(stock_package, profile.package, preferred);
    if (profile.extended_tables()) {
        const auto matches_at = [view](std::uintptr_t rva, const auto& expected) {
            std::remove_cvref_t<decltype(expected)> actual{};
            return copy_native(actual.data(), view + rva, sizeof(actual)) && actual == expected;
        };
        constexpr std::array<std::uintptr_t, 13> expected_map{
            preferred + 0x1578ac0, preferred + 0x4d9a88e, preferred + 0x4d9a88e, preferred + 0x4d9a88e,
            preferred + 0x4d9a88e, preferred + 0x4d9a88e, preferred + 0x4d9a88e, preferred + 0x4d9a88e,
            preferred + 0x1578c00, preferred + 0x3b8f80, preferred + 0x4d9a88e, preferred + 0x1578c20,
            preferred + 0x5cbade0, // next complete-object locator
        };
        constexpr std::array<std::uint8_t, 11> readiness{
            0x48, 0x8b, 0x49, 0x18, 0x48, 0x8b, 0x01, 0x48, 0xff, 0x60, 0x48,
        };
        constexpr std::array<std::uint8_t, 32> map_update{
            0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x8b, 0x01, 0x48, 0x8b, 0xd9, 0xff, 0x50, 0x50, 0x48,
            0x8b, 0x03, 0x48, 0x8b, 0xcb, 0xff, 0x50, 0x58, 0xb0, 0x01, 0x48, 0x83, 0xc4, 0x20, 0x5b, 0xc3,
        };
        constexpr std::array<std::uint8_t, 3> always_ready{0xb0, 0x01, 0xc3};
        constexpr std::array<std::uintptr_t, 9> package_slots{3, 4, 5, 6, 7, 11, 12, 13, 14};
        for (std::size_t i = 0; i < reader_slots.size(); ++i) {
            ok = ok && profile.physical_worker_slot(reader_slots[i]) == package_slots[i];
        }
        ok = ok && reinterpret_cast<std::uintptr_t>(base_disk[3]) == preferred + profile.base_readiness
            && reinterpret_cast<std::uintptr_t>(package_disk[3]) == preferred + profile.package_readiness
            && matches_at(profile.map_table, expected_map) && matches_at(profile.package_readiness, readiness)
            && matches_at(0x1578c00, map_update) && matches_at(0x3b8f80, always_ready);
        auto legacy = profile;
        legacy.base_readiness = legacy.package_readiness = 0;
        ok = ok && !matches_stock_methods(logical_worker_methods(legacy, package_disk), profile.package, preferred)
            && check_dmm_reader(profile, preferred, stock_package, 0, mapped_image, context)
                == NasWaterReaderProgress::refused
            && profile.mount == ReaderMount::stock_only
            && allows_stock_publication(profile, preferred, stock_package, false)
            && !allows_stock_publication(profile, preferred, stock_package, true);
        // Even methods Pywel does not replace must still be stock-owned.
        for (std::size_t slot = 0; slot < stock_package.size(); ++slot) {
            auto foreign = stock_package;
            foreign[slot] = nullptr;
            ok = ok && !allows_stock_publication(profile, preferred, foreign, false);
        }
        const auto* old_fishing = nas_fishing_sites(AlmanacGameBuild::steam_26776744);
        ok = ok && old_fishing && !old_fishing->match(preferred, mapped_image, context);
        const auto changed_call = +[](void* view, std::uint64_t at,
            std::span<std::uint8_t> out) noexcept -> std::size_t {
            if (at < preferred
                || !copy_native(out.data(), static_cast<const std::uint8_t*>(view) + (at-preferred), out.size())) {
                return 0;
            }
            if (at == preferred+0x2bed9ae) out[1] ^= 1;
            return out.size();
        };
        ok = ok && !fishing->match(preferred, changed_call, context);
        if (ok) std::puts("2.06 stock angler callsites matched. Old and altered callsites refused.");
        const auto& curtain = nas_curtain_27031466_profile;
        ok = ok && matches_nas_curtain_prefab(preferred, mapped_image, context, curtain)
            && matches_nas_curtain_creation(preferred, mapped_image, context, curtain)
            && !matches_nas_curtain_prefab(preferred, mapped_image, context)
            && !matches_nas_curtain_creation(preferred, mapped_image, context);
        auto stale = curtain;
        stale.add_return = nas_curtain_26776744_profile.add_return;
        ok = ok && !matches_nas_curtain_creation(preferred, mapped_image, context, stale);
        if (ok) std::puts("2.06 prefab lifetime, stock Add, native Effect and emitter bindings matched the mapped image.");
    } else {
        ok = ok && matches_nas_water_resident_cover_route(preferred, mapped_image, context, build)
            && matches_nas_curtain_prefab(preferred, mapped_image, context)
            && matches_nas_curtain_creation(preferred, mapped_image, context);
    }
    UnmapViewOfFile(view);
    return ok;
}

std::array<std::uintptr_t, 12> wanted{};

void check_dmm_publication()
{
    using Progress = NasWaterReaderProgress;
    constexpr std::uintptr_t game_base = 0x140000000;
    constexpr std::uintptr_t dmm_base = 0x180000000;
    const auto& game = reader_26776744;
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
    const bool patch_206 = argc >= 2 && std::wstring_view(argv[1]) == L"--206";
    if (patch_206) {
        --argc;
        ++argv;
    }
    const auto& profile = patch_206 ? reader_27031466 : reader_26776744;
    if (argc < 6 || argc > 8) {
        return 2;
    }
    check_dmm_publication();
    need(tables_match(argv[1], profile), "exact non-executing native image tables");
    if (patch_206) std::puts("2.06 stock-only reader accepts native slots and rejects DMM and foreign methods.");
    const auto pami = read(argv[3]);
    const auto meshinfo = read(argv[4]);
    const auto prefab = read(argv[5]);
    const auto climate = argc >= 7 ? read(argv[6]) : std::vector<std::uint8_t>{};
    NasWaterResourcePayload waterfall;
    if (argc == 8) {
        waterfall.path = nas_waterfall_effect_path;
        waterfall.bytes = read(std::filesystem::path(argv[7]) / nas_waterfall_effect_path);
        need(!waterfall.bytes.empty(), "retained waterfall effect fixture");
    }
    static bool winter = false;
    const auto liquid = NasWaterResources::prepare(argv[2], pami, meshinfo, prefab, {}, nullptr,
        IceCover::open, argc == 8 ? &waterfall : nullptr);
    need(liquid && !liquid->resolve(nas_water_original_path) && !liquid->resolve(nas_waterfall_effect_path)
         && !liquid->startup_requests(), "Off on restart forwards the original river and waterfall paths");
    const auto catalog_fixture = NasWaterResources::prepare(argv[2], pami, meshinfo, prefab, climate,
        []() noexcept { return winter; }, IceCover::thick, argc == 8 ? &waterfall : nullptr);
    need(bool(catalog_fixture), "prepared exact catalog");
    need(!install_nas_water_reader(*catalog_fixture), "no installation in another executable");
    need(prepare_readers(*catalog_fixture, profile), "prepare actual immutable reader handles");
    auto& private_reader = readers.front();
    NativeText* private_filename = nullptr;
    const auto file_name = reinterpret_cast<decltype(&filename)>(private_reader.map.table[7]);
    const auto map_ready = reinterpret_cast<decltype(&ready)>(private_reader.map.table[8]);
    need(file_name(&private_reader.map, nullptr, &private_filename) && private_filename == &private_reader.map.name
        && map_ready(&private_reader.map), "private filename and map callbacks");
    if (patch_206) {
        const auto worker_is_ready = reinterpret_cast<decltype(&worker_ready)>(private_reader.worker.table[2]);
        const auto map_is_ready = reinterpret_cast<decltype(&ready)>(private_reader.map.table[9]);
        need(worker_is_ready(&private_reader.worker) && !worker_is_ready(nullptr)
            && map_is_ready(&private_reader.map), "2.06 private worker and map readiness");
    }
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

    if (patch_206) {
        slot_transaction.emplace(fixture_image, published_slots);
        installed.store(slot_transaction->install(), std::memory_order_release);
        need(nas_water_reader_prepared() && !published_climate_catalog() && !current_nas_water_resources()
            && advance_nas_water_reader() == NasWaterReaderProgress::refused,
            "stock slots must remain dormant until world callbacks are admitted");
        call(PywelNasWaterReaderSlot2, 1, 2, path, 4);
        need(restore_unpublished_nas_water_reader() && !nas_water_reader_prepared()
            && !slot_transaction->needs_restore() && !activate_nas_water_reader(),
            "failed world startup must restore the exact stock reader");
        std::puts("2.06 dormant stock reader forwarded before activation and restored after simulated world refusal.");
    }

    WindowsImageDispatchSlots transaction(fixture_image, published_slots);
    need(transaction.install() && transaction.needs_restore(), "nine-slot owner transaction");
    installed = true;
    need(activate_nas_water_reader(), "activate only after complete table install");
    need(!restore_unpublished_nas_water_reader(), "a published reader cannot use startup rollback");

    const auto forward_open = [&](std::string_view name, bool metadata = false) {
        const auto original = input;
        input = {name.data(), static_cast<std::uint32_t>(name.size())};
        if (metadata) {
            wanted = {1, path, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
            call(PywelNasWaterReaderSlot10, 1, path, 3, 4);
            call(PywelNasWaterReaderSlot11, 1, path, 3, 4);
        } else {
            wanted = {1, 2, path, 4, 5, 6, 7, 8, 9, 10, 11, 12};
            call(PywelNasWaterReaderSlot2, 1, 2, path, 4);
            call(PywelNasWaterReaderSlot13, 1, 2, path, 4);
        }
        input = original;
        wanted = {1, 2, path, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    };
    const auto shader_name = [](std::size_t i) {
        return std::string(nas_ice_shader_prefix) + std::string(nas_ice_shader_paths[i].suffix);
    };
    const auto sample_shader = shader_name(0);
    forward_open(sample_shader, true);
    forward_open("dlc/dlc_01/" + sample_shader);
    forward_open(sample_shader + ".bak");
    forward_open(std::string(nas_ice_shader_prefix) + "unknown.padxil");
    need(!catalog_fixture->resolve(sample_shader) && !catalog_fixture->ice_shader_opens(),
         "metadata, foreign and catalog-only requests do not count as shader opens");

    const auto owned_slot = published_slots.front().replacement;
    published_slots.front().replacement = reinterpret_cast<void*>(forward);
    forward_open(sample_shader);
    published_slots.front().replacement = owned_slot;
    need(!catalog_fixture->ice_shader_opens(), "a lost reader slot cannot observe a shader request");

    std::uint64_t seen_shaders = 0;
    unsigned retained_count = 0;
    for (std::size_t i = 0; i < nas_ice_shader_paths.size(); ++i) {
        auto name = shader_name(i);
        if (i == 0) {
            for (auto& c : name) {
                if (c == '/') c = '\\';
                else if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
            }
            name.insert(0, "\\");
        }
        forward_open(name);
        seen_shaders |= std::uint64_t{1} << i;
        retained_count += nas_ice_shader_paths[i].retained ? 1 : 0;
        need(catalog_fixture->ice_shader_opens() == seen_shaders,
             "exact stock Ice shader opens are observed by the owned reader and forwarded");
    }
    need(retained_count == 6, "exactly six Ice paths have a retained payload");
    std::puts("Ice shader replay observed and forwarded 64 exact opens with metadata and lost-owner refusal.");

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

    if (argc == 8) need(catalog_fixture->entries().size() == NasWaterResources::capacity,
                        "the waterfall effect handle is populated");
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

    if (argc == 8) {
        const auto flags = NasWaterResources::waterfall_effect | NasWaterResources::waterfall_file;
        need((catalog_fixture->startup_requests() & flags) == flags, "the authored effect reached the filename callback");
        std::puts("Verified stock release PAE request and physical filename through the compiled reader.");
    }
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
    std::puts("Verified the pinned native reader tables, catalog routes, Windows ABI, activation and slot rollback.");
}
