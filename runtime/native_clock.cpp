#include "native_clock.hpp"

#include <array>
#include <bit>
#include <cstring>
#include <limits>

namespace pywel {
namespace {

constexpr std::uint8_t terminal_phase = 0x18;
constexpr std::uint16_t unselected_index = 0xffff;
constexpr std::uint32_t registered_time_write = 0x22a9bf2;
constexpr std::uint32_t selection_return = 0x85724e;
constexpr std::uint32_t clear_return = 0x85711c;
constexpr std::uint32_t frame_transition_return = 0xbdffc2;
constexpr std::uint32_t producer_time_return = 0xb4091d;
constexpr std::uint32_t owner_producer_return = 0xa2f4ad;
constexpr std::uint64_t client_field_vtable = 0x594db40;
constexpr std::uint32_t frame_transition_call = 0xbdffbd;
constexpr std::uint32_t alternate_return = 0x965263e;
constexpr std::uint64_t pinned_image_base = 0x140000000;

struct FieldRouteSample {
    ClientFieldOwnerRoute route{};
    std::uint64_t controller_wrapper = 0, producer_controller = 0, producer_wrapper = 0, field_table = 0;
    std::uint16_t previous_index = 0, index = 0;
    std::uint8_t phase = 0;

    bool matches(std::uint64_t image_base) const noexcept
    {
        return route.frame_owner != 0 && route.controller != 0 && route.producer != 0
            && route.wrapper != 0 && route.field != 0 && controller_wrapper == route.wrapper
            && producer_controller == route.controller && producer_wrapper == route.wrapper
            && image_base != 0 && image_base <= std::numeric_limits<std::uint64_t>::max() - client_field_vtable
            && field_table == image_base + client_field_vtable;
    }

    bool operator==(const FieldRouteSample&) const = default;
};

struct FieldRangeReader {
    NativeRangeReader read;
    void* context;

