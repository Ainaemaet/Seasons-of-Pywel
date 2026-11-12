#include "bootstrap_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <process.h>

#include "calendar_profile_windows.hpp"
#include "water_membership_report_windows.hpp"

#include <atomic>
#include <memory>

namespace {

HMODULE self = nullptr;
constinit std::atomic_flag initialized{};

struct ReportJob {
    std::filesystem::path log;
    std::uint64_t started;
};

bool restore_capture() noexcept
{
    try {
        return pywel::stop_windows_water_membership_capture();
    } catch (...) {
        return false;
    }
}

unsigned __stdcall report_counts(void* context) noexcept
{
    const std::unique_ptr<ReportJob> job(static_cast<ReportJob*>(context));
    constexpr DWORD sample_delays[]{30000, 60000, 60000, 60000, 60000};
    bool reporting = true;
    for (const auto delay : sample_delays) {
        Sleep(delay);
        reporting = pywel::append_water_probe_report(job->log, "sample", GetTickCount64() - job->started,
                                                     pywel::windows_water_membership_counts());
        if (!reporting) {
            break;
        }
    }
    if (reporting) {
        Sleep(30000);
    }

    const auto restored = restore_capture();
    pywel::append_water_probe_report(job->log, restored ? "restored" : "restore-pending",
                                    GetTickCount64() - job->started, pywel::windows_water_membership_counts());
    return 0;
}

void start_probe(const std::filesystem::path& log)
{
    const auto host = pywel::inspect_game_file(pywel::module_path(nullptr));
    if (host == pywel::HostStatus::other_process) {
        return;
    }
    if (host != pywel::HostStatus::matching_disk_profile) {
        pywel::append_water_probe_report(log, "disk-profile-refused", 0);
        return;
    }
    const auto route = pywel::inspect_current_water_membership_route();
    if (!route) {
        pywel::append_water_probe_report(log, "mapped-membership-route-refused", 0);
        return;
    }
    auto job = std::make_unique<ReportJob>(ReportJob{log, GetTickCount64()});
    if (!pywel::append_water_probe_report(log, "route-verified", 0)) {
        return;
    }

    const auto image = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (!pywel::install_windows_water_membership_capture(image, *route)) {
        const auto restored = restore_capture();
        pywel::append_water_probe_report(log, restored ? "attach-refused" : "attach-restore-pending", 0);
        return;
    }
    if (!pywel::append_water_probe_report(log, "attached", 0)) {
        restore_capture();
        return;
    }

    // Successful capture pinned this module before publishing any table entry.
    auto* pending = job.release();
    const auto worker = _beginthreadex(nullptr, 0, report_counts, pending, 0, nullptr);
    if (!worker) {
        const std::unique_ptr<ReportJob> cleanup(pending);
        const auto restored = restore_capture();
        pywel::append_water_probe_report(log, restored ? "reporter-refused" : "reporter-restore-pending", 0);
        return;
    }
    CloseHandle(reinterpret_cast<HANDLE>(worker));
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) noexcept
{
    if (reason == DLL_PROCESS_ATTACH) {
        self = instance;
    }
    return TRUE;
}

extern "C" __declspec(dllexport) void InitializeASI() noexcept
{
    if (!self || initialized.test_and_set(std::memory_order_relaxed)) {
        return;
    }
    try {
        const auto plugin = pywel::module_path(self);
        if (plugin.has_parent_path()) {
            start_probe(plugin.parent_path() / pywel::water_probe_log_name);
        }
    } catch (...) {
        restore_capture();
    }
}
