#pragma once

#include <windows.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>

namespace pywel::menu {

// Bound this launch's diagnostics independently of preserved earlier runs.
struct AlmanacRuntimeLogBudget {
    static constexpr std::uint32_t maximum_bytes = 1024 * 1024;
    static constexpr std::uint32_t result_bytes = 256 * 1024;
    static constexpr std::uint32_t water_bytes = 512 * 1024;
    static constexpr std::uint32_t health_bytes = 128 * 1024;
    struct Bucket {
        std::atomic<std::uint32_t> used{};
        std::atomic_flag reported{};

        bool reserve(std::uint32_t bytes, std::uint32_t limit) noexcept
        {
            auto previous = used.load(std::memory_order_relaxed);
            while (previous <= limit && bytes <= limit - previous) {
                if (used.compare_exchange_weak(previous, previous + bytes, std::memory_order_relaxed)) return true;
            }
            return false;
        }
    };
    Bucket ordinary, results, water, health;
};

// One append writes the entire UTF-8 record. Never truncate a status message.
inline bool append_almanac_runtime_log(const wchar_t* path, DWORD process,
    const char* message, AlmanacRuntimeLogBudget& budget,bool terrain_result=false,
    bool water_transition=false,bool health=false) noexcept
{
    const auto incoming_error = GetLastError();
    struct RestoreError {
        DWORD value;
        ~RestoreError() { SetLastError(value); }
    } restore{incoming_error};
    if (!path || !message) return false;
    std::array<char, 1024> line{};
    const auto length = std::snprintf(line.data(), line.size(), "Pywel Almanac pid=%lu %s\r\n", process, message);
    if (length <= 0 || static_cast<std::size_t>(length) >= line.size()) return false;
    const auto log = CreateFileW(path, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (log == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER size{};
    bool written = false;
    if (GetFileInformationByHandle(log, &info) && GetFileSizeEx(log, &size) && size.QuadPart >= 0
        && !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
        auto& bucket = health ? budget.health : water_transition ? budget.water : terrain_result ? budget.results : budget.ordinary;
        const auto limit = health ? budget.health_bytes : water_transition ? budget.water_bytes : terrain_result ? budget.result_bytes
            : budget.maximum_bytes-budget.result_bytes-budget.water_bytes-budget.health_bytes;
        if (bucket.reserve(static_cast<std::uint32_t>(length), limit)) {
            DWORD count = 0;
            written = WriteFile(log, line.data(), static_cast<DWORD>(length), &count, nullptr)
                && count == static_cast<DWORD>(length);
        } else if (!bucket.reported.test_and_set(std::memory_order_relaxed)) {
            const auto notice = std::snprintf(line.data(), line.size(),
                "Pywel Almanac pid=%lu diagnostic log budget reached for %s; later events in this channel omitted\r\n",
                process, health ? "health" : water_transition ? "water transitions" : terrain_result ? "terrain results" : "ordinary detail");
            DWORD count = 0;
            if (notice > 0 && static_cast<std::size_t>(notice) < line.size())
                WriteFile(log, line.data(), static_cast<DWORD>(notice), &count, nullptr);
        }
    }
    CloseHandle(log);
    return written;
}

}  // namespace pywel::menu
