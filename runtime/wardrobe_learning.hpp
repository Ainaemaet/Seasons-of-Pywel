#pragma once

#include <set>
#include <functional>
#include <string>
#include <string_view>
#include <utility>

namespace pywel {

using WardrobeExclusions = std::set<std::string, std::less<>>;

inline bool northern_wardrobe_source(std::string_view name) noexcept
{
    if (!(name.starts_with("cd_nhm_north_") || name.starts_with("cd_nhw_north_"))
        || !name.ends_with(".app_xml")) return false;
    name.remove_prefix(sizeof("cd_nhm_north_") - 1);
    name.remove_suffix(sizeof(".app_xml") - 1);
    return !name.empty() && name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == name.npos;
}

inline void merge_wardrobe_exclusions(std::string_view text, WardrobeExclusions& names)
{
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    const auto line = [&text]() {
        const auto end = text.find_first_of("\r\n");
        auto value = text.substr(0, end);
        text.remove_prefix(end == text.npos ? text.size() : end + 1);
        const auto first = value.find_first_not_of(" \t");
        if (first == value.npos) return std::string_view{};
        return value.substr(first, value.find_last_not_of(" \t") - first + 1);
    };
    // Earlier exclusion files did not require evidence that the NPC's other clothing loaded.
    if (line() != "# v2") return;
    while (!text.empty()) {
        std::string name(line());
        for (char& c : name) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
        if (northern_wardrobe_source(name)) names.insert(std::move(name));
    }
}

}  // namespace pywel
