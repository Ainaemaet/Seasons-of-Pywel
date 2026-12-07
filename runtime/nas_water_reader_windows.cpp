#include "nas_water_reader_windows.hpp"

#include "image_dispatch_slots_windows.hpp"
#include "nas_water_resources_windows.hpp"
#include "native_bytes.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <optional>
#include <vector>

#pragma comment(lib, "advapi32.lib")

extern "C" {
void PywelNasWaterReaderSlot2();
void PywelNasWaterReaderSlot3();
void PywelNasWaterReaderSlot4();
void PywelNasWaterReaderSlot5();
void PywelNasWaterReaderSlot6();
void PywelNasWaterReaderSlot10();
void PywelNasWaterReaderSlot11();
void PywelNasWaterReaderSlot12();
void PywelNasWaterReaderSlot13();
}

namespace pywel {
namespace {

// Project-authored Build 198/199 reader contract for the exact 2.04.08 image.
constexpr std::uintptr_t base_table_rva = 0x5abb968;
constexpr std::uintptr_t package_table_rva = 0x5abb750;
constexpr std::uintptr_t map_table_rva = 0x5aabd88;
constexpr std::array<std::uintptr_t, 14> base_rvas{
    0x15883b0, 0x4baaebe, 0x1588c10, 0x1588f00, 0x1588f30, 0x1588f70, 0x1588fd0,
    0x1589070, 0x1589050, 0x3a3730, 0x1589090, 0x15890a0, 0x15884a0, 0x1588720,
};
constexpr std::array<std::uintptr_t, 14> package_rvas{
    0x1589b40, 0x1589be0, 0x1589f30, 0x158a2d0, 0x158a6d0, 0x158a790, 0x1589cd0,
    0x1589070, 0x1589050, 0x1589ce0, 0x1589cf0, 0x15890a0, 0x158a2e0, 0x158a8f0,
};
constexpr std::array<std::size_t, 9> reader_slots{2, 3, 4, 5, 6, 10, 11, 12, 13};
constexpr std::array<std::uintptr_t, 9> dmm_rvas{
    0x6e80, 0x1140, 0x1220, 0x1300, 0x13e0, 0x6e30, 0x6f40, 0x14c0, 0x6d90,
};
constexpr char game_digest[] = "c94ad6c3ea54970a6d2da7a2719753210a7728a91698ed3405dd9125470ed98f";
constexpr char dmm_digest[] = "e937b39c8ba35584e238df10ab55b26038be1a3eec434cb3c492258570edfcce";

enum class ReaderMount { optional_dmm, paired_dmm, stock_only };

using ReaderMethods = std::array<void*, 14>;
// Native tables contain a complete-object locator before the first method.
using NativeWorkerTable = std::array<void*, 16>;

struct ReaderGameProfile {
    const char* digest;
    std::uintptr_t base_table;
    std::uintptr_t package_table;
    std::uintptr_t map_table;
    std::array<std::uintptr_t, 14> base;
    std::array<std::uintptr_t, 14> package;
    std::uintptr_t base_readiness = 0;
    std::uintptr_t package_readiness = 0;
    ReaderMount mount = ReaderMount::optional_dmm;

