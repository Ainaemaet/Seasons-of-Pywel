#include "water_profile.hpp"

#include <algorithm>
#include <array>
#include <charconv>

namespace pywel {
namespace {

constexpr std::string_view header = "[pywel-water-v1]";
constexpr std::array names{
    std::string_view("off"), std::string_view("thin"), std::string_view("thick"), std::string_view("solid")
};

std::string_view trim(std::string_view text) noexcept
{
    constexpr std::string_view space = " \t\r";
    const auto first = text.find_first_not_of(space);
    return first == std::string_view::npos ? std::string_view{}
        : text.substr(first, text.find_last_not_of(space) - first + 1);
}

}  // namespace

std::optional<WaterPreferences> read_water_profile(std::string_view text) noexcept
{
    if (text.size() > water_profile_limit || text.find('\0') != std::string_view::npos) {
        return std::nullopt;
    }
    if (text.starts_with("\xef\xbb\xbf")) {
        text.remove_prefix(3);
    }

    WaterPreferences preferences;
    bool header_seen = false;
    bool ice_seen = false;
    bool height_seen = false;
    while (!text.empty()) {
        const auto newline = text.find('\n');
        const auto line = trim(text.substr(0, newline));
        text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
        if (line.empty() || line.starts_with('#')) {
            continue;
        }
        if (!header_seen) {
            if (line != header) {
                return std::nullopt;
            }
            header_seen = true;
            continue;
        }
        const auto equals = line.find('=');
        if (equals == std::string_view::npos) {
            return std::nullopt;
        }
        const auto key = trim(line.substr(0, equals));
        const auto value = trim(line.substr(equals + 1));
        if (key == "ice" && !ice_seen) {
            ice_seen = true;
            if (value != "auto") {
                const auto mode = std::ranges::find(names, value);
                if (mode == names.end()) {
                    return std::nullopt;
                }
                preferences.fixed_ice = static_cast<IceCover>(mode - names.begin());
            }
        } else if (key == "height" && !height_seen) {
            height_seen = true;
            if (value != "authored") {
                if (value.empty()) {
                    return std::nullopt;
                }
                double offset = 0.0;
                const auto end = value.data() + value.size();
                const auto [after, error] = std::from_chars(value.data(), end, offset);
                if (error != std::errc{} || after != end || !valid_water_level_offset(offset)) {
                    return std::nullopt;
                }
                preferences.fixed_level_offset = offset;
            }
        } else {
            return std::nullopt;
        }
    }
    return header_seen ? std::optional{preferences} : std::nullopt;
}

std::optional<std::string> serialize_water_profile(const WaterPreferences& preferences)
{
    if (!valid_water_preferences(preferences)) {
        return std::nullopt;
    }
    std::string text(header);
    text += "\nice=";
    text += preferences.fixed_ice ? names[static_cast<std::size_t>(*preferences.fixed_ice)] : "auto";
    text += "\nheight=";
    if (preferences.fixed_level_offset) {
        std::array<char, 32> buffer{};
        const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(),
                                                *preferences.fixed_level_offset);
        if (error != std::errc{}) {
            return std::nullopt;
        }
        text.append(buffer.data(), end);
    } else {
        text += "authored";
    }
    text += '\n';
    return text;
}

}  // namespace pywel
