#include "water_membership_report_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>

namespace pywel {

bool append_water_probe_report(const std::filesystem::path& file, std::string_view phase,
                               std::uint64_t elapsed_ms,
                               const std::optional<WaterMembershipCaptureCounts>& counts,
                               const std::optional<WaterSelectedActorCaptureCounts>& actor) noexcept
{
    if (phase.empty() || phase.size() > 64 || phase.find_first_not_of("abcdefghijklmnopqrstuvwxyz-") != phase.npos) {
        return false;
    }
    SYSTEMTIME now{};
    GetSystemTime(&now);
    char line[512]{};
    const auto base = std::snprintf(line, sizeof(line),
        "Pywel water probe %04u-%02u-%02uT%02u:%02u:%02uZ pid=%lu phase=%.*s elapsed_ms=%llu",
        static_cast<unsigned>(now.wYear), static_cast<unsigned>(now.wMonth), static_cast<unsigned>(now.wDay),
        static_cast<unsigned>(now.wHour), static_cast<unsigned>(now.wMinute), static_cast<unsigned>(now.wSecond),
        GetCurrentProcessId(), static_cast<int>(phase.size()), phase.data(), static_cast<unsigned long long>(elapsed_ms));
    if (base < 0 || static_cast<std::size_t>(base) >= sizeof(line)) {
        return false;
    }
    const auto remaining = sizeof(line) - static_cast<std::size_t>(base);
    const auto tail = counts
        ? std::snprintf(line + base, remaining,
              " presence_default=%u/%u presence_alternate=%u/%u presence_guarded=%u/%u active=%u/%u shape_body_pairs=%u guarded_default_shared=%u",
              counts->presence[0].negative, counts->presence[0].positive,
              counts->presence[1].negative, counts->presence[1].positive,
              counts->presence[2].negative, counts->presence[2].positive,
              counts->active.negative, counts->active.positive, counts->shape_body_pairs, counts->guarded_default_shared)
        : 0;
    if (tail < 0 || static_cast<std::size_t>(tail) >= remaining) {
        return false;
    }

    const auto used = static_cast<std::size_t>(base + tail);
    const auto final = actor
        ? std::snprintf(line + used, sizeof(line) - used, " selected_actor=%u/%u\r\n",
                        actor->selected, actor->checked)
        : std::snprintf(line + used, sizeof(line) - used, "\r\n");
    if (final < 0 || static_cast<std::size_t>(final) >= sizeof(line) - used) {
        return false;
    }

    const auto bytes = static_cast<DWORD>(used + final);
    const auto log = CreateFileW(file.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                                 nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (log == INVALID_HANDLE_VALUE) {
        return false;
    }
    LARGE_INTEGER size{};
    BY_HANDLE_FILE_INFORMATION info{};
    DWORD written = 0;
    const auto appended = GetFileType(log) == FILE_TYPE_DISK && GetFileSizeEx(log, &size)
        && GetFileInformationByHandle(log, &info) && info.nNumberOfLinks == 1
        && !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        && size.QuadPart <= 64 * 1024 - bytes
        && WriteFile(log, line, bytes, &written, nullptr) && written == bytes;
    CloseHandle(log);
    return appended;
}

}  // namespace pywel
