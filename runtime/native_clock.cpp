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
constexpr std::uint32_t selection_return = 0x85724e;
constexpr std::uint32_t clear_return = 0x85711c;
constexpr std::uint32_t frame_transition_return = 0xbdffc2;
constexpr std::uint32_t producer_time_return = 0xb4091d;
constexpr std::uint64_t client_field_vtable = 0x594db40;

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
    if (write_rva == clear_write) {
        retire(selection);
    }
}

bool ClientFieldCollector::observe_completion(
    std::uint32_t write_rva, const ClientFieldSelection& selection,
    std::uint8_t before, std::uint8_t after) noexcept
{
    if (!tracks(selection)) {
        return false;
    }
    if (write_rva == alternate_completion_write
        || (write_rva == ordinary_completion_write && (complete_ || before != 0x17 || after != terminal_phase))) {
        retire(selection);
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
    if (complete_ && current.phase != terminal_phase) {
        retire(current.selection);
    }
}

void ClientFieldCollector::retire(const ClientFieldSelection& selection) noexcept
{
    if (tracks(selection)) {
        selection_.reset();
        complete_ = false;
    }
}

bool ClientFieldCollector::tracks(const ClientFieldSelection& selection) const noexcept
{
    return selection_ == selection;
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

ClientFieldFrame::ClientFieldFrame(ClientFieldOwnerRoute route, std::uint16_t previous_index,
                                   std::uint16_t index, std::uint8_t phase) noexcept
    : route_(route), previous_index_(previous_index), index_(index), phase_(phase)
{
}

std::optional<ClientFieldFrame> ClientFieldFrame::admit(const NativeClientFieldCopy& copy) noexcept
{
    using native_bytes::present;
    using native_bytes::value_at;
    if (!present(copy.frame_owner, 0x1268) || !present(copy.controller, 0x15d)
        || !present(copy.time_producer, 0x28) || !present(copy.wrapper, 8) || !present(copy.field, 0x2bc)
        || copy.image_base == 0 || copy.image_base > std::numeric_limits<std::uint64_t>::max() - client_field_vtable) {
        return std::nullopt;
    }
    const auto owner = copy.frame_owner.bytes;
    const auto controller = copy.controller.bytes;
    const auto producer = copy.time_producer.bytes;
    const auto field = copy.field.bytes;
    if (value_at<std::uint64_t>(owner, 0x11a0) != copy.time_producer.address
        || value_at<std::uint64_t>(owner, 0x11c0) != copy.controller.address
        || value_at<std::uint64_t>(owner, 0x1260) != copy.wrapper.address
        || value_at<std::uint64_t>(controller, 0xc0) != copy.wrapper.address
        || value_at<std::uint64_t>(producer, 0x18) != copy.controller.address
        || value_at<std::uint64_t>(producer, 0x20) != copy.wrapper.address
        || value_at<std::uint64_t>(copy.wrapper.bytes, 0) != copy.field.address
        || value_at<std::uint64_t>(field, 0) != copy.image_base + client_field_vtable) {
        return std::nullopt;
    }
    return ClientFieldFrame({copy.frame_owner.address, copy.controller.address, copy.time_producer.address,
                             copy.wrapper.address, copy.field.address},
                            value_at<std::uint16_t>(field, 0x2b8), value_at<std::uint16_t>(field, 0x2ba),
                            controller[0x15c]);
}

std::optional<RoutedClientFieldSelection> ClientFieldFrame::select(ClientFieldCollector& collector,
                                                                  const NativeFieldSite& site) const noexcept
{
    if (site.receiver != route_.field || site.return_rva != selection_return) {
        return std::nullopt;
    }
    const auto selected = collector.observe_selection(site.write_rva, route_.field, index_);
    return selected ? std::optional{RoutedClientFieldSelection{*selected, route_}} : std::nullopt;
}

void ClientFieldFrame::clear(ClientFieldCollector& collector, const NativeFieldSite& site,
                             const RoutedClientFieldSelection& selected) const noexcept
{
    if (site.receiver == route_.field && site.return_rva == clear_return && selected.route == route_
        && selected.selection.owner == route_.field && index_ == unselected_index
        && previous_index_ == selected.selection.identity.index) {
        collector.observe_clear(site.write_rva, selected.selection);
    }
}

bool ClientFieldFrame::complete(ClientFieldCollector& collector, const NativeFieldSite& site,
                                const RoutedClientFieldSelection& selected, std::uint8_t previous_phase) const noexcept
{
    if (site.receiver != route_.controller || !phase(selected)
        || (site.write_rva == ordinary_completion_write && site.return_rva != frame_transition_return)) {
        return false;
    }
    return collector.observe_completion(site.write_rva, selected.selection, previous_phase, phase_);
}

std::optional<CopiedClientFieldPhase> ClientFieldFrame::phase(const RoutedClientFieldSelection& selected) const noexcept
{
    if (selected.route != route_ || selected.selection.owner != route_.field
        || index_ == unselected_index || selected.selection.identity.index != index_) {
        return std::nullopt;
    }
    return CopiedClientFieldPhase{selected.selection, phase_};
}

std::optional<CopiedClientFieldTime> ClientFieldFrame::time(
    const NativeFieldSite& site, std::uint64_t producer, const RoutedClientFieldSelection& selected,
    std::span<const std::uint8_t> record) const noexcept
{
    if (site.write_rva != registered_time_write || site.return_rva != producer_time_return
        || site.receiver != route_.field || producer != route_.producer || phase_ != terminal_phase || !phase(selected)) {
        return std::nullopt;
    }
    return CopiedClientFieldTime{selected.selection, site.write_rva, record};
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