    constexpr bool extended_tables() const noexcept { return base_readiness != 0; }
    constexpr std::size_t physical_worker_slot(std::size_t logical) const noexcept
    {
        return logical + (extended_tables() && logical >= 2 ? 1u : 0u);
    }
    constexpr std::size_t worker_table_bytes() const noexcept
    {
        return (ReaderMethods{}.size() + 1u + (extended_tables() ? 1u : 0u)) * sizeof(void*);
    }
    constexpr std::size_t map_table_bytes() const noexcept
    {
        return (extended_tables() ? 13u : 12u) * sizeof(void*);
    }
};

constexpr ReaderGameProfile reader_26776744{
    "dfcf5c507d09aa0e09cf9766db866fd1e7cf513b9dd7fdc72a8f121ba2d9a9d5",
    0x5b3b350, 0x5b3b0e8, 0x5b2b700,
    {0x15ca420, 0x4c2ba9e, 0x15cac80, 0x15caf70, 0x15cafa0, 0x15cafe0, 0x15cb040,
     0x15cb0e0, 0x15cb0c0, 0x3a7190, 0x15cb100, 0x15cb110, 0x15ca510, 0x15ca790},
    {0x15cbbb0, 0x15cbc50, 0x15cbfe0, 0x15cc380, 0x15cc780, 0x15cc840, 0x15cbd40,
     0x15cb0e0, 0x15cb0c0, 0x15cbd50, 0x15cbd60, 0x15cb110, 0x15cc390, 0x15cc9a0},
    0, 0, ReaderMount::paired_dmm,
};

// Steam 2.06 can use the original reader directly. A DMM installation needs
// its own method and fallback witnesses before these slots can be shared.
constexpr ReaderGameProfile reader_27031466{
    "08d72c2b1a7c938c50ff17b328b7f6719ccf84cefd58c67ae8d0e68676a4f954",
    0x5ccaa10, 0x5cca6e8, 0x5cbadd0,
    {0x1652660, 0x4d9a79e, 0x1652ec0, 0x16531b0, 0x16531e0, 0x1653220, 0x1653280, 0x1653320, 0x1653300, 0x3b26f0, 0x1653340, 0x1653350, 0x1652750, 0x16529d0},
    {0x1653df0, 0x1653e90, 0x1654230, 0x16545d0, 0x16549d0, 0x1654a90, 0x1653f90, 0x1653320, 0x1653300, 0x1653fa0, 0x1653fb0, 0x1653350, 0x16545e0, 0x1654bf0},
    0x4d9a79e, 0x1653f80, ReaderMount::stock_only,
};

constexpr std::array reader_game_profiles{
    ReaderGameProfile{game_digest, base_table_rva, package_table_rva, map_table_rva, base_rvas, package_rvas},
    reader_26776744,
    reader_27031466,
};

struct ReaderDmmProfile {
    const char* digest;
    std::array<std::uintptr_t, reader_slots.size()> methods;
    std::array<std::uintptr_t, reader_slots.size()> saved_methods{};
};

constexpr std::array reader_dmm_profiles{
    ReaderDmmProfile{dmm_digest, dmm_rvas},
    ReaderDmmProfile{
        "ec0929a7d4697249020ae09704fb96aebdce4db4b201049598045224ec4261af",
        {0x9970, 0x1540, 0x1620, 0x1700, 0x17e0, 0x9920, 0x9a30, 0x18c0, 0x9880},
        {0x52620, 0x52668, 0x52670, 0x52678, 0x52680, 0x52630, 0x52638, 0x526b0, 0x52640},
    },
};

struct LastError {
    DWORD value = GetLastError();
    ~LastError() { SetLastError(value); }
};

struct NativeText {
    const char* data = nullptr;
    std::uint32_t length = 0;
    std::uint32_t capacity = UINT32_MAX;
    std::int32_t references = INT32_MIN;
    std::uint32_t reserved = 0;
};
static_assert(sizeof(NativeText) == 24 && offsetof(NativeText, references) == 16);

struct Map;
struct Worker {
    void** table = nullptr;
    std::uint64_t reserved = 0;
    std::uint32_t priority = 0x10000000;
    std::array<std::uint8_t, 4> flags{1, 0, 1, 0};
    Map* map = nullptr;
};
static_assert(offsetof(Worker, map) == 0x18);

struct Map {
    void** table = nullptr;
    const NasWaterResolvedResource* asset = nullptr;
    NativeText name;
    NativeText* name_ref = nullptr;
};

struct Reader {
    Worker worker;
    Map map;
};

ReaderMethods previous{}, base_methods{};
NativeWorkerTable worker_table{};
std::array<void*, 13> map_table{};
std::vector<Reader> readers;
const NasWaterResources* catalog = nullptr;
constinit std::atomic_flag attempted{};
constinit std::atomic<bool> active{false};
constinit std::atomic<bool> installed{false};
const ReaderGameProfile* waiting_game = nullptr;
std::uintptr_t game_image = 0;
std::optional<WindowsImageDispatchSlots> slot_transaction;
std::array<WindowsImageDispatchEntry, reader_slots.size()> published_slots{};

bool copy_native(void* to, const void* from, std::size_t bytes) noexcept
{
    __try {
        if (!from) {
            return false;
        }
        std::memcpy(to, from, bytes);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

ReaderMethods logical_worker_methods(const ReaderGameProfile& game, const NativeWorkerTable& table) noexcept
{
    ReaderMethods methods{};
    for (std::size_t slot = 0; slot < methods.size(); ++slot) {
        methods[slot] = table[game.physical_worker_slot(slot) + 1];
    }
    return methods;
}

bool matches_stock_methods(const ReaderMethods& methods, const std::array<std::uintptr_t, 14>& expected,
                           std::uintptr_t image) noexcept
{
    for (std::size_t slot = 0; slot < methods.size(); ++slot) {
        if (reinterpret_cast<std::uintptr_t>(methods[slot]) != image + expected[slot]) return false;
    }
    return true;
}

bool allows_stock_publication(const ReaderGameProfile& game, std::uintptr_t image,
    const ReaderMethods& methods, bool dmm_present) noexcept
{
    return !dmm_present && matches_stock_methods(methods, game.package, image);
}

bool copy_package_methods(const ReaderGameProfile& game, std::uintptr_t image, ReaderMethods& methods) noexcept
{
    NativeWorkerTable table{};
    if (!copy_native(table.data(), reinterpret_cast<const void*>(image + game.package_table - sizeof(void*)),
                     game.worker_table_bytes())
        || (game.extended_tables() && reinterpret_cast<std::uintptr_t>(table[3]) != image + game.package_readiness)) {
        return false;
    }
    methods = logical_worker_methods(game, table);
    return true;
}

bool matches_module(HMODULE module, const char* expected)
{
    std::array<wchar_t, 32768> path;
    const auto length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!module || length == 0 || length >= path.size()) {
        return false;
    }
    const auto file = CreateFileW(path.data(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    HCRYPTPROV provider = 0;
    HCRYPTHASH hash = 0;
    bool ok = CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)
        && CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash);
    std::array<BYTE, 65536> buffer;
    while (ok) {
        DWORD got = 0;
        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &got, nullptr)) {
            ok = false;
            break;
        }
        if (got == 0) {
            break;
        }
        ok = CryptHashData(hash, buffer.data(), got, 0) != FALSE;
    }
    std::array<BYTE, 32> digest;
    auto size = static_cast<DWORD>(digest.size());
    ok = ok && CryptGetHashParam(hash, HP_HASHVAL, digest.data(), &size, 0) && size == digest.size();
    constexpr auto hex = "0123456789abcdef";
    for (std::size_t i = 0; ok && i < digest.size(); ++i) {
        ok = hex[digest[i] >> 4] == expected[i * 2] && hex[digest[i] & 15] == expected[i * 2 + 1];
    }
    if (hash) {
        CryptDestroyHash(hash);
    }
    if (provider) {
        CryptReleaseContext(provider, 0);
    }
    CloseHandle(file);
    return ok;
}

void* no_destroy(void* self, unsigned) { return self; }
void no_operation(void*) {}
bool exists(Map*, const void*) { return true; }
bool ready(Map*) { return true; }
bool worker_ready(Worker* worker) { return worker && worker->map && ready(worker->map); }

bool size_of(Map* map, const void*, std::uint64_t* out)
{
    if (out) {
        *out = map->asset->bytes;
    }
    return true;
}

// The qualified loose-file reader has no native file-open identifier.
bool no_identifier(Map*, const void*, std::uint64_t* out)
{
    if (out) {
        *out = UINT64_MAX;
    }
    return false;
}

bool filename(Map* map, const void*, NativeText** out)
{
    if (!out) {
        return false;
    }
    *out = &map->name;
    if (catalog) catalog->filename_requested(map->asset);
    return true;
}

bool prepare_readers(const NasWaterResources& resources, const ReaderGameProfile& game) noexcept
{
    if (active.load(std::memory_order_acquire)) return false;
    try {
        readers.resize(resources.reader_count());
    } catch (...) {
        return false;
    }
    worker_table[1] = reinterpret_cast<void*>(no_destroy);
    worker_table[2] = reinterpret_cast<void*>(no_operation);
    std::fill(map_table.begin() + 1, map_table.end(), reinterpret_cast<void*>(no_operation));
    map_table[1] = reinterpret_cast<void*>(no_destroy);
    map_table[5] = reinterpret_cast<void*>(exists);
    map_table[6] = reinterpret_cast<void*>(size_of);
    map_table[7] = reinterpret_cast<void*>(no_identifier);
    map_table[8] = reinterpret_cast<void*>(filename);
    map_table[9] = reinterpret_cast<void*>(ready);

    if (game.extended_tables()) {
        worker_table[3] = reinterpret_cast<void*>(worker_ready);
        // The added map operation runs the two trailing map operations, which
        // are no-ops for a private loose file, and returns true. Readiness is
        // the next slot. The indices here include the RTTI locator.
        map_table[10] = reinterpret_cast<void*>(ready);
    }

    for (std::size_t i = 0; i < readers.size(); ++i) {
        const auto& asset = resources.reader_resource(i);
        auto& reader = readers[i];
        if (asset.path.empty() || asset.path.size() > 32767 || (!asset.native_alias && !asset.bytes)) {
            return false;
        }
        reader.map.table = map_table.data() + 1;
        reader.map.asset = &asset;
        reader.map.name = {asset.path.c_str(), static_cast<std::uint32_t>(asset.path.size())};
        reader.map.name_ref = &reader.map.name;
        reader.worker.table = worker_table.data() + 1;
        reader.worker.map = &reader.map;
    }
    catalog = &resources;
    return true;
}

Reader* lookup(std::uintptr_t argument, NasWaterResources::Lookup purpose = NasWaterResources::Lookup::request,
               NasWaterResources::LookupAdmission admitted = nullptr) noexcept
{
    const NativeText* reference = nullptr;
    NativeText text;
    std::array<char, 1024> name;
    if (!copy_native(&reference, reinterpret_cast<const void*>(argument), sizeof(reference))
        || !copy_native(&text, reference, sizeof(text)) || !text.length || text.length >= name.size()
        || !copy_native(name.data(), text.data, std::size_t(text.length) + 1) || name[text.length]) {
        return nullptr;
    }
    const auto index = catalog->resolve_index({name.data(), text.length}, purpose, admitted);
    return index ? &readers[*index] : nullptr;
}

Worker* owner(std::uintptr_t handle) noexcept
{
    constexpr std::uintptr_t owner_offset = 0x20;
    const Worker* pointer = nullptr;
    if (!handle || handle > UINTPTR_MAX - owner_offset
        || !copy_native(&pointer, reinterpret_cast<const void*>(handle + owner_offset), sizeof(pointer))) {
        return nullptr;
    }
    static_assert(offsetof(Reader, worker) == 0);
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    const auto base = reinterpret_cast<std::uintptr_t>(readers.data());
    if (address < base) return nullptr;
    const auto delta = address - base;
    const auto index = delta / sizeof(Reader);
    if (index >= readers.size() || delta % sizeof(Reader)) return nullptr;
    return &readers[index].worker;
}

bool publish_reader(const ReaderGameProfile& game, std::uintptr_t base,
                    const ReaderMethods& methods, std::uintptr_t required_dmm = 0)
{
    if (game.mount == ReaderMount::stock_only
        && !allows_stock_publication(game, base, methods, required_dmm || GetModuleHandleW(L"DmmRuntime.asi"))) {
        return false;
    }
    const std::array<void*, reader_slots.size()> hooks{
        reinterpret_cast<void*>(PywelNasWaterReaderSlot2), reinterpret_cast<void*>(PywelNasWaterReaderSlot3),
        reinterpret_cast<void*>(PywelNasWaterReaderSlot4), reinterpret_cast<void*>(PywelNasWaterReaderSlot5),
        reinterpret_cast<void*>(PywelNasWaterReaderSlot6), reinterpret_cast<void*>(PywelNasWaterReaderSlot10),
        reinterpret_cast<void*>(PywelNasWaterReaderSlot11), reinterpret_cast<void*>(PywelNasWaterReaderSlot12),
        reinterpret_cast<void*>(PywelNasWaterReaderSlot13),
    };
    std::uintptr_t dmm_base = 0;
    const ReaderDmmProfile* dmm_profile = nullptr;
    for (std::size_t i = 0; i < reader_slots.size(); ++i) {
        const auto slot = reader_slots[i];
        const auto method = reinterpret_cast<std::uintptr_t>(methods[slot]);
        auto owner_image = base;
        if (required_dmm) {
            owner_image = required_dmm;
        } else if (method != base + game.package[slot]) {
            if (!dmm_base) {
                const auto dmm = GetModuleHandleW(L"DmmRuntime.asi");
                if (!dmm) {
                    return false;
                }
                const auto found = std::ranges::find_if(reader_dmm_profiles, [dmm](const auto& candidate) {
                    return matches_module(dmm, candidate.digest);
                });
                if (found == reader_dmm_profiles.end()) {
                    return false;
                }
                dmm_profile = &*found;
                dmm_base = reinterpret_cast<std::uintptr_t>(dmm);
            }
            if (method != dmm_base + dmm_profile->methods[i]) {
                return false;
            }
            owner_image = dmm_base;
        }
        published_slots[i] = {base + game.package_table + game.physical_worker_slot(slot) * sizeof(void*),
                              methods[slot], hooks[i], owner_image};
    }

    previous = methods;
    slot_transaction.emplace(base, published_slots);
    const bool published = slot_transaction->install();
    installed.store(published, std::memory_order_release);
    return published;
}

bool owns_reader_slots() noexcept
{
    for (const auto& slot : published_slots) {
        void* method = nullptr;
        if (!copy_native(&method, reinterpret_cast<const void*>(slot.address), sizeof(method))
            || method != slot.replacement) {
            return false;
        }
    }
    return true;
}

NasWaterReaderProgress check_dmm_reader(const ReaderGameProfile& game, std::uintptr_t base,
    const ReaderMethods& methods, std::uintptr_t dmm_base, NativeRangeReader read, void* context) noexcept
{
    using Progress = NasWaterReaderProgress;
    if (game.mount != ReaderMount::paired_dmm) return Progress::refused;
    const auto& dmm = reader_dmm_profiles.back();
    bool incomplete = false;
    for (std::size_t i = 0; i < reader_slots.size(); ++i) {
        const auto slot = reader_slots[i];
        const auto method = reinterpret_cast<std::uintptr_t>(methods[slot]);
        if (method == base + game.package[slot]) {
            incomplete = true;
        } else if (!dmm_base || method != dmm_base + dmm.methods[i]) {
            return Progress::refused;
        }
    }
    if (incomplete) {
        return Progress::waiting_for_dmm;
    }
    // DMM saves the prior methods before publishing its replacements. Check that
    // its fallback is game-owned, so a call through DMM cannot return to our hook.
    for (std::size_t i = 0; i < reader_slots.size(); ++i) {
        std::array<std::uint8_t, sizeof(std::uintptr_t)> bytes{};
        if (read(context, dmm_base + dmm.saved_methods[i], bytes) != bytes.size()
            || native_bytes::value_at<std::uintptr_t>(bytes, 0) != base + game.package[reader_slots[i]]) {
            return Progress::refused;
        }
    }
    return Progress::ready;
}

}  // namespace

