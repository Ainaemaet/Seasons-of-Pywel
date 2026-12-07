#pragma once
#include <array>
#include <cstdint>
#include <string_view>
namespace pywel {
struct RegionalArchiveWindow {const wchar_t* path;std::uint32_t size;std::string_view sha;};
inline constexpr std::array regional_water_indices{
    RegionalArchiveWindow{L"0015/0.pamt",8769783,"83bbdd878dfa8ece02d36421993fcc9080c9ed0edabb45e4f8c51d217c1cc77d"},
    RegionalArchiveWindow{L"dlc/dlc_01/0015/0.pamt",3127722,"fb45f5741ae3f3604e4b4689d076fc9644614d91146070b168453d3c18a18677"}
};
inline constexpr std::string_view regional_water_pack_sha="3c00f7418ad74d6f240b05d1aebc5bf015b8490981e66548b17193cb72ff348c";
}
