#include "bootstrap_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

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
            && pywel::describe_startup(fixed).find("climate capture disk profile matched") != std::string::npos
            && pywel::describe_startup(fixed).ends_with("native observation detached"),
            "fixed profile did not distinguish the request and matching disk profile from native observation");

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

void verify_water_profiles(const std::filesystem::path& image, const std::filesystem::path& wrong_image,
                           const std::filesystem::path& fixtures)
{
    using pywel::HostStatus;
    using pywel::IceCover;
    using pywel::StartupCalendarStatus;
    using pywel::StartupWaterStatus;
    using pywel::WaterPreferences;
    const auto wrong = pywel::inspect_startup(wrong_image, fixtures / L"fixed");
    require(wrong.host == HostStatus::different_profile && wrong.water == StartupWaterStatus::not_checked
            && !wrong.water_preferences, "unrecognized host admitted a water profile");

    const auto missing = pywel::inspect_startup(image, fixtures / L"missing");
    require(missing.water == StartupWaterStatus::default_water && missing.water_preferences == WaterPreferences{}
            && pywel::describe_startup(missing).find("water defaults requested") != std::string::npos,
            "missing water profile did not choose Auto at authored height");

    const auto fixed = pywel::inspect_startup(image, fixtures / L"fixed");
    require(fixed.calendar == StartupCalendarStatus::fixed_season && fixed.fixed
            && fixed.water == StartupWaterStatus::profile_loaded
            && fixed.water_preferences == WaterPreferences{IceCover::thick, -1.25}
            && pywel::describe_startup(fixed).find("water profile accepted") != std::string::npos,
            "valid startup water preferences were not admitted alongside the fixed calendar");

    const auto bad_calendar = pywel::inspect_startup(image, fixtures / L"malformed");
    require(bad_calendar.calendar == StartupCalendarStatus::invalid_profile
            && bad_calendar.water == StartupWaterStatus::profile_loaded
            && bad_calendar.water_preferences == WaterPreferences{IceCover::open, {}},
            "invalid calendar prevented a valid water profile from being read");

    const auto bad_water = pywel::inspect_startup(image, fixtures / L"water-malformed");
    require(bad_water.calendar == StartupCalendarStatus::fixed_season && bad_water.fixed
            && bad_water.fixed->season == pywel::Season::winter
            && bad_water.water == StartupWaterStatus::invalid_profile && !bad_water.water_preferences
            && pywel::describe_startup(bad_water).find("water profile refused") != std::string::npos,
            "malformed water profile affected the calendar or supplied a water preference");

    const auto oversized = pywel::inspect_startup(image, fixtures / L"oversized");
    require(oversized.water == StartupWaterStatus::invalid_profile && !oversized.water_preferences,
            "oversized water profile was accepted");
    const auto unreadable = pywel::inspect_startup(image, fixtures / L"unreadable");
    require(unreadable.water == StartupWaterStatus::profile_unreadable && !unreadable.water_preferences,
            "water profile path referring to a directory was accepted");

    std::cout << "Startup water profile admission verified independently of the calendar\n";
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

constexpr std::uint64_t pinned_base = 0x140000000;

struct MappedRange {
    std::uint32_t rva = 0;
    std::vector<std::uint8_t> bytes;
};

struct MappedImageFixture {
    std::vector<MappedRange> ranges;
    std::size_t reads = 0;
};

std::size_t read_mapped_fixture(void* context, std::uint64_t address, std::span<std::uint8_t> destination) noexcept
{
    auto& fixture = *static_cast<MappedImageFixture*>(context);
    ++fixture.reads;
    if (address < pinned_base) {
        return 0;
    }
    const auto match = std::ranges::find(fixture.ranges, address - pinned_base, &MappedRange::rva);
    if (match == fixture.ranges.end()) {
        return 0;
    }
    const auto count = std::min(match->bytes.size(), destination.size());
    std::copy_n(match->bytes.begin(), count, destination.begin());
    return count;
}

MappedImageFixture load_mapped_fixture(const std::filesystem::path& file)
{
    MappedImageFixture fixture{};
    std::ifstream input(file, std::ios::binary);
    require(static_cast<bool>(input), "could not open mapped image fixture");
    while (input.peek() != std::char_traits<char>::eof()) {
        require(fixture.ranges.size() < 128, "too many mapped image fixture ranges");
        auto& range = fixture.ranges.emplace_back();
        std::uint32_t length = 0;
        require(input.read(reinterpret_cast<char*>(&range.rva), sizeof(range.rva))
                && input.read(reinterpret_cast<char*>(&length), sizeof(length))
                && length > 0 && length <= 1024, "invalid mapped climate fixture range");
        range.bytes.resize(length);
        require(static_cast<bool>(input.read(reinterpret_cast<char*>(range.bytes.data()), length)),
                "mapped image fixture range truncated");
    }
    require(!fixture.ranges.empty() && fixture.ranges.front().rva == 0, "mapped fixture lacks its header");
    return fixture;
}

void verify_mapped_climate(const std::filesystem::path& file)
{
    using pywel::ClimateImageStatus;
    auto fixture = load_mapped_fixture(file);
    const auto verify = [&] {
        fixture.reads = 0;
        return pywel::inspect_climate_image(pinned_base, read_mapped_fixture, &fixture);
    };
    require(verify() == ClimateImageStatus::matching_profile && fixture.reads == fixture.ranges.size(),
            "matching fixed-base image refused");
    fixture.reads = 0;
    require(pywel::inspect_climate_image(pinned_base + 0x1000, read_mapped_fixture, &fixture)
            == ClimateImageStatus::different_base && fixture.reads == 0, "different base was read or admitted");
    require(pywel::inspect_climate_image(pinned_base, nullptr, nullptr)
            == ClimateImageStatus::unavailable_range, "missing reader admitted");

    auto& header = fixture.ranges.front().bytes;
    header.front() ^= std::uint8_t{1};
    require(verify() == ClimateImageStatus::different_profile && fixture.reads == 1,
            "changed headers admitted or extra ranges read");
    header.front() ^= std::uint8_t{1};

    struct ChangedInstruction {
        std::uint32_t window_rva, instruction_rva;
    };
    for (const auto change : std::array{
             ChangedInstruction{0x11018da0, 0x11018fa0}, // Native queue binding return.
             ChangedInstruction{0x3b814f0, 0x3b8151a},  // Fence release call.
             ChangedInstruction{0xf8e7fe5, 0xf8e802c}   // Primary fence assignment boundary.
         }) {
        const auto range = std::ranges::find(fixture.ranges, change.window_rva, &MappedRange::rva);
        const auto index = change.instruction_rva - change.window_rva;
        require(range != fixture.ranges.end() && index < range->bytes.size(), "missing startup or lifetime fixture range");
        range->bytes[index] ^= std::uint8_t{1};
        require(verify() == ClimateImageStatus::different_profile, "changed mapped startup or retirement code admitted");
        range->bytes[index] ^= std::uint8_t{1};
    }

    constexpr std::uint32_t queue_rva = 0x11018da0;
    const auto queue = std::ranges::find(fixture.ranges, queue_rva, &MappedRange::rva);
    require(queue != fixture.ranges.end(), "missing native queue initialization range");
    queue->rva = 0x10b0bba0;
    require(verify() == ClimateImageStatus::unavailable_range, "disk offset accepted in place of the mapped RVA");
    queue->rva = queue_rva;
    queue->bytes.pop_back();
    require(verify() == ClimateImageStatus::unavailable_range, "partial mapped range admitted");

    pywel::StartupStatus status{pywel::HostStatus::matching_disk_profile};
    status.climate_capture = pywel::HostStatus::matching_disk_profile;
    status.climate_image = ClimateImageStatus::different_profile;
    const auto message = pywel::describe_startup(status);
    require(message.find("climate capture disk profile matched, loaded profile differs") != std::string::npos
            && message.ends_with("native observation detached"),
            "loaded mismatch was not distinguished from the disk match and detached observer");
    require(pywel::inspect_current_climate_image() != ClimateImageStatus::matching_profile,
            "test executable admitted as a loaded game image");
    std::cout << "Mapped climate profile verified with " << fixture.ranges.size()
              << " copied ranges and 9 refusal cases\n";
}

void verify_mapped_field(const std::filesystem::path& file)
{
    using pywel::LoadedImageStatus;
    auto fixture = load_mapped_fixture(file);
    const auto verify = [&] {
        fixture.reads = 0;
        return pywel::inspect_field_image(pinned_base, read_mapped_fixture, &fixture);
    };
    require(fixture.ranges.size() == 26 && verify() == LoadedImageStatus::matching_profile
            && fixture.reads == fixture.ranges.size(), "exact field windows refused");
    fixture.reads = 0;
    require(pywel::inspect_field_image(pinned_base + 0x1000, read_mapped_fixture, &fixture)
            == LoadedImageStatus::different_base && fixture.reads == 0, "different field base was read");
    require(pywel::inspect_field_image(pinned_base, nullptr, nullptr)
            == LoadedImageStatus::unavailable_range, "missing field reader admitted");

    fixture.ranges.front().bytes.front() ^= std::uint8_t{1};
    require(verify() == LoadedImageStatus::different_profile && fixture.reads == 1,
            "changed header admitted the field windows");
    fixture.ranges.front().bytes.front() ^= std::uint8_t{1};
    for (auto& range : std::span(fixture.ranges).subspan(1)) {
        range.bytes.back() ^= std::uint8_t{1};
        require(verify() == LoadedImageStatus::different_profile, "changed field instruction window admitted");
        range.bytes.back() ^= std::uint8_t{1};
    }

    constexpr std::uint32_t clear_rva = 0x98308d1;
    const auto clear = std::ranges::find(fixture.ranges, clear_rva, &MappedRange::rva);
    require(clear != fixture.ranges.end(), "clear-store fixture missing");
    clear->rva = 0x93236d1;
    require(verify() == LoadedImageStatus::unavailable_range, "raw clear-store offset accepted as a mapped RVA");
    clear->rva = clear_rva;
    clear->bytes.pop_back();
    require(verify() == LoadedImageStatus::unavailable_range, "short clear-store window admitted");
    require(pywel::inspect_climate_image(pinned_base, read_mapped_fixture, &fixture)
            == LoadedImageStatus::unavailable_range, "field profile supplied unrelated climate windows");

    pywel::StartupStatus status{pywel::HostStatus::matching_disk_profile};
    status.climate_capture = pywel::HostStatus::matching_disk_profile;
    status.climate_image = LoadedImageStatus::matching_profile;
    status.field_image = LoadedImageStatus::different_profile;
    const auto description = pywel::describe_startup(status);
    require(description.find("climate capture disk profile matched, loaded profile matched") != std::string::npos
            && description.find("field capture loaded profile differs") != std::string::npos
            && description.ends_with("native observation detached"),
            "a field refusal changed the climate status or implied attachment");
    status.field_image = LoadedImageStatus::matching_profile;
    require(pywel::describe_startup(status).ends_with("field capture loaded profile matched, native observation detached"),
            "a field match implied native attachment");
    require(pywel::inspect_current_field_image() != LoadedImageStatus::matching_profile,
            "the test executable admitted as the loaded field image");
    std::cout << "Mapped field profile verified with 25 copied windows and independent refusal checks\n";
}

void verify_loader_witness(const std::filesystem::path& file)
{
    auto fixture = load_mapped_fixture(file);
    std::array frames{
        reinterpret_cast<void*>(pinned_base + 0x218a1),
        reinterpret_cast<void*>(pinned_base + 0x30df8),
        reinterpret_cast<void*>(pinned_base + 0x333b3),
        reinterpret_cast<void*>(pinned_base + 0x1fc8d),
    };
    const auto verify = [&] {
        return pywel::inspect_loader_route(pinned_base, frames, read_mapped_fixture, &fixture);
    };
    const auto startup = verify();
    require(startup.description == "GetStartupInfoW" && startup.origin_frame == 4
            && fixture.reads == fixture.ranges.size(),
            "pinned deferred startup route refused");
    frames.back() = reinterpret_cast<void*>(pinned_base + 0x1f918);
    const auto command_line = verify();
    require(command_line.description == "GetCommandLineW", "a different pinned wrapper was not distinguished");

    // Reproduce the entry detours seen in the loaded proxy. None of these
    // forwarders supplies a frame in a deferred startup route.
    fixture.ranges.insert(fixture.ranges.end(), {
        {0x1fd80, {0xe9, 0x4f, 0x12, 0xfd, 0xff}},
        {0x1fda0, {0xe9, 0xee, 0x11, 0xfd, 0xff}},
        {0x1fde0, {0xe9, 0x2e, 0x11, 0xfd, 0xff}},
        {0x1fe20, {0xe9, 0x2f, 0x11, 0xfd, 0xff}},
    });
    fixture.reads = 0;
    const auto with_forwarder_detours = verify();
    require(with_forwarder_detours.description == "GetCommandLineW"
            && with_forwarder_detours.origin_frame == 4
            && fixture.reads == fixture.ranges.size() - 4,
            "unrelated forwarder detours blocked the observed deferred startup");
    fixture.ranges.resize(fixture.ranges.size() - 4);

    std::array with_origin{frames[0], frames[1], frames[2], frames[3],
                           reinterpret_cast<void*>(pinned_base + 0x87e48e1)};
    require(pywel::matches_almanac_startup(command_line, with_origin, pinned_base)
            && !pywel::matches_almanac_startup(startup, with_origin, pinned_base)
            && !pywel::matches_almanac_startup(command_line, frames, pinned_base)
            && !pywel::matches_almanac_startup(command_line, with_origin, pinned_base + 1),
            "Almanac startup did not enforce the qualified proxy and game origin");
    for (const auto enumeration : {0x21d84, 0x21e64}) {
        for (const auto parent : {0x30eac, 0x30f6c, 0x31058}) {
            const std::array enumerated{
                frames[0], reinterpret_cast<void*>(pinned_base + enumeration),
                reinterpret_cast<void*>(pinned_base + parent), frames[2], frames[3],
            };
            const auto found = pywel::inspect_loader_route(pinned_base, enumerated, read_mapped_fixture, &fixture);
            require(found.description == "GetCommandLineW" && found.origin_frame == 5,
                    "an enumerated loader route was refused or its origin offset was wrong");
        }
    }
    constexpr std::array<std::string_view, 4> refusal{
        "initializer return differs", "plugin-loader return differs", "dispatcher return differs",
        "wrapper return differs",
    };
    fixture.reads = 0;
    for (std::size_t index = 0; index < frames.size(); ++index) {
        auto& frame = frames[index];
        const auto original = frame;
        frame = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(frame) + 1);
        require(verify().description == refusal[index] && fixture.reads == 0,
                "an incorrect return frame was read or its refusal stage was lost");
        frame = original;
    }
    require(pywel::inspect_loader_route(pinned_base, std::span(frames).first(3),
                                        read_mapped_fixture, &fixture).description == "deferred chain truncated"
            && fixture.reads == 0,
            "a partial call chain was read or admitted");
    for (auto& range : fixture.ranges) {
        range.bytes.front() ^= std::uint8_t{1};
        require(verify().description == "proxy fingerprint differs", "changed mapped loader bytes were admitted");
        range.bytes.front() ^= std::uint8_t{1};
    }
    fixture.ranges.back().bytes.pop_back();
    require(verify().description == "proxy window unreadable", "a short loader window was admitted");

    const auto report = pywel::describe_current_startup_witness({}, nullptr);
    require(report.starts_with("loader route=caller missing from capture, direct=?, returns=none") && report.find("dynamic-code flags=") != std::string::npos
            && report.find("CFG flags=") != std::string::npos && report.find("shadow-stack flags=") != std::string::npos,
            "startup policy observations were lost when the loader route was unavailable");
    std::cout << "Detached startup witness verified against copied loader windows\n"
              << "Test process: " << report << '\n';
}

