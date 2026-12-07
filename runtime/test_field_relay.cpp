#include "field_relay.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>

#ifdef PYWEL_TEST_FIELD_REDIRECT
void verify_field_redirect_transaction(const std::array<pywel::FieldRelayCode, pywel::field_relay_count>& plan);
#endif

#ifdef PYWEL_TEST_WINDOWS_RELAY_REGISTRATION
void verify_windows_relay_registrations(std::span<const pywel::FieldRelayPlacement> placements,
                                       pywel::NativeRangeReader read, void* context);
#endif

namespace {

using namespace pywel;
constexpr std::uint64_t base = 0x140000000;

void require(bool pass, const char* message)
{
    if (!pass) {
        throw std::runtime_error(message);
    }
}

struct Range {
    std::uint32_t rva = 0, length = 0;
    std::array<std::uint8_t, 9> bytes{};
};

struct Fixture {
    std::array<Range, field_relay_count> ranges{};
    std::uint32_t short_rva = 0;
    std::size_t reads = 0;
};

Fixture load_fixture(const char* path)
{
    std::ifstream input(path, std::ios::binary);
    Fixture result;
    for (auto& range : result.ranges) {
        require(input.read(reinterpret_cast<char*>(&range.rva), sizeof(range.rva))
                && input.read(reinterpret_cast<char*>(&range.length), sizeof(range.length))
                && range.length >= 5 && range.length <= range.bytes.size()
                && input.read(reinterpret_cast<char*>(range.bytes.data()), range.length),
                "invalid audited relay fixture");
    }
    require(input.peek() == std::char_traits<char>::eof(), "unexpected relay fixture data");
    return result;
}

std::size_t read_fixture(void* context, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    auto& fixture = *static_cast<Fixture*>(context);
    ++fixture.reads;
    for (const auto& range : fixture.ranges) {
        if (address != base + range.rva || bytes.size() != range.length) {
            continue;
        }
        const auto count = range.rva == fixture.short_rva ? bytes.size() - 1 : bytes.size();
        std::copy_n(range.bytes.begin(), count, bytes.begin());
        return count;
    }
    return 0;
}

std::uint64_t resolve(std::uint64_t instruction_end, const std::uint8_t* displacement)
{
    std::int32_t delta = 0;
    std::memcpy(&delta, displacement, sizeof(delta));
    return static_cast<std::uint64_t>(static_cast<std::int64_t>(instruction_end) + delta);
}

void verify(const char* path, NativeFieldClockBuild build)
{
    auto fixture = load_fixture(path);
    std::array<FieldRelayPlacement, field_relay_count> placements{};
    for (std::size_t i = 0; i < placements.size(); ++i) {
        placements[i] = {fixture.ranges[i].rva, base + 0x14000000 + i * 0x200, 0x200, 0x100};
    }
    const auto sites = native_field_clock_sites(build);
    const auto plan = [&] { return plan_field_relays(base, placements, read_fixture, &fixture, build); };
    const auto emitted = plan();
    require(emitted && fixture.reads == placements.size(), "exact audited relay sites did not produce a plan");
    for (std::size_t i = 0; i < placements.size(); ++i) {
        const auto& code = (*emitted)[i];
        const auto& source = fixture.ranges[i];
        const auto& place = placements[i];
        const auto is_call = source.bytes[0] == 0xe8;
        const auto resume_prefix = is_call ? std::size_t{0} : source.length;
        require(code.site == base + source.rva && code.site_size == source.length && code.original == source.bytes
                && code.replay == place.gateway + place.replay_offset
                && code.replay_size == resume_prefix + (is_call ? 5 : 1),
                "relay lost the exact source span or did not honor its placement");
        require(code.redirect[0] == 0xe8
                && resolve(code.site + 5, code.redirect.data() + 1) == place.gateway
                && std::ranges::all_of(std::span(code.redirect).subspan(5, code.site_size - 5),
                                       [](std::uint8_t byte) { return byte == 0x90; }),
                "site branch or remaining span changed unexpectedly");
        const auto caller_stack = std::uint64_t{0x230000};
        const auto gateway_stack = caller_stack - 8;
        const auto native_return = code.site + 5;
        require(gateway_stack + code.context_stack_bias == caller_stack
                && resolve(native_return, code.redirect.data() + 1) == place.gateway,
                "gateway did not preserve the original site stack");
        if (is_call) {
            const auto target = resolve(native_return, source.bytes.data() + 1);
            require(native_return == code.site + code.site_size && code.resume[0] == 0xe9
                    && resolve(code.replay + code.replay_size, code.resume.data() + 1) == target,
                    "native call did not retain its original return and callee");
            continue;
        }
        require(code.resume[resume_prefix] == 0xc3 && native_return <= code.site + code.site_size,
                "inline replay does not return through the original site padding");
        if (source.rva == sites.owner_update_return()) {
            require(code.resume[0] == source.bytes[0] && code.resume[1] == source.bytes[1]
                    && code.resume[6] == source.bytes[6]
                    && resolve(code.replay + 7, code.resume.data() + 2)
                        == resolve(code.site + 7, source.bytes.data() + 2),
                    "relocated comparison did not address the same byte or preserve its opcode");
        } else {
            require(std::ranges::equal(std::span(code.resume).first(resume_prefix),
                                       std::span(source.bytes).first(resume_prefix)),
                    "position-independent replay changed an original instruction");
        }
    }

#ifdef PYWEL_TEST_FIELD_REDIRECT
    verify_field_redirect_transaction(*emitted);
#endif

#ifdef PYWEL_TEST_WINDOWS_RELAY_REGISTRATION
    if (build == NativeFieldClockBuild::retained) {
        verify_windows_relay_registrations(placements, read_fixture, &fixture);
    }
#endif

    const auto other = build == NativeFieldClockBuild::retained
        ? NativeFieldClockBuild::steam_26776744 : NativeFieldClockBuild::retained;
    require(!plan_field_relays(base, placements, read_fixture, &fixture, other),
            "another game profile admitted the same placements");
    for (auto& range : fixture.ranges) {
        for (auto& byte : std::span(range.bytes).first(range.length)) {
            byte ^= std::uint8_t{1};
            require(!plan(), "a changed source byte produced a relay plan");
            byte ^= std::uint8_t{1};
        }
    }
    fixture.short_rva = fixture.ranges.back().rva;
    require(!plan(), "short instruction read produced a relay plan");
    fixture.short_rva = 0;

    fixture.reads = 0;
    require(!plan_field_relays(base + 0x1000, placements, read_fixture, &fixture, build)
            && !plan_field_relays(base, std::span(placements).first(11), read_fixture, &fixture, build)
            && !plan_field_relays(base, placements, nullptr, nullptr, build) && fixture.reads == 0,
            "unqualified base, placement count or reader touched the image");

    const auto valid = placements;
    placements[1].gateway = placements[0].gateway + 0x1ff;
    require(!plan(), "overlapping gateway extents accepted");
    placements = valid;
    placements[1].site_rva = placements[0].site_rva;
    require(!plan(), "duplicate site placement accepted");
    placements = valid;
    placements[0].replay_offset = placements[0].capacity - 4;
    require(!plan(), "insufficient space for a five-byte replay tail");
    placements = valid;
    placements[0].gateway = base;
    require(!plan(), "gateway inside the native image accepted");
    placements = valid;
    placements[0].gateway = std::numeric_limits<std::uint64_t>::max() - 1;
    require(!plan(), "overflowing gateway extent accepted");
    placements = valid;
    placements[0].gateway = base + 0x100000000;
    require(!plan(), "out-of-range redirect accepted");
    placements = valid;
    placements[0].gateway = base + placements[0].site_rva + 5 + 0x7fffffff;
    placements[0].replay_offset = 0x100000;
    placements[0].capacity = 0x101000;
    require(!plan(), "reachable redirect with an unreachable native tail accepted");
    placements = valid;
    placements[3].gateway = base + placements[3].site_rva + 5 - 0x80000000;
    require(!plan() && fixture.reads == 0, "unreachable RIP-relative target or layout read the image");

    placements = valid;
    placements[10].gateway = base + placements[10].site_rva + 5 - 0x80000000;
    const auto boundary = plan();
    require(boundary && (*boundary)[10].redirect[4] == 0x80
            && resolve((*boundary)[10].site + 5, (*boundary)[10].redirect.data() + 1) == placements[10].gateway,
            "the exact negative rel32 boundary was misencoded");
}

}  // namespace

int main(int argc, char** argv)
try {
    const bool updated = argc == 3 && std::string_view(argv[2]) == "26776744";
    require(argc == 2 || updated, "usage: test-field-relay <audited instruction fixture> [26776744]");
    verify(argv[1], updated ? NativeFieldClockBuild::steam_26776744 : NativeFieldClockBuild::retained);
    std::cout << "Verified twelve balanced relay plans, native call tails, RIP relocation and source refusals\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
