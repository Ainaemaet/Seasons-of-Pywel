// CPU replay of the packaged outfit catalog and the existing file reader.
#include "nas_water_reader_windows.cpp"
#include "nas_water_startup_windows.hpp"

#include <bcrypt.h>
#include <cctype>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace pywel;

namespace {
std::optional<Season> selected;
std::uint64_t calendar_revision = 0;
std::optional<Season> season() noexcept { return selected; }
std::uint64_t revision() noexcept { return calendar_revision; }

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::string content_hash(const Map& map, BCRYPT_ALG_HANDLE algorithm) {
    std::ifstream in(map.asset->path, std::ios::binary);
    std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), {}};
    check(in.is_open() && !bytes.empty() && bytes.size() == map.asset->bytes, "loose garment extent");
    std::array<unsigned char, 32> hash{};
    check(BCryptHash(algorithm, nullptr, 0, bytes.data(), static_cast<ULONG>(bytes.size()),
                     hash.data(), static_cast<ULONG>(hash.size())) >= 0, "hash garment");
    constexpr char hex[] = "0123456789abcdef";
    std::string result;
    for (const auto byte : hash) { result += hex[byte >> 4]; result += hex[byte & 15]; }
    return result;
}
void ordinary() {}
void loose() {}
}

int wmain(int argc, wchar_t** argv) try {
    const bool patch_206 = argc >= 2 && std::wstring_view(argv[1]) == L"--206";
    if (patch_206) {
        --argc;
        ++argv;
    }
    if (argc != 4 && argc != 5) return 2;
    const auto exclusions = argc == 5 ? load_wardrobe_exclusions(argv[4]) : WardrobeExclusions{};
    const auto input = load_nas_water_inputs(argv[1]);
    check(input && input->waterfall && !input->wardrobe.empty(), "embedded and current wardrobe inputs");
    const auto catalog_fixture = NasWaterResources::prepare(argv[2], input->pami, input->meshinfo, input->prefab,
        input->climate, nullptr, IceCover::thick, &*input->waterfall,
        input->shipyard, input->wardrobe, {season, revision}, exclusions);
    check(catalog_fixture && catalog_fixture->reader_count() > catalog_fixture->entries().size(), "prepared wardrobe");
    check(prepare_readers(*catalog_fixture, patch_206 ? reader_27031466 : reader_26776744),
          "prepare wardrobe reader handles");
    previous.fill(reinterpret_cast<void*>(ordinary));
    base_methods.fill(reinterpret_cast<void*>(loose));
    // The compiled dispatch now requires all nine reader slots to stay owned.
    // These cells model the already installed private table for this CPU replay.
    std::array<void*, reader_slots.size()> fixture_slots{};
    for (std::size_t i = 0; i < fixture_slots.size(); ++i) {
        fixture_slots[i] = reinterpret_cast<void*>(loose);
        published_slots[i].address = reinterpret_cast<std::uintptr_t>(&fixture_slots[i]);
        published_slots[i].replacement = fixture_slots[i];
    }
    installed = true;
    check(activate_nas_water_reader(), "activate the owned fixture table");
    const auto open = [&](std::string_view path, void* method) {
        NativeText name{path.data(), static_cast<std::uint32_t>(path.size())};
        NativeText* ref = &name;
        std::uintptr_t args[]{1, 2, reinterpret_cast<std::uintptr_t>(&ref), 4};
        check(PywelNasWaterReaderDispatch(13, args) == method, "reader at shared catalog boundary");
        return args[0];
    };
    std::array<std::uintptr_t, 5> ice_handle{};
    ice_handle[4] = open(nas_water_original_path, reinterpret_cast<void*>(loose));
    std::array<std::uintptr_t, 5> curtain_handle{};
    curtain_handle[4] = open(nas_waterfall_effect_path, reinterpret_cast<void*>(loose));
    constexpr std::string_view player_appearance =
        "character/appearance/1_pc/1_phm/cd_phm_macduff/cd_phm_macduff_00000.app_xml";
    check(open(player_appearance, reinterpret_cast<void*>(ordinary)) == 1, "stock player appearance forwarding");
    std::ifstream manifest{std::filesystem::path(argv[3])};
    check(manifest.is_open(), "ZIP reference manifest");
    BCRYPT_ALG_HANDLE algorithm{};
    check(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0, "SHA256 provider");
    unsigned counts[4]{};
    unsigned forwarded = 0;
    bool observed_winter = false;
    constexpr auto observations = NasWaterResources::wardrobe_winter_request
        | NasWaterResources::wardrobe_summer_stock | NasWaterResources::wardrobe_filename;
    check(!(catalog_fixture->startup_requests() & observations), "unrelated player, river and curtain did not emit wardrobe observations");
    std::string row;
    while (std::getline(manifest, row)) {
        const auto first = row.find('|'), last = row.rfind('|');
        check(first != row.npos && last > first, "reference row");
        const auto path = row.substr(0, first), when = row.substr(first + 1, last - first - 1);
        auto requested = path;
        for (auto& c : requested) c = c == '/' ? '\\' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        requested.insert(requested.begin(), '\\');
        NativeText name{requested.c_str(), static_cast<std::uint32_t>(requested.size())};
        NativeText* reference = &name;
        const auto arg = reinterpret_cast<std::uintptr_t>(&reference);
        selected = when == "winter" ? Season::winter : when == "spring" ? Season::spring : Season::autumn;
        ++counts[static_cast<unsigned>(*selected)];
        std::uintptr_t args[]{1, 2, arg, 4};
        if (row.substr(last + 1) == "stock") {
            check(*selected == Season::winter && PywelNasWaterReaderDispatch(13, args)
                == reinterpret_cast<void*>(ordinary) && args[0] == 1 && !lookup(arg), "stock outfit must forward");
            ++forwarded;
            continue;
        }
        const bool trace_winter = *selected == Season::winter && !observed_winter;
        if (trace_winter) {
            const auto switch_to_summer = +[]() noexcept {
                if (selected != Season::summer) {
                    selected = Season::summer;
                    ++calendar_revision;
                }
                return true;
            };
            check(!catalog_fixture->resolve_index(path, NasWaterResources::Lookup::request, switch_to_summer)
                  && !(catalog_fixture->startup_requests() & NasWaterResources::wardrobe_winter_request),
                  "an admitted outfit open used stale Winter after a Summer commit");
            check(catalog_fixture->startup_requests() & NasWaterResources::wardrobe_summer_stock,
                  "the retry sampled the committed Summer profile");
            const auto switch_to_winter = +[]() noexcept {
                if (selected != Season::winter) {
                    selected = Season::winter;
                    ++calendar_revision;
                }
                return true;
            };
            const auto winter = catalog_fixture->resolve_index(path, NasWaterResources::Lookup::metadata, switch_to_winter);
            check(winter && content_hash(readers[*winter].map, algorithm) == row.substr(last + 1),
                  "the retry after a Winter commit returned the qualified Winter variant");
            const auto keep_saving = +[]() noexcept {
                ++calendar_revision;
                return true;
            };
            const auto revision_before_retries = calendar_revision;
            check(!catalog_fixture->resolve_index(path, NasWaterResources::Lookup::request, keep_saving)
                  && calendar_revision == revision_before_retries + 2
                  && !(catalog_fixture->startup_requests() & NasWaterResources::wardrobe_winter_request),
                  "an unstable calendar forwarded without recording a Winter open");
            auto* metadata = lookup(arg, NasWaterResources::Lookup::metadata);
            std::uint64_t length = 0;
            check(metadata && size_of(&metadata->map, nullptr, &length) && length
                  && !filename(&metadata->map, nullptr, nullptr), "valid wardrobe metadata");
            check(!catalog_fixture->resolve_index(path, NasWaterResources::Lookup::request, +[]() noexcept { return false; })
                  && !(catalog_fixture->startup_requests() & (NasWaterResources::wardrobe_winter_request
                                                               | NasWaterResources::wardrobe_filename)),
                  "metadata and refused admission cannot report a Winter open or filename");
        }
        check(PywelNasWaterReaderDispatch(13, args) == reinterpret_cast<void*>(loose), "seasonal request");
        auto* reader = lookup(arg);
        check(reader && args[0] == reinterpret_cast<std::uintptr_t>(&reader->worker), "seasonal reader identity");
        check(content_hash(reader->map, algorithm) == row.substr(last + 1), "retained XML bytes");
        if (trace_winter) {
            check((catalog_fixture->startup_requests() & NasWaterResources::wardrobe_winter_request)
                  && !(catalog_fixture->startup_requests() & NasWaterResources::wardrobe_filename),
                  "eligible Winter request reports before a successful filename lookup");
            NativeText* path_result = nullptr;
            check(filename(&reader->map, nullptr, &path_result) && path_result == &reader->map.name
                  && (catalog_fixture->startup_requests() & NasWaterResources::wardrobe_filename),
                  "exact wardrobe reader returns the private appearance filename");
            observed_winter = true;
        }
        std::array<std::uintptr_t, 5> handle{};
        handle[4] = args[0];
        for (const auto fallback : {std::optional{Season::summer}, std::optional<Season>{}}) {
            selected = fallback;
            args[0] = 1;
            check(PywelNasWaterReaderDispatch(13, args) == reinterpret_cast<void*>(ordinary) && args[0] == 1,
                  "new warm or unknown request must go to game");
            if (fallback == Season::summer)
                check(catalog_fixture->startup_requests() & NasWaterResources::wardrobe_summer_stock,
                      "known Summer request records forwarding to stock");
            check(owner(reinterpret_cast<std::uintptr_t>(handle.data())) == &reader->worker, "outstanding cold read");
            check(owner(reinterpret_cast<std::uintptr_t>(ice_handle.data()))
                  == reinterpret_cast<Worker*>(ice_handle[4]), "outstanding river read");
            check(owner(reinterpret_cast<std::uintptr_t>(curtain_handle.data()))
                  == reinterpret_cast<Worker*>(curtain_handle[4]), "outstanding curtain read");
        }
        ++handle[4];
        check(!owner(reinterpret_cast<std::uintptr_t>(handle.data())), "interior pointer is not an owned worker");
    }
    check(counts[0] == 1091 && counts[1] == 0 && counts[2] == 1091 && counts[3] == 1347, "all qualified assignments");
    check(catalog_fixture->resolve(nas_water_original_path) != nullptr, "Thick Nas surface");
    BCryptCloseAlgorithmProvider(algorithm, 0);
    check(observed_winter, "fixture needs one qualified Winter outfit");
    std::cout << "Outfit lookup reselected after a calendar commit and forwarded after two changing samples.\n";
    std::cout << "Wardrobe observations distinguish qualified Winter request, filename and Summer stock forwarding.\n";
    std::cout << (counts[0] + counts[2] + counts[3] - forwarded)
              << " native wardrobe requests matched independent ZIP hashes; " << forwarded
              << (argc == 5 || !forwarded ? " excluded Winter assignments forwarded"
                                          : " unavailable Winter variants fell back to stock")
              << "; Summer/unknown forwarded; outstanding cold handles retained.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