void verify_updated_loader_witness(const std::filesystem::path& file)
{
    using pywel::AlmanacGameBuild;
    constexpr auto build = AlmanacGameBuild::steam_26636972;
    auto fixture = load_mapped_fixture(file);
    std::array frames{reinterpret_cast<void*>(pinned_base + 0x2831a),
                      reinterpret_cast<void*>(pinned_base + 0x31157),
                      reinterpret_cast<void*>(pinned_base + 0x31733),
                      reinterpret_cast<void*>(pinned_base + 0x2c8a5),
                      reinterpret_cast<void*>(pinned_base + 0xf893941)};
    const auto verify = [&] {
        return pywel::inspect_loader_route(pinned_base, frames, read_mapped_fixture, &fixture);
    };
    const auto route = verify();
    require(route.description == "GetCommandLineW" && route.origin_frame == 4,
            "updated proxy startup route refused");
    require(pywel::matches_almanac_startup(route, frames, pinned_base, build)
            && !pywel::matches_almanac_startup(route, frames, pinned_base),
            "updated startup matched the wrong game build");
    for (auto& range : fixture.ranges) {
        range.bytes.back() ^= std::uint8_t{1};
        require(verify().origin_frame == 0, "changed updated loader range admitted");
        range.bytes.back() ^= std::uint8_t{1};
    }
    frames.back() = reinterpret_cast<void*>(pinned_base + 0x4173370);
    require(!pywel::matches_almanac_startup(route, frames, pinned_base, build),
            "render wrapper was admitted as the startup origin");
    frames.back() = reinterpret_cast<void*>(pinned_base + 0x126a9aa0);
    require(pywel::matches_almanac_startup(route, frames, pinned_base, AlmanacGameBuild::steam_26776744),
            "current build's entry-point section was refused");
    frames.back() = reinterpret_cast<void*>(pinned_base + 0x13998000);
    require(!pywel::matches_almanac_startup(route, frames, pinned_base, AlmanacGameBuild::steam_26776744),
            "current build's import section was admitted as a startup origin");

    // The player run on 26776744 used the normal directory enumeration path
    // and the alternate GetCommandLineW deferred wrapper. Neither the plugin
    // enumeration choice nor the proxy wrapper should disable the Almanac.
    const auto pointer = [](std::uint32_t rva) { return reinterpret_cast<void*>(pinned_base + rva); };
    const std::array chains{
        std::vector{pointer(0x2831a), pointer(0x31157), pointer(0x31733), pointer(0x2c8a5), pointer(0xf34cc4c)},
        std::vector{pointer(0x2831a), pointer(0x31157), pointer(0x2f4f8), pointer(0xf34cc4c)},
        std::vector{pointer(0x28b32), pointer(0x28cc6), pointer(0x283d1), pointer(0x31157),
                    pointer(0x31733), pointer(0x2c8a5), pointer(0xf34cc4c)},
        std::vector{pointer(0x28b32), pointer(0x28cc6), pointer(0x283d1), pointer(0x31157),
                    pointer(0x2f4f8), pointer(0xf34cc4c)},
    };
    for (auto chain : chains) {
        const auto found = pywel::inspect_loader_route(pinned_base, chain, read_mapped_fixture, &fixture);
        require(found.description == "GetCommandLineW" && found.origin_frame == chain.size() - 1
                && pywel::matches_almanac_startup(found, chain, pinned_base, AlmanacGameBuild::steam_26776744),
                "a legitimate enumerated plugin or alternate deferred loader route was refused");
        for (std::size_t index = 0; index < found.origin_frame; ++index) {
            const auto saved = chain[index];
            chain[index] = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(saved) + 1);
            fixture.reads = 0;
            require(pywel::inspect_loader_route(pinned_base, chain, read_mapped_fixture, &fixture).origin_frame == 0
                    && fixture.reads == 0, "a changed loader frame was admitted or read");
            chain[index] = saved;
        }
        require(!pywel::matches_almanac_startup(found, std::span(chain).first(found.origin_frame),
                    pinned_base, AlmanacGameBuild::steam_26776744),
                "a deferred route without the game origin was admitted");
    }
    frames[2] = nullptr;
    require(verify().origin_frame == 0, "invalid updated loader return admitted");
    std::cout << "Updated proxy startup route verified with per-range and return-frame refusals\n";
}

