#include "native_clock.hpp"

#include <array>
#include <bit>
#include <cstring>
#include <limits>

namespace pywel {
namespace {

constexpr std::uint8_t terminal_phase = 0x18;
constexpr std::uint16_t unselected_index = 0xffff;
constexpr std::uint32_t selection_write = 0xaaae2f;
constexpr std::uint32_t clear_write = 0x98308df;
constexpr std::uint32_t ordinary_completion_write = 0x8565ed;
constexpr std::uint32_t alternate_completion_write = 0x859754;
constexpr std::uint32_t registered_time_write = 0x22a9bf2;

}  // namespace

bool is_qualified_native_field(const NativeFieldCapture& capture) noexcept
{
    const auto& before = capture.before;
    const auto& after = capture.after;
    return before.transition_phase == terminal_phase && after.transition_phase == terminal_phase
        && before.identity.generation != 0 && before.identity.index != unselected_index
        && before.identity == after.identity && capture.normal_completion == before.identity;
}

std::optional<ClientFieldSelection> ClientFieldCollector::observe_selection(
    std::uint32_t write_rva, std::uint64_t owner, std::uint16_t index) noexcept
{
    if (write_rva != selection_write) {
        return std::nullopt;
    }
    selection_.reset();
    complete_ = false;
    if (owner == 0 || index == unselected_index || generation_ == std::numeric_limits<std::uint64_t>::max()) {
        return std::nullopt;
    }
    selection_ = ClientFieldSelection{owner, {++generation_, index}};
    return selection_;
}

void ClientFieldCollector::observe_clear(std::uint32_t write_rva, const ClientFieldSelection& selection) noexcept
{
    if (write_rva == clear_write && selection_ == selection) {
        selection_.reset();
        complete_ = false;
    }
}

bool ClientFieldCollector::observe_completion(
    std::uint32_t write_rva, const ClientFieldSelection& selection,
    std::uint8_t before, std::uint8_t after) noexcept
{
    if (selection_ != selection) {
        return false;
    }
    if (write_rva == alternate_completion_write
        || (write_rva == ordinary_completion_write && (complete_ || before != 0x17 || after != terminal_phase))) {
        selection_.reset();
        complete_ = false;
        return false;
    }
    if (write_rva != ordinary_completion_write) {
        return false;
    }
    complete_ = true;
    return true;
}

void ClientFieldCollector::observe_phase(const CopiedClientFieldPhase& current) noexcept
{
    if (complete_ && selection_ == current.selection && current.phase != terminal_phase) {
        selection_.reset();
        complete_ = false;
    }
}

bool ClientFieldCollector::is_current(const NativeFieldIdentity& field) const noexcept
{
    return complete_ && selection_ && selection_->identity == field;
}

std::optional<NativeFieldCapture> ClientFieldCollector::capture(
    const CopiedClientFieldPhase& before, const CopiedClientFieldPhase& after,
    const std::optional<CopiedClientFieldTime>& clock) const noexcept
{
    if (!complete_ || selection_ != before.selection || selection_ != after.selection) {
        return std::nullopt;
    }
    NativeFieldCapture result{{before.selection.identity, before.phase}, {after.selection.identity, after.phase},
                              before.selection.identity};
    if (!is_qualified_native_field(result)) {
        return std::nullopt;
    }
    if (clock && clock->selection == before.selection && clock->write_rva == registered_time_write
        && decode_native_field_time(clock->record)) {
        result.registered_time = clock->record;
    }
    return result;
}

std::optional<NativeClockReading> decode_native_clock(std::uint64_t ticks) noexcept
{
    constexpr std::uint64_t ticks_per_day = 75'600'000;
    const auto day = ticks / ticks_per_day;
    if (day == 0 || day > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }

    // The native clock runs twice as fast during the first and last three displayed hours.
    constexpr std::uint64_t dawn = 5'400'000;
    constexpr std::uint64_t dusk = 70'200'000;
    const auto within_day = ticks % ticks_per_day;
    auto display_time = within_day + dawn;
    if (within_day < dawn) {
        display_time = within_day * 2;
    } else if (within_day >= dusk) {
        display_time = within_day * 2 - (dusk - dawn);
    }
    return NativeClockReading{static_cast<std::uint32_t>(day), static_cast<std::uint32_t>(display_time)};
}

std::optional<NativeClockReading> decode_native_field_time(
    std::span<const std::uint8_t> record) noexcept
{
    if (record.size() != native_field_time_bytes) {
        return std::nullopt;
    }

    static_assert(std::endian::native == std::endian::little);
    std::array<std::uint32_t, 5> values{};
    std::memcpy(values.data(), record.data(), values.size() * sizeof(values[0]));
    const auto [day, hour, minute, second, millisecond] = values;
    if (day == 0 || hour >= 24 || minute >= 60 || second >= 60 || millisecond >= 1000) {
        return std::nullopt;
    }
    return NativeClockReading{day, ((hour * 60 + minute) * 60 + second) * 1000 + millisecond};
}

}  // namespace pywel
