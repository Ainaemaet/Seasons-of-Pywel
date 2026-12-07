#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <imgui.h>
#include <reshade.hpp>

#include "field_almanac_view.hpp"

#include <bit>

namespace {

constexpr char overlay_title[] = "Field Almanac##PywelClimate";

using OverlayCallback = void(*)(reshade::api::effect_runtime*);
using RegisterAddon = bool(*)(void*, std::uint32_t);
using UnregisterAddon = void(*)(void*);
using QueryImgui = const imgui_function_table*(*)(std::uint32_t);
using OverlayFunction = void(*)(const char*, OverlayCallback);

constinit pywel::menu::FieldAlmanacView almanac{};
constinit HMODULE active_addon = nullptr;
constinit HMODULE active_host = nullptr;
constinit UnregisterAddon unregister_addon = nullptr;
constinit OverlayFunction unregister_overlay = nullptr;

template<class Function>
Function find_export(HMODULE module, const char* name) noexcept
{
    return std::bit_cast<Function>(GetProcAddress(module, name));
}

void draw_almanac(reshade::api::effect_runtime*)
{
    almanac.draw(active_addon);
}

}  // namespace

extern "C" __declspec(dllexport) bool AddonInit(HMODULE addon, HMODULE host)
{
    if (!addon || !host || active_addon) {
        return false;
    }
    const auto register_addon = find_export<RegisterAddon>(host, "ReShadeRegisterAddon");
    const auto remove_addon = find_export<UnregisterAddon>(host, "ReShadeUnregisterAddon");
    const auto register_overlay = find_export<OverlayFunction>(host, "ReShadeRegisterOverlay");
    const auto remove_overlay = find_export<OverlayFunction>(host, "ReShadeUnregisterOverlay");
    const auto query_imgui = find_export<QueryImgui>(host, "ReShadeGetImGuiFunctionTable");
    if (!register_addon || !remove_addon || !register_overlay || !remove_overlay || !query_imgui
            || !register_addon(addon, RESHADE_API_VERSION)) {
        return false;
    }
    const auto table = query_imgui(IMGUI_VERSION_NUM);
    if (!table) {
        remove_addon(addon);
        return false;
    }

    imgui_function_table_instance() = table;
    unregister_addon = remove_addon;
    unregister_overlay = remove_overlay;
    active_addon = addon;
    active_host = host;
    register_overlay(overlay_title, draw_almanac);
    return true;
}

extern "C" __declspec(dllexport) void AddonUninit(HMODULE addon, HMODULE host)
{
    if (!active_addon || active_addon != addon || active_host != host) {
        return;
    }
    unregister_overlay(overlay_title, draw_almanac);
    unregister_addon(addon);
    active_addon = nullptr;
    active_host = nullptr;
    imgui_function_table_instance() = nullptr;
}
