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
constexpr std::array<std::string_view, 7> keys{
    "season", "year_start", "transition_days", "spring_days", "summer_days",
    "autumn_days", "winter_days"
};
enum Field : std::size_t { selection, year_start, transition_days, first_duration };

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

        unsigned days = 0;
        if (value.empty()) {
            return {{}, "expected an unsigned day count", line_number};
        }
        const char* end = value.data() + value.size();
        const auto [after, error] = std::from_chars(value.data(), end, days);
        if (error != std::errc{} || after != end) {
            return {{}, "expected an unsigned day count", line_number};
        }
        if (field == transition_days) {
            settings.changeover_days = days;
        } else {
            if (days > max_calendar_season_days) {
                return {{}, "season length must be between 0 and 365", line_number};
            }
            settings.season_days[field - first_duration] = days;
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
    if (first >= names.size()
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
    return text;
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
    const auto path = directory / calendar_profile_filename;
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                    OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return {GetLastError() == ERROR_FILE_NOT_FOUND ? Status::missing : Status::unreadable};
    }
    struct CloseProfile {
        HANDLE handle;
        ~CloseProfile() { CloseHandle(handle); }
    } close{handle};

    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER size{};
    std::array<char, calendar_profile_limit + 1> bytes{};
    if (GetFileType(handle) != FILE_TYPE_DISK || !GetFileInformationByHandle(handle, &info)
        || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        || !GetFileSizeEx(handle, &size) || size.QuadPart < 0) {
        return {Status::unreadable};
    }
    const auto wanted = static_cast<DWORD>(std::min<LONGLONG>(size.QuadPart, static_cast<LONGLONG>(bytes.size())));
    DWORD read = 0;
    if (!ReadFile(handle, bytes.data(), wanted, &read, nullptr) || read != wanted) {
        return {Status::unreadable};
    }

    std::istringstream input(std::string(bytes.data(), read));
    auto profile = read_calendar_profile(input);
    return {profile.settings ? Status::loaded : Status::invalid, profile};
}
#endif

}  // namespace pywel