void verify_mapped_almanac(const std::filesystem::path& file,
                           pywel::AlmanacGameBuild build = pywel::AlmanacGameBuild::steam_26480954)
{
    using pywel::LoadedImageStatus;
    auto fixture = load_mapped_fixture(file);
    const bool updated = build != pywel::AlmanacGameBuild::steam_26480954;
    const auto verify = [&] {
        fixture.reads = 0;
        return pywel::inspect_almanac_image(pinned_base, read_mapped_fixture, &fixture, build);
    };
    const auto expected_ranges = build == pywel::AlmanacGameBuild::steam_27031466 ? 16u : updated ? 15u : 14u;
    require(fixture.ranges.size() == expected_ranges && verify() == LoadedImageStatus::matching_profile
            && fixture.reads == fixture.ranges.size(), "exact Almanac route was refused");
    const auto other = updated ? pywel::AlmanacGameBuild::steam_26480954 : pywel::AlmanacGameBuild::steam_26636972;
    require(pywel::inspect_almanac_image(pinned_base, read_mapped_fixture, &fixture, other)
            == LoadedImageStatus::different_profile, "wrong build's Almanac route was admitted");
    fixture.reads = 0;
    require(pywel::inspect_almanac_image(pinned_base + 0x1000, read_mapped_fixture, &fixture, build)
            == LoadedImageStatus::different_base && fixture.reads == 0, "different Almanac base was read");
    require(pywel::inspect_almanac_image(pinned_base, nullptr, nullptr, build) == LoadedImageStatus::unavailable_range,
            "missing Almanac reader was admitted");
    for (auto& range : fixture.ranges) {
        range.bytes.back() ^= std::uint8_t{1};
        require(verify() == LoadedImageStatus::different_profile, "a changed Almanac route range was admitted");
        range.bytes.back() ^= std::uint8_t{1};
    }
    auto& present = fixture.ranges[13];
    require(present.rva == 0x40f69d0 + pywel::almanac_render_shift(build), "fixture lacks its Present wrapper");
    present.rva -= 0xc00;
    require(verify() == LoadedImageStatus::unavailable_range, "disk offset was used as the Present RVA");
    present.rva += 0xc00;
    present.bytes.pop_back();
    require(verify() == LoadedImageStatus::unavailable_range, "partial Present wrapper was admitted");
    require(pywel::inspect_current_almanac_image(build) != LoadedImageStatus::matching_profile,
            "test executable was admitted as the loaded Almanac host");
    std::cout << "Mapped Almanac route verified with " << fixture.ranges.size() << " copied ranges and per-range refusal\n";
}

