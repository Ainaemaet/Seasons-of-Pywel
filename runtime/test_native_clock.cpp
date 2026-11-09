#include "calendar.hpp"
#include "native_clock.hpp"

#include <array>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void check_clock()
{
    struct Case {
        std::uint64_t ticks;
        std::uint32_t day;
        std::uint32_t milliseconds;
    };
    constexpr Case cases[]{
        {75'600'000, 1, 0},
        {80'999'999, 1, 10'799'998},
        {81'000'000, 1, 10'800'000},
        {81'000'001, 1, 10'800'001},
        {113'400'000, 1, 43'200'000},
        {145'799'999, 1, 75'599'999},
        {145'800'000, 1, 75'600'000},
        {145'800'001, 1, 75'600'002},
        {151'199'999, 1, 86'399'998},
        {151'200'000, 2, 0},
        {4'611'600'000, 61, 0},
        {6'917'400'000, 91, 43'200'000},
        {324'699'527'577'599'999, 4'294'967'295u, 86'399'998},
    };
    for (const auto& test : cases) {
        const auto result = pywel::decode_native_clock(test.ticks);
        require(result && result->day == test.day && result->millisecond_of_day == test.milliseconds,
                "native clock result differed");
    }
    for (const std::uint64_t invalid : {std::uint64_t{0}, std::uint64_t{75'599'999},
                                        std::uint64_t{324'699'527'577'600'000},
                                        std::numeric_limits<std::uint64_t>::max()}) {
        require(!pywel::decode_native_clock(invalid), "invalid native clock day accepted");
    }

    const auto winter = pywel::decode_native_clock(4'611'600'000);
    require(winter.has_value(), "valid winter clock refused");
    const auto reading = pywel::read_calendar(pywel::CalendarSettings{}, winter->day);
    require(reading && reading->season == pywel::Season::winter && reading->day
            && reading->day->number == 1 && reading->temperature_shift_c == -12.0f,
            "clock day did not reach the expected calendar changeover");
}

void check_field_time()
{
    std::array<std::uint8_t, pywel::native_field_time_bytes> field{};
    field[0] = 1;
    field[4] = 12;
    field[22] = 12;
    const auto noon = pywel::decode_native_field_time(field);
    require(noon && noon->day == 1 && noon->millisecond_of_day == 43'200'000,
            "wrong day-one noon record");

    field[0] = 0x34;
    field[1] = 0x12;
    field[4] = 23;
    field[8] = 59;
    field[12] = 59;
    field[16] = 0xe7;
    field[17] = 0x03;
    const auto last = pywel::decode_native_field_time(field);
    require(last && last->day == 0x1234 && last->millisecond_of_day == 86'399'999,
            "wrong little-endian day or end-of-day record");
    require(!pywel::decode_native_field_time(std::span{field}.first(31)), "short record accepted");
    std::array<std::uint8_t, 33> oversized{};
    oversized[0] = 1;
    require(!pywel::decode_native_field_time(oversized), "oversized record accepted");

    const std::size_t offsets[]{0, 4, 8, 12, 16};
    for (const auto offset : offsets) {
        auto invalid = field;
        if (offset == 0) {
            invalid[0] = 0;
            invalid[1] = 0;
        } else {
            ++invalid[offset];
        }
        require(!pywel::decode_native_field_time(invalid), "out-of-range FieldTime accepted");
    }
}

void check_field_collector()
{
    using namespace pywel;
    constexpr std::uint64_t owner = 0x110000;
    constexpr std::uint16_t index = 4;
    ClientFieldCollector collector;
    require(!collector.observe_selection(0xaaae21, owner, index), "accepted the selection window instead of its store");
    const auto first = collector.observe_selection(0xaaae2f, owner, index);
    require(first && first->identity.generation == 1 && first->identity.index == index,
            "selection did not issue a nonzero lifetime");
    const CopiedClientFieldPhase first_ready{*first, 0x18};
    require(!collector.capture(first_ready, first_ready), "terminal phase alone admitted the field");
    require(!collector.observe_completion(0x85662a, *first, 0x17, 0x18),
            "ordinary notification was mistaken for the completion store");
    require(collector.observe_completion(0x8565ed, *first, 0x17, 0x18), "ordinary completion refused");

    std::array<std::uint8_t, native_field_time_bytes> record{};
    record[0] = 1;
    record[4] = 12;
    record[22] = 12;
    const CopiedClientFieldTime day_one{*first, 0x22a9bf2, record};
    const auto loaded = collector.capture(first_ready, first_ready, day_one);
    const auto reading = loaded ? decode_native_field_time(loaded->registered_time) : std::nullopt;
    require(loaded && is_qualified_native_field(*loaded) && reading && reading->day == 1,
            "registered day one was mistaken for a fallback");
    auto clock = day_one;
    clock.write_rva = 0x22a9c07;
    const auto fallback = collector.capture(first_ready, first_ready, clock);
    require(fallback && fallback->registered_time.empty(), "fallback bytes became a registered day");
    clock = day_one;
    clock.record = clock.record.first(31);
    const auto truncated = collector.capture(first_ready, first_ready, clock);
    require(truncated && truncated->registered_time.empty(), "truncated record became a registered day");
    auto changed = first_ready;
    changed.selection.owner++;
    require(!collector.capture(first_ready, changed, day_one), "mixed owners admitted a snapshot");
    changed = first_ready;
    changed.phase = 0x17;
    require(!collector.capture(changed, first_ready, day_one), "mixed phases admitted a snapshot");
    collector.observe_clear(0x98308d1, *first);
    require(collector.capture(first_ready, first_ready).has_value(), "a pre-clear read retired the selection");

    const auto second = collector.observe_selection(0xaaae2f, owner, index);
    require(second && second->identity.generation == 2, "reused index kept its previous generation");
    const CopiedClientFieldPhase second_ready{*second, 0x18};
    require(!collector.observe_completion(0x8565ed, *first, 0x17, 0x18)
            && !collector.capture(second_ready, second_ready), "late completion admitted the replacement field");
    require(collector.observe_completion(0x8565ed, *second, 0x17, 0x18), "replacement field failed to complete");
    collector.observe_clear(0x98308df, *first);
    const auto stale_clock = collector.capture(second_ready, second_ready, day_one);
    require(stale_clock && stale_clock->registered_time.empty(), "late clear or stale clock contaminated the replacement");
    collector.observe_clear(0x98308df, *second);
    require(!collector.capture(second_ready, second_ready), "field clear did not retire the active token");

    const auto third = collector.observe_selection(0xaaae2f, owner, index);
    require(third && third->identity.generation == 3, "reselected field did not receive a fresh generation");
    const CopiedClientFieldPhase third_ready{*third, 0x18};
    require(!collector.observe_completion(0x859754, *third, 1, 0x18)
            && !collector.observe_completion(0x8565ed, *third, 0x17, 0x18)
            && !collector.capture(third_ready, third_ready), "alternate finalization kept the old lifetime eligible");

    const auto fourth = collector.observe_selection(0xaaae2f, owner, index);
    require(fourth && collector.observe_completion(0x8565ed, *fourth, 0x17, 0x18),
            "ordinary completion did not recover after another selection");
    collector.observe_phase({*fourth, 0x01});
    const CopiedClientFieldPhase fourth_ready{*fourth, 0x18};
    require(!collector.capture(fourth_ready, fourth_ready)
            && !collector.observe_completion(0x8565ed, *fourth, 0x17, 0x18),
            "phase departure let the old lifetime become ready again");
}


template<class T, std::size_t N>
void put(std::array<std::uint8_t, N>& bytes, std::size_t offset, T value)
{
    require(offset <= N && sizeof(T) <= N - offset, "field route fixture offset is invalid");
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

void check_field_route()
{
    using namespace pywel;
    std::array<std::uint8_t, 0x1268> owner{};
    std::array<std::uint8_t, 0x15d> controller{};
    std::array<std::uint8_t, 0x28> producer{};
    std::array<std::uint8_t, 8> wrapper{};
    std::array<std::uint8_t, 0x2bc> field{};
    const NativeClientFieldCopy copy{
        0x140000000, {0x110000, owner}, {0x120000, controller}, {0x130000, producer},
        {0x140000, wrapper}, {0x150000, field}
    };
    put(owner, 0x11a0, copy.time_producer.address);
    put(owner, 0x11c0, copy.controller.address);
    put(owner, 0x1260, copy.wrapper.address);
    put(controller, 0xc0, copy.wrapper.address);
    put(producer, 0x18, copy.controller.address);
    put(producer, 0x20, copy.wrapper.address);
    put(wrapper, 0, copy.field.address);
    put(field, 0, copy.image_base + 0x594db40);
    put(field, 0x2ba, std::uint16_t{4});
    controller[0x15c] = 9;

    auto wrong = copy;
    wrong.frame_owner.bytes = wrong.frame_owner.bytes.first(0x1267);
    require(!ClientFieldFrame::admit(wrong), "truncated owner admitted");
    wrong = copy;
    wrong.field.address++;
    require(!ClientFieldFrame::admit(wrong), "wrapper linked to a different field");
    put(producer, 0x20, copy.wrapper.address + 8);
    require(!ClientFieldFrame::admit(copy), "mixed controller and producer wrappers admitted");
    put(producer, 0x20, copy.wrapper.address);
    put(producer, 0x18, copy.controller.address + 8);
    require(!ClientFieldFrame::admit(copy), "mixed producer and frame controllers admitted");
    put(producer, 0x18, copy.controller.address);
    put(field, 0, copy.image_base + 0x594db48);
    require(!ClientFieldFrame::admit(copy), "unqualified field type admitted");
    put(field, 0, copy.image_base + 0x594db40);

    constexpr std::uint64_t frame_context = 0x100000;
    std::array<std::uint8_t, 0x30> native_frame{};
    put(native_frame, 0x28, copy.frame_owner.address);
    constexpr std::uint64_t getter_stack = 0x160000;
    constexpr std::uint64_t registry_entry = 0x170000;
    std::array<std::uint8_t, 0x1e0> stack_bytes{};
    std::array<std::uint8_t, 0x6b> entry_bytes{};
    constexpr std::uint64_t select_stack = 0x180000;
    std::array<std::uint8_t, 0xbd0> transition_bytes{};
    struct Memory {
        std::array<CopiedNativeBytes, 9> ranges;
        std::uint64_t short_read = 0, changed_address = 0, changed_value = 0;
        std::size_t hits = 0, reads = 0, bytes = 0;
    } memory{{CopiedNativeBytes{frame_context, native_frame}, copy.frame_owner, copy.controller,
              copy.time_producer, copy.wrapper, copy.field, CopiedNativeBytes{getter_stack, stack_bytes},
              CopiedNativeBytes{registry_entry, entry_bytes}, CopiedNativeBytes{select_stack, transition_bytes}}};
    const auto read = [](void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept {
        auto& mem = *static_cast<Memory*>(context);
        ++mem.reads;
        mem.bytes += out.size();
        if (address == mem.short_read) {
            return out.size() - 1;
        }
        for (const auto& range : mem.ranges) {
            if (address < range.address) {
                continue;
            }
            const auto offset = address - range.address;
            if (offset > range.bytes.size() || out.size() > range.bytes.size() - offset) {
                continue;
            }
            std::memcpy(out.data(), range.bytes.data() + offset, out.size());
            if (address == mem.changed_address && ++mem.hits == 2 && out.size() <= sizeof(mem.changed_value)) {
                std::memcpy(out.data(), &mem.changed_value, out.size());
            }
            return out.size();
        }
        return std::size_t{0};
    };
    const NativeClientFrameCall transition_call{0xbdffbd, frame_context, copy.controller.address};
    const NativeClientFrameCall update_call{0xbdffea, frame_context, copy.frame_owner.address};
    const auto copied = [&](const NativeClientFrameCall& call) {
        return ClientFieldFrame::copy_from_call(copy.image_base, call, read, &memory);
    };
    require(!copied({0xbdffc2, frame_context, copy.controller.address})
            && !ClientFieldFrame::copy_from_call(copy.image_base + 0x1000, update_call, read, &memory)
            && !copied({update_call.call_rva, std::numeric_limits<std::uint64_t>::max() - 0x25, update_call.receiver})
            && memory.reads == 0, "unverified frame site, image base or overflowing range reached the reader");
    require(!copied({transition_call.call_rva, frame_context, copy.frame_owner.address})
            && !copied({update_call.call_rva, frame_context, copy.controller.address}),
            "swapped call receivers admitted a field snapshot");
    require(!ClientFieldFrame::copy_from_call(copy.image_base, update_call, nullptr, nullptr),
            "missing native reader admitted a field snapshot");

    memory.short_read = copy.controller.address + 0xc0;
    require(!copied(update_call), "short controller link admitted a field snapshot");
    memory.short_read = 0;
    for (const auto& [address, value] : std::array{
             std::pair{frame_context + 0x28, copy.frame_owner.address + 8},
             std::pair{copy.wrapper.address, copy.field.address + 8},
             std::pair{copy.field.address + 0x2ba, std::uint64_t{5}},
             std::pair{copy.controller.address + 0x15c, std::uint64_t{0x18}}
         }) {
        memory.changed_address = address;
        memory.changed_value = value;
        memory.hits = 0;
        require(!copied(update_call) && memory.hits == 2, "changing route, index or phase survived the reread");
    }
    memory.changed_address = 0;
    memory.reads = memory.bytes = 0;
    const auto selecting = copied(transition_call);
    require(selecting && memory.reads == 24 && memory.bytes == 154,
            "verified transition call did not produce a bounded sparse field snapshot");

    ClientFieldCollector collector;
    const NativeFieldSite select{0xaaae2f, 0x85724e, copy.field.address};
    const NativeFieldSite terminal{0x8565ed, 0xbdffc2, copy.controller.address};
    const NativeFieldSite time{0x22a9bf2, 0xb4091d, copy.field.address};
    const NativeFieldSite clear{0x98308df, 0x85711c, copy.field.address};
    require(!selecting->select(collector, {select.write_rva, select.return_rva, copy.controller.address})
            && !selecting->select(collector, {select.write_rva, 0, select.receiver}),
            "unrelated receiver or caller selected the field");
    const auto selected = selecting->select(collector, select);
    require(selected && selected->selection.identity.index == 4, "selection did not copy its written index");

    controller[0x15c] = 0x18;
    const auto completed = copied(update_call);
    require(completed && ClientFieldFrame::admit(copy), "valid completed route refused");
    wrong = copy;
    wrong.frame_owner.address++;
    const auto other_owner = ClientFieldFrame::admit(wrong);
    require(other_owner && !other_owner->phase(*selected)
            && !other_owner->complete(collector, terminal, *selected, 0x17),
            "a different frame owner inherited the selection");
    require(!completed->complete(collector, {terminal.write_rva, 0, terminal.receiver}, *selected, 0x17)
            && !completed->complete(collector, {terminal.write_rva, terminal.return_rva, copy.field.address},
                                    *selected, 0x17)
            && completed->complete(collector, terminal, *selected, 0x17),
            "ordinary completion was not bound to the frame call and controller");

    std::array<std::uint8_t, native_field_time_bytes> record{};
    record[0] = 64;
    const auto clock = completed->time(time, copy.time_producer.address, *selected, record);
    require(clock.has_value() && !completed->time(time, copy.time_producer.address + 8, *selected, record)
            && !completed->time({time.write_rva, 0, time.receiver}, copy.time_producer.address, *selected, record)
            && !completed->time({0x22a9c07, time.return_rva, time.receiver}, copy.time_producer.address,
                                *selected, record),
            "registered clock was not bound to its copy branch and producer");
    const auto phase = completed->phase(*selected);
    require(phase.has_value(), "valid completed selection lacked a phase");

    NativeRegisteredClockStore store{time.write_rva, getter_stack, getter_stack + 0xe0,
                                    registry_entry, copy.field.address, getter_stack + 0xa0, record};
    put(stack_bytes, 0x60, copy.time_producer.address);
    put(stack_bytes, 0x68, copy.image_base + 0xb4091d);
    put(stack_bytes, 0x70, selected->selection.identity.index);
    put(stack_bytes, 0xe8, copy.image_base + 0xa2f4ad);
    put(stack_bytes, 0x100, copy.frame_owner.address);
    put(stack_bytes, 0x1d8, copy.image_base + 0xbdffef);
    put(entry_bytes, 0x48, record);
    entry_bytes[0x6a] = 1;

    const auto copy_clock = [&] {
        return completed->copy_registered_clock(copy.image_base, store, *selected, read, &memory);
    };
    const auto owned_clock = copy_clock();
    require(owned_clock && owned_clock->site.return_rva == time.return_rva
            && owned_clock->producer == copy.time_producer.address && owned_clock->selection == *selected,
            "qualified native registered clock did not retain its owner and selection");
    for (const auto offset : {0x60u, 0x68u, 0x70u, 0xe8u, 0x100u, 0x1d8u}) {
        stack_bytes[offset] ^= 1;
        require(!copy_clock(), "changed caller, owner or registry index admitted a registered clock");
        stack_bytes[offset] ^= 1;
    }
    store.destination++;
    require(!copy_clock(), "wrong producer stack destination admitted a registered clock");
    store.destination--;
    store.stack++;
    require(!copy_clock(), "wrong getter stack admitted a registered clock");
    store.stack--;
    store.field++;
    require(!copy_clock(), "foreign ClientField admitted a registered clock");
    store.field--;
    store.write_rva = 0x22a9c07;
    require(!copy_clock(), "fallback getter branch admitted a registered clock");
    store.write_rva = time.write_rva;
    entry_bytes[0x6a] = 0;
    require(!copy_clock(), "unregistered registry entry admitted a clock");
    entry_bytes[0x6a] = 1;
    entry_bytes[0x48]++;
    require(!copy_clock(), "changed registry bytes admitted the old register snapshot");
    entry_bytes[0x48]--;
    memory.short_read = registry_entry + 0x48;
    require(!copy_clock(), "short registry read admitted a clock");
    memory.short_read = 0;
    store.record[0] = 0;
    put(entry_bytes, 0x48, store.record);
    require(!copy_clock(), "invalid time in a matching register and registry record was admitted");

    const auto clock_view = completed->time(owned_clock->site, owned_clock->producer, owned_clock->selection,
                                            owned_clock->record);
    const auto snapshot = collector.capture(*phase, *phase, clock_view);
    const auto owned_reading = snapshot ? decode_native_field_time(snapshot->registered_time) : std::nullopt;
    require(owned_reading && owned_reading->day == 64,
            "recycled input changed the owned registered clock or its qualified field");

    put(field, 0x2b8, std::uint16_t{3});
    put(field, 0x2ba, std::uint16_t{0xffff});
    const auto wrong_previous = ClientFieldFrame::admit(copy);
    require(wrong_previous.has_value(), "clear fixture missing");
    wrong_previous->clear(collector, clear, *selected);
    require(collector.is_current(selected->selection.identity), "clear for another index retired the field");
    put(field, 0x2b8, std::uint16_t{4});
    const auto cleared = ClientFieldFrame::admit(copy);
    require(cleared.has_value(), "clear route refused");
    cleared->clear(collector, clear, *selected);
    require(!collector.is_current(selected->selection.identity), "routed clear did not retire the field");

    const auto next = selecting->select(collector, select);
    require(next && next->selection.identity != selected->selection.identity,
            "reused route did not get a new generation");
    require(!completed->complete(collector, terminal, *selected, 0x17)
            && completed->complete(collector, terminal, *next, 0x17),
            "late routed completion displaced the new lifetime");
    require(!completed->complete(collector, {0x859754, 0x965263e, copy.controller.address}, *next, 1)
            && !collector.is_current(next->selection.identity),
            "alternate completion failed to retire the routed selection");

    constexpr auto transition_caller_stack = select_stack + 0xbd0;
    const auto bind = [&](const NativeFieldStoreRegisters& registers) {
        return TransitionStoreObservation::capture(copy.image_base, transition_call, transition_caller_stack,
                                                    registers, read, &memory);
    };
    const auto finish = [&](const TransitionStoreObservation& event, const NativeFieldStoreRegisters& registers,
                            std::uint32_t bytes) {
        return event.finish(registers.write_rva + bytes, registers.stack, read, &memory);
    };
    put(transition_bytes, 0x900, copy.controller.address);
    put(transition_bytes, 0x908, copy.image_base + select.return_rva);
    put(transition_bytes, 0x920, std::uint16_t{4});
    put(transition_bytes, 0x9b0, copy.controller.address);
    put(transition_bytes, 0x9d8, copy.image_base + 0x8560fe);
    put(transition_bytes, 0xba0, transition_call.frame_context);
    put(transition_bytes, 0xbc8, copy.image_base + terminal.return_rva);
    controller[0x15c] = 9;
    NativeFieldStoreRegisters select_regs{select.write_rva, select_stack, 0, select_stack + 0x100, 4,
                                          0, copy.field.address};
    const auto select_event = bind(select_regs);
    require(select_event && select_event->site().receiver == copy.field.address
            && select_event->site().return_rva == select.return_rva && !finish(*select_event, select_regs, 8),
            "selection was not bound to its store or accepted before the index was written");
    for (const auto offset : {0x900u, 0x908u, 0x920u, 0x9b0u, 0x9d8u, 0xba0u, 0xbc8u}) {
        transition_bytes[offset] ^= 1;
        require(!bind(select_regs), "selection accepted a changed native parent or register witness");
        transition_bytes[offset] ^= 1;
    }
    auto invalid_regs = select_regs;
    invalid_regs.r14++;
    require(!bind(invalid_regs), "wrong R14 admitted a selection store");
    invalid_regs = select_regs;
    invalid_regs.rbp++;
    require(!bind(invalid_regs), "wrong RBP admitted a selection store");
    invalid_regs = select_regs;
    invalid_regs.stack++;
    require(!bind(invalid_regs), "selection admitted a mismatched outer stack");
    put(field, 0x2ba, std::uint16_t{4});
    const auto after_select = finish(*select_event, select_regs, 8);
    require(after_select && !finish(*select_event, select_regs, 9)
            && !select_event->finish(select.write_rva + 8, select_stack + 8, read, &memory),
            "selection accepted an unrelated continuation or refused its exact result");
    controller[0x15c]++;
    require(!finish(*select_event, select_regs, 8), "selection ignored a concurrent phase change");
    const auto observed_selection = after_select->select(collector, select_event->site());
    require(observed_selection && observed_selection->selection.identity.index == 4,
            "captured selection did not feed the existing collector");

    const NativeFieldStoreRegisters completion_regs{terminal.write_rva, transition_caller_stack - 0x1f0,
                                                     0, 0, 0, copy.controller.address, 0};
    require(!bind(completion_regs), "ordinary store accepted an earlier phase");
    controller[0x15c] = 0x17;
    const auto completion_event = bind(completion_regs);
    require(completion_event && !finish(*completion_event, completion_regs, 8),
            "ordinary observation admitted a terminal phase before its store");
    controller[0x15c] = 0x18;
    const auto before_completion = completion_event->before().phase(*observed_selection);
    const auto after_completion = finish(*completion_event, completion_regs, 8);
    require(before_completion && before_completion->phase == 0x17 && after_completion
            && after_completion->complete(collector, completion_event->site(), *observed_selection,
                                          before_completion->phase)
            && collector.is_current(observed_selection->selection.identity),
            "observed ordinary edge did not complete its active selection");
    put(field, 0x2b8, std::uint16_t{3});
    require(!finish(*completion_event, completion_regs, 8), "terminal store ignored a changed field index history");

    constexpr auto clear_offset = 0xbd0 - 0x320;
    const NativeFieldStoreRegisters clear_regs{clear.write_rva, select_stack + clear_offset, 4,
                                                copy.field.address, 0, 0, 0};
    put(transition_bytes, clear_offset + 0x70, copy.controller.address);
    put(transition_bytes, clear_offset + 0x88, copy.image_base + clear.return_rva);
    put(transition_bytes, clear_offset + 0xf8, copy.controller.address);
    put(transition_bytes, clear_offset + 0x128, copy.image_base + 0x85606e);
    require(!bind(clear_regs), "clear admitted an inconsistent saved previous index");
    put(field, 0x2b8, std::uint16_t{4});
    invalid_regs = clear_regs;
    invalid_regs.rax++;
    require(!bind(invalid_regs), "clear admitted an inconsistent AX copy");
    const auto clear_event = bind(clear_regs);
    require(clear_event && !finish(*clear_event, clear_regs, 9), "clear completed before the native index write");
    put(field, 0x2ba, std::uint16_t{0xffff});
    const auto after_clear = finish(*clear_event, clear_regs, 9);
    require(after_clear.has_value(), "clear did not recognize the unselected result");
    after_clear->clear(collector, clear_event->site(), *observed_selection);
    require(!collector.is_current(observed_selection->selection.identity), "captured clear left the field active");

    const NativeFieldStoreRegisters alternate{native_field_alternate_store, select_stack, 0, 0,
                                               copy.controller.address, 0, 0};
    require(!bind(alternate), "alternate store entered the ordinary transition adapter");
    put(transition_bytes, 0x58, copy.image_base + 0x965263e);
    const auto alternate_site = copy_alternate_field_store(copy.image_base, alternate, read, &memory);
    require(alternate_site && alternate_site->receiver == copy.controller.address
            && alternate_site->return_rva == 0x965263e, "known alternate finalization caller was not identified");
    transition_bytes[0x58] ^= 1;
    require(!copy_alternate_field_store(copy.image_base, alternate, read, &memory),
            "unqualified alternate caller produced a scoped event");
}

}  // namespace

int main()
try {
    check_clock();
    check_field_time();
    check_field_collector();
    check_field_route();
    std::cout << "Verified native ticks, copied FieldTime, client field lifecycle and owner routes\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
