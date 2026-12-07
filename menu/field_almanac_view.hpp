#pragma once

#include <imgui.h>

#include "almanac_profile_save_windows.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace pywel::menu {

class FieldAlmanacView {
public:
    // The host opens an ImGui window before calling draw. The supplied module
    // determines where the optional local draft profiles are read.
    void draw(HMODULE profile_module);

private:
    void days_input(const char* label, unsigned& days);
    void draw_calendar_draft(HMODULE profile_module);
    void load_saved_profile(HMODULE profile_module);
    void draw_calendar_preview();
    void load_water_draft(HMODULE profile_module);
    void draw_water_draft(HMODULE profile_module);

    CalendarSettings draft{};
    int preview_day = 1;
    std::optional<IceCover> draft_ice{};
    bool fixed_height = false;
    double draft_offset = 0.0;
    const char* water_notice = "";
    const char* notice = "";
    AlmanacProfileSave calendar_save;
    AlmanacProfileSave water_save;
};

namespace almanac_detail {

inline constexpr std::array season_names{"Spring", "Summer", "Autumn", "Winter"};
inline constexpr std::array mode_names{"Follow the calendar", "Spring", "Summer", "Autumn", "Winter"};
inline constexpr std::array day_labels{"Spring days", "Summer days", "Autumn days", "Winter days"};
inline constexpr std::array ice_names{"Auto", "Off", "Thin", "Thick", "Solid"};
inline constexpr std::array<std::optional<pywel::IceCover>, ice_names.size()> ice_modes{
    std::nullopt, pywel::IceCover::open, pywel::IceCover::thin, pywel::IceCover::thick, pywel::IceCover::solid
};
inline constexpr std::array height_names{"Authored height", "Fixed offset"};
inline constexpr auto brass = IM_COL32(213, 180, 131, 255);
inline constexpr auto ink = IM_COL32(33, 39, 36, 255);

inline bool save_profile_button(const char* label, AlmanacProfileSaveStatus status)
{
    ImGui::BeginDisabled(status == AlmanacProfileSaveStatus::pending);
    const bool clicked = ImGui::Button(label);
    ImGui::EndDisabled();
    return clicked;
}

inline void show_save_status(AlmanacProfileSaveStatus status)
{
    switch (status) {
    case AlmanacProfileSaveStatus::idle: break;
    case AlmanacProfileSaveStatus::pending: ImGui::TextUnformatted("Saving profile..."); break;
    case AlmanacProfileSaveStatus::saved: ImGui::TextUnformatted("Profile saved."); break;
    case AlmanacProfileSaveStatus::invalid: ImGui::TextUnformatted("The draft is invalid."); break;
    case AlmanacProfileSaveStatus::failed: ImGui::TextUnformatted("Could not save the profile."); break;
    }
}

struct PlateColors {
    ImU32 sky, peak, floor, light;
};
inline constexpr std::array plates{
    PlateColors{IM_COL32(80, 99, 88, 255), IM_COL32(64, 84, 72, 255), IM_COL32(47, 69, 59, 255), IM_COL32(199, 210, 171, 255)},
    PlateColors{IM_COL32(81, 77, 55, 255), IM_COL32(76, 84, 56, 255), IM_COL32(56, 65, 44, 255), IM_COL32(240, 201, 142, 255)},
    PlateColors{IM_COL32(98, 71, 64, 255), IM_COL32(95, 71, 58, 255), IM_COL32(58, 53, 42, 255), IM_COL32(237, 184, 143, 255)},
    PlateColors{IM_COL32(53, 72, 83, 255), IM_COL32(60, 82, 96, 255), IM_COL32(38, 55, 59, 255), IM_COL32(212, 229, 235, 255)},
};

class AlmanacStyle {
public:
    AlmanacStyle()
    {
        ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(64, 54, 40, 255));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ink);
        ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(83, 64, 42, 255));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(116, 87, 55, 255));
    }
    ~AlmanacStyle() { ImGui::PopStyleColor(4); }
};