// Check the actual Windows RVA view without starting the game or its loader.
void verify_nonexecuting_almanac_map(const wchar_t* path, pywel::AlmanacGameBuild build)
{
    const auto file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    require(file != INVALID_HANDLE_VALUE, "could not open the 2.06 executable");
    const auto mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
    CloseHandle(file);
    require(mapping != nullptr, "could not create a nonexecuting 2.06 image map");
    auto* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(mapping);
    require(view != nullptr, "could not read the mapped 2.06 image");

    const auto read = +[](void* image, std::uint64_t address, std::span<std::uint8_t> out) noexcept {
        if (address < pinned_base) return std::size_t{0};
        const auto* bytes = static_cast<const std::uint8_t*>(image) + (address - pinned_base);
        MEMORY_BASIC_INFORMATION info{};
        if (VirtualQuery(bytes, &info, sizeof(info)) != sizeof(info) || info.AllocationBase != image
            || info.State != MEM_COMMIT || info.Protect != PAGE_READONLY) {
            return std::size_t{0};
        }
        const auto start = reinterpret_cast<std::uintptr_t>(bytes);
        const auto base = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
        if (start < base || start - base > info.RegionSize || out.size() > info.RegionSize - (start - base)) {
            return std::size_t{0};
        }
        std::memcpy(out.data(), bytes, out.size());
        return out.size();
    };
    const auto status = pywel::inspect_almanac_image(pinned_base, read, view, build);
    UnmapViewOfFile(view);
    require(status == pywel::LoadedImageStatus::matching_profile, "2.06 Windows image view differed from its profile");
    std::cout << "2.06 exact Windows image view passed without execution\n";
}

}  // namespace

