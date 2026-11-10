#include "bootstrap_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <array>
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

void record_boot(const std::filesystem::path& directory, const pywel::StartupStatus& status)
{
    char line[640]{};
    SYSTEMTIME now{};
    GetSystemTime(&now);
    const auto message = pywel::describe_startup(status);
    const int length = std::snprintf(line, sizeof(line),
        "Pywel Climate bootstrap %04u-%02u-%02uT%02u:%02u:%02uZ pid=%lu %s\r\n",
        static_cast<unsigned>(now.wYear), static_cast<unsigned>(now.wMonth), static_cast<unsigned>(now.wDay),
        static_cast<unsigned>(now.wHour), static_cast<unsigned>(now.wMinute), static_cast<unsigned>(now.wSecond),
        GetCurrentProcessId(), message.c_str());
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
// deferred loading setting. Bootstrap checks bounded disk and main-image ranges.
extern "C" __declspec(dllexport) void InitializeASI() noexcept
{
    if (!self || initialized.test_and_set(std::memory_order_relaxed)) {
        return;
    }
    try {
        const auto host = module_path(nullptr);
        const auto plugin = module_path(self);
        if (plugin.has_parent_path()) {
            const auto directory = plugin.parent_path();
            auto status = pywel::inspect_startup(host, directory);
            if (status.climate_capture == pywel::HostStatus::matching_disk_profile) {
                status.climate_image = pywel::inspect_current_climate_image();
            }
            if (status.host == pywel::HostStatus::matching_disk_profile) {
                status.field_image = pywel::inspect_current_field_image();
                std::array<void*, 16> stack{};
                const auto count = CaptureStackBackTrace(0, static_cast<DWORD>(stack.size()), stack.data(), nullptr);
                const auto captured = std::span(stack).first(count);
                const auto caller = std::ranges::find(captured, _ReturnAddress());
                status.startup_witness = pywel::describe_current_startup_witness(
                    captured.subspan(static_cast<std::size_t>(caller - captured.begin())));
            }
            if (status.host != pywel::HostStatus::other_process) {
                record_boot(directory, status);
            }
        }
    } catch (...) {
        // A bootstrap diagnostic must not propagate through the ASI loader.
    }
}