bool install_nas_water_reader(const NasWaterResources& resources, NasWaterDmm dmm)
{
    const LastError preserve;
    if (attempted.test_and_set(std::memory_order_acq_rel)) {
        return false;
    }
    const auto game = GetModuleHandleW(nullptr);
    const auto base = reinterpret_cast<std::uintptr_t>(game);
    const auto profile = std::ranges::find_if(reader_game_profiles, [game](const auto& candidate) {
        return matches_module(game, candidate.digest);
    });
    if (profile == reader_game_profiles.end()
        || (profile->mount == ReaderMount::stock_only && dmm != NasWaterDmm::absent)
        || !copy_native(worker_table.data(), reinterpret_cast<const void*>(base + profile->base_table - sizeof(void*)),
                        profile->worker_table_bytes())
        || (profile->extended_tables() && reinterpret_cast<std::uintptr_t>(worker_table[3]) != base + profile->base_readiness)) {
        return false;
    }
    base_methods = logical_worker_methods(*profile, worker_table);
    // Preserve the exact map's RTTI. prepare_readers supplies its methods.
    if (!matches_stock_methods(base_methods, profile->base, base)
        || !copy_native(map_table.data(), reinterpret_cast<const void*>(base + profile->map_table - sizeof(void*)),
                        profile->map_table_bytes())
        || !prepare_readers(resources, *profile)) {
        return false;
    }
    if (dmm == NasWaterDmm::wait_for_publication && profile->mount == ReaderMount::paired_dmm) {
        game_image = base;
        waiting_game = &*profile;
        return true;
    }
    ReaderMethods methods{};
    return copy_package_methods(*profile, base, methods) && publish_reader(*profile, base, methods);
}

