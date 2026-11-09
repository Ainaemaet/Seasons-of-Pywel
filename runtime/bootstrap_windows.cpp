#include "bootstrap_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cwchar>
#include <fstream>
#include <span>
#include <sstream>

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
    // Ordinary and alternate completion stores, at PE file offsets.
    DiskWindow{0x8559ed, 8},
    DiskWindow{0x858b54, 7},
};
using DiskDigest = std::array<std::uint8_t, 32>;
constexpr DiskDigest disk_profile{
    0x68, 0xed, 0xf7, 0x21, 0x7c, 0xfd, 0x0c, 0x1a, 0x69, 0x4c, 0x8b, 0x83, 0x29, 0x79, 0xae, 0x4b,
    0xd6, 0x73, 0xad, 0x1c, 0x87, 0xd9, 0xde, 0x0a, 0x62, 0x0e, 0x57, 0x7b, 0xf0, 0x17, 0x83, 0x27,
};

// Additional raw PE windows for the owned-context D3D12 climate route.
// The build evidence records each window and its source anchors.
constexpr std::array climate_capture_windows{
    DiskWindow{0x2f01b31, 58},
    DiskWindow{0x2f01ba4, 11},
    DiskWindow{0x31712e0, 134},
    DiskWindow{0x33b9488, 32},
    DiskWindow{0x33b9564, 32},
    DiskWindow{0x33bcae5, 32},
    DiskWindow{0x33bcc2d, 46},
    DiskWindow{0x33bcd47, 70},
    DiskWindow{0x33bce01, 33},
    DiskWindow{0x3b741c0, 29},
    DiskWindow{0x3b75be6, 40},
    DiskWindow{0x3b76117, 26},
    DiskWindow{0x3b7ea11, 35},
    DiskWindow{0x3b7ea73, 40},
    DiskWindow{0x3b7eae6, 60},
    DiskWindow{0x3b7f866, 51},
    DiskWindow{0x3b7f9d8, 30},
    DiskWindow{0x3b7fa58, 107},
    DiskWindow{0x3b7faee, 53},
    DiskWindow{0x3b7fb80, 95},
    DiskWindow{0x3b7fc12, 71},
    DiskWindow{0x3b80084, 20},
    DiskWindow{0x3b8021c, 15},
    DiskWindow{0x3b802cf, 40},
    DiskWindow{0x3ba38dc, 7},
    DiskWindow{0x3ba3964, 34},
    DiskWindow{0x3ba39e8, 55},
    DiskWindow{0x3ba3ad0, 7},
    DiskWindow{0x3ba3b5a, 155},
    DiskWindow{0x3ba3c20, 275},
    DiskWindow{0x3ba5812, 35},
    DiskWindow{0x3bab534, 70},
    DiskWindow{0x3bb68f8, 49},
    DiskWindow{0x3bb7a80, 263},
    DiskWindow{0x3bc79b4, 4},
    DiskWindow{0x3c04de2, 84},
    DiskWindow{0x3c0694e, 17},
    DiskWindow{0x3c06ab0, 67},
    DiskWindow{0x3c06ce5, 47},
    DiskWindow{0x3c06d2d, 94},
    DiskWindow{0x3c06e30, 76},
    DiskWindow{0x3c06eb0, 40},
    DiskWindow{0x3c06ee4, 41},
    DiskWindow{0x3c072ef, 12},
    DiskWindow{0x3c07317, 4},
    DiskWindow{0x4100723, 10},
    DiskWindow{0x4144751, 56},
    DiskWindow{0x41447eb, 12},
    DiskWindow{0x416b77c, 22},
    DiskWindow{0x416b9fd, 56},
    DiskWindow{0x416ba4b, 26},
    DiskWindow{0x60bd5e8, 24},
    DiskWindow{0x60bdc48, 8},
    DiskWindow{0x60bdd10, 32},
    DiskWindow{0x60bdd60, 56},
    DiskWindow{0x6122378, 16},
    DiskWindow{0x6122400, 24},
    DiskWindow{0x6130ee0, 8},
    DiskWindow{0x61320a8, 8},
    DiskWindow{0x61320b8, 8},
    DiskWindow{0x6132138, 8},
    DiskWindow{0xf3dade5, 71},
    DiskWindow{0x10b0bcfb, 42},
    DiskWindow{0x115ffeb4, 10},
    DiskWindow{0x11600987, 123},
    DiskWindow{0x116073ad, 10},
    DiskWindow{0x11607ef8, 24},
    DiskWindow{0x11613074, 18},
};
constexpr DiskDigest climate_capture_profile{
    0x72, 0x07, 0xbc, 0x1e, 0xde, 0x00, 0xe5, 0x1a, 0x81, 0x47, 0x33, 0x26, 0xd7, 0xf1, 0xb1, 0x6a,
    0xbb, 0xa3, 0xa6, 0xb7, 0xb2, 0xe4, 0x3d, 0x35, 0x5d, 0xb8, 0xbe, 0xd3, 0x7f, 0x2b, 0xa7, 0xf2,
};

struct ProfileFile {
    HANDLE handle;

