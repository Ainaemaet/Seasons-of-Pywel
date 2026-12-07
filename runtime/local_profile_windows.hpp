#pragma once

#include <algorithm>
#include <array>
#include <filesystem>
#include <string_view>
#include <windows.h>

namespace pywel {

enum class LocalProfileFileStatus { missing, unreadable, invalid, loaded };

// Read a bounded prefix of a regular file. The parser checks the extra byte
// so an oversized file cannot appear to be a valid short profile.
template<std::size_t Limit>
struct LocalProfileBytes {
    LocalProfileFileStatus status;
    std::array<char, Limit + 1> bytes{};
    std::size_t size = 0;
    std::string_view view() const noexcept { return {bytes.data(), size}; }
};

template<std::size_t Limit>
LocalProfileBytes<Limit> read_local_profile_bytes(const std::filesystem::path& path)
{
    using Status = LocalProfileFileStatus;
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return {GetLastError() == ERROR_FILE_NOT_FOUND ? Status::missing : Status::unreadable};
    }
    struct CloseProfile {
        HANDLE handle;
        ~CloseProfile() { CloseHandle(handle); }
    } close{handle};

    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER size{};
    LocalProfileBytes<Limit> result{Status::loaded};
    if (GetFileType(handle) != FILE_TYPE_DISK || !GetFileInformationByHandle(handle, &info)
        || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        || !GetFileSizeEx(handle, &size) || size.QuadPart < 0) {
        return {Status::unreadable};
    }
    const auto wanted = static_cast<DWORD>(std::min<LONGLONG>(size.QuadPart, static_cast<LONGLONG>(result.bytes.size())));
    DWORD read = 0;
    if (!ReadFile(handle, result.bytes.data(), wanted, &read, nullptr) || read != wanted) {
        return {Status::unreadable};
    }
    result.size = read;
    return result;
}

}  // namespace pywel
