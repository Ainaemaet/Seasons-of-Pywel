#include "nas_water_startup_windows.hpp"

#include "nas_water_reader_windows.hpp"
#include "nas_water_resources_windows.hpp"
#include "climate_grid.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include "local_profile_windows.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <span>

#pragma comment(lib, "bcrypt.lib")

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace pywel {
namespace {

struct File {
    HANDLE handle;
    ~File()
    {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
    }
};

struct ArchiveHash {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    ~ArchiveHash()
    {
        if (algorithm) {
            BCryptCloseAlgorithmProvider(algorithm, 0);
        }
    }

    bool matches(std::span<std::uint8_t> bytes, std::string_view expected) const noexcept
    {
        std::array<std::uint8_t, 32> digest{};
        if (expected.size() != 2 * digest.size()
            || BCryptHash(algorithm, nullptr, 0, bytes.data(), static_cast<ULONG>(bytes.size()),
                          digest.data(), static_cast<ULONG>(digest.size())) < 0) {
            return false;
        }
        constexpr auto hex = "0123456789abcdef";
        for (std::size_t i = 0; i < digest.size(); ++i) {
            if (hex[digest[i] >> 4] != expected[2 * i] || hex[digest[i] & 15] != expected[2 * i + 1]) {
                return false;
            }
        }
        return true;
    }
};

struct ArchiveWindow {
    const wchar_t* relative_path;
    std::int64_t offset;
    DWORD size;
    std::string_view sha256;
};

struct ArchiveProfile {
    ArchiveWindow objects;
    ArchiveWindow levels;
    ArchiveWindow pami;
    ArchiveWindow meshinfo;
    ArchiveWindow prefab;
};

constexpr std::array archive_profiles{
    ArchiveProfile{  // Steam 26480954
        {L"0000\\0.pamt", 0, 5292535, "b8a286f9f8b0b59f42bb464159426feebfc351d321fd9ca8eace4dcd40637482"},
        {L"0015\\0.pamt", 0, 8764729, "b33189f66bb395b4ce634a0cc6380a7c24a7a27f9ecd9f126d83f542857830c1"},
        {L"0015\\2.paz", 525020224, 951, "3c3a8335089ea09bfd306496de80bdf7ffe1f485d9647b1060280e1223b213de"},
        {L"0015\\0.paz", 9277632, 3983, "af84c7d6ea3a8a4287e25d45c8068f31209ecc7fbaf8211a1553837d5dd65dd3"},
        {L"0000\\14.paz", 917114080, 1877, "67a9b6a7955e8d2c6c9969b79ac8d682d3ea15f661c47947debc4540ab2d95a8"},
    },
    ArchiveProfile{  // Steam 26636972
        {L"0000\\0.pamt", 0, 5295641, "e7ec57e388721b792fc3399c55cdddbd0ea3d962ae409dedc0fd0031151361d7"},
        {L"0015\\0.pamt", 0, 8767454, "3778bb208323d0f7f5639093c62183cecf11a44cb3f15d245fb3e698bb8d0a65"},
        {L"0015\\2.paz", 525019440, 951, "3c3a8335089ea09bfd306496de80bdf7ffe1f485d9647b1060280e1223b213de"},
        {L"0015\\0.paz", 9138320, 3983, "af84c7d6ea3a8a4287e25d45c8068f31209ecc7fbaf8211a1553837d5dd65dd3"},
        {L"0000\\14.paz", 917040368, 1836, "79d6fd4d5b255b8663c8e553af70970fd041e5218b602928eafc7ccbbfcc02aa"},
    },
    ArchiveProfile{  // Steam 26776744
        {L"0000\\0.pamt", 0, 5295641, "e7ec57e388721b792fc3399c55cdddbd0ea3d962ae409dedc0fd0031151361d7"},
        {L"0015\\0.pamt", 0, 8767454, "bf0893dcc7db21a024ee8eff947e3abb38e3d59e39f307ecf684cf859854b683"},
        {L"0015\\2.paz", 525019440, 951, "3c3a8335089ea09bfd306496de80bdf7ffe1f485d9647b1060280e1223b213de"},
        {L"0015\\0.paz", 9138320, 3983, "af84c7d6ea3a8a4287e25d45c8068f31209ecc7fbaf8211a1553837d5dd65dd3"},
        {L"0000\\14.paz", 917040368, 1836, "79d6fd4d5b255b8663c8e553af70970fd041e5218b602928eafc7ccbbfcc02aa"},
    },
};

constexpr std::string_view decoded_pami_sha =
    "39bad53e5d89c1787637ae474d908392d2d3dcec538dbe0154ec2d56e9e124f3";

std::optional<std::vector<std::uint8_t>> read_window(
    const std::filesystem::path& root, const ArchiveWindow& window, const ArchiveHash& hash)
{
    const auto path = root / window.relative_path;
    const File file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER size{}, offset{};
    offset.QuadPart = window.offset;
    const auto end = offset.QuadPart + window.size;
    if (file.handle == INVALID_HANDLE_VALUE || GetFileType(file.handle) != FILE_TYPE_DISK
        || !GetFileInformationByHandle(file.handle, &info)
        || (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
        || !GetFileSizeEx(file.handle, &size) || size.QuadPart < end
        || (window.offset == 0 && size.QuadPart != end)
        || !SetFilePointerEx(file.handle, offset, nullptr, FILE_BEGIN)) {
        return std::nullopt;
    }

    std::vector<std::uint8_t> bytes(window.size);
    DWORD copied = 0;
    if (!ReadFile(file.handle, bytes.data(), window.size, &copied, nullptr)
        || copied != window.size || !hash.matches(bytes, window.sha256)) {
        return std::nullopt;
    }
    return bytes;
}

// Check both the shipyard schedule and its separately indexed action categories.
// A changed source only disables this lookup.
NasShipyardArchive identify_nas_shipyard(const std::filesystem::path& root, const ArchiveHash& hash)
{
    constexpr ArchiveWindow windows[]{
        {L"0014/0.pamt", 0, 520474, "94f047ecafa2ad76686702bcd4bf6c91131914c890891ab7bdf4ef99ed184fcc"},
        {L"dlc/dlc_01/0014/0.pamt", 0, 27438, "e80e38dc02008cc72f2f432781e4fc08f3703a32e0edb912f64837c3e1be2ee3"},
        {L"0014/0.paz", 9353984, 503802, "a8782517cb2c21d4ef0895893093fd4364454cafdbb619964dcf18619a0ae940"},
        {L"0014/0.paz", 32483536, 5932, "ef684d963ce4d06d982d5dc4084238ff177a5116e144d0eb5efc9e80c9450848"},
        {L"0008/0.pamt", 0, 986802, "d98bb3e7d2280e9f9caaac32523b3019311fc2bf24ebd9cb901762ea1d07b989"},
        {L"dlc/dlc_01/0008/0.pamt", 0, 61731, "d59e26e00b892e969b2edcb0119a77083b64df7921df2b86ec3abf665252ba38"},
        {L"0008/0.paz", 211028160, 2819, "551ad95f2f1f2ad9b8564014ac4422221c2e65dedc6747ac146be8becdd76434"},
        {L"0008/0.paz", 211030992, 204, "6a038a9c9da6781353307787d4bd10abcd25f624a18916624b8d27421e26262a"},
        {L"dlc/dlc_01/0008/0.paz", 4783472, 4, "df3f619804a92fdb4057192dc43dd748ea778adc52bc498ce80524c014b81119"},
    };
    for (const auto& window : windows) {
        if (!read_window(root, window, hash)) return NasShipyardArchive::unavailable;
    }
    // The schedule and both package indexes already match. The optional
    // companion path additionally identifies which residents return to Nas.
    constexpr ArchiveWindow paths{L"0014/0.paz", 50346608, 7402,
        "65d46386f981643f63b67a0e202a0e0b69dc326c592653a195564a7e354824ce"};
    return read_window(root, paths, hash) ? NasShipyardArchive::build_26776744_with_paths
                                         : NasShipyardArchive::build_26776744;
}

struct EmbeddedAsset { WORD id; DWORD size; std::string_view sha256; };

std::vector<std::uint8_t> embedded_bytes(const EmbeddedAsset& asset, const ArchiveHash& hash)
{
    const auto module = reinterpret_cast<HMODULE>(&__ImageBase);
    const auto info = FindResourceW(module, MAKEINTRESOURCEW(asset.id), MAKEINTRESOURCEW(10));
    if (!info || SizeofResource(module, info) != asset.size) return {};
    const auto data = static_cast<const std::uint8_t*>(LockResource(LoadResource(module, info)));
    if (!data) return {};
    std::vector<std::uint8_t> bytes(data, data + asset.size);
    if (!hash.matches(bytes, asset.sha256)) return {};
    return bytes;
}

std::optional<SnowFootprintAssets> load_snow_footprints(const std::filesystem::path& root, const ArchiveHash& hash)
{
    constexpr std::array<EmbeddedAsset, 4> assets{{
        {325, 35394, "7ed228333f470999045489d02128dcb79e2248d25262eb6f1a8de42ea3e80598"},
        {326, 21997, "39be5d44a0d67780e1bfcc1db80596ca86441faf0d4458fc9c73aeabb063205a"},
        {327, 21963, "6e693b18fb821b4602fadd159fb389f890b03204f475d09809e89a6e5ce3834c"},
        {328, 21964, "1eea3e8bd934e1e890efaf0fbb26a6196c456a145f4cc7e3348f7d4f09b3afcb"},
    }};
    SnowFootprintAssets result;
    for (std::size_t i = 0; i < assets.size(); ++i) {
        result[i].bytes = embedded_bytes(assets[i], hash);
        if (result[i].bytes.empty()) return {};
        result[i].path = snow_footprint_paths[i];
    }
    constexpr ArchiveWindow windows[]{
        {L"0007/0.pamt", 0, 410085, "8fdc56fe1d695efccdafcd98805183325faaadf6879599cb7efe6711d953ad31"},
        {L"dlc/dlc_01/0007/0.pamt", 0, 33, "96b4b349172bb5ec6489c537191df16b49ecee826587d6f20e521ba6e183b653"},
        {L"0007/0.paz", 14434304, 11841, "db8d9f5e18bffe79004652830f060e385dcf2974ca74922863c6cde3f0fb0fea"},
        {L"0007/1.paz", 259698656, 9538, "f9353831295a903bacc110374aecad7824e9d3ef9beb503cbf26a8155ec3d792"},
        {L"0007/1.paz", 259708208, 9576, "2ef70f106800314d5db7e8779edaa51212a3401669395eb232b2f2f6238c76bd"},
        {L"0007/1.paz", 259717792, 9571, "e50157a28a7eebc174a7ac817404e02406b8b9adad145c66f4c7339b01c74435"},
    };
    for (const auto& window : windows)
        if (!read_window(root, window, hash)) return {};
    return result;
}

// Optional private resources for the one placed Nas curtain. The ordinary
// build can omit the complete group. Resolve the assets from this ASI itself.
std::optional<NasWaterfallAssets> load_nas_waterfall(
    const std::filesystem::path& root, const ArchiveHash& hash)
{
    constexpr std::array<EmbeddedAsset, 3> assets{{
        {321, 39165, "1f58021eb4f639e60fc2e3ab80cab624608b7430526d65b0ac42f9e30de6cf11"},
        {322, 6338, "8378a0591e0e89dce3cbefdb9f0b18ca6408a831d8d7bb040c5226d37c632a2b"},
        {323, 25202, "89368a75ea0e881bf4ab5b3d8e5d1abd626ae7eb8f4149403853a6c605691a2b"},
    }};
    NasWaterfallAssets result;
    for (std::size_t i = 0; i < assets.size(); ++i) {
        result[i].bytes = embedded_bytes(assets[i], hash);
        if (result[i].bytes.empty()) return std::nullopt;
        result[i].path = nas_waterfall_paths[i];
    }
    // The caller has qualified the base object and level indexes. Confirm the
    // stored level, shared FX inputs and the DLC indexes checked for overrides.
    constexpr ArchiveWindow windows[]{
        {L"0015/0.paz", 61425520, 10271, "64635c40d36bf197ed50313e80dff8ab5e91a7683aa16bc219b4f1fc8e7d12a3"},
        {L"0000/15.paz", 95623872, 2015, "d9980efb653e9f8ec82e37e4d1917933ea5e4c1883658263c864733faa6c1b37"},
        {L"0007/0.paz", 117117696, 21762, "451c25bd46fdacf62c3cf5b8c6050cecc8e3df3ab6b2f2a06c9406adb36a5dde"},
        {L"0007/0.pamt", 0, 410085, "8fdc56fe1d695efccdafcd98805183325faaadf6879599cb7efe6711d953ad31"},
        {L"dlc/dlc_01/0000/0.pamt", 0, 169323, "68f70035aba726b5903371d0e0f33db045a3c1beeb23c548266f4871724dc3bd"},
        {L"dlc/dlc_01/0007/0.pamt", 0, 33, "96b4b349172bb5ec6489c537191df16b49ecee826587d6f20e521ba6e183b653"},
        {L"dlc/dlc_01/0015/0.pamt", 0, 3130193, "78d341b033650fd89d9a91009018deb369d93e4c3db3d6fe105ca845ff1c89bc"},
    };
    for (const auto& window : windows) {
        if (!read_window(root, window, hash)) return std::nullopt;
    }
    return result;
}

std::vector<std::uint8_t> load_wardrobe(const std::filesystem::path& root, const ArchiveHash& hash)
{
    const auto module = reinterpret_cast<HMODULE>(&__ImageBase);
    const auto info = FindResourceW(module, MAKEINTRESOURCEW(324), MAKEINTRESOURCEW(10));
    if (!info || SizeofResource(module, info) != 2030852) return {};
    constexpr ArchiveWindow indexes[]{
        {L"0009/0.pamt", 0, 9189015, "addd4fea10a493ff826a257c039238174ffb42fa2f08e688972f89644cce04f4"},
        {L"dlc/dlc_01/0009/0.pamt", 0, 326883, "d37cf9b5f851df2f8c41d25296ab3c7785d61918b82ae7bd01d2bcf4e3d4aada"},
    };
    for (const auto& index : indexes)
        if (!read_window(root, index, hash)) return {};
    const auto* data = static_cast<const std::uint8_t*>(LockResource(LoadResource(module, info)));
    if (!data) return {};
    std::vector<std::uint8_t> bytes(data, data + SizeofResource(module, info));
    if (!hash.matches(bytes, "1d8541ebcc7a005b9daba95b24032b689bee6c5e6868f34556336743f8b8db1c")) return {};
    return bytes;
}

// The two climate DDS entries each contain one LZ4 block after the DDS header.
std::vector<std::uint8_t> load_climate_dds(const std::filesystem::path& root, const ArchiveHash& hash,
    const ArchiveWindow& data, std::size_t header, std::string_view decoded_sha)
{
    const auto block = read_window(root, data, hash);
    if (!block || block->size() <= header) return {};
    std::vector<std::uint8_t> dds(header + 4 * climate_texels);
    std::copy_n(block->begin(), header, dds.begin());
    std::fill(dds.begin() + 32, dds.begin() + 48, std::uint8_t{0});
    std::size_t from = header, written = header;
    const auto length = [&](unsigned nibble) {
        std::size_t count = nibble;
        if (nibble == 15) {
            unsigned more = 255;
            while (more == 255 && from < block->size()) {
                more = (*block)[from++];
                count += more;
            }
        }
        return count;
    };
    while (from < block->size()) {
        const auto token = (*block)[from++];
        const auto literals = length(token >> 4);
        if (literals > block->size() - from || literals > dds.size() - written) return {};
        std::copy_n(block->data() + from, literals, dds.data() + written);
        written += literals;
        from += literals;
        if (from == block->size()) break;
        if (block->size() - from < 2) return {};
        const std::size_t offset = (*block)[from] | ((*block)[from + 1] << 8);
        from += 2;
        const auto match = length(token & 15) + 4;
        if (!offset || offset > written - header || match > dds.size() - written) return {};
        for (std::size_t i = 0; i < match; ++i, ++written) dds[written] = dds[written - offset];
    }
    if (written != dds.size() || !hash.matches(dds, decoded_sha)) {
        return {};
    }
    return dds;
}

void load_field_climate(const std::filesystem::path& root, const ArchiveHash& hash, NasWaterArchiveInputs& inputs)
{
    const ArchiveWindow index{L"0002/0.pamt", 0, 7459, "f257bf586aaebaac1f0bf89818959c224218752779ae80d668e136a56c7c50a3"};
    if (!read_window(root, index, hash)) return;
    inputs.climate = load_climate_dds(root, hash, {L"0002/0.paz", 1716240, 708682,
        "5a2d6db70c72483ab0db2ffafdde437659238356aae3d814459c2fdb1af721d5"}, 128,
        "a58a5ecf8e2633eac561b8449a2913847d7ecb55fec0c087fd1ff161294ac707");
    const auto height = load_climate_dds(root, hash, {L"0002/0.paz", 2424928, 195194,
        "0312abd1900855597c6e4d18d4ab7e67b1b1d02de8ffa41d5f8dd9405e1356a4"}, 148,
        "0dc1a88c4625deb88dfa39f2db6b5c70615cb2b8f65485dea95b2925dc3400f1");
    if (height.empty()) return;
    inputs.elevations.resize(climate_texels);
    for (std::size_t z = 0; z < climate_side; ++z) {
        for (std::size_t x = 0; x < climate_side; ++x) {
            const auto offset = 148 + 4 * ((climate_side - 1 - z) * climate_side + x);
            const auto word = native_bytes::value_at<std::uint32_t>(height, offset);
            inputs.elevations[z * climate_side + x] = static_cast<std::uint16_t>(((word >> 20) & 1023u) * 5 / 2);
        }
    }
}

using ChaChaState = std::array<std::uint32_t, 16>;

void quarter_round(ChaChaState& state, std::size_t a, std::size_t b,
                   std::size_t c, std::size_t d) noexcept
{
    state[a] += state[b];
    state[d] = std::rotl(state[d] ^ state[a], 16);
    state[c] += state[d];
    state[b] = std::rotl(state[b] ^ state[c], 12);
    state[a] += state[b];
    state[d] = std::rotl(state[d] ^ state[a], 8);
    state[c] += state[d];
    state[b] = std::rotl(state[b] ^ state[c], 7);
}

void decode_nas_pami(std::span<std::uint8_t> bytes) noexcept
{
    static_assert(std::endian::native == std::endian::little);
    // The project-authored GameDecrypt recipe from commit 524e5cb.
    // 0x1842a156 is the retained filename hash for this one admitted PAMI.
    constexpr std::uint32_t seed = 0x1842a156;
    constexpr std::array<std::uint32_t, 8> deltas{
        0, 168430090, 202116108, 101058054, 235802126, 168430090, 101058054, 33686018,
    };
    ChaChaState state{
        1634760805, 857760878, 2036477234, 1797285236,
        0, 0, 0, 0, 0, 0, 0, 0, seed, seed, seed, seed,
    };
    for (std::size_t i = 0; i < deltas.size(); ++i) {
        state[4 + i] = (seed ^ 0x60616263u) ^ deltas[i];
    }
    while (!bytes.empty()) {
        auto work = state;
        for (int round = 0; round < 10; ++round) {
            quarter_round(work, 0, 4, 8, 12);
            quarter_round(work, 1, 5, 9, 13);
            quarter_round(work, 2, 6, 10, 14);
            quarter_round(work, 3, 7, 11, 15);
            quarter_round(work, 0, 5, 10, 15);
            quarter_round(work, 1, 6, 11, 12);
            quarter_round(work, 2, 7, 8, 13);
            quarter_round(work, 3, 4, 9, 14);
        }
        for (std::size_t i = 0; i < work.size(); ++i) {
            work[i] += state[i];
        }
        const auto stream = std::bit_cast<std::array<std::uint8_t, 64>>(work);
        const auto count = (std::min)(bytes.size(), stream.size());
        for (std::size_t i = 0; i < count; ++i) {
            bytes[i] ^= stream[i];
        }
        bytes = bytes.subspan(count);
        ++state[12];
    }
}

}  // namespace

std::optional<NasWaterArchiveInputs> load_nas_water_inputs(const std::filesystem::path& game_root)
{
    ArchiveHash hash;
    if (!game_root.is_absolute()
        || BCryptOpenAlgorithmProvider(&hash.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        return std::nullopt;
    }

    const auto profile = std::ranges::find_if(archive_profiles, [&](const ArchiveProfile& entry) {
        return read_window(game_root, entry.objects, hash) && read_window(game_root, entry.levels, hash);
    });
    if (profile == archive_profiles.end()) {
        return std::nullopt;
    }

    auto pami = read_window(game_root, profile->pami, hash);
    auto meshinfo = read_window(game_root, profile->meshinfo, hash);
    auto prefab = read_window(game_root, profile->prefab, hash);
    if (!pami || !meshinfo || !prefab) {
        return std::nullopt;
    }
    decode_nas_pami(*pami);
    if (!hash.matches(*pami, decoded_pami_sha)) {
        return std::nullopt;
    }
    NasWaterArchiveInputs inputs{std::move(*pami), std::move(*meshinfo), std::move(*prefab), {}, {}};
    if (profile == archive_profiles.end() - 1) {
        load_field_climate(game_root, hash, inputs);
        inputs.waterfall = load_nas_waterfall(game_root, hash);
        inputs.shipyard = identify_nas_shipyard(game_root, hash);
        inputs.wardrobe = load_wardrobe(game_root, hash);
        inputs.snow_footprints = load_snow_footprints(game_root, hash);
    }
    return inputs;
}

WardrobeExclusions load_wardrobe_exclusions(const std::filesystem::path& plugin_directory)
{
    WardrobeExclusions result;
    constexpr std::size_t limit = 65536;
    for (const auto* name : {L"Seasons/data/npcgarb.bad", L"PywelClimate.wardrobe.bad"}) {
        const auto file = read_local_profile_bytes<limit>(plugin_directory / name);
        if (file.status == LocalProfileFileStatus::loaded && file.size <= limit)
            merge_wardrobe_exclusions(file.view(), result);
    }
    return result;
}

std::string_view start_nas_water_reader(const std::filesystem::path& game_root, bool has_donor_queue,
                                        bool (*winter_for_texture)() noexcept, NasWaterStartupIce ice,
                                        WardrobeSeason wardrobe_season, NasWaterfallSelection waterfall_selection,
                                        NasRiverSelection river_selection) noexcept
{
    try {
        auto inputs = load_nas_water_inputs(game_root);
        if (!inputs) {
            return "local archives refused";
        }
        auto resources = NasWaterResources::prepare(game_root / L"PywelClimateRuntimeCache",
            inputs->pami, inputs->meshinfo, inputs->prefab, inputs->climate, winter_for_texture, ice,
            inputs->waterfall ? &*inputs->waterfall : nullptr, inputs->shipyard, inputs->wardrobe, wardrobe_season,
            waterfall_selection, wardrobe_season && !inputs->wardrobe.empty()
                ? load_wardrobe_exclusions(game_root / L"bin64") : WardrobeExclusions{},
            std::move(inputs->elevations), river_selection, inputs->snow_footprints ? &*inputs->snow_footprints : nullptr);
        if (!resources) {
            return "paired resource cache refused";
        }
        const auto dmm_path = game_root / L"bin64" / L"DmmRuntime.asi";
        const auto attributes = GetFileAttributesW(dmm_path.c_str());
        const auto file_error = attributes == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_SUCCESS;
        const bool dmm_expected = GetModuleHandleW(L"DmmRuntime.asi") || (file_error != ERROR_FILE_NOT_FOUND
            && file_error != ERROR_PATH_NOT_FOUND);
        if (!install_nas_water_reader(*resources, has_donor_queue && dmm_expected)) {
            return "native reader slots refused";
        }

        // Native worker handles borrow the catalog for the rest of the process.
        resources.release();
        if (activate_nas_water_reader()) {
            return "paired reader active";
        }
        if (nas_water_reader_prepared() && advance_nas_water_reader() == NasWaterReaderProgress::ready) {
            return "paired reader active";
        }
        return nas_water_reader_prepared() ? "paired reader waiting for DMM" : "reader forwarding only";
    } catch (...) {
        return "resource preparation failed";
    }
}

}  // namespace pywel