bool activate_nas_water_reader() noexcept
{
    const LastError preserve;
    if (!installed.load(std::memory_order_acquire) || !owns_reader_slots()) {
        return false;
    }
    active.store(true, std::memory_order_release);
    return true;
}

bool restore_unpublished_nas_water_reader() noexcept
{
    const LastError preserve;
    if (!slot_transaction || active.load(std::memory_order_acquire)) return false;
    installed.store(false, std::memory_order_release);
    return slot_transaction->restore();
}

bool nas_water_reader_prepared() noexcept
{
    return waiting_game || installed.load(std::memory_order_acquire);
}

NasWaterReaderProgress advance_nas_water_reader() noexcept
{
    const LastError preserve;
    using Progress = NasWaterReaderProgress;
    if (!waiting_game) {
        if (!active.load(std::memory_order_acquire)) {
            return Progress::refused;
        }
        return owns_reader_slots() ? Progress::ready : Progress::lost;
    }
    const auto& game = *waiting_game;
    const auto table = reinterpret_cast<const void*>(game_image + game.package_table);
    ReaderMethods methods{};
    const bool copied = copy_package_methods(game, game_image, methods);
    const auto dmm = GetModuleHandleW(L"DmmRuntime.asi");
    const auto dmm_base = reinterpret_cast<std::uintptr_t>(dmm);
    const auto read = [](void*, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept -> std::size_t {
        return copy_native(bytes.data(), reinterpret_cast<const void*>(address), bytes.size()) ? bytes.size() : 0;
    };
    const auto progress = copied
        ? check_dmm_reader(game, game_image, methods, dmm_base, read, nullptr) : Progress::refused;
    if (progress == Progress::waiting_for_dmm) {
        return progress;
    }
    if (progress == Progress::ready) {
        // The last callback can be visible before DMM restores page protection.
        MEMORY_BASIC_INFORMATION page{};
        if (VirtualQuery(table, &page, sizeof(page)) == sizeof(page) && page.Protect == PAGE_READWRITE
            && page.AllocationBase == reinterpret_cast<const void*>(game_image)) {
            return Progress::waiting_for_dmm;
        }
    }
    waiting_game = nullptr;
    HMODULE pinned = nullptr;
    if (progress == Progress::ready && matches_module(dmm, reader_dmm_profiles.back().digest)
        && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                             reinterpret_cast<LPCWSTR>(dmm_base), &pinned) && pinned == dmm
        && publish_reader(game, game_image, methods, dmm_base) && activate_nas_water_reader()) {
        return Progress::ready;
    }
    return Progress::refused;
}

