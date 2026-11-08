#include "bootstrap_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include <array>
#include <cstdint>
#include <cwchar>
#include <fstream>

namespace pywel {
namespace {

struct DiskWindow {
    std::streamoff offset;
    unsigned long bytes;
};

constexpr std::streamoff image_size = 326872984;
constexpr std::array disk_windows{
    DiskWindow{0, 1024},
    DiskWindow{0x5ef8a68, 30},
    DiskWindow{0x28ce780, 1686},
    DiskWindow{0x40c3120, 548},
    DiskWindow{0xd91a5a0, 338},
    DiskWindow{0x3aca8f1, 28},
    DiskWindow{0x10a206c9, 28},
    // Texture-reference dispatch, readiness and resource acquisition.
    DiskWindow{0x5ff3ed0, 48},
    DiskWindow{0x36507d0, 33},
    DiskWindow{0x3650800, 1221},
    // Named manager dispatch, reader and retained-resource release.
    DiskWindow{0x3a4a902, 23},
    DiskWindow{0x3a4ac4a, 7},
    DiskWindow{0x6098080, 8},
    DiskWindow{0x3a4c529, 5},
    DiskWindow{0x3a4ec70, 532},
    DiskWindow{0x3d73a0, 92},
    // Shared client field owner, clock path, and select/clear boundaries.
    DiskWindow{0xbdb605, 8},
    DiskWindow{0xa2c780, 82},
    DiskWindow{0xa2cf01, 61},
    DiskWindow{0xa2d0c0, 7},
    DiskWindow{0xa2d1e6, 7},
    DiskWindow{0xa2d29a, 7},
    DiskWindow{0xbdc692, 12},
    DiskWindow{0xbdc945, 15},
    DiskWindow{0xbdca39, 7},
    DiskWindow{0xbdf3ad, 66},
    DiskWindow{0x22a8fb0, 282},
    DiskWindow{0x594cfa0, 8},
    DiskWindow{0xaaa8a0, 14},
    DiskWindow{0xaaa221, 22},
    DiskWindow{0xaaa650, 5},
    DiskWindow{0x93236d1, 23},
    DiskWindow{0x24814c0, 193},
    DiskWindow{0xbdb818, 15},
    DiskWindow{0xa2e8a1, 12},
    DiskWindow{0xb3fcf9, 36},
    DiskWindow{0x8554f3, 28},
};
constexpr std::array<std::uint8_t, 32> disk_profile{
    0xc3, 0x13, 0x75, 0xb6, 0xe4, 0x39, 0x84, 0xdd, 0xba, 0xe1, 0x35, 0x3f, 0xda, 0xe2, 0xe3, 0xb8,
    0x11, 0x8b, 0x87, 0x97, 0x17, 0x5d, 0xf5, 0xb3, 0x3e, 0x27, 0x3d, 0x7b, 0x32, 0xd3, 0x6b, 0x4d,
};

struct Hasher {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;

    ~Hasher()
    {
        if (hash) {
            BCryptDestroyHash(hash);
        }
        if (algorithm) {
            BCryptCloseAlgorithmProvider(algorithm, 0);
        }
    }
};

}  // namespace

HostStatus inspect_game_file(const std::filesystem::path& image)
{
    if (_wcsicmp(image.filename().c_str(), L"CrimsonDesert.exe") != 0) {
        return HostStatus::other_process;
    }
    std::ifstream file(image, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() < 0) {
        return HostStatus::unreadable;
    }
    if (file.tellg() != image_size) {
        return HostStatus::wrong_size;
    }

    Hasher hasher;
    if (BCryptOpenAlgorithmProvider(&hasher.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0
            || BCryptCreateHash(hasher.algorithm, &hasher.hash, nullptr, 0, nullptr, 0, 0) < 0) {
        return HostStatus::crypto_error;
    }

    std::array<std::uint8_t, 1686> bytes{};
    for (const auto& window : disk_windows) {
        if (window.bytes > bytes.size()
                || !file.seekg(window.offset)
                || !file.read(reinterpret_cast<char*>(bytes.data()), window.bytes)) {
            return HostStatus::unreadable;
        }
        if (BCryptHashData(hasher.hash, bytes.data(), window.bytes, 0) < 0) {
            return HostStatus::crypto_error;
        }
    }
    std::array<std::uint8_t, disk_profile.size()> observed{};
    if (BCryptFinishHash(hasher.hash, observed.data(), static_cast<ULONG>(observed.size()), 0) < 0) {
        return HostStatus::crypto_error;
    }
    return observed == disk_profile ? HostStatus::matching_disk_profile : HostStatus::different_profile;
}

const char* describe_host(HostStatus status) noexcept
{
    switch (status) {
    case HostStatus::matching_disk_profile: return "disk profile matched";
    case HostStatus::other_process: return "other process";
    case HostStatus::unreadable: return "executable unreadable";
    case HostStatus::wrong_size: return "unexpected executable size";
    case HostStatus::different_profile: return "disk profile differs";
    case HostStatus::crypto_error: return "SHA-256 unavailable";
    }
    return "unrecognized host state";
}

}  // namespace pywel
