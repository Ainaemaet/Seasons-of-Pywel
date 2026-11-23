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
std::optional<Season> season() noexcept { return selected; }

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

int wmain(int argc, wchar_t** argv) {
    if (argc != 4 && argc != 5) return 2;
    const auto exclusions = argc == 5 ? load_wardrobe_exclusions(argv[4]) : WardrobeExclusions{};
    const auto input = load_nas_water_inputs(argv[1]);
    check(input && !input->wardrobe.empty(), "embedded and current wardrobe inputs");
    const auto catalog_fixture = NasWaterResources::prepare(argv[2], input->pami, input->meshinfo, input->prefab,
        input->climate, nullptr, IceCover::thick, nullptr, input->shipyard, input->wardrobe, season, nullptr, exclusions);
    check(catalog_fixture && catalog_fixture->reader_count() > catalog_fixture->entries().size(), "prepared wardrobe");
    check(prepare_readers(*catalog_fixture), "prepare wardrobe reader handles");
    previous.fill(reinterpret_cast<void*>(ordinary));
    base_methods.fill(reinterpret_cast<void*>(loose));
    active.store(true, std::memory_order_release);
    std::ifstream manifest{std::filesystem::path(argv[3])};
    check(manifest.is_open(), "ZIP reference manifest");
    BCRYPT_ALG_HANDLE algorithm{};
    check(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0, "SHA256 provider");
    unsigned counts[4]{};
    unsigned forwarded = 0;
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
                == reinterpret_cast<void*>(ordinary) && args[0] == 1 && !lookup(arg), "excluded donor must forward");
            ++forwarded;
            continue;
        }
        check(PywelNasWaterReaderDispatch(13, args) == reinterpret_cast<void*>(loose), "seasonal request");
        auto* reader = lookup(arg);
        check(reader && args[0] == reinterpret_cast<std::uintptr_t>(&reader->worker), "seasonal reader identity");
        check(content_hash(reader->map, algorithm) == row.substr(last + 1), "retained XML bytes");
        std::array<std::uintptr_t, 5> handle{};
        handle[4] = args[0];
        for (const auto fallback : {std::optional{Season::summer}, std::optional<Season>{}}) {
            selected = fallback;
            args[0] = 1;
            check(PywelNasWaterReaderDispatch(13, args) == reinterpret_cast<void*>(ordinary) && args[0] == 1,
                  "new warm or unknown request must go to game");
            check(owner(reinterpret_cast<std::uintptr_t>(handle.data())) == &reader->worker, "outstanding cold read");
        }
        ++handle[4];
        check(!owner(reinterpret_cast<std::uintptr_t>(handle.data())), "interior pointer is not an owned worker");
    }
    BCryptCloseAlgorithmProvider(algorithm, 0);
    check(counts[0] == 1062 && counts[1] == 0 && counts[2] == 1062 && counts[3] == 1347, "all qualified assignments");
    check(catalog_fixture->resolve(nas_water_original_path) != nullptr, "Thick Nas surface");
    std::cout << (counts[0] + counts[2] + counts[3] - forwarded)
              << " native wardrobe requests matched independent ZIP hashes; " << forwarded
              << " excluded Winter assignments forwarded; Summer/unknown forwarded; outstanding cold handles retained.\n";
}
