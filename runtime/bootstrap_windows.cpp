#include "bootstrap_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cwchar>
#include <fstream>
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
constexpr std::array<std::uint8_t, 32> disk_profile{
    0x68, 0xed, 0xf7, 0x21, 0x7c, 0xfd, 0x0c, 0x1a, 0x69, 0x4c, 0x8b, 0x83, 0x29, 0x79, 0xae, 0x4b,
    0xd6, 0x73, 0xad, 0x1c, 0x87, 0xd9, 0xde, 0x0a, 0x62, 0x0e, 0x57, 0x7b, 0xf0, 0x17, 0x83, 0x27,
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

StartupStatus inspect_startup(
    const std::filesystem::path& image, const std::filesystem::path& plugin_directory)
{
    StartupStatus status{inspect_game_file(image)};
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
    return message;
}

}  // namespace pywel
