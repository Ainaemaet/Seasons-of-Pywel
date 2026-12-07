#include "calendar_profile.hpp"

#include <array>
#include <charconv>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <string>

namespace {

int inspect_calendar(const std::filesystem::path& directory, const std::optional<std::string>& day_text,
                     bool print_shift)
{
    std::optional<std::int64_t> day;
    if (day_text) {
        std::int64_t value = 0;
        const char* end = day_text->data() + day_text->size();
        const auto [after, error] = std::from_chars(day_text->data(), end, value);
        if (error != std::errc{} || after != end || value < 1) {
            std::cerr << "Game day must be a positive integer\n";
            return 2;
        }
        day = value;
    }

    std::ifstream input(directory / pywel::calendar_profile_filename, std::ios::binary);
    if (!input) {
        std::cerr << "Could not open " << pywel::calendar_profile_filename << '\n';
        return 2;
    }
    const auto profile = pywel::read_calendar_profile(input);
    if (!profile.settings) {
        std::cerr << profile.error;
        if (profile.line) {
            std::cerr << " on line " << profile.line;
        }
        std::cerr << '\n';
        return 2;
    }
    const auto reading = pywel::read_calendar(*profile.settings, day);
    if (!reading) {
        if (print_shift) {
            std::cerr << "Calendar mode requires a confirmed game day\n";
            return 2;
        }
        std::cout << "Calendar mode is waiting for a confirmed game day\n";
        return 0;
    }
    if (print_shift) {
        std::cout << std::setprecision(std::numeric_limits<float>::max_digits10)
                  << reading->temperature_shift_c << '\n';
        return 0;
    }

    constexpr std::array<std::string_view, 4> names{"Spring", "Summer", "Autumn", "Winter"};
    std::cout << names[static_cast<std::size_t>(reading->season)];
    if (reading->day) {
        std::cout << " day " << reading->day->number << " of " << reading->day->length;
    } else {
        std::cout << " (fixed)";
    }
    std::cout << "\nTemperature shift " << reading->temperature_shift_c << " C\n";
    return 0;
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
#else
int main(int argc, char** argv)
#endif
try {
    const bool print_shift = argc > 1 && std::filesystem::path(argv[1]) == "--shift";
    const int directory = print_shift ? 2 : 1;
    if (argc != directory + 1 && argc != directory + 2) {
        std::cerr << "Usage: pywel-calendar [--shift] <profile directory> [game day]\n";
        return 2;
    }
    std::optional<std::string> day;
    if (argc == directory + 2) {
        day = std::filesystem::path(argv[directory + 1]).string();
    }
    return inspect_calendar(argv[directory], day, print_shift);
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 2;
}
