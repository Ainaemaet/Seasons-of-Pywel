#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <d2d1_1.h>
#include <d3d11on12.h>
#include <d3d12.h>
#include <d3d11.h>
#include <dwrite.h>
#include <dxgi1_5.h>
#include <wrl/client.h>

#include "almanac_book_windows.hpp"
#include "almanac_profile_save_windows.hpp"
#include "almanac_window_input.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cerrno>
#include <cwchar>
#include <new>
#include <string_view>
#include <utility>
#ifdef PYWEL_ALMANAC_BOOK_REPLAY
#include <wincodec.h>
#include <cstdio>
#pragma comment(lib, "windowscodecs.lib")
#endif

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dwrite.lib")

namespace pywel::menu {
namespace {

using Microsoft::WRL::ComPtr;
constexpr float book_width = 1140, book_height = 678;
constexpr unsigned brass = 0xd6b478, ink = 0x151a18, paper = 0xf3e6cb, muted = 0xc6c0aa;
constexpr unsigned rule = 0x645d47, field = 0x252c27, focus = 0xffdc91;
constexpr std::array seasons{L"Spring", L"Summer", L"Autumn", L"Winter"};
constexpr std::array calendar_modes{L"Calendar", L"Spring", L"Summer", L"Autumn", L"Winter"};
constexpr std::array ice_modes{L"Auto", L"Off", L"Thin", L"Thick", L"Solid"};
constexpr std::array ice_notes{
    L"Save Auto for the climate system.",
    L"Restore the original river surface at Nas Riverside.",
    L"A surface of ice over flowing water. Treat it as water.",
    L"Translucent ice with firm collision at Nas Riverside.",
    L"Opaque winter ice with firm collision at Nas Riverside.",
};
constexpr std::array height_modes{L"Authored height", L"Fixed offset"};

enum class Page { calendar, water };
enum class Text { title, heading, body, caption };
enum class Action {
    calendar, water, close_book, season, first_season, preview, changeover,
    spring_days, summer_days, autumn_days, winter_days, ice, height, offset,
    save, load, reset, export_profile,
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

template<class T>
ComPtr<T> native_interface(T& object, AlmanacNativeInterface unwrap) noexcept
{
    ComPtr<T> result;
    if (unwrap) {
        void* native = nullptr;
        if (unwrap(&object, &native) == 0 && native) {
            ComPtr<IUnknown> owned;
            owned.Attach(static_cast<IUnknown*>(native));
            owned.As(&result);
        }
    }
    if (!result) result = &object;
    return result;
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
    bool using_pointer = false, controller = false, loaded = false, close = false, shift = false;
    float scale = 1, origin_x = 0, origin_y = 0;
    HWND window = nullptr;

    AlmanacProfileSave& save() noexcept { return page == Page::calendar ? calendar_save : water_save; }

    void load(HMODULE module, bool report)
    {
        const auto directory = module_path(module).parent_path();
        if (directory.empty()) {
            if (report) notice = L"Could not locate the profile folder.";
            return;
        }
        if (page == Page::calendar) {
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
            selected = next == Page::calendar ? 0 : 1;
            pressed.reset();
            edit_action.reset();
        }
    }

    void commit_number()
    {
        if (!edit_action || !digit_count) return;
        wchar_t* end = nullptr;
        errno = 0;
        const auto value = std::wcstod(digits.data(), &end);
        if (errno || end != digits.data() + digit_count || !std::isfinite(value)) {
            notice = L"Enter a number within the field's range.";
            return;
        }
        const auto action = *edit_action;
        if (action == Action::offset) {
            offset = std::clamp(value, -max_water_level_offset, max_water_level_offset);
            water.fixed_level_offset = offset;
        } else if (action == Action::preview) {
            preview_day = static_cast<int>(std::clamp(value, 1.0, 3650.0));
            return;
        } else {
            const auto days = static_cast<unsigned>(std::clamp(value, 0.0, static_cast<double>(max_calendar_season_days)));
            if (action == Action::changeover) {
                calendar.changeover_days = days;
            } else {
                calendar.season_days[static_cast<std::size_t>(action) - static_cast<std::size_t>(Action::spring_days)] = days;
            }
        }
        notice = L"Unsaved changes";
    }

    void type_number(Action action, char32_t character)
    {
        const bool digit = character >= U'0' && character <= U'9';
        if (!digit && (action != Action::offset || (character != U'.' && character != U'-' && character != U'+'))) return;
        if (edit_action != action) {
            edit_action = action;
            digit_count = 0;
        }
        if (digit_count + 1 < digits.size()) {
            digits[digit_count++] = static_cast<wchar_t>(character);
            digits[digit_count] = L'\0';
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
        default: return;
        }
        notice = L"Unsaved changes";
    }

    void activate(HMODULE module, const Control& control)
    {
        switch (control.action) {
        case Action::calendar: select_page(Page::calendar); return;
        case Action::water: select_page(Page::water); return;
        case Action::close_book: close = true; return;
        case Action::save:
            notice = {};
            if (page == Page::calendar) calendar_save.save(module, calendar);
            else water_save.save(module, water);
            return;
        case Action::load: load(module, true); return;
        case Action::reset:
            if (page == Page::calendar) { calendar = {}; preview_day = 1; }
            else { water = {}; offset = 0; }
            break;
        case Action::export_profile: {
            const auto text = page == Page::calendar ? serialize_calendar_profile(calendar) : serialize_water_profile(water);
            notice = text && copy_profile(window, *text) ? L"Profile copied to the clipboard." : L"Could not copy the profile.";
            return;
        }
        case Action::season:
            calendar.fixed_season = control.value ? std::optional{static_cast<Season>(control.value - 1)} : std::nullopt;
            break;
        case Action::first_season: calendar.first_season = static_cast<Season>(control.value); break;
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

    void input(HMODULE module, const AlmanacInputFrame& frame)
    {
        using Key = AlmanacKey;
        controller = frame.controller;
        if (frame.reset) {
            pressed.reset();
            pointer = {-100, -100};
            shift = false;
            using_pointer = false;
            edit_action.reset();
        }
        for (std::size_t i = 0; i < frame.key_count; ++i) {
            const auto& key = frame.keys[i];
            if (key.key == Key::shift) {
                shift = key.down;
                continue;
            }
            if (!count) continue;
            const auto control = controls[selected];
            if (key.character && control.adjust) {
                using_pointer = false;
                type_number(control.action, key.character);
                continue;
            }
            if (!key.down || key.character) continue;
            using_pointer = false;
            if (edit_action) {
                switch (key.key) {
                case Key::escape: case Key::pad_cancel: edit_action.reset(); continue;
                case Key::enter: case Key::pad_accept: commit_number(); edit_action.reset(); continue;
                case Key::backspace:
                    if (digit_count) digits[--digit_count] = L'\0';
                    continue;
                default:
                    if (key.key >= Key::zero && key.key <= Key::decimal) continue;
                    edit_action.reset();
                    break;
                }
            }
            switch (key.key) {
            case Key::escape: case Key::pad_cancel: close = true; return;
            case Key::pad_left_shoulder: case Key::pad_right_shoulder:
                select_page(page == Page::calendar ? Page::water : Page::calendar);
                return;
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
                if (control.enabled && !control.adjust) { activate(module, control); return; }
                break;
            default: break;
            }
        }
        for (std::size_t i = 0; i < frame.pointer_count; ++i) {
            const auto& event = frame.pointer[i];
            using_pointer = true;
            pointer = {(event.x - origin_x) / scale, (event.y - origin_y) / scale};
            const auto hovered = hit();
            if (event.button == 0 && event.down) {
                edit_action.reset();
                pressed = hovered;
                if (pressed) selected = *pressed;
            }
            if (pressed && *pressed < count && controls[*pressed].action == Action::offset && controls[*pressed].adjust) {
                const auto rect = controls[*pressed].rect;
                const auto ratio = std::clamp(static_cast<double>((pointer.x - rect.left) / (rect.right - rect.left)), 0.0, 1.0);
                offset = std::round(std::lerp(-max_water_level_offset, max_water_level_offset, ratio) * 20) / 20;
                water.fixed_level_offset = offset;
                notice = L"Unsaved changes";
            }
            if (event.button == 0 && !event.down) {
                const auto click = std::exchange(pressed, std::nullopt);
                if (click && click == hovered && !controls[*click].adjust) {
                    activate(module, controls[*click]);
                    return;
                }
            } else if (event.wheel && hovered && controls[*hovered].adjust) {
                adjust(controls[*hovered], event.wheel > 0 ? 1 : -1);
            }
        }
    }

    void button(const Canvas* canvas, const Control& control, std::wstring_view label,
                bool active = false, bool primary = false)
    {
        const auto index = count++;
        controls[index] = control;
        if (!canvas) return;
        const bool focused = !using_pointer && index == selected;
        const bool hover = using_pointer && control.enabled && contains(control.rect, pointer);
        const unsigned background = primary ? 0x695137 : active ? 0x49402e : hover || focused ? 0x384238 : field;
        canvas->fill(control.rect, background, control.enabled ? 1.0f : .55f);
        canvas->edge(control.rect, focused || hover ? focus : active || primary ? brass : rule, focused ? 2.0f : 1.0f);
        canvas->text(label, control.rect, Text::body, control.enabled ? paper : muted, true);
    }

    template<std::size_t N>
    void choices(const Canvas* canvas, float y, Action action, const std::array<const wchar_t*, N>& labels, int active)
    {
        constexpr float width = 674;
        const float cell = (width - 8 * (N - 1)) / N;
        for (std::size_t i = 0; i < N; ++i) {
            button(canvas, {box(424 + static_cast<float>(i) * (cell + 8), y, cell, 44), action, static_cast<int>(i)},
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
               edit_action == action ? digits.data() : number);
        button(canvas, {box(x + width - 40, y, 40, 41), action, 1}, L"+");
    }

    void calendar_page(const Canvas* canvas)
    {
        if (canvas) {
            canvas->text(L"Calendar", box(424, 110, 650, 44), Text::heading, brass);
            canvas->text(L"Season mode", box(424, 160, 650, 27), Text::caption, muted);
        }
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
        if (canvas) canvas->text(L"Season lengths are in days. Set a season to 0 to skip it.", box(424, 525, 672, 30), Text::caption, muted);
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
                   edit_action == Action::offset ? digits.data() : number);
            button(canvas, {box(1046, 387, 52, 42), Action::offset, 1}, L"+");
            if (canvas) {
                const float x = 486 + 550 * static_cast<float>((offset + 3) / 6);
                canvas->line(486, 425, x, 425, brass, 3);
            }
        }
        if (canvas) {
            canvas->text(water.fixed_level_offset && offset != 0
                ? L"Offsets are saved for later. Choose Authored height for the Nas Riverside test."
                : L"Live test at Nas Riverside, at the original waterline.",
                box(424, 443, 674, 30), Text::caption, muted);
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
            canvas->plate(box(42, 243, 314, 233), season);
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
        button(canvas, {box(1000, 40, 98, 42), Action::close_book}, L"Close");
        if (page == Page::calendar) calendar_page(canvas);
        else water_page(canvas);
        const bool ready = save().status() != AlmanacProfileSaveStatus::pending;
        if (canvas) {
            canvas->line(424, 562, 1098, 562, rule);
            canvas->text(notice.empty() ? save_notice(save().status()) : notice,
                         box(424, 618, 670, 32), Text::caption, muted);
        }
        button(canvas, {box(424, 574, 244, 42), Action::save, 0, false, ready},
               page == Page::calendar ? L"Save calendar profile" : L"Save water profile", false, true);
        button(canvas, {box(680, 574, 130, 42), Action::load, 0, false, ready}, L"Load saved");
        button(canvas, {box(822, 574, 125, 42), Action::reset}, L"Reset draft");
        button(canvas, {box(959, 574, 139, 42), Action::export_profile}, L"Copy profile");
        if (selected >= count || !controls[selected].enabled) {
            selected = page == Page::calendar ? 0 : 1;
        }
    }
};

struct AlmanacBook::Resources {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> immediate;
    ComPtr<ID3D11On12Device> interop;
    ComPtr<ID2D1DeviceContext> drawing;
    ComPtr<ID2D1SolidColorBrush> brush;
    std::array<ComPtr<IDWriteTextFormat>, 4> fonts;
    struct Buffer {
        ID3D12Resource* key = nullptr;
        ComPtr<ID3D11Resource> wrapped;
        ComPtr<ID2D1Bitmap1> target;
        ComPtr<ID3D11RenderTargetView> output;
    };
    std::array<Buffer, DXGI_MAX_SWAP_CHAIN_BUFFERS> buffers;
    AlmanacNativeInterface unwrap = nullptr;
    bool stopped = false;
    ComPtr<ID2D1Bitmap1> composite;
    ComPtr<ID2D1ColorContext> srgb, scrgb;
    ComPtr<ID2D1Effect> color_management;
    D2D1_SIZE_U composite_size{};
    AlmanacGeometryBytecode shaders;
    ComPtr<ID3D11Texture2D> packed_world;
    ComPtr<ID3D11ShaderResourceView> packed_world_view, packed_book_view;
    ComPtr<ID3D11VertexShader> packed_vertex;
    ComPtr<ID3D11PixelShader> packed_pixel;
    ComPtr<ID3D11Buffer> packed_mode;

    bool prepare_packed(const AlmanacD3D12Target& frame) noexcept
    {
        if (packed_world) {
            return composite_size.width == frame.width && composite_size.height == frame.height;
        }
        D3D11_TEXTURE2D_DESC description{};
        description.Width = frame.width;
        description.Height = frame.height;
        description.MipLevels = description.ArraySize = description.SampleDesc.Count = 1;
        description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> book, world;
        ComPtr<IDXGISurface> surface;
        ComPtr<ID2D1Bitmap1> bitmap;
        ComPtr<ID3D11ShaderResourceView> book_view, world_view;
        if (FAILED(device->CreateTexture2D(&description, nullptr, &book))
            || FAILED(book.As(&surface))
            || FAILED(drawing->CreateBitmapFromDxgiSurface(surface.Get(), D2D1::BitmapProperties1(
                D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(description.Format, D2D1_ALPHA_MODE_PREMULTIPLIED),
                96, 96), &bitmap))
            || FAILED(device->CreateShaderResourceView(book.Get(), nullptr, &book_view))) {
            return false;
        }

        description.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_BUFFER_DESC mode_desc{16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
        if (FAILED(device->CreateTexture2D(&description, nullptr, &world))
            || FAILED(device->CreateShaderResourceView(world.Get(), nullptr, &world_view))
            || FAILED(device->CreateVertexShader(shaders.vertex_shader.data(), shaders.vertex_shader.size(), nullptr, &packed_vertex))
            || FAILED(device->CreatePixelShader(shaders.pixel_shader.data(), shaders.pixel_shader.size(), nullptr, &packed_pixel))
            || FAILED(device->CreateBuffer(&mode_desc, nullptr, &packed_mode))) {
            return false;
        }
        composite_size = {frame.width, frame.height};
        composite = std::move(bitmap);
        packed_book_view = std::move(book_view);
        packed_world_view = std::move(world_view);
        packed_world = std::move(world);
        return true;
    }

    void composite_packed(const Buffer& buffer, const AlmanacD3D12Target& frame, bool hdr10) noexcept
    {
        // Blend against a snapshot of the same frame. Both the scene and book
        // are decoded to linear light in the shader before alpha blending.
        immediate->ClearState();
        immediate->CopyResource(packed_world.Get(), buffer.wrapped.Get());
        const std::array<std::uint32_t, 4> mode{hdr10 ? 1u : 0u, 0, 0, 0};
        immediate->UpdateSubresource(packed_mode.Get(), 0, nullptr, mode.data(), 0, 0);
        const D3D11_VIEWPORT viewport{0, 0, static_cast<float>(frame.width), static_cast<float>(frame.height), 0, 1};
        auto* output = buffer.output.Get();
        auto* constants = packed_mode.Get();
        ID3D11ShaderResourceView* inputs[]{packed_world_view.Get(), packed_book_view.Get()};
        immediate->OMSetRenderTargets(1, &output, nullptr);
        immediate->RSSetViewports(1, &viewport);
        immediate->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        immediate->VSSetShader(packed_vertex.Get(), nullptr, 0);
        immediate->PSSetShader(packed_pixel.Get(), nullptr, 0);
        immediate->PSSetConstantBuffers(0, 1, &constants);
        immediate->PSSetShaderResources(0, 2, inputs);
        immediate->Draw(3, 0);
        // Remove the private context's back-buffer references before resize.
        ID3D11ShaderResourceView* empty[]{nullptr, nullptr};
        immediate->PSSetShaderResources(0, 2, empty);
        immediate->OMSetRenderTargets(0, nullptr, nullptr);
    }

    bool prepare_composite(const AlmanacD3D12Target& frame) noexcept
    {
        if (composite) return composite_size.width == frame.width && composite_size.height == frame.height;
        composite_size = {frame.width, frame.height};
        return SUCCEEDED(drawing->CreateBitmap(composite_size, nullptr, 0, D2D1::BitmapProperties1(
                D2D1_BITMAP_OPTIONS_TARGET, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                96, 96), &composite))
            && SUCCEEDED(drawing->CreateColorContext(D2D1_COLOR_SPACE_SRGB, nullptr, 0, &srgb))
            && SUCCEEDED(drawing->CreateColorContext(D2D1_COLOR_SPACE_SCRGB, nullptr, 0, &scrgb))
            && SUCCEEDED(drawing->CreateEffect(CLSID_D2D1ColorManagement, &color_management))
            && SUCCEEDED(color_management->SetValue(D2D1_COLORMANAGEMENT_PROP_SOURCE_COLOR_CONTEXT, srgb.Get()))
            && SUCCEEDED(color_management->SetValue(D2D1_COLORMANAGEMENT_PROP_DESTINATION_COLOR_CONTEXT, scrgb.Get()));
    }

    bool bind(const AlmanacD3D12Target& frame) noexcept
    {
        auto& buffer = buffers[frame.buffer_index];
        if (buffer.key == frame.back_buffer && (buffer.target || buffer.output)) return true;
        if (buffer.key) return false;
        const auto back_buffer = native_interface(*frame.back_buffer, unwrap);
        constexpr D3D11_RESOURCE_FLAGS flags{D3D11_BIND_RENDER_TARGET, 0, 0, 0};
        ComPtr<ID3D11Resource> wrapped;
        if (FAILED(interop->CreateWrappedResource(back_buffer.Get(), &flags, D3D12_RESOURCE_STATE_PRESENT,
                D3D12_RESOURCE_STATE_PRESENT, IID_PPV_ARGS(&wrapped)))) {
            return false;
        }
        if (frame.dxgi_format == DXGI_FORMAT_R10G10B10A2_UNORM) {
            ComPtr<ID3D11RenderTargetView> output;
            if (!prepare_packed(frame) || FAILED(device->CreateRenderTargetView(wrapped.Get(), nullptr, &output))) {
                return false;
            }
            buffer = {frame.back_buffer, std::move(wrapped), {}, std::move(output)};
            return true;
        }

        ComPtr<IDXGISurface> surface;
        ComPtr<ID2D1Bitmap1> target;
        const auto properties = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(static_cast<DXGI_FORMAT>(frame.dxgi_format), D2D1_ALPHA_MODE_IGNORE), 96, 96);
        if (FAILED(wrapped.As(&surface)) || FAILED(drawing->CreateBitmapFromDxgiSurface(surface.Get(), properties, &target))) {
            return false;
        }
        if (frame.dxgi_format == DXGI_FORMAT_R16G16B16A16_FLOAT && !prepare_composite(frame)) return false;
        buffer = {frame.back_buffer, std::move(wrapped), std::move(target), {}};
        return true;
    }
};

AlmanacBook::AlmanacBook(void* module, AlmanacWindowInput& input) noexcept : module_(module), input_(input) {}
AlmanacBook::~AlmanacBook() = default;

bool AlmanacBook::prepare(ID3D12Device& device, ID3D12CommandQueue& queue, AlmanacNativeInterface unwrap,
                          const AlmanacGeometryBytecode& shaders) noexcept
{
    if (render_ || !module_) return false;
    auto next = std::unique_ptr<Resources>{new (std::nothrow) Resources};
    if (!next) return false;
    if (!view_) view_.reset(new (std::nothrow) View);
    if (!view_) return false;
    next->unwrap = unwrap;
    next->shaders = shaders;
    const auto native_device = native_interface(device, unwrap);
    const auto native_queue = native_interface(queue, unwrap);
    IUnknown* queues[]{native_queue.Get()};
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<ID2D1Factory1> factory;
    ComPtr<ID2D1Device> d2d;
    ComPtr<IDWriteFactory> writing;
    if (FAILED(D3D11On12CreateDevice(native_device.Get(), D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr, 0, queues, 1, 0, &next->device, &next->immediate, nullptr))
        || FAILED(next->device.As(&next->interop)) || FAILED(next->device.As(&dxgi))
        || FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, factory.GetAddressOf()))
        || FAILED(factory->CreateDevice(dxgi.Get(), &d2d))
        || FAILED(d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &next->drawing))
        || FAILED(next->drawing->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &next->brush))
        || FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                     reinterpret_cast<IUnknown**>(writing.GetAddressOf())))) {
        return false;
    }
    constexpr std::array sizes{43.0f, 27.0f, 18.0f, 15.0f};
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        if (FAILED(writing->CreateTextFormat(i < 2 ? L"Georgia" : L"Segoe UI", nullptr,
                DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                sizes[i], L"en-US", &next->fonts[i]))
            || FAILED(next->fonts[i]->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER))) {
            return false;
        }
    }
    next->drawing->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    render_ = std::move(next);
    return true;
}

