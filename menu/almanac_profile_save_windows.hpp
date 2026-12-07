#pragma once

#include "calendar_profile_windows.hpp"
#include "water_profile_windows.hpp"

#if defined(PYWEL_NAS_WATER_DONORS) && defined(PYWEL_NAS_WATER_LIVE)
#include "nas_water_donors_windows.hpp"
#endif

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <utility>
#include <variant>

namespace pywel::menu {

enum class AlmanacProfileSaveStatus { idle, pending, saved, superseded, invalid, failed };

class AlmanacProfileSave {
public:
    AlmanacProfileSaveStatus status() const noexcept
    {
        return result_ ? result_->load(std::memory_order_acquire) : immediate_;
    }

    void save(HMODULE module, const CalendarSettings& settings) noexcept
    {
        if (status() != Status::pending) {
            try {
                submit(module, calendar_profile_filename, serialize_calendar_profile(settings), settings);
            } catch (...) {
                fail();
            }
        }
    }

    void save(HMODULE module, const WaterPreferences& settings) noexcept
    {
        if (status() != Status::pending) {
            try {
                submit(module, water_profile_filename, serialize_water_profile(settings), settings);
            } catch (...) {
                fail();
            }
        }
    }

private:
    using Status = AlmanacProfileSaveStatus;
    using Preferences = std::variant<CalendarSettings, WaterPreferences>;

    struct Work {
        HMODULE module;
        HMODULE callback_module = nullptr;
        const char* filename;
        std::string contents;
        std::shared_ptr<std::atomic<Status>> result;
        Preferences preferences;
        std::uint64_t ticket;
    };

    void fail() noexcept
    {
        result_.reset();
        immediate_ = Status::failed;
    }

    void submit(HMODULE module, const char* filename, std::optional<std::string> contents, Preferences preferences)
    {
        result_.reset();
        immediate_ = contents ? Status::failed : Status::invalid;
        if (!module || !contents) {
            return;
        }
        auto result = std::make_shared<std::atomic<Status>>(Status::pending);
        const auto ticket = submitted_.fetch_add(1, std::memory_order_relaxed) + 1;
        auto work = std::make_unique<Work>(Work{module, nullptr, filename, std::move(*contents), result, preferences, ticket});
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                reinterpret_cast<LPCWSTR>(&run), &work->callback_module)) {
            return;
        }
        if (work->callback_module != module || !TrySubmitThreadpoolCallback(run, work.get(), nullptr)) {
            FreeLibrary(work->callback_module);
            return;
        }
        work.release();
        result_ = std::move(result);
    }

    static void CALLBACK run(PTP_CALLBACK_INSTANCE instance, void* pointer) noexcept
    {
        const std::unique_ptr<Work> work{static_cast<Work*>(pointer)};
        FreeLibraryWhenCallbackReturns(instance, work->callback_module);
        auto outcome = Status::failed;
        try {
            const auto addon = module_path(work->module);
            if (addon.has_parent_path()) {
                const auto path = addon.parent_path() / work->filename;
                const auto replace_latest = [&](std::uint64_t& committed) {
                    if (work->ticket <= committed) {
                        outcome = Status::superseded;
                        return false;
                    }
                    if (!replace_file(path, work->contents)) return false;
                    committed = work->ticket;
                    return true;
                };
                if (const auto* calendar = std::get_if<CalendarSettings>(&work->preferences)) {
                    if (calendar_profile_saves().save(*calendar, [&] { return replace_latest(calendar_committed_); })) {
                        outcome = Status::saved;
                    }
                } else {
                    // Keep disk replacement and the live choice in the same
                    // order, including saves from different Almanac views.
                    const std::lock_guard lock(water_save_mutex_);
                    if (replace_latest(water_committed_)) {
#if defined(PYWEL_NAS_WATER_DONORS) && defined(PYWEL_NAS_WATER_LIVE)
                        request_nas_water_profile(std::get<WaterPreferences>(work->preferences));
#endif
                        outcome = Status::saved;
                    }
                }
            }
        } catch (...) {
            // Report the failed save through the copy owned by the view.
        }
        work->result->store(outcome, std::memory_order_release);
    }

    static bool replace_file(const std::filesystem::path& path, std::string_view contents)
    {
        if (!path.is_absolute() || contents.empty()
            || contents.size() > std::max(calendar_profile_limit, water_profile_limit)) {
            return false;
        }
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            if (GetLastError() != ERROR_FILE_NOT_FOUND) {
                return false;
            }
        } else if (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) {
            return false;
        }

        const auto& destination = path.native();
        const auto name_bytes = destination.size() * sizeof(wchar_t);
        const auto info_bytes = offsetof(FILE_RENAME_INFO, FileName) + name_bytes + sizeof(wchar_t);
        if (info_bytes > MAXDWORD) {
            return false;
        }
        const std::unique_ptr<FILE_RENAME_INFO, decltype(&std::free)> rename{
            static_cast<FILE_RENAME_INFO*>(std::calloc(1, info_bytes)), std::free
        };
        if (!rename) {
            return false;
        }
        rename->ReplaceIfExists = TRUE;
        rename->FileNameLength = static_cast<DWORD>(name_bytes);
        std::memcpy(rename->FileName, destination.data(), name_bytes);

        auto temporary = path;
        temporary += L".";
        temporary += std::to_wstring(GetCurrentProcessId());
        temporary += L".";
        temporary += std::to_wstring(sequence_.fetch_add(1, std::memory_order_relaxed));
        temporary += L".tmp";
        const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                                        FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            return false;
        }
        DWORD written = 0;
        const auto size = static_cast<DWORD>(contents.size());
        const bool saved = WriteFile(file, contents.data(), size, &written, nullptr) && written == size
            && FlushFileBuffers(file)
            && SetFileInformationByHandle(file, FileRenameInfo, rename.get(), static_cast<DWORD>(info_bytes));
        if (!saved) {
            FILE_DISPOSITION_INFO remove{TRUE};
            SetFileInformationByHandle(file, FileDispositionInfo, &remove, sizeof(remove));
        }
        CloseHandle(file);
        return saved;
    }

    inline static std::atomic<std::uint64_t> sequence_{0};
    inline static std::atomic<std::uint64_t> submitted_{0};
    // Each commit runs under its profile's existing file/publication lock.
    inline static std::uint64_t calendar_committed_ = 0;
    inline static std::uint64_t water_committed_ = 0;
    inline static std::mutex water_save_mutex_;
    std::shared_ptr<std::atomic<Status>> result_;
    Status immediate_ = Status::idle;
};

}  // namespace pywel::menu