const NasWaterResources* current_nas_water_resources() noexcept
{
    return active.load(std::memory_order_acquire) && owns_reader_slots() ? catalog : nullptr;
}

const NasWaterResources* published_climate_catalog() noexcept
{
    // After publication the catalog and grids live for the life of this process.
    // This accessor is only for reading immutable data and request status.
    return active.load(std::memory_order_acquire) ? catalog : nullptr;
}

}  // namespace pywel

extern "C" void* PywelNasWaterReaderDispatch(unsigned slot, std::uintptr_t* args) noexcept
{
    using namespace pywel;
    const LastError preserve;
    void* target = previous[slot];
    if (!active.load(std::memory_order_acquire)) {
        return target;
    }

    const bool opening = slot == 2 || slot == 13;
    if (opening || slot == 10 || slot == 11) {
        // Only admit new names when the full reader can service their handles.
        if (!owns_reader_slots()) return target;
        // The existence and size slots resolve the same file as open.
        const auto purpose = opening ? NasWaterResources::Lookup::request : NasWaterResources::Lookup::metadata;
        const auto index = opening ? 2 : 1;
        if (auto* reader = lookup(args[index], purpose, owns_reader_slots); reader && owns_reader_slots()) {
            if (reader->map.asset->native_alias) {
                args[index] = reinterpret_cast<std::uintptr_t>(&reader->map.name_ref);
            } else {
                args[0] = reinterpret_cast<std::uintptr_t>(&reader->worker);
                target = base_methods[slot];
            }
        }
    } else {
        // A private handle already handed out still needs its original worker.
        std::uintptr_t handle = args[1];
        if (slot == 12 && !copy_native(&handle, reinterpret_cast<const void*>(args[2]), sizeof(handle))) {
            return target;
        }
        if (auto* worker = owner(handle)) {
            args[0] = reinterpret_cast<std::uintptr_t>(worker);
            target = base_methods[slot];
        }
    }
    return target;
}