AlmanacRecordResult AlmanacBook::draw(const AlmanacD3D12Target& frame, std::uint32_t color_space) noexcept
{
    const bool packed = frame.dxgi_format == DXGI_FORMAT_R10G10B10A2_UNORM;
    const bool hdr10 = color_space == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
    if (packed && !hdr10 && color_space != DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709) {
        input_.close();
        return AlmanacRecordResult::deferred;
    }
    if (!render_ || render_->stopped || !frame.back_buffer || !frame.width || !frame.height
        || frame.buffer_index >= render_->buffers.size() || !render_->bind(frame)) {
        return AlmanacRecordResult::failed;
    }
    auto& view = *view_;
    const float w = static_cast<float>(frame.width), h = static_cast<float>(frame.height);
    const float pixel_scale = std::min(w * .94f / book_width, h * .94f / book_height);
    const float left = (w - book_width * pixel_scale) / 2, top = (h - book_height * pixel_scale) / 2;
    auto input = input_.take_frame();
    for (std::size_t i = 0; i < input.pointer_count; ++i) {
        input.pointer[i].x *= w;
        input.pointer[i].y *= h;
    }
    view.origin_x = left;
    view.origin_y = top;
    view.scale = pixel_scale;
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
    } catch (...) {
        view.notice = L"Could not read or copy the profile.";
    }
    if (std::exchange(view.close, false)) {
        input_.close();
        return AlmanacRecordResult::deferred;
    }

    auto& render = *render_;
    auto& buffer = render.buffers[frame.buffer_index];
    auto* wrapped = buffer.wrapped.Get();
    render.interop->AcquireWrappedResources(&wrapped, 1);
    auto& drawing = *render.drawing.Get();
    drawing.SetTarget(render.composite ? render.composite.Get() : buffer.target.Get());
    drawing.BeginDraw();
    if (render.composite) drawing.Clear(D2D1::ColorF(0, 0.0f));
    drawing.SetTransform(D2D1::Matrix3x2F::Identity());
    const Canvas canvas(drawing, *render.brush.Get(), render.fonts);
    canvas.fill(box(0, 0, w, h), 0x0c110f, .55f);
    drawing.SetTransform(D2D1::Matrix3x2F(pixel_scale, 0, 0, pixel_scale, left, top));
    view.layout(&canvas);
    if (view.using_pointer) {
        const auto p = view.pointer;
        canvas.line(p.x, p.y, p.x + 10, p.y + 14, focus, 2);
        canvas.line(p.x, p.y, p.x + 1, p.y + 16, focus, 2);
    }
    auto result = drawing.EndDraw();
    if (SUCCEEDED(result) && packed) {
        drawing.SetTarget(nullptr);
        render.composite_packed(buffer, frame, hdr10);
    } else if (SUCCEEDED(result) && render.composite) {
        drawing.SetTarget(buffer.target.Get());
        drawing.SetTransform(D2D1::Matrix3x2F::Identity());
        render.color_management->SetInput(0, render.composite.Get());
        drawing.BeginDraw();
        drawing.DrawImage(render.color_management.Get());
        result = drawing.EndDraw();
        render.color_management->SetInput(0, nullptr);
    }
    drawing.SetTarget(nullptr);
    render.interop->ReleaseWrappedResources(&wrapped, 1);
    render.immediate->Flush();
    // Even a failed EndDraw may have queued a resource transition. Fence it.
    render.stopped = FAILED(result);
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

