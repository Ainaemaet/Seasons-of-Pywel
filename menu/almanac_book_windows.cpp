#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <d2d1_1.h>
#include <d3d12.h>
#include <dwrite.h>
#include <dxgi1_5.h>
#include <wrl/client.h>
#include <wincodec.h>

#include "almanac_book_windows.hpp"
#include "almanac_host_windows.hpp"
#include "almanac_profile_save_windows.hpp"
#include "almanac_window_input.hpp"
#if defined(PYWEL_NAS_WATER_DONORS) && defined(PYWEL_NAS_WATER_LIVE)
#include "nas_water_reader_windows.hpp"
#include "nas_water_resources_windows.hpp"
#endif
#ifdef PYWEL_LIVE_SEASONS
#include "native_season_sampler.hpp"
#endif
#ifdef PYWEL_REGIONAL_SNOW
#include "native_snow_weather.hpp"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <charconv>
#include <cwchar>
#include <cstdio>
#include <new>
#include <string_view>
#include <utility>
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

namespace pywel::menu {
namespace {

using Microsoft::WRL::ComPtr;
constexpr float book_width = 1140, book_height = 678;
constexpr unsigned brass = 0xd6b478, ink = 0x151a18, paper = 0xf3e6cb, muted = 0xc6c0aa;
constexpr unsigned rule = 0x645d47, field = 0x252c27, focus = 0xffdc91;
constexpr std::array seasons{L"Spring", L"Summer", L"Autumn", L"Winter"};
constexpr std::array calendar_modes{L"Calendar", L"Spring", L"Summer", L"Autumn", L"Winter"};
constexpr std::array snow_paces{L"Slow", L"Normal", L"Fast"};
constexpr std::array ice_modes{L"Auto", L"Off", L"Thin", L"Thick", L"Solid"};
constexpr std::array ice_notes{
    L"Save Auto for the climate system.",
    L"Restore the original river surface at Nas Riverside.",
    L"A surface of ice over flowing water. Treat it as water.",
    L"Translucent ice with firm collision at Nas Riverside.",
    L"Opaque winter ice with firm collision at Nas Riverside.",
};
constexpr std::array height_modes{L"Authored height", L"Fixed offset"};

enum class Page { calendar, water, wind };
enum class Text { title, heading, body, caption };
enum class Action {
    calendar, water, close_book, season, first_season, preview, changeover,
    spring_days, summer_days, autumn_days, winter_days, ice, height, offset,
    save, load, reset, export_profile, book_size, snow_pace, wind, wind_region, wind_value, wind_inherit,
};

struct Control {
    D2D1_RECT_F rect{};
    Action action{};
    int value = 0;
    bool adjust = false;
    bool enabled = true;
};

D2D1_RECT_F box(float x, float y, float width, float height) noexcept
{
    return D2D1::RectF(x, y, x + width, y + height);
}

bool contains(const D2D1_RECT_F& rect, D2D1_POINT_2F point) noexcept
{
    return point.x >= rect.left && point.x < rect.right && point.y >= rect.top && point.y < rect.bottom;
}

std::wstring_view save_notice(AlmanacProfileSaveStatus status) noexcept
{
    switch (status) {
    case AlmanacProfileSaveStatus::pending: return L"Saving profile...";
    case AlmanacProfileSaveStatus::saved: return L"Profile saved.";
    case AlmanacProfileSaveStatus::invalid: return L"Check the profile values before saving.";
    case AlmanacProfileSaveStatus::failed: return L"Could not save the profile.";
    case AlmanacProfileSaveStatus::idle: return {};
    }
    return {};
}

bool copy_profile(HWND window, const std::string& text)
{
    const std::wstring wide(text.begin(), text.end());
    HGLOBAL storage = GlobalAlloc(GMEM_MOVEABLE, (wide.size() + 1) * sizeof(wchar_t));
    if (!storage) return false;
    auto* buffer = static_cast<wchar_t*>(GlobalLock(storage));
    if (!buffer) {
        GlobalFree(storage);
        return false;
    }
    std::copy_n(wide.c_str(), wide.size() + 1, buffer);
    GlobalUnlock(storage);
    if (!OpenClipboard(window)) {
        GlobalFree(storage);
        return false;
    }
    const bool copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, storage);
    CloseClipboard();
    if (!copied) GlobalFree(storage);
    return copied;
}

class Canvas {
public:
    Canvas(ID2D1RenderTarget& target, ID2D1SolidColorBrush& brush,
           const std::array<ComPtr<IDWriteTextFormat>, 4>& fonts) noexcept
        : target_(target), brush_(brush), fonts_(fonts)
    {}

    void fill(const D2D1_RECT_F& rect, unsigned color, float opacity = 1) const noexcept
    {
        brush_.SetColor(D2D1::ColorF(color, opacity));
        target_.FillRectangle(rect, &brush_);
    }

    void edge(const D2D1_RECT_F& rect, unsigned color, float width = 1) const noexcept
    {
        brush_.SetColor(D2D1::ColorF(color));
        target_.DrawRectangle(rect, &brush_, width);
    }

