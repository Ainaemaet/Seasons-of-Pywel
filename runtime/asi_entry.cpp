#include "bootstrap_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <string>

namespace {

HMODULE self = nullptr;
constinit std::atomic_flag initialized{};

std::filesystem::path module_path(HMODULE module)
{
    std::wstring path(32768, L'\0');
    const DWORD count = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (count == 0 || count >= path.size()) {
        return {};
    }
    path.resize(count);
    return std::filesystem::path(std::move(path));
}

void record_boot(const std::filesystem::path& directory, pywel::HostStatus status)
{
    char line[128]{};
    const int length = std::snprintf(line, sizeof(line), "Pywel Climate bootstrap: %s\r\n",
                                     pywel::describe_host(status));
    if (length <= 0 || static_cast<std::size_t>(length) >= sizeof(line)) {
        return;
    }
    const auto path = directory / L"PywelClimate.bootstrap.log";
    const HANDLE log = CreateFileW(path.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                                   nullptr, OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (log == INVALID_HANDLE_VALUE) {
        return;
    }
    LARGE_INTEGER size{};
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileSizeEx(log, &size) && GetFileInformationByHandle(log, &info)
            && !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            && size.QuadPart <= 64 * 1024 - length) {
        DWORD written = 0;
        WriteFile(log, line, static_cast<DWORD>(length), &written, nullptr);
    }
    CloseHandle(log);
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) noexcept
{
    if (reason == DLL_PROCESS_ATTACH) {
        self = instance;
    }
    return TRUE;
}

// Ultimate ASI Loader invokes this after loading the DLL with its normal
// deferred loading setting. Bootstrap uses only bounded on-disk verification.
extern "C" __declspec(dllexport) void InitializeASI() noexcept
{
    if (!self || initialized.test_and_set(std::memory_order_relaxed)) {
        return;
    }
    try {
        const auto host = module_path(nullptr);
        const auto status = pywel::inspect_game_file(host);
        if (status != pywel::HostStatus::other_process) {
            const auto plugin = module_path(self);
            if (plugin.has_parent_path()) {
                record_boot(plugin.parent_path(), status);
            }
        }
    } catch (...) {
        // A bootstrap diagnostic must not propagate through the ASI loader.
    }
}