    template<class T>
    bool copy(std::uint64_t object, std::uint64_t offset, T& value) const noexcept
    {
        std::array<std::uint8_t, sizeof(T)> bytes{};
        if (!read || object == 0 || object > std::numeric_limits<std::uint64_t>::max() - offset - (sizeof(T) - 1)
            || read(context, object + offset, bytes) != bytes.size()) {
            return false;
        }
        value = native_bytes::value_at<T>(bytes, 0);
        return true;
    }
};

std::optional<FieldRouteSample> copy_field_route(
    std::uint64_t image_base, const NativeClientFrameCall& call, const FieldRangeReader& reader) noexcept
{
    FieldRouteSample sample;
    auto& route = sample.route;
    if (!reader.copy(call.frame_context, 0x28, route.frame_owner)
        || (call.call_rva == native_field_owner_update_call && route.frame_owner != call.receiver)
        || !reader.copy(route.frame_owner, 0x11c0, route.controller)
        || (call.call_rva == frame_transition_call && route.controller != call.receiver)
        || !reader.copy(route.frame_owner, 0x11a0, route.producer)
        || !reader.copy(route.frame_owner, 0x1260, route.wrapper)
        || !reader.copy(route.controller, 0xc0, sample.controller_wrapper)
        || !reader.copy(route.producer, 0x18, sample.producer_controller)
        || !reader.copy(route.producer, 0x20, sample.producer_wrapper)
        || !reader.copy(route.wrapper, 0, route.field)
        || !reader.copy(route.field, 0, sample.field_table)
        || !sample.matches(image_base)
        || !reader.copy(route.field, 0x2b8, sample.previous_index)
        || !reader.copy(route.field, 0x2ba, sample.index)
        || !reader.copy(route.controller, 0x15c, sample.phase)) {
        return std::nullopt;
    }
    return sample;
}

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
    if (write_rva != native_field_selection_store) {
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
    if (write_rva == native_field_clear_store) {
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
    if (write_rva == native_field_alternate_store
        || (write_rva == native_field_completion_store && (complete_ || before != 0x17 || after != terminal_phase))) {
        retire(selection);
        return false;
    }
    if (write_rva != native_field_completion_store) {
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
        || !present(copy.time_producer, 0x28) || !present(copy.wrapper, 8) || !present(copy.field, 0x2bc)) {
        return std::nullopt;
    }
    const auto owner = copy.frame_owner.bytes;
    const auto controller = copy.controller.bytes;
    const auto producer = copy.time_producer.bytes;
    const auto field = copy.field.bytes;
    const FieldRouteSample sample{
        {copy.frame_owner.address, value_at<std::uint64_t>(owner, 0x11c0), value_at<std::uint64_t>(owner, 0x11a0),
         value_at<std::uint64_t>(owner, 0x1260), value_at<std::uint64_t>(copy.wrapper.bytes, 0)},
        value_at<std::uint64_t>(controller, 0xc0), value_at<std::uint64_t>(producer, 0x18),
        value_at<std::uint64_t>(producer, 0x20), value_at<std::uint64_t>(field, 0),
        value_at<std::uint16_t>(field, 0x2b8), value_at<std::uint16_t>(field, 0x2ba), controller[0x15c]
    };
    const ClientFieldOwnerRoute expected{copy.frame_owner.address, copy.controller.address, copy.time_producer.address,
                                         copy.wrapper.address, copy.field.address};
    if (sample.route != expected || !sample.matches(copy.image_base)) {
        return std::nullopt;
    }
    return ClientFieldFrame(sample.route, sample.previous_index, sample.index, sample.phase);
}

std::optional<ClientFieldFrame> ClientFieldFrame::copy_from_call(
    std::uint64_t image_base, const NativeClientFrameCall& call, NativeRangeReader read, void* context) noexcept
{
    if (image_base != pinned_image_base || call.receiver == 0
        || (call.call_rva != frame_transition_call && call.call_rva != native_field_owner_update_call)) {
        return std::nullopt;
    }
    const FieldRangeReader reader{read, context};
    const auto before = copy_field_route(image_base, call, reader);
    if (!before || copy_field_route(image_base, call, reader) != before) {
        return std::nullopt;
    }
    return ClientFieldFrame(before->route, before->previous_index, before->index, before->phase);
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
        || (site.write_rva == native_field_completion_store && site.return_rva != frame_transition_return)) {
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

std::optional<CopiedSeasonClock> ClientFieldFrame::copy_registered_clock(
    std::uint64_t image_base, const NativeRegisteredClockStore& store, const RoutedClientFieldSelection& selected,
    NativeRangeReader read, void* context) const noexcept
{
    const NativeFieldSite site{store.write_rva, producer_time_return, store.field};
    if (image_base != pinned_image_base || selected.selection.identity.generation == 0 || store.producer_frame <= 0xe0
        || store.stack != store.producer_frame - 0xe0 || store.destination != store.producer_frame - 0x40
        || !time(site, route_.producer, selected, store.record) || !decode_native_field_time(store.record)) {
        return std::nullopt;
    }

    const FieldRangeReader reader{read, context};
    std::uint64_t producer = 0, owner = 0, return_address = 0;
    std::uint16_t index = 0;
    std::uint8_t registered = 0;
    std::array<std::uint8_t, native_field_time_bytes> record{};
    if (!reader.copy(store.stack, 0x60, producer) || producer != route_.producer
        || !reader.copy(store.stack, 0x68, return_address) || return_address != image_base + producer_time_return
        || !reader.copy(store.stack, 0x70, index) || index != selected.selection.identity.index
        || !reader.copy(store.producer_frame, 8, return_address) || return_address != image_base + owner_producer_return
        || !reader.copy(store.producer_frame, 0x20, owner) || owner != route_.frame_owner
        || !reader.copy(store.producer_frame, 0xf8, return_address)
        || return_address != image_base + native_field_owner_update_return
        || !reader.copy(store.entry, 0x6a, registered) || registered == 0
        || !reader.copy(store.entry, 0x48, record) || record != store.record) {
        return std::nullopt;
    }
    return CopiedSeasonClock{site, producer, selected, record};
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

TransitionStoreObservation::TransitionStoreObservation(
    std::uint64_t image_base, NativeClientFrameCall transition, NativeFieldSite site, std::uint64_t stack,
    std::uint32_t next_rva, ClientFieldFrame before, ClientFieldFrame expected) noexcept
    : image_base_(image_base), transition_(transition), site_(site), stack_(stack), next_rva_(next_rva),
      before_(before), expected_(expected)
{
}

std::optional<TransitionStoreObservation> TransitionStoreObservation::capture(
    std::uint64_t image_base, const NativeClientFrameCall& transition, std::uint64_t transition_caller_stack,
    const NativeFieldStoreRegisters& store, NativeRangeReader read, void* context) noexcept
{
    if (image_base != pinned_image_base || transition.call_rva != frame_transition_call
        || store.stack == 0 || transition_caller_stack <= store.stack) {
        return std::nullopt;
    }

    const FieldRangeReader reader{read, context};
    const auto has_return = [&](std::uint64_t offset, std::uint32_t rva) {
        std::uint64_t address = 0;
        return reader.copy(store.stack, offset, address) && address == image_base + rva;
    };
    const auto saved_controller = [&](std::uint64_t offset) {
        std::uint64_t controller = 0;
        return reader.copy(store.stack, offset, controller) && controller == transition.receiver;
    };
    const auto caller_depth = transition_caller_stack - store.stack;
    std::uint64_t transition_offset = 0;
    NativeFieldSite site{store.write_rva, frame_transition_return, store.r13};
    std::uint32_t write_bytes = 8;
    std::uint16_t selected_index = 0;
    switch (store.write_rva) {
    case native_field_selection_store:
        transition_offset = 0x9e0;
        site = {store.write_rva, selection_return, store.r14};
        if (caller_depth != 0xbd0 || store.rbp != store.stack + 0x100
            || !has_return(0x908, selection_return) || !has_return(0x9d8, 0x8560fe)
            || !saved_controller(0x900) || !saved_controller(0x9b0)
            || !reader.copy(store.rbp, 0x820, selected_index)
            || selected_index == unselected_index || selected_index != static_cast<std::uint16_t>(store.rdi)) {
            return std::nullopt;
        }
        break;
    case native_field_clear_store:
        transition_offset = 0x130;
        site = {store.write_rva, clear_return, store.rbp};
        write_bytes = 9;
        if (caller_depth != 0x320 || !has_return(0x88, clear_return) || !has_return(0x128, 0x85606e)
            || !saved_controller(0x70) || !saved_controller(0xf8)) {
            return std::nullopt;
        }
        break;
    case native_field_completion_store:
        if (caller_depth != 0x1f0 || store.r13 != transition.receiver) {
            return std::nullopt;
        }
        break;
    default:
        return std::nullopt;
    }

    std::uint64_t frame_context = 0;
    if (!has_return(transition_offset + 0x1e8, frame_transition_return)
        || !reader.copy(store.stack, transition_offset + 0x1c0, frame_context)
        || frame_context != transition.frame_context) {
        return std::nullopt;
    }
    const auto before = ClientFieldFrame::copy_from_call(image_base, transition, read, context);
    if (!before) {
        return std::nullopt;
    }
    auto expected = *before;
    if (site.write_rva == native_field_completion_store) {
        if (before->phase_ != 0x17) {
            return std::nullopt;
        }
        expected.phase_ = terminal_phase;
    } else {
        if (site.receiver != before->route_.field) {
            return std::nullopt;
        }
        if (site.write_rva == native_field_clear_store) {
            // The preceding instruction has already saved the current index.
            if (before->previous_index_ != before->index_
                || before->index_ != static_cast<std::uint16_t>(store.rax)) {
                return std::nullopt;
            }
            expected.index_ = unselected_index;
        } else {
            expected.index_ = selected_index;
        }
    }
    return TransitionStoreObservation{image_base, transition, site, store.stack, site.write_rva + write_bytes,
                                      *before, expected};
}

std::optional<ClientFieldFrame> TransitionStoreObservation::finish(
    std::uint32_t next_rva, std::uint64_t stack, NativeRangeReader read, void* context) const noexcept
{
    if (next_rva != next_rva_ || stack != stack_) {
        return std::nullopt;
    }
    const auto after = ClientFieldFrame::copy_from_call(image_base_, transition_, read, context);
    return after && *after == expected_ ? after : std::nullopt;
}

std::optional<NativeFieldSite> copy_alternate_field_store(
    std::uint64_t image_base, const NativeFieldStoreRegisters& store, NativeRangeReader read, void* context) noexcept
{
    const FieldRangeReader reader{read, context};
    std::uint64_t address = 0;
    if (image_base != pinned_image_base || store.write_rva != native_field_alternate_store || store.rdi == 0
        || !reader.copy(store.stack, 0x58, address) || address != image_base + alternate_return) {
        return std::nullopt;
    }
    return NativeFieldSite{store.write_rva, alternate_return, store.rdi};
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