int replay_almanac_book(const wchar_t* path)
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
    if (view.count != 34 || view.page != Page::calendar) return 1;
    click(459, 210, 459);
    click(1060, 210, 1060);
    if (view.calendar.fixed_season != Season::winter) return 2;
    command(Key::pad_right_shoulder);
    if (view.page != Page::water) return 3;
    click(755, 208, 755);
    if (view.water.fixed_ice != IceCover::thin) return 4;
    click(920, 353, 920);
    click(528, 409, 900);
    if (!view.water.fixed_level_offset || *view.water.fixed_level_offset <= 1.0) return 5;
    command(Key::pad_right);
    if (*view.water.fixed_level_offset <= 1.5) return 6;
    AlmanacInputFrame typed{};
    typed.key_count = 5;
    typed.keys[0] = {Key::minus, false, U'-'};
    typed.keys[1] = {Key::zero, false, U'0'};
    typed.keys[2] = {Key::decimal, false, U'.'};
    typed.keys[3] = {Key::five, false, U'5'};
    typed.keys[4] = {Key::enter, true, 0};
    view.input(nullptr, typed);
    if (view.water.fixed_level_offset != -.5) return 15;
    click(497, 353, 497);
    if (view.water.fixed_level_offset) return 7;
    command(Key::pad_cancel);
    if (!view.close) return 8;
    view.close = false;
    view.using_pointer = false;

    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 9;
    struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1Factory> d2d;
    ComPtr<ID2D1RenderTarget> target;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<IDWriteFactory> writing;
    const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))
        || FAILED(wic->CreateBitmap(static_cast<UINT>(book_width), static_cast<UINT>(book_height),
                                    GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap))
        || FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf()))
        || FAILED(d2d->CreateWicBitmapRenderTarget(bitmap.Get(), props, &target))
        || FAILED(target->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), &brush))
        || FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                      reinterpret_cast<IUnknown**>(writing.GetAddressOf())))) return 10;
    std::array<ComPtr<IDWriteTextFormat>, 4> fonts;
    constexpr std::array sizes{43.0f, 27.0f, 18.0f, 15.0f};
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        if (FAILED(writing->CreateTextFormat(i < 2 ? L"Georgia" : L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sizes[i], L"en-US", &fonts[i]))
            || FAILED(fonts[i]->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER))) return 11;
    }
    target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    target->BeginDraw();
    const Canvas canvas(*target.Get(), *brush.Get(), fonts);
    view.layout(&canvas);
    if (FAILED(target->EndDraw())) return 12;

    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(wic->CreateStream(&stream)) || FAILED(stream->InitializeFromFilename(path, GENERIC_WRITE))
        || FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder))
        || FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))
        || FAILED(encoder->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr))
        || FAILED(frame->WriteSource(bitmap.Get(), nullptr)) || FAILED(frame->Commit()) || FAILED(encoder->Commit())) return 13;
    std::puts("Almanac page, keyboard/controller focus, mouse slider, authored height and software drawing passed.");
    return 0;
}

}  // namespace pywel::menu

int wmain(int argc, wchar_t** argv)
{
    return argc == 2 ? pywel::menu::replay_almanac_book(argv[1]) : 14;
}
#endif
