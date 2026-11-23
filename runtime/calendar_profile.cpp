#include "calendar_profile.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <istream>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "calendar_profile_windows.hpp"

#include <sstream>
#include <utility>
#endif

namespace pywel {
namespace {

constexpr std::string_view profile_header = "[pywel-calendar-v1]";
constexpr std::array<std::string_view, 4> names{"spring", "summer", "autumn", "winter"};
constexpr std::array<std::string_view, 3> snow_paces{"slow", "normal", "fast"};
constexpr std::array<std::string_view, 17> keys{
    "season", "year_start", "transition_days", "spring_days", "summer_days",
    "autumn_days", "winter_days", "snow_pace",
    "wind_everywhere", "wind_hernand", "wind_pailune", "wind_demeniss", "wind_delesyia",
    "wind_crimson_desert", "wind_mountains", "wind_desert", "wind_settlements"
};
enum Field : std::size_t { selection, year_start, transition_days, first_duration, first_wind=8 };
static_assert(keys.size()-first_wind == static_cast<std::size_t>(WindRegion::count));

std::string_view trim(std::string_view text)
{
    constexpr std::string_view space = " \t\r";
    const auto first = text.find_first_not_of(space);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(space) - first + 1);
}

std::optional<Season> parse_season(std::string_view text)
{
    const auto found = std::ranges::find(names, text);
    if (found == names.end()) {
        return std::nullopt;
    }
    return static_cast<Season>(found - names.begin());
}

}  // namespace

CalendarProfileResult read_calendar_profile(std::istream& input)
{
    std::array<char, calendar_profile_limit + 1> bytes{};
    input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    const auto count = static_cast<std::size_t>(input.gcount());
    if (count > calendar_profile_limit) {
        return {{}, "calendar profile exceeds 4096 bytes", 0};
    }
    if (input.bad() || !input.eof()) {
        return {{}, "could not read calendar profile", 0};
    }

    std::string_view text(bytes.data(), count);
    if (text.starts_with("\xef\xbb\xbf")) {
        text.remove_prefix(3);
    }
    if (text.find('\0') != std::string_view::npos) {
        return {{}, "calendar profile contains a NUL byte", 0};
    }

    std::array<bool, keys.size()> seen{};
    CalendarSettings settings;
    bool header_seen = false;
    std::size_t line_number = 0;
    while (!text.empty()) {
        ++line_number;
        const auto newline = text.find('\n');
        const auto line = trim(text.substr(0, newline));
        text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
        if (line.empty() || line.starts_with('#')) {
            continue;
        }
        if (!header_seen) {
            if (line != profile_header) {
                return {{}, "expected [pywel-calendar-v1] header", line_number};
            }
            header_seen = true;
            continue;
        }

        const auto equals = line.find('=');
        if (equals == std::string_view::npos) {
            return {{}, "expected key=value", line_number};
        }
        const auto key = trim(line.substr(0, equals));
        const auto value = trim(line.substr(equals + 1));
        const auto found = std::ranges::find(keys, key);
        if (found == keys.end()) {
            return {{}, "unknown calendar key", line_number};
        }
        const auto field = static_cast<std::size_t>(found - keys.begin());
        if (seen[field]) {
            return {{}, "duplicate calendar key", line_number};
        }
        seen[field] = true;

        if (key == "snow_pace") {
            const auto pace = std::ranges::find(snow_paces, value);
            if (pace == snow_paces.end()) return {{}, "unknown snow pace", line_number};
            settings.snow_pace = static_cast<SnowPace>(pace - snow_paces.begin());
            continue;
        }

        if (field == selection && value == "calendar") {
            continue;
        }
        if (field == selection || field == year_start) {
            const auto season = parse_season(value);
            if (!season) {
                return {{}, "unknown season", line_number};
            }
            if (field == selection) {
                settings.fixed_season = season;
            } else {
                settings.first_season = *season;
            }
            continue;
        }

        unsigned number = 0;
        const auto number_error = field >= first_wind ? "expected a wind percentage" : "expected an unsigned day count";
        if (value.empty()) {
            return {{}, number_error, line_number};
        }
        const char* end = value.data() + value.size();
        const auto [after, error] = std::from_chars(value.data(), end, number);
        if (error != std::errc{} || after != end) {
            return {{}, number_error, line_number};
        }
        if (field >= first_wind) {
            if (number > max_wind_percent) return {{}, "wind must be between 0 and 400 percent", line_number};
            settings.wind_percent[field-first_wind] = number;
            continue;
        }
        if (field == transition_days) {
            settings.changeover_days = number;
        } else {
            if (number > max_calendar_season_days) {
                return {{}, "season length must be between 0 and 365", line_number};
            }
            settings.season_days[field - first_duration] = number;
        }
    }

    if (!header_seen) {
        return {{}, "expected [pywel-calendar-v1] header", 0};
    }
    if (!read_calendar(settings, 1)) {
        return {{}, "day mode needs at least one enabled season", 0};
    }
    return {settings, {}, 0};
}

std::optional<std::string> serialize_calendar_profile(const CalendarSettings& settings)
{
    const auto first = static_cast<std::size_t>(settings.first_season);
    const auto pace = static_cast<std::size_t>(settings.snow_pace);
    if (first >= names.size() || pace >= snow_paces.size()
            || std::ranges::any_of(settings.season_days, [](unsigned days) { return days > max_calendar_season_days; })
            || !read_calendar(settings, 1)) {
        return std::nullopt;
    }

    std::string text(profile_header);
    text += '\n';
    const auto append = [&](std::string_view key, std::string_view value) {
        text += key;
        text += '=';
        text += value;
        text += '\n';
    };
    append(keys[selection], settings.fixed_season ? names[static_cast<std::size_t>(*settings.fixed_season)] : "calendar");
    append(keys[year_start], names[first]);
    append(keys[transition_days], std::to_string(settings.changeover_days));
    for (std::size_t index = 0; index < settings.season_days.size(); ++index) {
        append(keys[first_duration + index], std::to_string(settings.season_days[index]));
    }
    // Normal is the historical default. Preserve existing profiles on an ordinary save.
    if (settings.snow_pace != SnowPace::normal) append("snow_pace", snow_paces[pace]);
    for (std::size_t index = 0; index < settings.wind_percent.size(); ++index) {
        if (const auto wind = settings.wind_percent[index]) {
            if (*wind > max_wind_percent) return {};
            append(keys[first_wind+index],std::to_string(*wind));
        }
    }
    return text;
}

std::optional<SavedCalendarProfile> CalendarProfileSaves::try_read_after(std::uint64_t last_revision) const
{
    if (last_revision >= revision()) {
        return std::nullopt;
    }
    const std::unique_lock lock(mutex_, std::try_to_lock);
    return lock && latest_ && latest_->revision > last_revision ? latest_ : std::nullopt;
}

CalendarProfileSaves& calendar_profile_saves() noexcept
{
    static CalendarProfileSaves saves;
    return saves;
}

#ifdef _WIN32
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

CalendarProfileFileResult read_calendar_profile_file(const std::filesystem::path& directory)
{
    using Status = CalendarProfileFileStatus;
    const auto bytes = read_local_profile_bytes<calendar_profile_limit>(directory / calendar_profile_filename);
    if (bytes.status != Status::loaded) {
        return {bytes.status};
    }

    std::istringstream input{std::string(bytes.view())};
    auto profile = read_calendar_profile(input);
    return {profile.settings ? Status::loaded : Status::invalid, profile};
}
#endif

}  // namespace pywel
