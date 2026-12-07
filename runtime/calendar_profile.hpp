#pragma once

#include "calendar.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <mutex>
#include <string>
#include <string_view>

namespace pywel {

inline constexpr char calendar_profile_filename[] = "PywelClimate.calendar";
inline constexpr std::size_t calendar_profile_limit = 4096;

struct CalendarProfileResult {
    std::optional<CalendarSettings> settings;
    std::string_view error;
    std::size_t line;
};

CalendarProfileResult read_calendar_profile(std::istream& input);
std::optional<std::string> serialize_calendar_profile(const CalendarSettings& settings);

struct SavedCalendarProfile {
    std::uint64_t revision;
    CalendarSettings settings;
};

// Serialize the replacement and notification together so the revision order
// agrees with the profile on disk, including concurrent saves.
class CalendarProfileSaves {
public:
    template<class ReplaceFile>
    bool save(const CalendarSettings& settings, ReplaceFile replace_file)
    {
        const std::lock_guard lock(mutex_);
        if (!replace_file()) {
            return false;
        }
        latest_ = SavedCalendarProfile{latest_ ? latest_->revision + 1 : 1, settings};
        fixed_winter_.store(settings.fixed_season == Season::winter, std::memory_order_release);
        revision_.store(latest_->revision, std::memory_order_release);
        return true;
    }

    std::uint64_t revision() const noexcept { return revision_.load(std::memory_order_acquire); }
    bool fixed_winter_or(bool startup) const noexcept {
        const int saved = fixed_winter_.load(std::memory_order_acquire);
        return saved < 0 ? startup : saved != 0;
    }
    std::optional<SavedCalendarProfile> try_read_after(std::uint64_t revision) const;

private:
    mutable std::mutex mutex_;
    std::optional<SavedCalendarProfile> latest_;
    std::atomic<std::uint64_t> revision_{0};
    std::atomic<int> fixed_winter_{-1};
};

// The Almanac and the game-thread observer share the same ASI instance.
CalendarProfileSaves& calendar_profile_saves() noexcept;

}  // namespace pywel
