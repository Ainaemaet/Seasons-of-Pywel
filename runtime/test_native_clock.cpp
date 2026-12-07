#include "calendar.hpp"
#include "native_clock.hpp"

#include <array>
#include <cstring>
#include <fstream>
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

void check_registered_clock_206(const char* image_fixture)
{
    using namespace pywel;
    constexpr std::uint64_t image = 0x140000000;
    if (image_fixture) {
        auto mapped = std::ifstream(image_fixture, std::ios::binary);
        require(mapped.is_open(), "could not open the pinned 2.06 clock fixture");
        const auto read_image = +[](void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept {
            auto& file = *static_cast<std::ifstream*>(context);
            file.seekg(static_cast<std::streamoff>(address - image));
            file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
            return static_cast<std::size_t>(file.gcount());
        };
        require(matches_steam_27031466_registered_clock(image, read_image, &mapped),
                "registered 2.06 clock differs from the pinned image");
        require(!matches_steam_27031466_registered_clock(image - 1, read_image, &mapped),
                "offset clock operands passed the image check");
        std::cout << "2.06 registered field clock matched the mapped image\n";
    }

    constexpr std::uint64_t registry = 0x10000, service = 0x20000, rows = 0x30000, entry = 0x40000;
    constexpr std::uint64_t owner = 0x60000, controller = 0x70000, producer = 0x80000;
    constexpr std::uint64_t wrapper = 0x90000, field = 0xa0000;
    constexpr std::uint16_t index = 3;
    constexpr std::uint32_t owner_thread = 42;
    constexpr auto row = index * 0x30 + 0x20;
    struct Memory {
        std::uint64_t registry_ptr = registry;
        std::uint64_t fallback = 0x50000;
        std::array<std::uint8_t, 0x30> registry_object{}, service_object{};
        std::array<std::uint8_t, 4 * 0x30> row_objects{};
        std::array<std::uint8_t, 0x74> entry_object{};
        std::array<std::uint8_t, 0x1270> owner_object{};
        std::array<std::uint8_t, 0x24d> controller_object{};
        std::array<std::uint8_t, 0x2c> producer_object{};
        std::array<std::uint8_t, 0x294> field_object{};
        std::uint64_t wrapper_object = field;
        std::size_t entry_reads = 0;
        bool update_mid_copy = false;
        bool refuse_record = false, refuse_confirmation = false;
        unsigned confirmation_action = 0, diagnostic_reads = 0;
    } memory;
    const auto read = +[](void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept -> std::size_t {
        auto& source = *static_cast<Memory*>(context);
        const auto copy = [&](std::uint64_t base, const auto& bytes) noexcept -> std::size_t {
            if (address < base || address - base >= sizeof(bytes) || out.size() > sizeof(bytes) - (address - base)) {
                return 0;
            }
            const auto* start = reinterpret_cast<const std::uint8_t*>(&bytes);
            std::memcpy(out.data(), start + (address - base), out.size());
            return out.size();
        };
        if (address == image + 0x73f63f8) return copy(image + 0x73f63f8, source.registry_ptr);
        if (address == image + 0x737dcc0) return copy(image + 0x737dcc0, source.fallback);
        if (address >= field) return copy(field, source.field_object);
        if (address >= wrapper) return copy(wrapper, source.wrapper_object);
        if (address >= producer) return copy(producer, source.producer_object);
        if (address >= controller) return copy(controller, source.controller_object);
        if (address >= owner) return copy(owner, source.owner_object);
        if (address >= entry) {
            if (address == entry + 0x50 && out.size() == 0x23) {
                if (source.refuse_record) return 0;
                if ((source.refuse_confirmation || source.confirmation_action) && ++source.diagnostic_reads == 2) {
                    if (source.refuse_confirmation) return 0;
                    if (source.confirmation_action == 1) std::memset(source.row_objects.data() + row, 0, 8);
                    if (source.confirmation_action == 2) {
                        const std::uint64_t changed = wrapper + 8;
                        std::memcpy(source.controller_object.data() + 0x1b0, &changed, sizeof(changed));
                    }
                    if (source.confirmation_action == 3) source.producer_object[0x2b] = 1;
                }
            }
            if (source.update_mid_copy && source.entry_reads++ == 1) source.entry_object[0x50]++;
            return copy(entry, source.entry_object);
        }
        if (address >= rows) return copy(rows, source.row_objects);
        if (address >= service) return copy(service, source.service_object);
        return copy(registry, source.registry_object);
    };
    const auto set = [](auto& bytes, std::size_t offset, const auto& value) {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    };
    set(memory.registry_object, 0x08, service);
    set(memory.registry_object, 0x18, rows);
    set(memory.registry_object, 0x20, std::uint32_t{4});
    set(memory.service_object, 0x1c, owner_thread);
    set(memory.row_objects, row, entry);
    memory.entry_object[0x50] = 91;
    memory.entry_object[0x54] = 12;
    memory.entry_object[0x72] = 1;
    using Gate = NativeFieldClockGate;
    Gate gate = Gate::input;
    NativeFieldClockDetail detail;
    unsigned gates = 0;
    const auto at_gate = [&](Gate expected) {
        require(gate == expected, "field diagnostic reported another refusal stage");
        gates |= 1u << static_cast<unsigned>(gate);
    };
    const auto sample = [&] {
        detail = {};
        return copy_steam_27031466_registered_clock(image, index, owner_thread, read, &memory, &gate, &detail);
    };
    const auto noon = sample();
    require(noon && noon->registration == entry && noon->time.day == 91 && noon->time.millisecond_of_day == 43'200'000,
            "2.06 registered time failed to decode from the relocated record");
    at_gate(Gate::ready);
    require(!copy_steam_27031466_registered_clock(image, index, 0, read, &memory, &gate), "missing frame thread qualified");
    at_gate(Gate::input);
    require(!copy_steam_27031466_registered_clock(image, index, owner_thread + 1, read, &memory, &gate),
            "thread-bound registry accepted a different frame thread");
    at_gate(Gate::registry);
    memory.service_object[0x19] = 1;
    require(copy_steam_27031466_registered_clock(image, index, owner_thread + 1, read, &memory).has_value(),
            "registry marked accessible to other threads refused a current record");
    set(memory.registry_object, 0x20, std::uint32_t{3});
    require(!sample(), "out-of-range field index used another slot");
    set(memory.registry_object, 0x20, std::uint32_t{4});
    set(memory.row_objects, row, std::uint64_t{0});
    require(!sample(), "unloaded entry qualified a field day");
    set(memory.row_objects, row, entry);
    memory.fallback = entry;
    require(!sample(), "fallback record qualified a field day");
    memory.fallback = 0x50000;
    memory.entry_object[0x72] = 0;
    require(!sample(), "unregistered entry qualified a field day");
    at_gate(Gate::registered);
    require(detail.registered == 0 && (detail.read_mask & (1u << 10)) && !(detail.read_mask & (1u << 11)),
            "diagnostic hid an unregistered time flag or claimed its confirmation");
    memory.entry_object[0x72] = 1;
    memory.update_mid_copy = true;
    require(!sample(), "clock update during the read escaped the confirmation");
    at_gate(Gate::time_confirmation);
    memory.update_mid_copy = false;
    memory.entry_object[0x50] = 91;

    set(memory.owner_object, 0x1268, wrapper);
    set(memory.owner_object, 0x11c0, controller);
    set(memory.owner_object, 0x11a0, producer);
    set(memory.controller_object, 0x1b0, wrapper);
    memory.controller_object[0x24c] = steam_27031466_terminal_phase;
    set(memory.producer_object, 0x18, controller);
    set(memory.producer_object, 0x20, wrapper);
    memory.producer_object[0x28] = 1;
    set(memory.field_object, 0, image + 0x5b5cca0);
    set(memory.field_object, 0x290, std::uint16_t{1});
    set(memory.field_object, 0x292, index);
    const auto field_day = [&] {
        return copy_steam_27031466_registered_field_day(image, owner, owner_thread, read, &memory, &gate, &detail);
    };
    const auto active_field = [&] { return copy_steam_27031466_active_field(image, owner, read, &memory); };
    memory.entry_object[0x72] = 0;
    require(!field_day() && gate == Gate::registered
        && active_field() == ActiveClientField{{owner, controller, producer, wrapper, field}, index},
        "fixed terrain depended on a registered clock or lost field ownership");
    memory.controller_object[0x24c] = 0x18;
    require(!active_field(), "a transitioning field qualified for a fixed terrain update");
    memory.controller_object[0x24c] = steam_27031466_terminal_phase;
    memory.producer_object[0x2b] = 1;
    require(!active_field(), "a disabled producer qualified for a fixed terrain update");
    memory.producer_object[0x2b] = 0;
    memory.entry_object[0x72] = 1;
    const auto confirmed = field_day();
    const auto current = [&] {
        return is_current_steam_27031466_field(image, *confirmed, owner_thread, read, &memory);
    };
    require(confirmed == RegisteredFieldDay{{owner, controller, producer, wrapper, field}, entry, index, 91, 43'200'000},
            "typed current 2.06 field failed to qualify its registered day");
    require(current(), "newly read day could not be revalidated");
    require(detail.phase == steam_27031466_terminal_phase && detail.index == index && detail.previous_index == 1
            && detail.producer_flags == 1 && detail.registered == 1 && detail.day == 91
            && detail.millisecond_of_day == 43'200'000 && detail.registry == registry
            && detail.entry == entry && (detail.read_mask & 0xe003u) == 0xe003u,
            "successful field diagnostic did not preserve actual values and confirmed ownership");
    memory.refuse_record = true;
    require(!field_day(), "unreadable native time record qualified");
    at_gate(Gate::time_record);
    memory.refuse_record = false;
    memory.refuse_confirmation = true;
    memory.diagnostic_reads = 0;
    require(!field_day(), "unreadable second time copy qualified");
    at_gate(Gate::time_confirmation);
    memory.refuse_confirmation = false;
    memory.entry_object[0x50] = 0;
    require(!field_day(), "zero native day qualified");
    at_gate(Gate::time_decode);
    memory.entry_object[0x50] = 91;
    for (const auto action : {1u, 2u, 3u}) {
        memory.confirmation_action = action;
        memory.diagnostic_reads = 0;
        require(!field_day(), "changed registration or ownership qualified during confirmation");
        at_gate(action == 1 ? Gate::slot_confirmation : action == 2 ? Gate::owner_confirmation : Gate::producer_confirmation);
        set(memory.row_objects, row, entry);
        set(memory.controller_object, 0x1b0, wrapper);
        memory.producer_object[0x2b] = 0;
    }
    memory.confirmation_action = 0;
    memory.entry_object[0x50] = 92;
    require(!current(), "clock rollover left yesterday's terrain rows current");
    memory.entry_object[0x50] = 91;
    set(memory.field_object, 0, image + 0x59ce8a8);
    require(!field_day() && !current(), "previous build's field table passed the 2.06 owner check");
    at_gate(Gate::owner_route);
    set(memory.field_object, 0, image + 0x5b5cca0);
    memory.controller_object[0x24c] = 0x18;
    require(!field_day() && !current(), "transient pre-finalization route admitted a registered field");
    at_gate(Gate::terminal_phase);
    require(detail.phase == 0x18 && (detail.read_mask & 1) && !(detail.read_mask & 2)
            && detail.registered == 255, "refused phase diagnostic invented later producer/time reads");
    for (unsigned raw=0;raw<256;++raw) {
        memory.controller_object[0x24c]=static_cast<std::uint8_t>(raw);
        require(bool(field_day()) == (raw==steam_27031466_terminal_phase),
                "only the exact current native steady phase admits the existing registered field");
    }
    memory.controller_object[0x24c] = steam_27031466_terminal_phase;
    memory.producer_object[0x2b] = 1;
    require(!field_day() && !current(), "retiring producer admitted a registered field");
    at_gate(Gate::active_producer);
    require(detail.producer_flags == 0x01000001 && (detail.read_mask & 2),
            "producer diagnostic lost the actual enable/retiring bytes");
    memory.producer_object[0x2b] = 0;
    set(memory.controller_object, 0x1b0, wrapper + 8);
    require(!field_day(), "different controller and producer ownership admitted a registered field");
    set(memory.controller_object, 0x1b0, wrapper);
    set(memory.field_object, 0x292, std::uint16_t{0xffff});
    require(!field_day(), "unselected index admitted a registered field");
    at_gate(Gate::field_index);
    require(gates == ((1u << (static_cast<unsigned>(Gate::ready) + 1)) - 1), "not all field refusal stages were replayed");
    std::cout << "All 14 field admission stages replayed without granting refused field ownership\n";
    std::cout << "2.06 registered field time passed the detached registry checks\n";
    std::cout << "2.06 typed field day accepted the ordinary route and refused stale or alternate owners\n";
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

int main(int argc, char** argv)
try {
    check_clock();
    check_field_time();
    check_field_collector();
    check_field_route();
    check_registered_clock_206(argc > 1 ? argv[1] : nullptr);
    std::cout << "Verified native ticks, copied FieldTime, client field lifecycle and owner routes\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
