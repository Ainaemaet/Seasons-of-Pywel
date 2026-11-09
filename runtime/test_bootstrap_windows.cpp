#include "bootstrap_windows.hpp"

#include <iostream>
#include <stdexcept>

namespace {

void require(bool ok, const char* message)
{
    if (!ok) {
        throw std::runtime_error(message);
    }
}

void verify_profiles(const std::filesystem::path& image, const std::filesystem::path& wrong_image,
                     const std::filesystem::path& fixtures)
{
    using pywel::HostStatus;
    using pywel::Season;
    using pywel::StartupCalendarStatus;
    const auto wrong = pywel::inspect_startup(wrong_image, fixtures / L"fixed");
    require(wrong.host == HostStatus::different_profile && wrong.calendar == StartupCalendarStatus::not_checked
            && !wrong.profile.settings && !wrong.fixed && !wrong.climate_capture,
            "unrecognized host read the profile or checked climate capture");

    const auto missing = pywel::inspect_startup(image, fixtures / L"missing");
    require(missing.host == HostStatus::matching_disk_profile
            && missing.climate_capture == HostStatus::matching_disk_profile
            && missing.calendar == StartupCalendarStatus::default_calendar
            && missing.profile.settings && !missing.profile.settings->fixed_season && !missing.fixed
            && pywel::describe_startup(missing).find("waiting for a confirmed field day") != std::string::npos,
            "missing profile did not use default calendar");

    const auto calendar = pywel::inspect_startup(image, fixtures / L"calendar");
    require(calendar.calendar == StartupCalendarStatus::waiting_for_day && calendar.profile.settings
            && calendar.profile.settings->first_season == Season::autumn
            && calendar.profile.settings->season_days[3] == 22 && !calendar.fixed,
            "valid calendar profile did not preserve settings while waiting");

    const auto fixed = pywel::inspect_startup(image, fixtures / L"fixed");
    require(fixed.calendar == StartupCalendarStatus::fixed_season && fixed.profile.settings
            && fixed.fixed && fixed.fixed->season == Season::winter && fixed.fixed->temperature_shift_c == -24
            && pywel::describe_startup(fixed).find("fixed season requested Winter") != std::string::npos
            && pywel::describe_startup(fixed).find("climate capture disk profile matched") != std::string::npos,
            "fixed profile did not expose the requested season");

    const auto malformed = pywel::inspect_startup(image, fixtures / L"malformed");
    require(malformed.calendar == StartupCalendarStatus::invalid_profile
            && !malformed.profile.settings && !malformed.fixed && malformed.profile.line == 2
            && pywel::describe_startup(malformed).find("unknown season on line 2") != std::string::npos,
            "malformed profile was not refused with its line");

    const auto oversized = pywel::inspect_startup(image, fixtures / L"oversized");
    require(oversized.calendar == StartupCalendarStatus::invalid_profile
            && !oversized.profile.settings && oversized.profile.error == "calendar profile exceeds 4096 bytes",
            "oversized profile was not refused");

    const auto unreadable = pywel::inspect_startup(image, fixtures / L"unreadable");
    require(unreadable.calendar == StartupCalendarStatus::profile_unreadable
            && !unreadable.profile.settings, "profile path referring to a directory was accepted");

    std::cout << "Startup profile gate verified with seven host and profile cases\n";
}

void verify_climate_refusal(const std::filesystem::path& changed_image, const std::filesystem::path& fixtures)
{
    using pywel::HostStatus;
    const auto startup = pywel::inspect_startup(changed_image, fixtures / L"fixed");
    require(pywel::inspect_game_file(changed_image) == HostStatus::matching_disk_profile
            && startup.host == HostStatus::matching_disk_profile
            && startup.climate_capture == HostStatus::different_profile
            && startup.calendar == pywel::StartupCalendarStatus::fixed_season
            && startup.fixed && startup.fixed->season == pywel::Season::winter
            && pywel::describe_startup(startup).find("climate capture disk profile differs") != std::string::npos,
            "climate-only change did not refuse capture independently of the calendar");
    std::cout << "Altered climate window refused while the base host and calendar passed\n";
}

}  // namespace

int wmain(int argc, wchar_t** argv)
try {
    if (argc < 5 || argc > 7) {
        std::cerr << "usage: test_bootstrap <real image> <short image> <same-size wrong image> "
                     "<missing image> [profile fixtures [climate-only changed image]]\n";
        return 2;
    }
    using pywel::HostStatus;
    struct Case {
        std::filesystem::path image;
        HostStatus expected;
    };
    const Case cases[]{
        {argv[1], HostStatus::matching_disk_profile},
        {argv[2], HostStatus::wrong_size},
        {argv[3], HostStatus::different_profile},
        {argv[4], HostStatus::unreadable},
        {L"unrelated.exe", HostStatus::other_process},
    };
    for (const auto& test : cases) {
        const auto actual = pywel::inspect_game_file(test.image);
        if (actual != test.expected) {
            std::cerr << "Expected " << pywel::describe_host(test.expected)
                      << ", got " << pywel::describe_host(actual) << '\n';
            return 1;
        }
    }
    std::cout << "Windows host bootstrap verified: admitted profile and four refusal paths\n";
    if (argc >= 6) {
        verify_profiles(argv[1], argv[3], argv[5]);
    }
    if (argc == 7) {
        verify_climate_refusal(argv[6], argv[5]);
    }
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
