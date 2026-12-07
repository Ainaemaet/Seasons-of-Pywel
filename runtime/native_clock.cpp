#include "native_clock.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <type_traits>

namespace pywel {
namespace {

constexpr std::uint8_t terminal_phase = 0x18;
constexpr std::uint16_t unselected_index = 0xffff;
constexpr std::uint64_t pinned_image_base = 0x140000000;

void clock_gate(NativeFieldClockGate* output, NativeFieldClockGate gate) noexcept
{
    if (output) *output = gate;
}

struct StoreStack {
    std::uint16_t transition_offset, field_return, helper_return, saved_controller, helper_controller;
    std::uint32_t call_return, transition_helper_return;
};

struct FieldClockLayout {
    std::uint32_t field_vtable;
    std::uint16_t owner_wrapper, controller_wrapper, controller_phase;
    std::uint16_t transition_return, transition_saved_context, selection_index;
    std::uint32_t producer_time_return, owner_producer_return;
    StoreStack select, clear;
    std::array<std::uint32_t, 5> alternate_returns;
};

constexpr FieldClockLayout retained_clock{
    0x594db40, 0x1260, 0xc0, 0x15c, 0x1e8, 0x1c0, 0x820, 0xb4091d, 0xa2f4ad,
    {0x9e0, 0x908, 0x9d8, 0x900, 0x9b0, 0x85724e, 0x8560fe},
    {0x130, 0x88, 0x128, 0x70, 0xf8, 0x85711c, 0x85606e},
    {0x965263e},
};

constexpr FieldClockLayout steam_26776744_clock{
    0x59ce8a8, 0x1268, 0x1b0, 0x24c, 0x1d8, 0x1b0, 0x818, 0xb783ed, steam_26776744_field_clock_producer_return,
    {0x9f0, 0x908, 0x9e8, 0x8d0, 0x9c0, 0x8843c2, 0x88316e},
    {0x130, 0x88, 0x128, 0x70, 0xf8, 0x88428c, 0x8830e2},
    {0xcb933f, 0xcf08f7, 0xd64983, 0xe243b9, 0x94cf9ae},
};

constexpr const FieldClockLayout& clock_layout(NativeFieldClockBuild build) noexcept
{
    return build == NativeFieldClockBuild::steam_26776744 ? steam_26776744_clock : retained_clock;
}

struct FieldRouteSample {
    ClientFieldOwnerRoute route{};
    std::uint64_t controller_wrapper = 0, producer_controller = 0, producer_wrapper = 0, field_table = 0;
    std::uint16_t previous_index = 0, index = 0;
    std::uint8_t phase = 0;