inline void draw_plate(const PlateColors& colors)
{
    const float width = std::min(ImGui::GetContentRegionAvail().x, 560.0f);
    if (width < 80.0f) {
        return;
    }
    const float height = width * 0.40f;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const auto point = [&](float x, float y) { return ImVec2(origin.x + x * width, origin.y + y * height); };
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(point(0, 0), point(1, 1), colors.sky);
    draw->AddCircleFilled(point(0.72f, 0.29f), height * 0.16f, colors.light);
    draw->AddTriangleFilled(point(0.02f, 0.79f), point(0.36f, 0.22f), point(0.66f, 0.79f), colors.peak);
    draw->AddTriangleFilled(point(0.45f, 0.79f), point(0.76f, 0.42f), point(0.98f, 0.79f), colors.peak);
    draw->AddLine(point(0.02f, 0.79f), point(0.36f, 0.22f), colors.light);
    draw->AddLine(point(0.36f, 0.22f), point(0.65f, 0.77f), colors.light);
    draw->AddLine(point(0.45f, 0.79f), point(0.76f, 0.42f), colors.light);
    draw->AddLine(point(0.76f, 0.42f), point(0.98f, 0.79f), colors.light);
    draw->AddRectFilled(point(0, 0.77f), point(1, 1), colors.floor);
    draw->AddBezierCubic(point(0.71f, 0.77f), point(0.22f, 0.84f), point(0.71f, 0.88f),
                         point(0.61f, 0.98f), colors.light, 1.2f);
    draw->AddRect(point(0.012f, 0.03f), point(0.988f, 0.97f), brass);
    ImGui::Dummy(ImVec2(width, height));
}

}  // namespace almanac_detail

inline void FieldAlmanacView::days_input(const char* label, unsigned& days)
{
    int value = static_cast<int>(days);
    if (ImGui::InputInt(label, &value, 1, 10)) {
        days = static_cast<unsigned>(std::clamp(value, 0, static_cast<int>(pywel::max_calendar_season_days)));
        notice = "Draft edited.";
    }
}

inline void FieldAlmanacView::load_saved_profile(HMODULE profile_module)
{
    try {
        const auto addon = pywel::module_path(profile_module);
        if (!addon.has_parent_path()) {
            notice = "Could not find the Almanac folder.";
            return;
        }
        const auto file = pywel::read_calendar_profile_file(addon.parent_path());
        switch (file.status) {
        case pywel::CalendarProfileFileStatus::loaded:
            draft = *file.profile.settings;
            notice = "Saved profile loaded into the draft.";
            break;
        case pywel::CalendarProfileFileStatus::missing:
            notice = "No saved calendar profile beside the Almanac.";
            break;
        case pywel::CalendarProfileFileStatus::unreadable:
            notice = "Could not read the saved calendar profile.";
            break;
        case pywel::CalendarProfileFileStatus::invalid:
            notice = "The saved calendar profile is invalid.";
            break;
        }
    } catch (...) {
        notice = "Could not load the saved calendar profile.";
    }
}

inline void FieldAlmanacView::draw_calendar_preview()
{
    using almanac_detail::draw_plate;
    using almanac_detail::plates;
    using almanac_detail::season_names;

    ImGui::Separator();
    ImGui::TextUnformatted("Calendar preview");
    if (ImGui::InputInt("Preview game day", &preview_day, 1, 10)) {
        preview_day = std::max(1, preview_day);
    }

    const auto reading = pywel::read_calendar(draft, preview_day);
    if (!reading) {
        ImGui::TextUnformatted("Enable a season to preview the calendar.");
        return;
    }

    const auto season = static_cast<std::size_t>(reading->season);
    draw_plate(plates[season]);
    if (const auto day = reading->day) {
        ImGui::Text("%s, day %u of %u", season_names[season], day->number, day->length);
        if (reading->previous_season != reading->season && reading->changeover < 1.0f) {
            const auto previous = static_cast<std::size_t>(reading->previous_season);
            ImGui::Text("Changing from %s", season_names[previous]);
            ImGui::ProgressBar(reading->changeover);
        }
    } else {
        ImGui::Text("Fixed %s", season_names[season]);
    }
    ImGui::Text("Seasonal temperature shift %+.1f C", static_cast<double>(reading->temperature_shift_c));
}

