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
};
constexpr std::array<std::uint8_t, 32> disk_profile{
    0xc1, 0x62, 0xcd, 0xbd, 0xfa, 0xb5, 0xf7, 0xfe, 0x21, 0x6d, 0x80, 0x4f, 0xec, 0xc1, 0xb8, 0x04,
    0x8e, 0x14, 0x45, 0x88, 0xee, 0x5c, 0xa6, 0xef, 0xe5, 0x37, 0xd9, 0x7a, 0xa7, 0xa8, 0xfe, 0x40,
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