    ~ProfileFile()
    {
        if (handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
    }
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

HostStatus check_disk_windows(std::ifstream& file, std::span<const DiskWindow> windows, const DiskDigest& expected)
{
    Hasher hasher;
    if (BCryptOpenAlgorithmProvider(&hasher.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0
            || BCryptCreateHash(hasher.algorithm, &hasher.hash, nullptr, 0, nullptr, 0, 0) < 0) {
        return HostStatus::crypto_error;
    }

    std::array<std::uint8_t, 1686> bytes{};
    for (const auto& window : windows) {
        if (window.bytes > bytes.size()
                || !file.seekg(window.offset)
                || !file.read(reinterpret_cast<char*>(bytes.data()), window.bytes)) {
            return HostStatus::unreadable;
        }
        if (BCryptHashData(hasher.hash, bytes.data(), window.bytes, 0) < 0) {
            return HostStatus::crypto_error;
        }
    }
    DiskDigest observed{};
    if (BCryptFinishHash(hasher.hash, observed.data(), static_cast<ULONG>(observed.size()), 0) < 0) {
        return HostStatus::crypto_error;
    }
    return observed == expected ? HostStatus::matching_disk_profile : HostStatus::different_profile;
}

struct GameProfiles {
    HostStatus host;
    std::optional<HostStatus> climate_capture{};
};

GameProfiles inspect_game_profiles(const std::filesystem::path& image, bool check_climate)
{
    if (_wcsicmp(image.filename().c_str(), L"CrimsonDesert.exe") != 0) {
        return {HostStatus::other_process};
    }
    std::ifstream file(image, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() < 0) {
        return {HostStatus::unreadable};
    }
    if (file.tellg() != image_size) {
        return {HostStatus::wrong_size};
    }

    const auto host = check_disk_windows(file, disk_windows, disk_profile);
    if (host != HostStatus::matching_disk_profile || !check_climate) {
        return {host};
    }
    return {host, check_disk_windows(file, climate_capture_windows, climate_capture_profile)};
}

}  // namespace

HostStatus inspect_game_file(const std::filesystem::path& image)
{
    return inspect_game_profiles(image, false).host;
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

StartupStatus inspect_startup(
    const std::filesystem::path& image, const std::filesystem::path& plugin_directory)
{
    const auto profiles = inspect_game_profiles(image, true);
    StartupStatus status{profiles.host};
    status.climate_capture = profiles.climate_capture;
    if (status.host != HostStatus::matching_disk_profile) {
        return status;
    }

    const auto path = plugin_directory / calendar_profile_filename;
    const ProfileFile file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                      OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    if (file.handle == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND) {
            status.calendar = StartupCalendarStatus::default_calendar;
            status.profile.settings = CalendarSettings{};
        } else {
            status.calendar = StartupCalendarStatus::profile_unreadable;
        }
        return status;
    }

    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER size{};
    std::array<char, calendar_profile_limit + 1> bytes{};
    if (GetFileType(file.handle) != FILE_TYPE_DISK || !GetFileInformationByHandle(file.handle, &info)
        || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        || !GetFileSizeEx(file.handle, &size) || size.QuadPart < 0) {
        status.calendar = StartupCalendarStatus::profile_unreadable;
        return status;
    }
    const auto wanted = static_cast<DWORD>(std::min<LONGLONG>(size.QuadPart, static_cast<LONGLONG>(bytes.size())));
    DWORD read = 0;
    if (!ReadFile(file.handle, bytes.data(), wanted, &read, nullptr) || read != wanted) {
        status.calendar = StartupCalendarStatus::profile_unreadable;
        return status;
    }

    std::istringstream input(std::string(bytes.data(), read));
    status.profile = read_calendar_profile(input);
    if (!status.profile.settings) {
        status.calendar = StartupCalendarStatus::invalid_profile;
        return status;
    }

    status.fixed = read_calendar(*status.profile.settings, std::nullopt);
    status.calendar = status.fixed ? StartupCalendarStatus::fixed_season : StartupCalendarStatus::waiting_for_day;
    return status;
}

std::string describe_startup(const StartupStatus& status)
{
    std::string message = describe_host(status.host);
    switch (status.calendar) {
    case StartupCalendarStatus::not_checked:
        break;
    case StartupCalendarStatus::default_calendar:
        message += ", no profile, waiting for a confirmed field day";
        break;
    case StartupCalendarStatus::profile_unreadable:
        message += ", calendar profile unreadable";
        break;
    case StartupCalendarStatus::invalid_profile:
        message += ", calendar profile refused (";
        message += status.profile.error;
        if (status.profile.line != 0) {
            message += " on line " + std::to_string(status.profile.line);
        }
        message += ')';
        break;
    case StartupCalendarStatus::waiting_for_day:
        message += ", waiting for a confirmed field day";
        break;
    case StartupCalendarStatus::fixed_season:
        if (status.fixed) {
            constexpr std::array<std::string_view, 4> names{"Spring", "Summer", "Autumn", "Winter"};
            const auto index = static_cast<std::size_t>(status.fixed->season);
            if (index < names.size()) {
                message += ", fixed season requested ";
                message += names[index];
            }
        }
        break;
    }
    if (status.climate_capture) {
        message += ", climate capture ";
        message += describe_host(*status.climate_capture);
    }
    return message;
}

}  // namespace pywel