inline void FieldAlmanacView::load_water_draft(HMODULE profile_module)
{
    try {
        const auto addon = pywel::module_path(profile_module);
        if (!addon.has_parent_path()) {
            water_notice = "Could not find the Almanac folder.";
            return;
        }
        const auto file = pywel::read_water_profile_file(addon.parent_path());
        switch (file.status) {
        case pywel::LocalProfileFileStatus::loaded:
            draft_ice = file.preferences->fixed_ice;
            fixed_height = file.preferences->fixed_level_offset.has_value();
            draft_offset = file.preferences->fixed_level_offset.value_or(0.0);
            water_notice = "Saved water profile loaded into the draft.";
            break;
        case pywel::LocalProfileFileStatus::missing:
            water_notice = "No saved water profile beside the Almanac.";
            break;
        case pywel::LocalProfileFileStatus::unreadable:
            water_notice = "Could not read the saved water profile.";
            break;
        case pywel::LocalProfileFileStatus::invalid:
            water_notice = "The saved water profile is invalid.";
            break;
        }
    } catch (...) {
        water_notice = "Could not load the saved water profile.";
    }
}

inline void FieldAlmanacView::draw_water_draft(HMODULE profile_module)
{
    using almanac_detail::height_names;
    using almanac_detail::ice_modes;
    using almanac_detail::ice_names;

    ImGui::Separator();
    ImGui::TextUnformatted("Water draft");
    const auto ice = std::ranges::find(ice_modes, draft_ice);
    int ice_mode = static_cast<int>(ice - ice_modes.begin());
    if (ImGui::Combo("Inland ice", &ice_mode, ice_names.data(), static_cast<int>(ice_names.size()))) {
        draft_ice = ice_modes[static_cast<std::size_t>(ice_mode)];
        water_notice = "Water draft edited.";
    }

    int height_mode = fixed_height ? 1 : 0;
    if (ImGui::Combo("Inland water level", &height_mode, height_names.data(), static_cast<int>(height_names.size()))) {
        fixed_height = height_mode == 1;
        water_notice = "Water draft edited.";
    }
    if (fixed_height) {
        // Presets from the project-authored WaterHeightMenu191. Keep custom
        // values loaded from a profile visible until a new choice is made.
        constexpr std::array presets{-3.0, -2.0, -1.0, -0.5, -0.25, 0.0, 0.25, 0.5, 1.0, 2.0, 3.0};
        char current[32]{};
        std::snprintf(current, sizeof(current), "%+.9g", draft_offset);
        if (ImGui::BeginCombo("Height offset (world units)", current)) {
            for (const double preset : presets) {
                char label[16]{};
                std::snprintf(label, sizeof(label), "%+.2g", preset);
                if (ImGui::Selectable(label, preset == draft_offset)) {
                    draft_offset = preset;
                    water_notice = "Water draft edited.";
                }
                if (preset == draft_offset) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
    } else {
        ImGui::TextUnformatted("Draft inland height uses the authored water level.");
    }
    if (ImGui::Button("Load water profile")) {
        load_water_draft(profile_module);
    }
    ImGui::SameLine();
    if (ImGui::Button("Copy water profile")) {
        try {
            const auto text = pywel::serialize_water_profile(
                {draft_ice, fixed_height ? std::optional{draft_offset} : std::nullopt});
            if (text) {
                ImGui::SetClipboardText(text->c_str());
                water_notice = "Water profile copied. Save it as PywelClimate.water beside the Almanac.";
            } else {
                water_notice = "The water draft is invalid.";
            }
        } catch (...) {
            water_notice = "Could not copy water profile.";
        }
    }
    ImGui::SameLine();
    if (almanac_detail::save_profile_button("Save water profile", water_save.status())) {
        water_save.save(profile_module, WaterPreferences{draft_ice, fixed_height ? std::optional{draft_offset}
                                                                               : std::nullopt});
    }
    if (ImGui::Button("Reset water draft")) {
        draft_ice.reset();
        fixed_height = false;
        draft_offset = 0;
        water_notice = "Water draft reset.";
    }
    almanac_detail::show_save_status(water_save.status());
#if defined(PYWEL_NAS_WATER_DONORS) && defined(PYWEL_NAS_WATER_LIVE)
    ImGui::TextWrapped("Live test at Nas River supports Thick, Solid, and Off at authored height. Other choices are saved for later.");
    ImGui::TextWrapped("%s", nas_water_profile_status());
#else
    ImGui::TextWrapped("Water choices are saved for future use. Live water changes are pending.");
#endif
    if (*water_notice) {
        ImGui::TextWrapped("%s", water_notice);
    }
}

inline void FieldAlmanacView::draw_calendar_draft(HMODULE profile_module)
{
    using almanac_detail::day_labels;
    using almanac_detail::mode_names;
    using almanac_detail::season_names;

    int mode = draft.fixed_season ? static_cast<int>(*draft.fixed_season) + 1 : 0;
    if (ImGui::Combo("Season mode", &mode, mode_names.data(), static_cast<int>(mode_names.size()))) {
        draft.fixed_season = mode ? std::optional{static_cast<pywel::Season>(mode - 1)} : std::nullopt;
        notice = "Draft edited.";
    }
    int first = static_cast<int>(draft.first_season);
    if (ImGui::Combo("First season", &first, season_names.data(), static_cast<int>(season_names.size()))) {
        draft.first_season = static_cast<pywel::Season>(first);
        notice = "Draft edited.";
    }
    days_input("Days to change over", draft.changeover_days);
    for (std::size_t index = 0; index < draft.season_days.size(); ++index) {
        days_input(day_labels[index], draft.season_days[index]);
    }
    ImGui::TextWrapped("Set a season to 0 days to skip it. Save the profile to keep your changes.");
    if (ImGui::Button("Load saved profile")) {
        load_saved_profile(profile_module);
    }
    ImGui::SameLine();
    if (almanac_detail::save_profile_button("Save calendar profile", calendar_save.status())) {
        calendar_save.save(profile_module, draft);
    }
    ImGui::SameLine();
    if (ImGui::Button("Copy profile")) {
        try {
            if (const auto text = pywel::serialize_calendar_profile(draft)) {
                ImGui::SetClipboardText(text->c_str());
                notice = "Profile copied.";
            } else {
                notice = "Enable at least one season to use the calendar.";
            }
        } catch (...) {
            notice = "Could not copy profile.";
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset calendar draft")) {
        draft = {};
        preview_day = 1;
        notice = "Draft reset.";
    }
    almanac_detail::show_save_status(calendar_save.status());
    if (*notice) {
        ImGui::TextWrapped("%s", notice);
    }
    draw_calendar_preview();
}

inline void FieldAlmanacView::draw(HMODULE profile_module)
{
    const almanac_detail::AlmanacStyle style;
    ImGui::TextColored(ImVec4(0.84f, 0.71f, 0.51f, 1.0f), "Field Almanac");
    if (ImGui::BeginTabBar("Almanac sections")) {
        if (ImGui::BeginTabItem("Calendar")) {
            draw_calendar_draft(profile_module);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Water")) {
            draw_water_draft(profile_module);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

}  // namespace pywel::menu