    void line(float x1, float y1, float x2, float y2, unsigned color, float width = 1) const noexcept
    {
        brush_.SetColor(D2D1::ColorF(color));
        target_.DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), &brush_, width);
    }

    void circle(float x, float y, float radius, unsigned color, bool filled = true) const noexcept
    {
        brush_.SetColor(D2D1::ColorF(color));
        const auto shape = D2D1::Ellipse(D2D1::Point2F(x, y), radius, radius);
        if (filled) target_.FillEllipse(shape, &brush_);
        else target_.DrawEllipse(shape, &brush_);
    }

    void text(std::wstring_view value, const D2D1_RECT_F& rect, Text size = Text::body,
              unsigned color = paper, bool center = false) const noexcept
    {
        if (value.empty()) return;
        auto& font = *fonts_[static_cast<std::size_t>(size)].Get();
        font.SetTextAlignment(center ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
        brush_.SetColor(D2D1::ColorF(color));
        target_.DrawText(value.data(), static_cast<UINT32>(value.size()), &font, rect, &brush_, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    void plate(const D2D1_RECT_F& rect, std::size_t season) const noexcept
    {
        constexpr std::array skies{0x495d51u, 0x69533bu, 0x694a43u, 0x354b57u};
        constexpr std::array highlights{0xdad7a0u, 0xf2d28eu, 0xf1ba8au, 0xd9e8e6u};
        const float w = rect.right - rect.left, h = rect.bottom - rect.top;
        const auto x = [&](float v) { return rect.left + w * v; };
        const auto y = [&](float v) { return rect.top + h * v; };
        fill(rect, skies[season]);
        target_.PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        const auto light = highlights[season];
        for (int ring = 16; ring > 0; --ring) {
            brush_.SetColor(D2D1::ColorF(light, .013f));
            const float radius = h * (.18f + .012f * static_cast<float>(ring));
            target_.FillEllipse(D2D1::Ellipse(D2D1::Point2F(x(.66f), y(.32f)), radius, radius), &brush_);
        }
        circle(x(.66f), y(.32f), h * .18f, light);
        circle(x(.66f), y(.32f), h * .216f, light, false);
        circle(x(.66f), y(.32f), h * .249f, light, false);
        constexpr std::array points{.14f, .22f, .31f, .46f, .58f, .76f, .84f};
        for (std::size_t i = 0; i < points.size(); ++i) {
            const float sx = x(points[i]), sy = y(.15f + .043f * static_cast<float>(i % 4));
            line(sx - 3, sy, sx + 3, sy, light);
            line(sx, sy - 3, sx, sy + 3, light);
        }
        constexpr std::array ridge{.86f, .69f, .75f, .49f, .61f, .58f, .80f, .73f, .87f};
        for (std::size_t i = 0; i + 1 < ridge.size(); ++i) {
            const auto u = static_cast<float>(i) / 8, v = static_cast<float>(i + 1) / 8;
            line(x(u), y(ridge[i]), x(v), y(ridge[i + 1]), light, 1.4f);
            for (int hatch = 1; hatch < 9; ++hatch) {
                const auto t = static_cast<float>(hatch) / 9;
                const auto px = x(std::lerp(u, v, t)), py = y(std::lerp(ridge[i], ridge[i + 1], t));
                line(px, py + 3, px - 9, std::min(py + 28, y(.89f)), 0xb3ab8e);
            }
        }
        fill(box(x(0), y(.89f), w, h * .11f), 0x26332e);
        line(x(.07f), y(.96f), x(.93f), y(.96f), light);
        target_.PopAxisAlignedClip();
        edge(rect, brass);
    }

private:
    ID2D1RenderTarget& target_;
    ID2D1SolidColorBrush& brush_;
    const std::array<ComPtr<IDWriteTextFormat>, 4>& fonts_;
};

}  // namespace

struct AlmanacBook::View {
    Page page = Page::calendar;
    CalendarSettings calendar{};
    WaterPreferences water{};
    int preview_day = 1;
    double offset = 0;
    AlmanacProfileSave calendar_save, water_save;
    std::wstring_view notice{};
    std::array<Control, 48> controls{};
    std::size_t count = 0, selected = 0;
    std::optional<std::size_t> pressed;
    std::optional<Action> edit_action;
    std::array<wchar_t, 16> digits{};
    std::size_t digit_count = 0;
    D2D1_POINT_2F pointer{-100, -100};
    bool using_pointer = false, controller = false, loaded = false, close = false;
    bool shift = false, control_held = false, dragging_offset = false, number_invalid = false;
    float scale = 1, origin_x = 0, origin_y = 0;
    std::size_t book_size = 1;
    std::size_t wind_region = 0;
    HWND window = nullptr;
#ifdef PYWEL_REGIONAL_SNOW
    std::optional<SeasonalFieldWeather> field_weather;
    ULONGLONG next_weather_read = 0;
#endif

    AlmanacProfileSave& save() noexcept { return page == Page::water ? water_save : calendar_save; }

    void load(HMODULE module, bool report)
    {
        const auto directory = module_path(module).parent_path();
        if (directory.empty()) {
            if (report) notice = L"Could not locate the profile folder.";
            return;
        }
        if (page != Page::water) {
            const auto file = read_calendar_profile_file(directory);
            if (file.status == CalendarProfileFileStatus::loaded) {
                calendar = *file.profile.settings;
                if (report) notice = L"Calendar profile loaded.";
            } else if (report) {
                notice = file.status == CalendarProfileFileStatus::missing
                    ? L"No saved calendar profile." : L"Could not load the calendar profile.";
            }
        } else {
            const auto file = read_water_profile_file(directory);
            if (file.status == LocalProfileFileStatus::loaded) {
                water = *file.preferences;
                offset = water.fixed_level_offset.value_or(0);
                if (report) notice = L"Water profile loaded.";
            } else if (report) {
                notice = file.status == LocalProfileFileStatus::missing
                    ? L"No saved water profile." : L"Could not load the water profile.";
            }
        }
    }

    void select_page(Page next) noexcept
    {
        if (page != next) {
            page = next;
            notice = {};
            selected = static_cast<std::size_t>(next);
            pressed.reset();
            edit_action.reset();
        }
    }

    void begin_number(Action action) noexcept
    {
        if (edit_action == action) return;
        edit_action = action;
        digits[0] = L'\0';
        digit_count = 0;
        number_invalid = false;
    }

    bool commit_number()
    {
        if (!edit_action) return true;
        if (!digit_count) {
            edit_action.reset();
            return true;
        }
        std::array<char, 16> ascii{};
        std::transform(digits.begin(), digits.begin() + digit_count, ascii.begin(),
                       [](wchar_t digit) { return static_cast<char>(digit); });
        const auto* first = ascii.data() + (ascii[0] == '+');
        const auto* last = ascii.data() + digit_count;
        double value = 0;
        const auto result = std::from_chars(first, last, value, std::chars_format::fixed);
        if (result.ec != std::errc{} || result.ptr != last || !std::isfinite(value)) {
            number_invalid = true;
            return false;
        }
        number_invalid = false;
        const auto action = *edit_action;
        edit_action.reset();
        if (action == Action::offset) {
            offset = std::clamp(value, -max_water_level_offset, max_water_level_offset);
            water.fixed_level_offset = offset;
        } else if (action == Action::preview) {
            preview_day = static_cast<int>(std::clamp(value, 1.0, 3650.0));
            return true;
        } else if (action == Action::wind_value) {
            calendar.wind_percent[wind_region] = static_cast<unsigned>(
                std::clamp(value,0.0,static_cast<double>(max_wind_percent)));
        } else {
            const auto days = static_cast<unsigned>(std::clamp(value, 0.0, static_cast<double>(max_calendar_season_days)));
            if (action == Action::changeover) {
                calendar.changeover_days = days;
            } else {
                calendar.season_days[static_cast<std::size_t>(action) - static_cast<std::size_t>(Action::spring_days)] = days;
            }
        }
        notice = L"Unsaved changes";
        return true;
    }

    void type_number(Action action, char32_t character)
    {
        const bool digit = character >= U'0' && character <= U'9';
        if (!digit && (action != Action::offset || (character != U'.' && character != U'-' && character != U'+'))) return;
        begin_number(action);
        if ((character == U'-' || character == U'+') && digit_count) return;
        if (character == U'.' && std::wstring_view(digits.data(), digit_count).find(L'.') != std::wstring_view::npos) return;
        if (digit_count + 1 < digits.size()) {
            digits[digit_count++] = static_cast<wchar_t>(character);
            digits[digit_count] = L'\0';
            number_invalid = false;
        }
    }

    void adjust(const Control& control, int step)
    {
        switch (control.action) {
        case Action::preview:
            preview_day = std::clamp(preview_day + step, 1, 3650);
            return;
        case Action::changeover:
            calendar.changeover_days = static_cast<unsigned>(std::clamp(
                static_cast<int>(calendar.changeover_days) + step, 0, static_cast<int>(max_calendar_season_days)));
            break;
        case Action::spring_days: case Action::summer_days: case Action::autumn_days: case Action::winter_days: {
            auto& days = calendar.season_days[static_cast<std::size_t>(control.action) - static_cast<std::size_t>(Action::spring_days)];
            days = static_cast<unsigned>(std::clamp(static_cast<int>(days) + step, 0, static_cast<int>(max_calendar_season_days)));
            break;
        }
        case Action::offset:
            offset = std::clamp(std::round((offset + .05 * step) * 20) / 20, -max_water_level_offset, max_water_level_offset);
            water.fixed_level_offset = offset;
            break;
        case Action::wind_value: {
            const auto speed = static_cast<int>(calendar.wind_percent[wind_region].value_or(100));
            calendar.wind_percent[wind_region] = static_cast<unsigned>(
                std::clamp(speed+5*step,0,static_cast<int>(max_wind_percent)));
            break;
        }
        default: return;
        }
        notice = L"Unsaved changes";
    }

    void activate(HMODULE module, const Control& control)
    {
        switch (control.action) {
        case Action::calendar: select_page(Page::calendar); return;
        case Action::water: select_page(Page::water); return;
        case Action::wind: select_page(Page::wind); return;
        case Action::wind_region:
            wind_region = static_cast<std::size_t>(control.value);
            return;
        case Action::wind_inherit:
            calendar.wind_percent[wind_region].reset();
            break;
        case Action::close_book: close = true; return;
        case Action::book_size: book_size = (book_size + 1) % 3; return;
        case Action::save:
            notice = {};
            if (page == Page::water) water_save.save(module, water);
            else calendar_save.save(module, calendar);
            return;
        case Action::load: load(module, true); return;
        case Action::reset:
            if (page == Page::water) { water = {}; offset = 0; }
            else if (page == Page::wind) calendar.wind_percent = {};
            else {
                const auto wind = calendar.wind_percent;
                calendar = {};
                calendar.wind_percent = wind;
                preview_day = 1;
            }
            break;
        case Action::export_profile: {
            const auto text = page == Page::water ? serialize_water_profile(water) : serialize_calendar_profile(calendar);
            notice = text && copy_profile(window, *text) ? L"Profile copied to the clipboard." : L"Could not copy the profile.";
            return;
        }
        case Action::season:
            calendar.fixed_season = control.value ? std::optional{static_cast<Season>(control.value - 1)} : std::nullopt;
            break;
        case Action::first_season: calendar.first_season = static_cast<Season>(control.value); break;
        case Action::snow_pace: calendar.snow_pace = static_cast<SnowPace>(control.value); break;
        case Action::ice:
            water.fixed_ice = control.value ? std::optional{static_cast<IceCover>(control.value - 1)} : std::nullopt;
            break;
        case Action::height: water.fixed_level_offset = control.value ? std::optional{offset} : std::nullopt; break;
        default: adjust(control, control.value); return;
        }
        notice = L"Unsaved changes";
    }

    std::optional<std::size_t> hit() const noexcept
    {
        for (std::size_t i = 0; i < count; ++i) {
            if (controls[i].enabled && contains(controls[i].rect, pointer)) return i;
        }
        return std::nullopt;
    }

    void move_tab(int direction) noexcept
    {
        for (std::size_t i = 0; i < count; ++i) {
            selected = direction > 0 ? (selected + 1) % count : (selected + count - 1) % count;
            if (controls[selected].enabled) return;
        }
    }

    void move_direction(float dx, float dy) noexcept
    {
        const auto center = [](const D2D1_RECT_F& rect) {
            return D2D1::Point2F((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
        };
        const auto from = center(controls[selected].rect);
        auto next = selected;
        float best = 1.0e6f;
        for (std::size_t i = 0; i < count; ++i) {
            if (!controls[i].enabled) continue;
            const auto to = center(controls[i].rect);
            const float x = to.x - from.x, y = to.y - from.y;
            const float forward = x * dx + y * dy;
            if (forward <= 1) continue;
            const float across = std::abs(y * dx - x * dy);
            const float score = forward + 3 * across;
            if (score < best) {
                best = score;
                next = i;
            }
        }
        selected = next;
    }

    void key_input(HMODULE module, const AlmanacInputFrame::KeyEvent& key)
    {
        using Key = AlmanacKey;
        if (key.key == Key::shift || key.key == Key::control) {
            (key.key == Key::shift ? shift : control_held) = key.down;
            return;
        }
        // The game can omit WM_CHAR. Numeric entry uses the same owned key
        // presses as navigation, so translated characters cannot double them.
        if (!count || !key.down || key.character) return;
        const auto control = controls[selected];
        using_pointer = false;
        if (control.adjust && !control_held && key.key >= Key::zero && key.key <= Key::decimal) {
            constexpr std::u32string_view numeric_keys = U"0123456789-+.";
            type_number(control.action, numeric_keys[static_cast<unsigned>(key.key) - static_cast<unsigned>(Key::zero)]);
            return;
        }
        if (edit_action) {
            switch (key.key) {
            case Key::escape: case Key::pad_cancel:
                edit_action.reset();
                return;
            case Key::enter: case Key::pad_accept:
                commit_number();
                return;
            case Key::backspace:
                if (digit_count) digits[--digit_count] = L'\0';
                number_invalid = false;
                return;
            case Key::a:
                if (!control_held) return;
                [[fallthrough]];
            case Key::erase:
                digit_count = 0;
                digits[0] = L'\0';
                number_invalid = false;
                return;
            case Key::tab: case Key::up: case Key::down:
            case Key::pad_up: case Key::pad_down:
            case Key::pad_left_shoulder: case Key::pad_right_shoulder:
                if (!commit_number()) return;
                break;
            default: return;
            }
        }
        switch (key.key) {
        case Key::escape: case Key::pad_cancel: close = true; break;
        case Key::pad_left_shoulder: case Key::pad_right_shoulder:
            select_page(static_cast<Page>((static_cast<unsigned>(page)
                + (key.key == Key::pad_left_shoulder ? 2u : 1u)) % 3u));
            layout(nullptr);
            break;
        case Key::tab: move_tab(shift ? -1 : 1); break;
        case Key::down: case Key::pad_down: move_direction(0, 1); break;
        case Key::up: case Key::pad_up: move_direction(0, -1); break;
        case Key::left: case Key::pad_left:
            if (control.adjust) adjust(control, -1); else move_direction(-1, 0);
            break;
        case Key::right: case Key::pad_right:
            if (control.adjust) adjust(control, 1); else move_direction(1, 0);
            break;
        case Key::page_up: if (control.adjust) adjust(control, 10); break;
        case Key::page_down: if (control.adjust) adjust(control, -10); break;
        case Key::enter: case Key::space: case Key::pad_accept:
            if (!control.enabled) break;
            if (control.adjust) {
                if (key.key == Key::enter) begin_number(control.action);
            } else {
                activate(module, control);
                layout(nullptr);
            }
            break;
        default: break;
        }
    }

    void pointer_input(HMODULE module, const AlmanacInputFrame::PointerEvent& event)
    {
        using_pointer = true;
        pointer = book_point(event.x, event.y);
        const auto hovered = hit();
        if (event.button == 0 && event.down) {
            pressed.reset();
            dragging_offset = false;
            if (hovered) {
                const auto& control = controls[*hovered];
                dragging_offset = control.adjust && control.action == Action::offset
                    && pointer.y >= control.rect.bottom - 12;
                if (control.adjust && !dragging_offset && edit_action == control.action) return;
            }
            if (!commit_number()) {
                dragging_offset = false;
                return;
            }
            pressed = hovered;
            if (pressed) selected = *pressed;
        }
        if (dragging_offset && pressed && *pressed < count) {
            const auto rect = controls[*pressed].rect;
            const auto ratio = std::clamp(static_cast<double>((pointer.x - rect.left) / (rect.right - rect.left)), 0.0, 1.0);
            offset = std::round(std::lerp(-max_water_level_offset, max_water_level_offset, ratio) * 20) / 20;
            water.fixed_level_offset = offset;
            notice = L"Unsaved changes";
        }
        if (event.button == 0 && !event.down) {
            const bool dragged = std::exchange(dragging_offset, false);
            const auto click = std::exchange(pressed, std::nullopt);
            if (click && click == hovered && !dragged) {
                const auto control = controls[*click];
                if (control.adjust) {
                    begin_number(control.action);
                } else {
                    activate(module, control);
                    layout(nullptr);
                }
            }
        } else if (event.wheel && hovered && controls[*hovered].adjust && commit_number()) {
            adjust(controls[*hovered], event.wheel > 0 ? 1 : -1);
        }
    }

    D2D1_POINT_2F book_point(float x, float y) const noexcept
    {
        return D2D1::Point2F((x - origin_x) / scale, (y - origin_y) / scale);
    }

    void input(HMODULE module, const AlmanacInputFrame& frame)
    {
        controller = frame.controller;
        if (frame.reset) {
            pressed.reset();
            pointer = {-100, -100};
            shift = control_held = using_pointer = dragging_offset = false;
            edit_action.reset();
        }
        std::size_t key = 0, mouse = 0;
        while (!close && (key < frame.key_count || mouse < frame.pointer_count)) {
            if (mouse < frame.pointer_count
                && (key == frame.key_count || frame.pointer[mouse].order < frame.keys[key].order)) {
                pointer_input(module, frame.pointer[mouse++]);
            } else {
                key_input(module, frame.keys[key++]);
            }
        }
    }

    void button(const Canvas* canvas, const Control& control, std::wstring_view label,
                bool active = false, bool primary = false)
    {
        const auto index = count++;
        controls[index] = control;
        if (!canvas) return;
        const bool editing = control.adjust && edit_action == control.action;
        const bool focused = editing || (!using_pointer && index == selected);
        const bool hover = using_pointer && control.enabled && contains(control.rect, pointer);
        const unsigned background = primary ? 0x695137 : active ? 0x49402e : hover || focused ? 0x384238 : field;
        canvas->fill(control.rect, background, control.enabled ? 1.0f : .55f);
        canvas->edge(control.rect, focused || hover ? focus : active || primary ? brass : rule, focused ? 2.0f : 1.0f);
        canvas->text(label, control.rect, Text::body, control.enabled ? paper : muted, true);
    }

    template<std::size_t N>
    void choices(const Canvas* canvas, float y, Action action, const std::array<const wchar_t*, N>& labels,
                 int active, float left = 424, float width = 674)
    {
        const float cell = (width - 8 * (N - 1)) / N;
        for (std::size_t i = 0; i < N; ++i) {
            button(canvas, {box(left + static_cast<float>(i) * (cell + 8), y, cell, 44), action, static_cast<int>(i)},
                   labels[i], active == static_cast<int>(i));
        }
    }

    void stepper(const Canvas* canvas, float y, float x, float width, Action action,
                 std::wstring_view label, int value)
    {
        if (canvas) canvas->text(label, box(x, y, width - 146, 41));
        button(canvas, {box(x + width - 132, y, 40, 41), action, -1}, L"\u2212");
        wchar_t number[16]{};
        std::swprintf(number, std::size(number), L"%d", value);
        button(canvas, {box(x + width - 88, y, 44, 41), action, 0, true},
               edit_action == action ? (digit_count ? digits.data() : L"Type") : number);
        button(canvas, {box(x + width - 40, y, 40, 41), action, 1}, L"+");
    }

    void calendar_page(const Canvas* canvas)
    {
        if (canvas) {
            canvas->text(L"Calendar", box(424, 110, 260, 44), Text::heading, brass);
#ifdef PYWEL_REGIONAL_SNOW
            const auto now = GetTickCount64();
            if (now >= next_weather_read) {
                field_weather = nearby_seasonal_weather();
                next_weather_read = now + 250;
            }
            if (field_weather) {
                const auto [rain, snow] = field_weather->precipitation;
                const wchar_t* conditions = snow > 0 ? (rain > 0 ? L"Rain & snow" : L"Snow")
                                                     : (rain > 0 ? L"Rain" : L"Dry");
                wchar_t ground[40]{};
                if (const auto cover = field_weather->ground) {
                    std::swprintf(ground, std::size(ground), L"  \u00b7  Cover %u%%  \u00b7  Depth %u%%",
                                  (100u * cover->cover + 127u) / 255u, (100u * cover->depth + 127u) / 255u);
                }
                wchar_t local[96]{};
                std::swprintf(local, std::size(local), L"%ls  \u00b7  %.1f \u00b0C daily high%ls",
                              conditions, field_weather->day_high, ground);
#ifdef PYWEL_SEASONAL_PRECIPITATION
                const auto label = field_weather->projected_precipitation ? L"Seasonal weather estimate" : L"Weather source";
                canvas->text(label, box(424, 18, 280, 23), Text::caption, muted);
#endif
                canvas->text(local, box(424, 45, 552, 34), Text::caption, muted);
            }
#endif
            canvas->text(L"Snow buildup & melt", box(710, 83, 285, 27), Text::caption, muted);
            canvas->text(L"Season mode", box(424, 160, 650, 27), Text::caption, muted);
        }
        choices(canvas, 111, Action::snow_pace, snow_paces, static_cast<int>(calendar.snow_pace), 710, 388);
        choices(canvas, 191, Action::season, calendar_modes, calendar.fixed_season ? static_cast<int>(*calendar.fixed_season) + 1 : 0);
        if (canvas) canvas->text(L"Starting season", box(424, 248, 650, 27), Text::caption, muted);
        choices(canvas, 277, Action::first_season, seasons, static_cast<int>(calendar.first_season));
        for (std::size_t i = 0; i < seasons.size(); ++i) {
            stepper(canvas, 354 + 54 * static_cast<float>(i / 2), 424 + 348 * static_cast<float>(i % 2), 326,
                    static_cast<Action>(static_cast<int>(Action::spring_days) + static_cast<int>(i)),
                    seasons[i], static_cast<int>(calendar.season_days[i]));
        }
        stepper(canvas, 474, 424, 326, Action::changeover, L"Changeover days", static_cast<int>(calendar.changeover_days));
        stepper(canvas, 474, 772, 326, Action::preview, L"Preview game day", preview_day);
        if (canvas) {
            const wchar_t* note = L"Season lengths are in days. Set a season to 0 to skip it.";
#ifdef PYWEL_LIVE_SEASONS
            const auto observation = observe_native_season();
            wchar_t sampled[96]{};
            switch (observation.status) {
            case NativeSeasonSamplerStatus::unavailable: break;
            case NativeSeasonSamplerStatus::clock_unavailable: note = L"Game day unavailable. Fixed seasons are available."; break;
            case NativeSeasonSamplerStatus::waiting_for_day: note = L"Waiting for the loaded field's game day."; break;
            case NativeSeasonSamplerStatus::waiting_for_sample: note = L"Waiting for the game to sample the saved season."; break;
            case NativeSeasonSamplerStatus::snow_sample_refused: note = L"Snow update reached. Its climate sample could not be verified."; break;
            case NativeSeasonSamplerStatus::snow_sampled: {
                const auto texture = last_nas_climate_texture_request();
                note = texture == 1 ? L"Temperature sampled. Last map request used Nas Winter."
                    : texture == 0 ? L"Temperature sampled. Last map request used the native climate."
                    : L"Temperature sampled. Waiting for the climate texture request.";
                break;
            }
            case NativeSeasonSamplerStatus::sampled:
                if (observation.game_day && observation.season) {
                    std::swprintf(sampled, std::size(sampled), L"Game day %u  \u00b7  %ls temperature sampled",
                        observation.game_day, seasons[static_cast<std::size_t>(*observation.season)]);
                    note = sampled;
                } else {
                    note = L"Season temperature sampled. Waiting for a snow update to use it.";
                }
                break;
            }
#endif
            canvas->text(note, box(424, 525, 672, 30), Text::caption, muted);
        }
    }

    void water_page(const Canvas* canvas)
    {
        const auto ice = water.fixed_ice ? static_cast<int>(*water.fixed_ice) + 1 : 0;
        if (canvas) {
            canvas->text(L"Rivers & Ice", box(424, 110, 650, 44), Text::heading, brass);
            canvas->text(L"Inland ice", box(424, 160, 650, 27), Text::caption, muted);
        }
        choices(canvas, 191, Action::ice, ice_modes, ice);
        if (canvas) {
            canvas->text(ice_notes[static_cast<std::size_t>(ice)], box(424, 244, 674, 44), Text::caption, muted);
            canvas->text(L"Water level", box(424, 299, 650, 27), Text::caption, muted);
        }
        choices(canvas, 330, Action::height, height_modes, water.fixed_level_offset ? 1 : 0);
        if (water.fixed_level_offset) {
            button(canvas, {box(424, 387, 52, 42), Action::offset, -1}, L"\u2212");
            wchar_t number[32]{};
            std::swprintf(number, std::size(number), L"%+.2f world units", offset);
            button(canvas, {box(486, 387, 550, 42), Action::offset, 0, true},
                   edit_action == Action::offset ? (digit_count ? digits.data() : L"Type") : number);
            button(canvas, {box(1046, 387, 52, 42), Action::offset, 1}, L"+");
            if (canvas) {
                const float x = 486 + 550 * static_cast<float>((offset + 3) / 6);
                canvas->line(486, 425, x, 425, brass, 3);
            }
        }
        if (canvas) {
            std::wstring_view note = L"Live test at Nas Riverside, at the original waterline.";
#if defined(PYWEL_NAS_WATER_DONORS) && defined(PYWEL_NAS_WATER_LIVE)
            if (const auto* catalog = published_climate_catalog()) {
                const auto progress = catalog->waterfall_status();
                if (!progress.empty()) note = progress;
            }
#endif
            if (water.fixed_level_offset && offset != 0)
                note = L"Offsets are saved for later. Choose Authored height for the Nas Riverside test.";
            canvas->text(note, box(424, 443, 674, 42), Text::caption, muted);
            canvas->line(424, 486, 1098, 486, rule);
#if defined(PYWEL_NAS_WATER_DONORS) && defined(PYWEL_NAS_WATER_LIVE)
            const std::string_view status = nas_water_profile_status();
            std::array<wchar_t, 256> wide{};
            const auto length = std::min(status.size(), wide.size());
            std::copy_n(status.begin(), length, wide.begin());
            canvas->text({wide.data(), length}, box(424, 491, 674, 57), Text::body, paper);
#else
            canvas->text(L"Water choices are saved to the profile.", box(424, 491, 674, 57), Text::body, paper);
#endif
        }
    }

    void wind_page(const Canvas* canvas)
    {
        constexpr std::array labels{L"Everywhere", L"Hernand", L"Pailune", L"Demeniss", L"Delesyia",
            L"Crimson Desert", L"Mountains", L"Desert terrain", L"Settlements"};
        static_assert(labels.size()==static_cast<std::size_t>(WindRegion::count));
        if (canvas) {
            canvas->text(L"Wind", box(424, 110, 260, 44), Text::heading, brass);
            canvas->text(L"Choose where the rule applies", box(424, 160, 650, 27), Text::caption, muted);
        }
        for (std::size_t index=0; index<labels.size(); ++index) {
            const float x=424+227*static_cast<float>(index%3);
            const float y=190+55*static_cast<float>(index/3);
            button(canvas, {box(x,y,220,44),Action::wind_region,static_cast<int>(index)}, labels[index],
                   index==wind_region);
        }
        const auto percent=calendar.wind_percent[wind_region];
        wchar_t value[20]{};
        if (percent) std::swprintf(value,std::size(value),L"%u%%",*percent);
        if (canvas) canvas->text(L"Wind strength",box(424,382,260,42));
        button(canvas, {box(620,382,44,42),Action::wind_value,-1}, L"\u2212");
        button(canvas, {box(672,382,114,42),Action::wind_value,0,true},
               edit_action==Action::wind_value ? (digit_count ? digits.data() : L"Type") : (percent ? value : L"Inherited"));
        button(canvas, {box(794,382,44,42),Action::wind_value,1}, L"+");
        button(canvas, {box(866,382,232,42),Action::wind_inherit,0,false,percent.has_value()}, L"Use inherited");
        if (canvas) {
            canvas->text(L"100% uses the game's authored wind. Terrain rules take priority over province rules.",
                         box(424,448,674,58), Text::caption, muted);
        }
    }

    void layout(const Canvas* canvas)
    {
        count = 0;
        if (canvas) {
            canvas->fill(box(0, 0, book_width, book_height), ink);
            canvas->fill(box(18, 18, 365, 642), 0x202823);
            canvas->edge(box(2, 2, 1136, 674), brass, 2);
            canvas->edge(box(10, 10, 1120, 658), rule);
            for (const float x : {14.0f, 1126.0f}) {
                for (const float y : {14.0f, 664.0f}) {
                    const float sx = x < book_width / 2 ? 1.0f : -1.0f;
                    const float sy = y < book_height / 2 ? 1.0f : -1.0f;
                    canvas->line(x, y, x + 30 * sx, y, brass);
                    canvas->line(x, y, x, y + 30 * sy, brass);
                    canvas->circle(x + 8 * sx, y + 8 * sy, 3, brass, false);
                }
            }
            canvas->line(391, 22, 391, 654, brass);
            canvas->line(398, 22, 398, 654, rule);
            canvas->text(L"Field Almanac", box(40, 35, 335, 61), Text::title, paper);
            canvas->line(42, 103, 356, 103, rule);
            const auto reading = read_calendar(calendar, preview_day);
            const auto season = reading ? static_cast<std::size_t>(reading->season) : 0;
            canvas->plate(box(42, 286, 314, 190), season);
            if (reading) {
                wchar_t name[96]{};
                if (const auto day = reading->day) {
                    std::swprintf(name, std::size(name), L"%ls \u00b7 Day %u of %u", seasons[season], day->number, day->length);
                } else {
                    std::swprintf(name, std::size(name), L"Fixed %ls", seasons[season]);
                }
                canvas->text(name, box(42, 494, 314, 37), Text::heading, brass);
                std::swprintf(name, std::size(name), L"Day %d preview \u00b7 %+.1f \u00b0C", preview_day,
                              static_cast<double>(reading->temperature_shift_c));
                canvas->text(name, box(42, 540, 314, 33), Text::caption, muted);
                if (reading->changeover < 1 && reading->previous_season != reading->season) {
                    std::swprintf(name, std::size(name), L"Changing from %ls \u00b7 %.0f%%",
                                  seasons[static_cast<std::size_t>(reading->previous_season)],
                                  static_cast<double>(reading->changeover) * 100);
                    canvas->text(name, box(42, 574, 314, 32), Text::caption, muted);
                }
            } else {
                canvas->text(L"Enable a season to preview.", box(42, 497, 314, 35), Text::caption, muted);
            }
            canvas->text(controller ? L"LB / RB   Turn page   \u00b7   B   Close" : L"Tab   Navigate   \u00b7   Esc   Close",
                         box(42, 613, 314, 32), Text::caption, muted);
        }
        button(canvas, {box(42, 125, 314, 43), Action::calendar}, L"Calendar", page == Page::calendar);
        button(canvas, {box(42, 180, 314, 43), Action::water}, L"Rivers & Ice", page == Page::water);
        button(canvas, {box(42, 235, 314, 43), Action::wind}, L"Wind", page == Page::wind);
        button(canvas, {box(1000, 40, 98, 42), Action::close_book}, L"Close");
        if (page == Page::calendar) calendar_page(canvas);
        else if (page == Page::water) water_page(canvas);
        else wind_page(canvas);
        const bool ready = save().status() != AlmanacProfileSaveStatus::pending;
        if (canvas) {
            canvas->line(424, 562, 1098, 562, rule);
            const auto status = edit_action ? (number_invalid ? L"Enter a valid number." : L"Type a value  \u00b7  Enter to apply  \u00b7  Esc to cancel")
                : notice.empty() ? save_notice(save().status()) : notice;
            canvas->text(status,
                         box(424, 618, 670, 32), Text::caption, muted);
        }
        button(canvas, {box(424, 574, 244, 42), Action::save, 0, false, ready},
               page == Page::water ? L"Save water profile" : L"Save calendar profile", false, true);
        button(canvas, {box(680, 574, 130, 42), Action::load, 0, false, ready}, L"Load saved");
        button(canvas, {box(822, 574, 125, 42), Action::reset}, L"Reset draft");
        button(canvas, {box(959, 574, 139, 42), Action::export_profile}, L"Copy profile");
        constexpr std::array sizes{L"Size  Small", L"Size  Medium", L"Size  Large"};
        button(canvas, {box(42, 609, 145, 37), Action::book_size}, sizes[book_size]);
        if (selected >= count || !controls[selected].enabled) {
            selected = static_cast<std::size_t>(page);
        }
    }
};

namespace {

constexpr UINT book_pixels_w = static_cast<UINT>(book_width);
constexpr UINT book_pixels_h = static_cast<UINT>(book_height);
constexpr auto book_format = DXGI_FORMAT_B8G8R8A8_UNORM;

void report_book_failure(const char* step, HRESULT result) noexcept
{
#ifndef PYWEL_ALMANAC_BOOK_REPLAY
    report_almanac_draw_failure(step, result);
#else
    (void)step;
    (void)result;
#endif
}

bool check_book(HRESULT result, const char* step) noexcept
{
    if (SUCCEEDED(result)) return true;
    report_book_failure(step, result);
    return false;
}

struct BookRectangle {
    float left, top, width, height, scale;
};

BookRectangle center_book(float width, float height, std::size_t size) noexcept
{
    constexpr std::array fractions{.69f, .81f, .94f};
    const auto fraction = fractions[size];
    const float scale = fraction * std::min(width / book_width, height / book_height);
    const float w = book_width * scale, h = book_height * scale;
    return {(width - w) / 2, (height - h) / 2, w, h, scale};
}

std::optional<D2D1_POINT_2F> current_pointer(HWND window, float width, float height) noexcept
{
    POINT point{};
    RECT client{};
    if (!window || GetForegroundWindow() != window || !GetCursorPos(&point)
        || !ScreenToClient(window, &point) || !GetClientRect(window, &client)
        || !PtInRect(&client, point)) {
        return std::nullopt;
    }
    return D2D1::Point2F(width * static_cast<float>(point.x) / static_cast<float>(client.right),
                         height * static_cast<float>(point.y) / static_cast<float>(client.bottom));
}

std::optional<UINT> book_encoding(DXGI_FORMAT format, std::uint32_t color_space) noexcept
{
    if (format == DXGI_FORMAT_R16G16B16A16_FLOAT) return 2;
    if (format == DXGI_FORMAT_R10G10B10A2_UNORM) {
        if (color_space == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) return 1;
        if (color_space != DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709) return std::nullopt;
        return 0;
    }
    if (format == DXGI_FORMAT_R8G8B8A8_UNORM || format == book_format) return 0;
    return std::nullopt;
}

D3D12_RESOURCE_BARRIER transition(ID3D12Resource* texture, D3D12_RESOURCE_STATES before,
                                  D3D12_RESOURCE_STATES after) noexcept
{
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {texture, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    return barrier;
}

struct BookComApartment {
    HRESULT status = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~BookComApartment() { if (SUCCEEDED(status)) CoUninitialize(); }
};

}  // namespace

struct AlmanacBook::Resources {
    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1RenderTarget> drawing;
    ComPtr<ID2D1SolidColorBrush> brush;
    std::array<ComPtr<IDWriteTextFormat>, 4> fonts;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pipeline;
    ComPtr<ID3D12DescriptorHeap> heap;
    struct Buffer {
        ComPtr<ID3D12Resource> texture;
        ComPtr<ID3D12Resource> upload;
        D3D12_GPU_DESCRIPTOR_HANDLE descriptor{};
    };
    std::array<Buffer, DXGI_MAX_SWAP_CHAIN_BUFFERS> buffers;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    UINT64 upload_bytes = 0;
    std::uint32_t count = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;

    bool prepare_bitmap() noexcept
    {
        const BookComApartment apartment;
        if (apartment.status != RPC_E_CHANGED_MODE && !check_book(apartment.status, "initialize book COM"))
            return false;
        ComPtr<IWICImagingFactory> wic;
        ComPtr<ID2D1Factory> factory;
        ComPtr<IDWriteFactory> writing;
        const auto properties = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(book_format, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        if (!check_book(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)),
                        "create book bitmap factory")
            || !check_book(wic->CreateBitmap(book_pixels_w, book_pixels_h, GUID_WICPixelFormat32bppPBGRA,
                                           WICBitmapCacheOnLoad, &bitmap), "create book bitmap")
            || !check_book(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, factory.GetAddressOf()),
                           "create book drawing factory")
            || !check_book(factory->CreateWicBitmapRenderTarget(bitmap.Get(), properties, &drawing),
                           "create software book target")
            || !check_book(drawing->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &brush),
                           "create book brush")
            || !check_book(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                              reinterpret_cast<IUnknown**>(writing.GetAddressOf())), "create book text factory")) {
            return false;
        }

        constexpr std::array sizes{43.0f, 27.0f, 18.0f, 15.0f};
        for (std::size_t i = 0; i < sizes.size(); ++i) {
            if (!check_book(writing->CreateTextFormat(i < 2 ? L"Georgia" : L"Segoe UI", nullptr,
                    DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                    sizes[i], L"en-US", &fonts[i]), "create book font")
                || !check_book(fonts[i]->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER), "align book font")) {
                return false;
            }
        }
        drawing->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        return true;
    }

    bool prepare_pipeline(ID3D12Device& device, const AlmanacGeometryBytecode& shaders) noexcept
    {
        if (shaders.root_signature.empty() || shaders.vertex_shader.empty() || shaders.pixel_shader.empty()) return false;
        if (!check_book(device.CreateRootSignature(0, shaders.root_signature.data(), shaders.root_signature.size(),
                                                   IID_PPV_ARGS(&root)), "create book root signature")) return false;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = root.Get();
        desc.VS = {shaders.vertex_shader.data(), shaders.vertex_shader.size()};
        desc.PS = {shaders.pixel_shader.data(), shaders.pixel_shader.size()};
        desc.BlendState.RenderTarget[0] = {
            FALSE, FALSE, D3D12_BLEND_ONE, D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD,
            D3D12_BLEND_ONE, D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP,
            D3D12_COLOR_WRITE_ENABLE_ALL};
        desc.SampleMask = UINT_MAX;
        desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        desc.RasterizerState.DepthClipEnable = TRUE;
        desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        const D3D12_DEPTH_STENCILOP_DESC stencil{
            D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS};
        desc.DepthStencilState.FrontFace = desc.DepthStencilState.BackFace = stencil;
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets = 1;
        desc.RTVFormats[0] = format;
        desc.SampleDesc.Count = 1;
        return check_book(device.CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline)), "create book pipeline");
    }

    bool prepare_buffers(ID3D12Device& device) noexcept
    {
        const D3D12_DESCRIPTOR_HEAP_DESC heap_desc{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, count,
                                                   D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        if (!check_book(device.CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&heap)), "create book descriptor heap")) {
            return false;
        }
        const D3D12_RESOURCE_DESC texture_desc{D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, book_pixels_w, book_pixels_h,
            1, 1, book_format, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_NONE};
        device.GetCopyableFootprints(&texture_desc, 0, 1, 0, &footprint, nullptr, nullptr, &upload_bytes);
        if (footprint.Footprint.RowPitch < book_pixels_w * 4u || upload_bytes > UINT_MAX
            || upload_bytes < static_cast<UINT64>(footprint.Footprint.RowPitch) * (book_pixels_h - 1) + book_pixels_w * 4u) {
            report_book_failure("verify book upload footprint", E_FAIL);
            return false;
        }
        const D3D12_RESOURCE_DESC upload_desc{D3D12_RESOURCE_DIMENSION_BUFFER, 0, upload_bytes, 1, 1, 1,
            DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
        constexpr D3D12_HEAP_PROPERTIES texture_heap{D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
                                                     D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        constexpr D3D12_HEAP_PROPERTIES upload_heap{D3D12_HEAP_TYPE_UPLOAD, D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
                                                    D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        auto cpu = heap->GetCPUDescriptorHandleForHeapStart();
        auto gpu = heap->GetGPUDescriptorHandleForHeapStart();
        const auto stride = device.GetDescriptorHandleIncrementSize(heap_desc.Type);
        if (!cpu.ptr || !gpu.ptr || !stride) {
            report_book_failure("verify book descriptors", E_FAIL);
            return false;
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            auto& buffer = buffers[i];
            if (!check_book(device.CreateCommittedResource(&texture_heap, D3D12_HEAP_FLAG_NONE, &texture_desc,
                              D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&buffer.texture)),
                            "allocate book texture")
                || !check_book(device.CreateCommittedResource(&upload_heap, D3D12_HEAP_FLAG_NONE, &upload_desc,
                              D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffer.upload)),
                               "allocate book upload")) {
                return false;
            }
            device.CreateShaderResourceView(buffer.texture.Get(), nullptr, cpu);
            buffer.descriptor = gpu;
            cpu.ptr += stride;
            gpu.ptr += stride;
        }
        return true;
    }

    bool record(const AlmanacD3D12Target& frame, const BookRectangle& rect, UINT encoding,
                std::optional<D2D1_POINT_2F> cursor) noexcept
    {
        // The frame owner waits for this slot's prior GPU read before recording.
        auto& buffer = buffers[frame.buffer_index];
        const D3D12_RANGE no_reads{0, 0};
        void* mapped = nullptr;
        if (!check_book(buffer.upload->Map(0, &no_reads, &mapped), "map book upload") || !mapped) return false;
        const auto copied = bitmap->CopyPixels(nullptr, footprint.Footprint.RowPitch, static_cast<UINT>(upload_bytes),
                                               static_cast<BYTE*>(mapped));
        buffer.upload->Unmap(0, nullptr);
        if (!check_book(copied, "copy book pixels")) return false;

        auto& commands = *frame.commands;
        auto barrier = transition(buffer.texture.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                  D3D12_RESOURCE_STATE_COPY_DEST);
        commands.ResourceBarrier(1, &barrier);
        D3D12_TEXTURE_COPY_LOCATION src{buffer.upload.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
        src.PlacedFootprint = footprint;
        D3D12_TEXTURE_COPY_LOCATION dst{buffer.texture.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
        dst.SubresourceIndex = 0;
        commands.CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        barrier = transition(buffer.texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                             D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        commands.ResourceBarrier(1, &barrier);
        const D3D12_VIEWPORT viewport{rect.left, rect.top, rect.width, rect.height, 0, 1};
        const D3D12_RECT scissor{0, 0, static_cast<LONG>(frame.width), static_cast<LONG>(frame.height)};
        auto* descriptors = heap.Get();
        commands.SetDescriptorHeaps(1, &descriptors);
        commands.SetGraphicsRootSignature(root.Get());
        commands.SetGraphicsRoot32BitConstant(0, encoding, 0);
        commands.SetGraphicsRootDescriptorTable(1, buffer.descriptor);
        commands.SetPipelineState(pipeline.Get());
        commands.RSSetViewports(1, &viewport);
        commands.RSSetScissorRects(1, &scissor);
        commands.IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        commands.SetGraphicsRoot32BitConstant(0, 0, 1);
        commands.DrawInstanced(3, 1, 0, 0);
        if (cursor) {
            const float size = std::clamp(static_cast<float>(frame.height) / 56.0f, 20.0f, 40.0f);
            const D3D12_VIEWPORT cursor_view{cursor->x, cursor->y, size * .78f, size, 0, 1};
            commands.RSSetViewports(1, &cursor_view);
            commands.SetGraphicsRoot32BitConstant(0, 1, 1);
            commands.DrawInstanced(3, 1, 0, 0);
        }
        return true;
    }
};

AlmanacBook::AlmanacBook(void* module, AlmanacWindowInput& input) noexcept : module_(module), input_(input) {}
AlmanacBook::~AlmanacBook() = default;

bool AlmanacBook::prepare(const AlmanacD3D12Context& context, const AlmanacGeometryBytecode& shaders) noexcept
{
    if (render_ || !module_ || !context.device || !context.buffer_count || context.buffer_count > DXGI_MAX_SWAP_CHAIN_BUFFERS) {
        return false;
    }
    auto next = std::unique_ptr<Resources>{new (std::nothrow) Resources};
    if (!next) return false;
    if (!view_) view_.reset(new (std::nothrow) View);
    if (!view_) return false;
    next->count = context.buffer_count;
    next->format = static_cast<DXGI_FORMAT>(context.dxgi_format);
    if (!next->prepare_bitmap() || !next->prepare_pipeline(*context.device, shaders)
        || !next->prepare_buffers(*context.device)) return false;
    render_ = std::move(next);
    return true;
}

AlmanacRecordResult AlmanacBook::draw(const AlmanacD3D12Target& frame, std::uint32_t color_space) noexcept
{
    const auto encoding = book_encoding(static_cast<DXGI_FORMAT>(frame.dxgi_format), color_space);
    if (!encoding) {
        report_book_failure("select book output color space", E_INVALIDARG);
        input_.close();
        return AlmanacRecordResult::deferred;
    }
    if (!render_ || !frame.commands || !frame.width || !frame.height || frame.buffer_index >= render_->count
        || frame.dxgi_format != static_cast<std::uint32_t>(render_->format)) {
        report_book_failure("validate book frame target", E_INVALIDARG);
        return AlmanacRecordResult::failed;
    }

    auto& view = *view_;
    const float w = static_cast<float>(frame.width), h = static_cast<float>(frame.height);
    auto rect = center_book(w, h, view.book_size);
    auto input = input_.take_frame();
    for (std::size_t i = 0; i < input.pointer_count; ++i) {
        input.pointer[i].x *= w;
        input.pointer[i].y *= h;
    }
    view.origin_x = rect.left;
    view.origin_y = rect.top;
    view.scale = rect.scale;
    view.window = reinterpret_cast<HWND>(input_.window());
    const auto module = static_cast<HMODULE>(module_);
    try {
        if (!view.loaded) {
            view.loaded = true;
            view.load(module, false);
            view.page = Page::water;
            view.load(module, false);
            view.page = Page::calendar;
        }
        view.layout(nullptr);
        view.input(module, input);
        const auto resized = center_book(w, h, view.book_size);
        if (rect.scale != resized.scale) {
            view.pointer = {-100, -100};
            rect = resized;
        }
    } catch (...) {
        view.notice = L"Could not read or copy the profile.";
    }
    if (std::exchange(view.close, false)) {
        input_.close();
        return AlmanacRecordResult::deferred;
    }

    auto& render = *render_;
    const auto cursor = current_pointer(view.window, w, h);
    if (view.using_pointer) {
        view.origin_x = rect.left;
        view.origin_y = rect.top;
        view.scale = rect.scale;
        view.pointer = cursor ? view.book_point(cursor->x, cursor->y) : D2D1::Point2F(-100, -100);
    }
    auto& drawing = *render.drawing.Get();
    drawing.BeginDraw();
    const Canvas canvas(drawing, *render.brush.Get(), render.fonts);
    view.layout(&canvas);
    if (!check_book(drawing.EndDraw(), "rasterize book") || !render.record(frame, rect, *encoding, cursor)) {
        return AlmanacRecordResult::failed;
    }
    return AlmanacRecordResult::recorded;
}

void AlmanacBook::release() noexcept
{
    render_.reset();
    if (view_) view_->pressed.reset();
}

}  // namespace pywel::menu

#ifdef PYWEL_ALMANAC_BOOK_REPLAY
namespace pywel::menu {

int replay_almanac_book(const wchar_t* path, bool calendar_preview, bool wind_preview)
{
    using Key = AlmanacKey;
    AlmanacBook::View view;
    const auto command = [&](Key key) {
        AlmanacInputFrame frame{};
        frame.controller = true;
        frame.key_count = 1;
        frame.keys[0] = {key, true, 0};
        view.layout(nullptr);
        view.input(nullptr, frame);
    };
    const auto click = [&](float x, float y, float up_x) {
        AlmanacInputFrame frame{};
        frame.pointer_count = 2;
        frame.pointer[0] = {x, y, 0, 0, true};
        frame.pointer[1] = {up_x, y, 0, 0, false};
        view.layout(nullptr);
        view.input(nullptr, frame);
    };
    view.layout(nullptr);
    if (view.count != 39 || view.page != Page::calendar || view.calendar.snow_pace != SnowPace::normal) return 1;
    click(1040, 132, 1040);
    if (view.calendar.snow_pace != SnowPace::fast) return 30;
    command(Key::pad_left);
    command(Key::pad_accept);
    if (view.calendar.snow_pace != SnowPace::normal) return 31;
    click(459, 210, 459);
    click(1060, 210, 1060);
    if (view.calendar.fixed_season != Season::winter) return 2;
    command(Key::pad_right_shoulder);
    if (view.page != Page::water) return 3;
    click(755, 208, 755);
    if (view.water.fixed_ice != IceCover::thin) return 4;
    click(920, 353, 920);
    click(528, 423, 900);
    if (!view.water.fixed_level_offset || *view.water.fixed_level_offset <= 1.0) return 5;
    command(Key::pad_right);
    if (*view.water.fixed_level_offset <= 1.5) return 6;
    constexpr std::uint64_t test_window = 1;
    AlmanacWindowInput routed{test_window};
    routed.set_renderer_ready(true);
    if (!routed.set_keyboard_idle_focus(test_window, true) || !routed.set_open(test_window, true)) return 20;
    const auto tap = [&](unsigned virtual_key, unsigned scan, char32_t translated = 0) {
        const auto press = decode_almanac_key_message(WM_KEYDOWN, virtual_key, scan << 16);
        const auto up = decode_almanac_key_message(WM_KEYUP, virtual_key, (scan << 16) | (3u << 30));
        if (!press || !up || !routed.keyboard(test_window, *press)) return false;
        const bool text_owned = !translated || routed.text(test_window, translated);
        return routed.keyboard(test_window, *up) && text_owned;
    };
    if (!routed.pointer(test_window, 701, 404, 0, true, 0)
        || !routed.pointer(test_window, 701, 404, 0, false, 0)
        || !tap(VK_OEM_MINUS, 0x0c) || !tap('0', 0x0b, U'0')
        || !tap(VK_DECIMAL, 0x53) || !tap(VK_NUMPAD5, 0x4c) || !tap(VK_RETURN, 0x1c)) return 21;
    view.input(nullptr, routed.take_frame());
    if (view.water.fixed_level_offset != -.5) return 15;
    click(701, 404, 701);
    if (!tap(VK_OEM_MINUS, 0x0c) || !tap(VK_RETURN, 0x1c)) return 22;
    view.input(nullptr, routed.take_frame());
    if (!view.number_invalid || view.water.fixed_level_offset != -.5) return 23;
    command(Key::escape);
    if (view.close || view.edit_action || view.water.fixed_level_offset != -.5) return 24;
    click(497, 353, 497);
    if (view.water.fixed_level_offset) return 7;
    click(61, 140, 61);
    // The click and first digit arrive before the same Present.
    if (!routed.pointer(test_window, 1026, 429, 0, true, 0)
        || !routed.pointer(test_window, 1026, 429, 0, false, 0)
        || !tap('1', 0x02) || !tap(VK_NUMPAD2, 0x50, U'2') || !tap('7', 0x08)
        || !tap(VK_BACK, 0x0e) || !tap('0', 0x0b) || !tap(VK_TAB, 0x0f)) return 25;
    view.input(nullptr, routed.take_frame());
    if (view.edit_action || view.calendar.season_days[3] != 120) return 26;
    click(1026, 429, 1026);
    if (!tap('0', 0x0b) || !routed.pointer(test_window, 728, 443, 0, true, 0)
        || !routed.pointer(test_window, 728, 443, 0, false, 0)) return 27;
    view.input(nullptr, routed.take_frame());
    if (view.edit_action || view.calendar.season_days[3] != 0 || view.calendar.season_days[2] != 31) return 28;
    click(75,252,75);
    if (view.page != Page::wind || &view.save() != &view.calendar_save) return 32;
    click(710,212,710);
    click(726,400,726);
    if (!tap('0',0x0b) || !tap(VK_RETURN,0x1c)) return 33;
    view.input(nullptr,routed.take_frame());
    if (view.calendar.wind_percent[1]!=0u) return 34;
    command(Key::pad_right);
    if (view.calendar.wind_percent[1]!=5u) return 35;
    click(1000,400,1000);
    if (view.calendar.wind_percent[1]) return 36;
    command(Key::pad_left_shoulder);
    if (view.page!=Page::water) return 37;
    command(Key::pad_right_shoulder);
    if (view.page!=Page::wind) return 38;
    click(835,400,835);
    const auto seasonal_calendar=view.calendar.season_days;
    click(883,595,883);
    if (view.calendar.wind_percent[1] || view.calendar.season_days!=seasonal_calendar) return 39;
    click(835,400,835);
    command(Key::pad_right_shoulder);
    if (view.page!=Page::calendar) return 40;
    click(883,595,883);
    if (view.calendar.wind_percent[1]!=105u || view.calendar.season_days[3]!=30u) return 41;
    click(62, 197, 62);
    command(Key::pad_cancel);
    if (!view.close) return 8;
    view.close = false;
    view.using_pointer = false;
    if (calendar_preview) view.select_page(Page::calendar);
    if (wind_preview) view.select_page(Page::wind);

    const BookComApartment apartment;
    if (FAILED(apartment.status) && apartment.status != RPC_E_CHANGED_MODE) return 9;
    AlmanacBook::Resources resources;
    if (!resources.prepare_bitmap()) return 10;
    resources.drawing->BeginDraw();
    const Canvas canvas(*resources.drawing.Get(), *resources.brush.Get(), resources.fonts);
    view.layout(&canvas);
    if (FAILED(resources.drawing->EndDraw())) return 12;

    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return 11;
    click(90, 627, 90);
    if (view.book_size != 2) return 17;
    click(90, 627, 90);
    if (view.book_size != 0) return 18;
    view.book_size = 1;
    const auto rect = center_book(2560.0f, 1440.0f, view.book_size);
    if (rect.width >= center_book(2560.0f, 1440.0f, 2).width
        || rect.width <= center_book(2560.0f, 1440.0f, 0).width) return 19;
    if (std::abs(rect.left * 2 + rect.width - 2560.0f) > .01f
        || std::abs(rect.top * 2 + rect.height - 1440.0f) > .01f
        || book_encoding(DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) != 1u
        || book_encoding(DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709) != 0u
        || book_encoding(DXGI_FORMAT_R10G10B10A2_UNORM, UINT32_MAX)
        || book_encoding(DXGI_FORMAT_R16G16B16A16_FLOAT, UINT32_MAX) != 2u) return 16;
    for (std::size_t size = 0; size < 3; ++size) {
        const auto scaled = center_book(3440.0f, 1440.0f, size);
        view.origin_x = scaled.left;
        view.origin_y = scaled.top;
        view.scale = scaled.scale;
        // A client point normalized at half-resolution lands at the same
        // book coordinate after resizing, including in a controller-opened frame.
        const float x = (scaled.left + 90.0f * scaled.scale) / 2.0f;
        const float y = (scaled.top + 140.0f * scaled.scale) / 2.0f;
        const auto hotspot = view.book_point(3440.0f * (x / 1720.0f), 1440.0f * (y / 720.0f));
        if (std::abs(hotspot.x - 90.0f) > .01f || std::abs(hotspot.y - 140.0f) > .01f) return 29;
    }

    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(wic->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(path, GENERIC_WRITE))
        || FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))
        || FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))
        || FAILED(encoder->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr))
        || FAILED(frame->WriteSource(resources.bitmap.Get(), nullptr)) || FAILED(frame->Commit()) || FAILED(encoder->Commit())) return 13;
    std::puts("Almanac calendar, water and wind passed keyboard, controller, pointer and software drawing checks.");
    return 0;
}

}  // namespace pywel::menu

int wmain(int argc, wchar_t** argv)
{
    const bool calendar_preview = argc == 3 && std::wstring_view(argv[2]) == L"--calendar";
    const bool wind_preview = argc == 3 && std::wstring_view(argv[2]) == L"--wind";
    return argc == 2 || calendar_preview || wind_preview
        ? pywel::menu::replay_almanac_book(argv[1], calendar_preview, wind_preview) : 14;
}
#endif
