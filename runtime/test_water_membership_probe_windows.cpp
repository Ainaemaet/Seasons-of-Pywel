#include "water_membership_report_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <bit>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

int wmain(int argc, wchar_t** argv)
{
    using namespace pywel;
    if (argc != 2) {
        return 1;
    }
    const std::filesystem::path plugin = argv[1];
    const auto directory = plugin.parent_path();
    if (!plugin.is_absolute() || std::filesystem::exists(directory / water_probe_log_name)) {
        return 2;
    }
    const auto module = LoadLibraryExW(plugin.c_str(), nullptr,
                                       LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!module) {
        return 3;
    }
    const auto initialize = std::bit_cast<void (*)()>(GetProcAddress(module, "InitializeASI"));
    if (!initialize) {
        return 4;
    }
    initialize();
    initialize();
    if (!FreeLibrary(module) || GetModuleHandleW(plugin.filename().c_str())
        || std::filesystem::exists(directory / water_probe_log_name)) {
        return 5;
    }

    const auto report = directory / (L"fixture-report-" + std::to_wstring(GetCurrentProcessId()) + L".log");
    if (std::filesystem::exists(report)) {
        return 6;
    }
    constexpr WaterMembershipCaptureCounts counts{
        {WaterMembershipInvocationCounts{1, 2}, {3, 4}, {5, 6}}, {7, 8}, 9, 10
    };
    if (!append_water_probe_report(report, "route-verified", 0)
        || !append_water_probe_report(report, "sample", 30000, counts)
        || !append_water_probe_report(report, "sample", 90000, counts, WaterSelectedActorCaptureCounts{19, 17})
        || append_water_probe_report(report, "bad\nphase", 60000, counts)) {
        return 7;
    }
    std::ifstream input(report, std::ios::binary);
    const std::string lines((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>{});
    input.close();
    if (lines.find("phase=route-verified elapsed_ms=0\r\n") == std::string::npos
        || lines.find("phase=sample elapsed_ms=30000 presence_default=1/2 presence_alternate=3/4"
                      " presence_guarded=5/6 active=7/8 shape_body_pairs=9 guarded_default_shared=10\r\n") == std::string::npos
        || lines.find("phase=sample elapsed_ms=90000 presence_default=1/2 presence_alternate=3/4"
                      " presence_guarded=5/6 active=7/8 shape_body_pairs=9 guarded_default_shared=10 selected_actor=17/19\r\n") == std::string::npos) {
        return 8;
    }
    std::filesystem::resize_file(report, 64 * 1024);
    if (append_water_probe_report(report, "restored", 300000, counts)
        || std::filesystem::file_size(report) != 64 * 1024) {
        return 9;
    }
    std::puts("The private ASI loaded, refused an unrelated process, wrote no probe log, and unloaded.");
    std::puts("The standalone reporter preserved append order, count labels and the exact file limit.");
}
