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
};
constexpr std::array<std::uint8_t, 32> disk_profile{
    0x10, 0xfd, 0xd6, 0x59, 0xd4, 0xc9, 0xc2, 0x96, 0x46, 0x16, 0xbb, 0x06, 0xf4, 0x9d, 0xbc, 0x8c,
    0x93, 0xa8, 0x4e, 0x85, 0x71, 0xe7, 0x4b, 0xff, 0xe8, 0xdf, 0x3d, 0xa6, 0xec, 0x36, 0x85, 0x3e,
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