int wmain(int argc, wchar_t** argv)
try {
    if (argc == 3 && std::wstring_view(argv[1]) == L"--mapped") {
        verify_mapped_climate(argv[2]);
        return 0;
    }
    if (argc == 3 && std::wstring_view(argv[1]) == L"--field-mapped") {
        verify_mapped_field(argv[2]);
        return 0;
    }
    if (argc == 3 && std::wstring_view(argv[1]) == L"--almanac-mapped") {
        verify_mapped_almanac(argv[2]);
        return 0;
    }
    if (argc == 4 && (std::wstring_view(argv[1]) == L"--updated-almanac"
                     || std::wstring_view(argv[1]) == L"--current-almanac")) {
        const auto expected = std::wstring_view(argv[1]) == L"--current-almanac"
            ? pywel::AlmanacGameBuild::steam_26776744 : pywel::AlmanacGameBuild::steam_26636972;
        require(pywel::inspect_updated_almanac_file(argv[2]) == expected, "updated Almanac disk profile was refused");
        require(pywel::inspect_game_file(argv[2]) != pywel::HostStatus::matching_disk_profile,
                "updated game was admitted to the legacy water and climate routes");
        require(!pywel::inspect_updated_almanac_file(L"unrelated.exe"), "unrelated file was admitted");
        verify_mapped_almanac(argv[3], expected);
        return 0;
    }
    if (argc == 5 && std::wstring_view(argv[1]) == L"--206-almanac") {
        constexpr auto build = pywel::AlmanacGameBuild::steam_27031466;
        require(pywel::inspect_updated_almanac_file(argv[2]) == build, "2.06 Almanac disk profile was refused");
        require(pywel::inspect_game_file(argv[2]) != pywel::HostStatus::matching_disk_profile,
                "2.06 was admitted to the legacy native world routes");
        const pywel::StartupLoaderRoute route{"GetCommandLineW", 1};
        const std::array frames{static_cast<void*>(nullptr), reinterpret_cast<void*>(pinned_base + 0xf34cc4c)};
        const std::array disk_candidate{
            static_cast<void*>(nullptr), reinterpret_cast<void*>(pinned_base + 0x12add4d1)
        };
        require(!pywel::matches_almanac_startup(route, frames, pinned_base, build),
                "2.06 startup admitted the old build's caller");
        const std::array witnessed{
            static_cast<void*>(nullptr), reinterpret_cast<void*>(pinned_base + 0xaaa7745)
        };
        require(pywel::matches_almanac_startup(route, witnessed, pinned_base, build),
                "2.06 startup refused the actual witnessed caller");
        for (const auto neighbor : {0xaaa7744, 0xaaa7746}) {
            auto wrong = witnessed;
            wrong.back() = reinterpret_cast<void*>(pinned_base + neighbor);
            require(!pywel::matches_almanac_startup(route, wrong, pinned_base, build),
                    "2.06 startup accepted a neighbor of the witnessed caller");
        }
        auto fixture = load_mapped_fixture(argv[4]);
        const auto verify_site = [&] {
            return pywel::matches_27031466_startup_site(pinned_base, read_mapped_fixture, &fixture);
        };
        auto entry = std::ranges::find(fixture.ranges, 0xaaa772bu, &MappedRange::rva);
        require(entry != fixture.ranges.end() && verify_site(), "2.06 mapped caller bytes refused");
        for (auto& byte : entry->bytes) {
            byte ^= std::uint8_t{1};
            require(!verify_site(), "2.06 startup admitted changed caller bytes");
            byte ^= std::uint8_t{1};
        }
        fixture.ranges.erase(entry);
        require(!verify_site(), "2.06 startup admitted missing caller bytes");
        std::cout << "Exact witnessed 2.06 startup and changed caller refusals passed.\n";
        require(!pywel::matches_almanac_startup(route, disk_candidate, pinned_base, build),
                "static 2.06 caller candidate admitted writable features");
        verify_mapped_almanac(argv[3], build);
        verify_nonexecuting_almanac_map(argv[2], build);
        return 0;
    }
    if (argc == 3 && std::wstring_view(argv[1]) == L"--previous-almanac-mapped") {
        verify_mapped_almanac(argv[2], pywel::AlmanacGameBuild::steam_26636972);
        return 0;
    }
    if (argc == 3 && std::wstring_view(argv[1]) == L"--26776744-almanac-mapped") {
        verify_mapped_almanac(argv[2], pywel::AlmanacGameBuild::steam_26776744);
        return 0;
    }
    if (argc == 3 && std::wstring_view(argv[1]) == L"--loader-mapped") {
        verify_loader_witness(argv[2]);
        return 0;
    }
    if (argc == 3 && std::wstring_view(argv[1]) == L"--updated-loader") {
        verify_updated_loader_witness(argv[2]);
        return 0;
    }
    if (argc == 5 && std::wstring_view(argv[1]) == L"--water-profiles") {
        verify_water_profiles(argv[2], argv[3], argv[4]);
        return 0;
    }
    if (argc == 4 && std::wstring_view(argv[1]) == L"--current-startup-profiles") {
        const auto current = pywel::inspect_startup(argv[2], argv[3]);
        if (current.updated_almanac_profile != pywel::AlmanacGameBuild::steam_26776744
            || current.calendar != pywel::StartupCalendarStatus::fixed_season || !current.fixed
            || current.fixed->season != pywel::Season::winter
            || current.water != pywel::StartupWaterStatus::profile_loaded || !current.water_preferences
            || current.water_preferences->fixed_ice != pywel::IceCover::thick
            || current.water_preferences->fixed_level_offset) {
            throw std::runtime_error("current build did not load its saved Winter and Thick profiles");
        }
        std::cout << "Verified current game build loads the saved Winter and Thick profiles at startup\n";
        return 0;
    }
    if (argc < 5 || argc > 7) {
        std::cerr << "usage: test_bootstrap <real image> <short image> <same-size wrong image> "
                     "<missing image> [profile fixtures [climate-only changed image]]\n"
                     "   or: test_bootstrap --mapped <copied climate image fixture>\n"
                     "   or: test_bootstrap --field-mapped <copied field image fixture>\n"
                     "   or: test_bootstrap --almanac-mapped <copied Almanac image fixture>\n"
                     "   or: test_bootstrap --updated-almanac <game executable> <copied updated Almanac fixture>\n"
                     "   or: test_bootstrap --current-almanac <game executable> <copied current Almanac fixture>\n"
                     "   or: test_bootstrap --206-almanac <game executable> <copied patch fixture>\n"
                     "   or: test_bootstrap --previous-almanac-mapped <copied updated Almanac fixture>\n"
                     "   or: test_bootstrap --loader-mapped <copied proxy image fixture>\n"
                     "   or: test_bootstrap --updated-loader <copied updated proxy image fixture>\n"
                     "   or: test_bootstrap --current-startup-profiles <game executable> <profile directory>\n"
                     "   or: test_bootstrap --water-profiles <real image> <same-size wrong image> <fixtures>\n";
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