    bool matches(std::uint64_t image_base, std::uint32_t field_vtable) const noexcept
    {
        return route.frame_owner != 0 && route.controller != 0 && route.producer != 0
            && route.wrapper != 0 && route.field != 0 && controller_wrapper == route.wrapper
            && producer_controller == route.controller && producer_wrapper == route.wrapper
            && image_base != 0 && image_base <= std::numeric_limits<std::uint64_t>::max() - field_vtable
            && field_table == image_base + field_vtable;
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

struct FieldRouteLayout {
    std::uint32_t field_vtable;
    std::uint16_t owner_wrapper, controller_wrapper, controller_phase, previous_index, index;
};

constexpr FieldRouteLayout steam_27031466_field_route{0x5b5cca0, 0x1268, 0x1b0, 0x24c, 0x290, 0x292};

std::optional<FieldRouteSample> copy_field_route(
    std::uint64_t image_base, std::uint64_t frame_owner, const FieldRangeReader& reader,
    const FieldRouteLayout& layout) noexcept
{
    FieldRouteSample sample;
    auto& route = sample.route;
    route.frame_owner = frame_owner;
    if (!reader.copy(route.frame_owner, 0x11c0, route.controller)
        || !reader.copy(route.frame_owner, 0x11a0, route.producer)
        || !reader.copy(route.frame_owner, layout.owner_wrapper, route.wrapper)
        || !reader.copy(route.controller, layout.controller_wrapper, sample.controller_wrapper)
        || !reader.copy(route.producer, 0x18, sample.producer_controller)
        || !reader.copy(route.producer, 0x20, sample.producer_wrapper)
        || !reader.copy(route.wrapper, 0, route.field)
        || !reader.copy(route.field, 0, sample.field_table)
        || !sample.matches(image_base, layout.field_vtable)
        || !reader.copy(route.field, layout.previous_index, sample.previous_index)
        || !reader.copy(route.field, layout.index, sample.index)
        || !reader.copy(route.controller, layout.controller_phase, sample.phase)) {
        return std::nullopt;
    }
    return sample;
}

std::optional<FieldRouteSample> copy_field_route(
    std::uint64_t image_base, std::uint64_t frame_owner, const FieldRangeReader& reader,
    NativeFieldClockBuild build) noexcept
{
    const auto& layout = clock_layout(build);
    return copy_field_route(image_base, frame_owner, reader, FieldRouteLayout{
        layout.field_vtable, layout.owner_wrapper, layout.controller_wrapper, layout.controller_phase, 0x2b8, 0x2ba
    });
}

std::optional<FieldRouteSample> copy_field_route(
    std::uint64_t image_base, const NativeClientFrameCall& call, const FieldRangeReader& reader,
    NativeFieldClockBuild build) noexcept
{
    const auto sites = native_field_clock_sites(build);
    std::uint64_t owner = 0;
    if (!reader.copy(call.frame_context, 0x28, owner)
        || (call.call_rva == sites.owner_update_call && owner != call.receiver)) {
        return std::nullopt;
    }
    auto sample = copy_field_route(image_base, owner, reader, build);
    if (sample && call.call_rva == sites.transition_call && sample->route.controller != call.receiver) {
        return std::nullopt;
    }
    return sample;
}

std::uint64_t registered_field_entry(std::uint64_t image, std::uint16_t index, const FieldRangeReader& copy) noexcept
{
    constexpr std::uint32_t registry_rva = 0x7250f30, fallback_rva = 0x71d8af0;
    const auto slot_offset = std::uint64_t{index} * 0x18 + 8;
    std::uint64_t registry = 0, slots = 0, entry = 0, fallback = 0;
    std::uint32_t count = 0;
    return copy.copy(image, registry_rva, registry)
        && copy.copy(image, fallback_rva, fallback) && fallback != 0
        && copy.copy(registry, 0x28, count) && index < count
        && copy.copy(registry, 0x20, slots) && copy.copy(slots, slot_offset, entry) && entry != fallback
        ? entry : 0;
}

bool active_clock_producer(std::uint64_t producer, const FieldRangeReader& copy,
                           NativeFieldClockDetail* detail = nullptr) noexcept
{
    std::array<std::uint8_t, 4> state{};
    if (detail) { detail->read_mask &= ~2u; detail->producer_flags = UINT32_MAX; }
    if (!copy.copy(producer, 0x28, state)) return false;
    if (detail) {
        detail->producer_flags = native_bytes::value_at<std::uint32_t>(state, 0);
        detail->read_mask |= 2;
    }
    return state.front() != 0 && state.back() == 0;
}

struct RegisteredClockSlot {
    std::uint64_t registry = 0, service = 0, slots = 0, entry = 0;
    bool operator==(const RegisteredClockSlot&) const = default;
};

std::optional<RegisteredClockSlot> copy_steam_27031466_clock_slot(
    std::uint64_t image, std::uint16_t index, std::uint32_t frame_thread, const FieldRangeReader& copy,
    NativeFieldClockDetail* detail = nullptr) noexcept
{
    RegisteredClockSlot slot;
    if (detail) detail->read_mask &= ~0x3fcu;
    std::uint32_t count = 0, service_thread = 0;
    std::uint64_t fallback = 0;
    std::uint8_t accepts_other_threads = 0;
    const auto entry_offset = std::uint64_t{index} * 0x30 + 0x20;
    const auto capture = [&](std::uint64_t object, std::uint64_t offset, auto& value, unsigned bit) {
        if (!copy.copy(object, offset, value)) return false;
        if (detail) detail->read_mask |= std::uint32_t{1} << bit;
        return true;
    };
    const auto result = [&](bool ready) -> std::optional<RegisteredClockSlot> {
        if (detail) {
            detail->registry = slot.registry; detail->service = slot.service; detail->slots = slot.slots;
            detail->entry = slot.entry; detail->fallback = fallback; detail->registry_count = count;
            detail->service_thread = service_thread; detail->accepts_other_threads = accepts_other_threads;
        }
        return ready ? std::optional{slot} : std::nullopt;
    };
    if (!capture(image, 0x73f63f8, slot.registry, 2) || !capture(image, 0x737dcc0, fallback, 3) || !fallback
        || !capture(slot.registry, 0x20, count, 4) || index >= count
        || !capture(slot.registry, 0x08, slot.service, 5)
        || !capture(slot.service, 0x19, accepts_other_threads, 6)
        || (!accepts_other_threads
            && (!capture(slot.service, 0x1c, service_thread, 7) || service_thread != frame_thread))
        || !capture(slot.registry, 0x18, slot.slots, 8) || !capture(slot.slots, entry_offset, slot.entry, 9)
        || !slot.entry || slot.entry == fallback) {
        return result(false);
    }
    return result(true);
}

}  // namespace

bool matches_steam_26776744_registered_clock(std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    const FieldRangeReader copy{read, context};
    const auto matches = [&](std::uint32_t rva, const auto& expected) noexcept {
        std::remove_cvref_t<decltype(expected)> actual{};
        return copy.copy(image, rva, actual) && std::ranges::equal(actual, expected);
    };
    return matches(0xc17ee0, std::to_array<std::uint8_t>({
        0xc5, 0xfa, 0x10, 0x50, 0x74, 0xc5, 0xfa, 0x10, 0x48, 0x6c, 0x49, 0x8b, 0x4d, 0x28, 0xe8, 0xcd,
        0x83, 0xe4, 0xff, 0x80, 0x3d, 0x3e, 0x3e, 0x58, 0x06, 0x00
    })) && matches(0xa602c0, std::to_array<std::uint8_t>({
        0xc5, 0xfa, 0x11, 0x54, 0x24, 0x18, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57,
        0x48, 0x8d, 0x6c, 0x24, 0xd9, 0x48, 0x81, 0xec, 0xb0, 0x00, 0x00, 0x00
    })) && matches(0xa602e9, std::to_array<std::uint8_t>({
        0x48, 0x8b, 0xf9
    })) && matches(0xa60301, std::to_array<std::uint8_t>({
        0x48, 0x8b, 0x8f, 0xa0, 0x11, 0x00, 0x00, 0xe8, 0x93, 0x80, 0x11, 0x00
    })) && matches(steam_26776744_field_clock_producer, std::to_array<std::uint8_t>({
        0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7c, 0x24, 0x18
    })) && matches(0xb783c9, std::to_array<std::uint8_t>({
        0x80, 0x79, 0x28, 0x00, 0x0f, 0x84, 0xe4, 0x02, 0x00, 0x00, 0x80, 0x79, 0x2b, 0x00, 0x0f, 0x85,
        0xda, 0x02, 0x00, 0x00, 0x48, 0x8b, 0x49, 0x20, 0x48, 0x8d, 0x55, 0xc0, 0x48, 0x8b, 0x09, 0xe8,
        0x13, 0x3a, 0x7a, 0x01
    })) && matches(0x231be20, std::to_array<std::uint8_t>({
        0x66, 0x3b, 0x44, 0x24, 0x70, 0x74, 0x34, 0x48, 0x8d, 0x4c, 0x24, 0x70, 0xe8, 0x9f, 0xf7, 0x25,
        0xfe, 0x80, 0x78, 0x6a, 0x00, 0x74, 0x24, 0x48, 0x8d, 0x4c, 0x24, 0x70, 0xe8, 0x8f, 0xf7, 0x25,
        0xfe, 0xc5, 0xfc, 0x10, 0x40, 0x48, 0xc5, 0xfc, 0x11, 0x07, 0x48
    })) && matches(0x57b5d4, std::to_array<std::uint8_t>({
        0x44, 0x0f, 0xb7, 0x01, 0x48, 0x8b, 0x0d, 0x51, 0x59, 0xcd, 0x06, 0x44, 0x3b, 0x41, 0x28, 0x72,
        0x0c, 0x48, 0x8b, 0x05, 0x04, 0xd5, 0xc5, 0x06, 0x48, 0x83, 0xc4, 0x28, 0xc3, 0x48, 0x8b, 0x41,
        0x20, 0x4b, 0x8d, 0x14, 0x40, 0x48, 0x83, 0x7c, 0xd0, 0x08, 0x00, 0x48, 0x89, 0x5c, 0x24, 0x20
    }));
}

bool matches_steam_27031466_registered_clock(std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    const FieldRangeReader copy{read, context};
    const auto matches = [&](std::uint32_t rva, const auto& expected) noexcept {
        std::remove_cvref_t<decltype(expected)> actual{};
        return copy.copy(image, rva, actual) && actual == expected;
    };
    std::uint64_t index_getter = 0;
    return copy.copy(image, steam_27031466_field_route.field_vtable + 0x60, index_getter)
        && index_getter == image + 0xb292b0
        && matches(0xb292b0, std::to_array<std::uint8_t>({
            0x0f, 0xb7, 0x81, 0x92, 0x02, 0x00, 0x00, 0x66, 0x89, 0x02, 0x48, 0x8b, 0xc2, 0xc3
        })) && matches(0x8beb10, std::to_array<std::uint8_t>({
            0xc6, 0x87, 0x4c, 0x02, 0x00, 0x00, 0x18
        }))
        && matches(0xa9fdb0, std::to_array<std::uint8_t>({
            0x48, 0x8b, 0xc4, 0xc5, 0xfa, 0x11, 0x50, 0x18, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8d, 0x68, 0xa1, 0x48, 0x81, 0xec, 0xc0, 0x00, 0x00, 0x00
        })) && matches(0xc6aeef, std::to_array<std::uint8_t>({
            0xc5, 0xfa, 0x10, 0x50, 0x74, 0xc5, 0xfa, 0x10, 0x48, 0x6c, 0x49, 0x8b, 0x4d, 0x28, 0xe8, 0xae, 0x4e, 0xe3, 0xff
        })) && matches(0xa9fe54, std::to_array<std::uint8_t>({
            0x48, 0x8b, 0x8f, 0xa0, 0x11, 0x00, 0x00, 0xe8, 0xf0, 0x22, 0x12, 0x00
        })) && matches(0xbc2179, std::to_array<std::uint8_t>({
            0x80, 0x79, 0x28, 0x00, 0x0f, 0x84, 0xe4, 0x02, 0x00, 0x00, 0x80, 0x79, 0x2b, 0x00, 0x0f, 0x85, 0xda, 0x02, 0x00, 0x00, 0x48, 0x8b, 0x49, 0x20, 0x48, 0x8d, 0x55, 0xc0, 0x48, 0x8b, 0x09, 0xe8, 0x03, 0x99, 0x82, 0x01
        })) && matches(0x23ebab8, std::to_array<std::uint8_t>({
            0xff, 0x50, 0x60, 0x0f, 0xb7, 0x54, 0x24, 0x70, 0x81, 0xfa, 0xff, 0xff, 0x00, 0x00, 0x74, 0x59, 0x48, 0x8b, 0x0d, 0x29, 0xa9, 0x00, 0x05, 0xe8, 0x8c, 0x5e, 0x1c, 0xfe, 0x48, 0x8b, 0x0d, 0xe5, 0x21, 0xf9, 0x04, 0x48, 0x85, 0xc0, 0x48, 0x0f, 0x45, 0xc8, 0x80, 0x79, 0x72, 0x00, 0x74, 0x39, 0x0f, 0xb7, 0x54, 0x24, 0x70, 0x48, 0x8b, 0x0d, 0x04, 0xa9, 0x00, 0x05, 0xe8, 0x67, 0x5e, 0x1c, 0xfe, 0x48, 0x8b, 0x0d, 0xc0, 0x21, 0xf9, 0x04, 0x48, 0x85, 0xc0, 0x48, 0x0f, 0x45, 0xc8, 0x48, 0x8b, 0xc7, 0xc5, 0xfc, 0x10, 0x41, 0x50, 0xc5, 0xfc, 0x11, 0x07
        })) && matches(0x5b1979, std::to_array<std::uint8_t>({
            0x3b, 0x51, 0x20, 0x0f, 0x83, 0x0e, 0x01, 0x00, 0x00, 0x48, 0x8b, 0x49, 0x08, 0xe8, 0x55, 0xf2, 0x37, 0x02, 0x84, 0xc0, 0x0f, 0x84, 0xfd, 0x00, 0x00, 0x00, 0x48, 0x8d, 0x3c, 0x6d, 0x00, 0x00, 0x00, 0x00, 0x48, 0x03, 0xfd, 0x48, 0xc1, 0xe7, 0x04, 0x48, 0x03, 0x7e, 0x18
        })) && matches(0x5b1a39, std::to_array<std::uint8_t>({
            0xe8, 0xb2, 0x3a, 0x11, 0x01, 0x48, 0x05, 0x30, 0x75, 0x00, 0x00, 0x48, 0x89, 0x47, 0x28, 0x48, 0x8b, 0x7f, 0x20
        })) && matches(0x2930bed, std::to_array<std::uint8_t>({
            0x80, 0x79, 0x19, 0x00, 0x75, 0x42
        }))
        && matches(0x2930c21, std::to_array<std::uint8_t>({
            0x8b, 0x03, 0x39, 0x47, 0x1c, 0x74, 0x0d, 0x32, 0xc0
        })) && matches(0x8be25a, std::to_array<std::uint8_t>({0x44,0xf,0xb6,0xb7,0x4c,0x2,0x0,0x0,0x44,0x88,0xb5,0xe0,0x0,0x0,0x0,0x41,0x8d,0x46,0xff,0x3c,0x17,0xf,0x87,0x3f,0x4,0x0,0x0,0x41,0x8d,0x46,0xff,0x83,0xf8,0x17,0xf,0x87,0x70,0x9,0x0,0x0})) && matches(0x8bec70, std::to_array<std::uint8_t>({0x1c,0xeb,0x8b,0x0})) && matches(0x8beb4e, std::to_array<std::uint8_t>({0x41,0xf,0xb6,0x9d,0xc3,0x0,0x0,0x0,0x48,0x8b,0x4d,0xf0,0x48,0x8b,0x1,0xb2,0x1,0xff,0x50,0x20,0x84,0xdb,0xf,0x84,0x88,0x0,0x0,0x0})) && matches(0x8beb6a, std::to_array<std::uint8_t>({0xc6,0x85,0xe0,0x0,0x0,0x0,0x1,0x48,0x8d,0x4d,0x68,0xff,0x15,0x65,0x69,0xee,0x4,0xc6,0x87,0x4c,0x2,0x0,0x0,0x19})) && matches(0x8bebf2, std::to_array<std::uint8_t>({0x48,0x8b,0xcf,0xe8,0x66,0x5b,0x0,0x0,0x44,0x3a,0xb7,0x4c,0x2,0x0,0x0,0xf,0x84,0xad,0xfa,0xff,0xff,0xbe,0x1,0x0,0x0,0x0,0xe9,0x34,0xf6,0xff,0xff}));
}

std::optional<RegisteredClockRecord> copy_steam_27031466_registered_clock(
    std::uint64_t image, std::uint16_t field_index, std::uint32_t frame_thread,
    NativeRangeReader read, void* context, NativeFieldClockGate* gate, NativeFieldClockDetail* detail) noexcept
{
    using Gate = NativeFieldClockGate;
    clock_gate(gate, Gate::input);
    if (field_index == unselected_index || !frame_thread) return std::nullopt;
    const FieldRangeReader copy{read, context};
    clock_gate(gate, Gate::registry);
    const auto slot = copy_steam_27031466_clock_slot(image, field_index, frame_thread, copy, detail);
    if (!slot) return std::nullopt;
    // Copy the time and its registration byte together. Never call the lazy
    // native lookup, even if a published slot has yet to receive an entry.
    std::array<std::uint8_t, 0x23> record{}, confirmed{};
    clock_gate(gate, Gate::time_record);
    if (!copy.copy(slot->entry, 0x50, record)) return std::nullopt;
    if (detail) { detail->registered = record.back(); detail->read_mask |= 1u << 10; }
    clock_gate(gate, Gate::registered);
    if (!record.back()) return std::nullopt;
    clock_gate(gate, Gate::time_confirmation);
    if (!copy.copy(slot->entry, 0x50, confirmed) || record != confirmed) return std::nullopt;
    if (detail) detail->read_mask |= 1u << 11;
    clock_gate(gate, Gate::slot_confirmation);
    if (slot != copy_steam_27031466_clock_slot(image, field_index, frame_thread, copy, detail)) return std::nullopt;
    if (detail) detail->read_mask |= 1u << 12;
    clock_gate(gate, Gate::time_decode);
    const auto time = decode_native_field_time(std::span(record).first<native_field_time_bytes>());
    if (!time) return std::nullopt;
    if (detail) {
        detail->day = time->day; detail->millisecond_of_day = time->millisecond_of_day;
        detail->read_mask |= 1u << 13;
    }
    clock_gate(gate, Gate::ready);
    return RegisteredClockRecord{slot->entry, *time};
}

std::optional<RegisteredFieldDay> copy_steam_27031466_registered_field_day(
    std::uint64_t image, std::uint64_t frame_owner, std::uint32_t frame_thread,
    NativeRangeReader read, void* context, NativeFieldClockGate* gate, NativeFieldClockDetail* detail) noexcept
{
    using Gate = NativeFieldClockGate;
    const FieldRangeReader copy{read, context};
    if (detail) { *detail = {}; detail->route.frame_owner = frame_owner; }
    clock_gate(gate, Gate::owner_route);
    const auto field = copy_field_route(image, frame_owner, copy, steam_27031466_field_route);
    if (!field) return std::nullopt;
    if (detail) {
        detail->route = field->route; detail->phase = field->phase;
        detail->previous_index = field->previous_index; detail->index = field->index; detail->read_mask |= 1;
    }
    clock_gate(gate, Gate::terminal_phase);
    if (field->phase != steam_27031466_terminal_phase) return std::nullopt;
    clock_gate(gate, Gate::field_index);
    if (field->index == unselected_index) return std::nullopt;
    clock_gate(gate, Gate::active_producer);
    if (!active_clock_producer(field->route.producer, copy, detail)) return std::nullopt;
    const auto registered = copy_steam_27031466_registered_clock(image, field->index, frame_thread, read, context, gate, detail);
    if (!registered) return std::nullopt;
    clock_gate(gate, Gate::owner_confirmation);
    if (copy_field_route(image, frame_owner, copy, steam_27031466_field_route) != field) return std::nullopt;
    if (detail) detail->read_mask |= 1u << 14;
    clock_gate(gate, Gate::producer_confirmation);
    if (!active_clock_producer(field->route.producer, copy, detail)) return std::nullopt;
    if (detail) detail->read_mask |= 1u << 15;
    clock_gate(gate, Gate::ready);
    return RegisteredFieldDay{field->route, registered->registration, field->index,
        registered->time.day, registered->time.millisecond_of_day};
}

std::optional<ActiveClientField> copy_steam_27031466_active_field(
    std::uint64_t image, std::uint64_t frame_owner, NativeRangeReader read, void* context) noexcept
{
    const FieldRangeReader copy{read, context};
    const auto field = copy_field_route(image, frame_owner, copy, steam_27031466_field_route);
    if (!field || field->phase != steam_27031466_terminal_phase || field->index == unselected_index
        || !active_clock_producer(field->route.producer, copy)
        || field != copy_field_route(image, frame_owner, copy, steam_27031466_field_route)
        || !active_clock_producer(field->route.producer, copy)) return {};
    return ActiveClientField{field->route, field->index};
}

bool is_current_steam_27031466_field(
    std::uint64_t image, const RegisteredFieldDay& day, std::uint32_t frame_thread,
    NativeRangeReader read, void* context) noexcept
{
    if (!day.day || day.field_index == unselected_index || !frame_thread) return false;
    const FieldRangeReader copy{read, context};
    const auto field = copy_field_route(image, day.route.frame_owner, copy, steam_27031466_field_route);
    if (!field || field->route != day.route || field->index != day.field_index || field->phase != steam_27031466_terminal_phase
        || !active_clock_producer(day.route.producer, copy)) return false;
    const auto slot = copy_steam_27031466_clock_slot(image, day.field_index, frame_thread, copy);
    std::uint8_t registered = 0;
    std::uint32_t current_day = 0;
    return slot && slot->entry == day.registration && copy.copy(slot->entry, 0x72, registered) && registered
        && copy.copy(slot->entry, 0x50, current_day) && current_day == day.day;
}

std::optional<RegisteredFieldDay> copy_steam_26776744_registered_field_day(
    std::uint64_t image, std::uint64_t frame_owner, NativeRangeReader read, void* context) noexcept
{
    constexpr auto build = NativeFieldClockBuild::steam_26776744;
    const FieldRangeReader copy{read, context};
    const auto field = copy_field_route(image, frame_owner, copy, build);
    if (!field || field->phase != terminal_phase || field->index == unselected_index
        || !active_clock_producer(field->route.producer, copy)) {
        return std::nullopt;
    }
    const auto entry = registered_field_entry(image, field->index, copy);
    // A single copy spans the native 32-byte record and the registration flag.
    std::array<std::uint8_t, 0x23> record{}, confirmed{};
    if (!copy.copy(entry, 0x48, record) || !record.back()
        || registered_field_entry(image, field->index, copy) != entry || !copy.copy(entry, 0x48, confirmed)
        || record != confirmed
        || copy_field_route(image, frame_owner, copy, build) != field
        || !active_clock_producer(field->route.producer, copy)) {
        return std::nullopt;
    }
    const auto reading = decode_native_field_time(std::span(record).first<native_field_time_bytes>());
    return reading ? std::optional(RegisteredFieldDay{field->route, entry, field->index,
        reading->day, reading->millisecond_of_day}) : std::nullopt;
}

bool is_current_steam_26776744_field(
    std::uint64_t image, const RegisteredFieldDay& day, NativeRangeReader read, void* context) noexcept
{
    const FieldRangeReader copy{read, context};
    const auto field = copy_field_route(image, day.route.frame_owner, copy, NativeFieldClockBuild::steam_26776744);
    std::uint8_t registered = 0;
    std::uint32_t current_day = 0;
    return day.day != 0 && day.field_index != unselected_index && field && field->phase == terminal_phase
        && field->route == day.route && field->index == day.field_index
        && registered_field_entry(image, day.field_index, copy) == day.registration
        && copy.copy(day.registration, 0x6a, registered) && registered != 0
        && copy.copy(day.registration, 0x48, current_day) && current_day == day.day
        && active_clock_producer(day.route.producer, copy);
}

bool is_qualified_native_field(const NativeFieldCapture& capture) noexcept
{
    const auto& before = capture.before;
    const auto& after = capture.after;
    return before.transition_phase == terminal_phase && after.transition_phase == terminal_phase
        && before.identity.generation != 0 && before.identity.index != unselected_index
        && before.identity == after.identity && capture.normal_completion == before.identity;
}

std::optional<FieldClockInstant> FieldClockInstant::capture(const NativeFieldCapture& field) noexcept
{
    if (!is_qualified_native_field(field)) return {};
    const auto reading = decode_native_field_time(field.registered_time);
    if (!reading) return {};
    return FieldClockInstant(field.before.identity, *reading);
}

std::optional<FieldClockInstant> FieldClockInstant::from_registered(
    const RegisteredFieldDay& field, std::uint64_t generation) noexcept
{
    if (!generation || !field.registration || field.field_index == unselected_index || !field.day
        || field.millisecond_of_day >= 86400000 || !field.route.frame_owner || !field.route.controller
        || !field.route.producer || !field.route.wrapper || !field.route.field) return {};
    return FieldClockInstant({generation, field.field_index}, {field.day, field.millisecond_of_day});
}

std::optional<ClientFieldSelection> ClientFieldCollector::observe_selection(
    std::uint32_t write_rva, std::uint64_t owner, std::uint16_t index) noexcept
{
    if (write_rva != native_field_clock_sites(build_).selection_store) {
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
    if (write_rva == native_field_clock_sites(build_).clear_store) {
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
    const auto sites = native_field_clock_sites(build_);
    if (write_rva == sites.alternate_store
        || (write_rva == sites.completion_store && (complete_ || before != 0x17 || after != terminal_phase))) {
        retire(selection);
        return false;
    }
    if (write_rva != sites.completion_store) {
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
    if (clock && clock->selection == before.selection && clock->write_rva == native_field_clock_sites(build_).clock_store
        && decode_native_field_time(clock->record)) {
        result.registered_time = clock->record;
    }
    return result;
}

ClientFieldFrame::ClientFieldFrame(ClientFieldOwnerRoute route, std::uint16_t previous_index,
                                   std::uint16_t index, std::uint8_t phase, NativeFieldClockBuild build) noexcept
    : route_(route), previous_index_(previous_index), index_(index), phase_(phase), build_(build)
{
}

std::optional<ClientFieldFrame> ClientFieldFrame::admit(
    const NativeClientFieldCopy& copy, NativeFieldClockBuild build) noexcept
{
    using native_bytes::present;
    using native_bytes::value_at;
    const auto& layout = clock_layout(build);
    if (!present(copy.frame_owner, std::size_t{layout.owner_wrapper} + sizeof(std::uint64_t))
        || !present(copy.controller, std::size_t{layout.controller_phase} + 1)
        || !present(copy.time_producer, 0x28) || !present(copy.wrapper, 8) || !present(copy.field, 0x2bc)) {
        return std::nullopt;
    }
    const auto owner = copy.frame_owner.bytes;
    const auto controller = copy.controller.bytes;
    const auto producer = copy.time_producer.bytes;
    const auto field = copy.field.bytes;
    const FieldRouteSample sample{
        {copy.frame_owner.address, value_at<std::uint64_t>(owner, 0x11c0), value_at<std::uint64_t>(owner, 0x11a0),
         value_at<std::uint64_t>(owner, layout.owner_wrapper), value_at<std::uint64_t>(copy.wrapper.bytes, 0)},
        value_at<std::uint64_t>(controller, layout.controller_wrapper), value_at<std::uint64_t>(producer, 0x18),
        value_at<std::uint64_t>(producer, 0x20), value_at<std::uint64_t>(field, 0),
        value_at<std::uint16_t>(field, 0x2b8), value_at<std::uint16_t>(field, 0x2ba), controller[layout.controller_phase]
    };
    const ClientFieldOwnerRoute expected{copy.frame_owner.address, copy.controller.address, copy.time_producer.address,
                                         copy.wrapper.address, copy.field.address};
    if (sample.route != expected || !sample.matches(copy.image_base, layout.field_vtable)) {
        return std::nullopt;
    }
    return ClientFieldFrame(sample.route, sample.previous_index, sample.index, sample.phase, build);
}

std::optional<ClientFieldFrame> ClientFieldFrame::copy_from_call(
    std::uint64_t image_base, const NativeClientFrameCall& call, NativeRangeReader read, void* context,
    NativeFieldClockBuild build) noexcept
{
    const auto sites = native_field_clock_sites(build);
    if (image_base != pinned_image_base || call.receiver == 0
        || (call.call_rva != sites.transition_call && call.call_rva != sites.owner_update_call)) {
        return std::nullopt;
    }
    const FieldRangeReader reader{read, context};
    const auto before = copy_field_route(image_base, call, reader, build);
    if (!before || copy_field_route(image_base, call, reader, build) != before) {
        return std::nullopt;
    }
    return ClientFieldFrame(before->route, before->previous_index, before->index, before->phase, build);
}

std::optional<RoutedClientFieldSelection> ClientFieldFrame::select(ClientFieldCollector& collector,
                                                                  const NativeFieldSite& site) const noexcept
{
    if (collector.build() != build_ || site.receiver != route_.field || site.return_rva != clock_layout(build_).select.call_return) {
        return std::nullopt;
    }
    const auto selected = collector.observe_selection(site.write_rva, route_.field, index_);
    return selected ? std::optional{RoutedClientFieldSelection{*selected, route_}} : std::nullopt;
}

void ClientFieldFrame::clear(ClientFieldCollector& collector, const NativeFieldSite& site,
                             const RoutedClientFieldSelection& selected) const noexcept
{
    if (collector.build() == build_ && site.receiver == route_.field && site.return_rva == clock_layout(build_).clear.call_return
        && selected.route == route_
        && selected.selection.owner == route_.field && index_ == unselected_index
        && previous_index_ == selected.selection.identity.index) {
        collector.observe_clear(site.write_rva, selected.selection);
    }
}

bool ClientFieldFrame::complete(ClientFieldCollector& collector, const NativeFieldSite& site,
                                const RoutedClientFieldSelection& selected, std::uint8_t previous_phase) const noexcept
{
    const auto sites = native_field_clock_sites(build_);
    if (collector.build() != build_ || site.receiver != route_.controller || !phase(selected)
        || (site.write_rva == sites.completion_store && site.return_rva != sites.transition_return())) {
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
    const auto& layout = clock_layout(build_);
    const NativeFieldSite site{store.write_rva, layout.producer_time_return, store.field};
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
        || !reader.copy(store.stack, 0x68, return_address) || return_address != image_base + layout.producer_time_return
        || !reader.copy(store.stack, 0x70, index) || index != selected.selection.identity.index
        || !reader.copy(store.producer_frame, 8, return_address) || return_address != image_base + layout.owner_producer_return
        || !reader.copy(store.producer_frame, 0x20, owner) || owner != route_.frame_owner
        || !reader.copy(store.producer_frame, 0xf8, return_address)
        || return_address != image_base + native_field_clock_sites(build_).owner_update_return()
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
    if (site.write_rva != native_field_clock_sites(build_).clock_store || site.return_rva != clock_layout(build_).producer_time_return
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
    const NativeFieldStoreRegisters& store, NativeRangeReader read, void* context, NativeFieldClockBuild build) noexcept
{
    const auto sites = native_field_clock_sites(build);
    const auto& layout = clock_layout(build);
    if (image_base != pinned_image_base || transition.call_rva != sites.transition_call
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
    NativeFieldSite site{store.write_rva, sites.transition_return(), store.r13};
    std::uint32_t next_rva = sites.completion_continuation;
    std::uint16_t selected_index = 0;
    const bool selecting = store.write_rva == sites.selection_store;
    const bool clearing = store.write_rva == sites.clear_store;
    if (selecting || clearing) {
        const auto& witness = selecting ? layout.select : layout.clear;
        transition_offset = witness.transition_offset;
        next_rva = selecting ? sites.selection_next() : sites.clear_next();
        site = {store.write_rva, witness.call_return, selecting ? store.r14 : store.rbp};
        if (!has_return(witness.field_return, witness.call_return)
            || !has_return(witness.helper_return, witness.transition_helper_return)
            || !saved_controller(witness.saved_controller) || !saved_controller(witness.helper_controller)) {
            return std::nullopt;
        }
        if (selecting && (store.rbp != store.stack + 0x100
            || !reader.copy(store.rbp, layout.selection_index, selected_index)
            || selected_index == unselected_index || selected_index != static_cast<std::uint16_t>(store.rdi))) {
            return std::nullopt;
        }
    } else if (store.write_rva != sites.completion_store || store.r13 != transition.receiver) {
        return std::nullopt;
    }

    std::uint64_t frame_context = 0;
    if (caller_depth != transition_offset + layout.transition_return + 8
        || !has_return(transition_offset + layout.transition_return, sites.transition_return())
        || !reader.copy(store.stack, transition_offset + layout.transition_saved_context, frame_context)
        || frame_context != transition.frame_context) {
        return std::nullopt;
    }
    const auto before = ClientFieldFrame::copy_from_call(image_base, transition, read, context, build);
    if (!before) {
        return std::nullopt;
    }
    auto expected = *before;
    if (!selecting && !clearing) {
        if (before->phase_ != 0x17) {
            return std::nullopt;
        }
        expected.phase_ = terminal_phase;
    } else {
        if (site.receiver != before->route_.field) {
            return std::nullopt;
        }
        if (clearing) {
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
    return TransitionStoreObservation{image_base, transition, site, store.stack, next_rva,
                                      *before, expected};
}

std::optional<ClientFieldFrame> TransitionStoreObservation::finish(
    std::uint32_t next_rva, std::uint64_t stack, NativeRangeReader read, void* context) const noexcept
{
    if (next_rva != next_rva_ || stack != stack_) {
        return std::nullopt;
    }
    const auto after = ClientFieldFrame::copy_from_call(image_base_, transition_, read, context, before_.build());
    return after && *after == expected_ ? after : std::nullopt;
}

std::optional<NativeFieldSite> copy_alternate_field_store(
    std::uint64_t image_base, const NativeFieldStoreRegisters& store, NativeRangeReader read, void* context,
    NativeFieldClockBuild build) noexcept
{
    const FieldRangeReader reader{read, context};
    std::uint64_t address = 0;
    if (image_base != pinned_image_base || store.write_rva != native_field_clock_sites(build).alternate_store || !store.rdi
        || !reader.copy(store.stack, 0x58, address) || address <= image_base
        || address - image_base > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }
    const auto caller = static_cast<std::uint32_t>(address - image_base);
    const auto& allowed = clock_layout(build).alternate_returns;
    if (std::ranges::find(allowed, caller) == allowed.end()) {
        return std::nullopt;
    }
    return NativeFieldSite{store.write_rva, caller, store.rdi};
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
