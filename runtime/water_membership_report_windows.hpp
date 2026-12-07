#pragma once

#include "water_membership_capture_windows.hpp"
#include "water_selected_actor_capture_windows.hpp"

#include <filesystem>
#include <string_view>

namespace pywel {

inline constexpr std::wstring_view water_probe_log_name = L"PywelWaterProbe.log";

bool append_water_probe_report(const std::filesystem::path& file, std::string_view phase,
                               std::uint64_t elapsed_ms,
                               const std::optional<WaterMembershipCaptureCounts>& counts = std::nullopt,
                               const std::optional<WaterSelectedActorCaptureCounts>& actor = std::nullopt) noexcept;

}  // namespace pywel
