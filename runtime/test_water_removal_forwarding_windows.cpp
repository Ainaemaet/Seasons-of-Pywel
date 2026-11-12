#include "image_dispatch_slots_windows.hpp"
#include "native_water_source.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

namespace {

using namespace pywel;

extern "C" {
void fixture_removal(void*, const std::uint64_t*, std::int32_t, std::uint32_t, const void*, std::uint64_t);
extern const std::uint8_t fixture_removal_return;
extern const std::uint8_t fixture_removal_interpreter_return;
extern const std::uint8_t fixture_removal_manager_return;
}

constexpr std::uint64_t image = 0x140000000;
constexpr std::uint64_t owner = 0x910000, tls_vector = 0x920000, tls = 0x930000;
constexpr std::uint64_t context_address = 0x940000, table = 0x950000, page = 0x960000;
constexpr std::uint32_t handle = 0x1200002c;
constexpr std::uint64_t key = (std::uint64_t{1} << 63) | handle;
constexpr ObservedNativeWaterRow expected_row{page + 0x180, handle};

void put(auto& bytes, std::size_t offset, auto value)
{
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

struct Fixture {
    Fixture()
    {
        put(context_slot, 0, context_address);
        put(fallback_slot, 0, address(world_bytes.data()));
        put(context_bytes, 0x60, address(world_bytes.data()));
        put(world_bytes, 0, image + 0x60df460);
        put(world_bytes, 8, std::uint64_t{0x970000});
        put(world_bytes, 0x10, std::uint64_t{2});
        put(world_bytes, 0x18, image + 0x60df198);
        put(world_bytes, 0x20, image + 0x60def90);
        put(world_bytes, 0x40, table);
        put(world_bytes, 0x124, std::uint32_t{44});
        put(page_pointer, 0, page);
        put(body, 0x50, handle);
        body[0x54] = 2;
        put(record, 0, std::uint32_t{0x02000020});
        put(record, 4, std::uint16_t{3});
        put(record, 8, key);
        record[0x10] = 1;
        token = {{{NativeWaterAttachmentRole::cold, image, 0x981000, 3, {{0x982000, 1}, 0x983000, 2, 0x984000}},
                  key, 5}, address(world_bytes.data()), 7};
        world = {7, {image + 0x70dc2f0, context_slot}, {context_address, context_bytes},
                 {image + 0x71ac260, fallback_slot}, {token.world, world_bytes}};
        command = {0x452a11b, address(receiver()), image + 0x453db40, address(tokens()), 1, 1,
                   {address(record.data()), record}};
        membership = {{}, {}, {table + 8, page_pointer}, {expected_row.body, body}};
    }

    static std::uint64_t address(const void* pointer) noexcept
    {
        return reinterpret_cast<std::uintptr_t>(pointer);
    }

    void* receiver() noexcept { return world_bytes.data() + 0x18; }
    const std::uint64_t* tokens() const noexcept { return reinterpret_cast<const std::uint64_t*>(record.data() + 8); }

    void reset() noexcept
    {
        body[0x8c] = 1;
        calls = entries = returns = command_reads = 0;
        wrong_order = false;
        result.reset();
    }

    alignas(8) std::array<std::uint8_t, 0x20> record{};
    std::array<std::uint8_t, 8> context_slot{}, fallback_slot{}, page_pointer{};
    std::array<std::uint8_t, 0x68> context_bytes{};
    std::array<std::uint8_t, 0x128> world_bytes{};
    std::array<std::uint8_t, 0x8d> body{};
    BoundNativeWaterToken token{};
    NativePhysicsWorldCopy world{};
    NativeWaterQueuedRemovalCopy command{};
    NativeWaterMembershipSnapshot membership{};
    NativeWaterRemovalArguments delivered{};
    std::uint64_t return_slot = 0;
    unsigned calls = 0, entries = 0, returns = 0, command_reads = 0;
    bool observe = true, wrong_order = false, skip_return = false, clear_active = true;
    bool short_command = false, change_command = false, inherited_guard = false;
    std::optional<ObservedNativeWaterRow> result;
};

Fixture* fixture = nullptr;

std::size_t read(void* context, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    auto& f = *static_cast<Fixture*>(context);
    if (address == f.command.record.address && bytes.size() == f.record.size()) {
        ++f.command_reads;
        const auto copied = bytes.size() - static_cast<std::size_t>(f.short_command);
        std::memcpy(bytes.data(), f.record.data(), copied);
        return copied;
    }
    const auto stack = f.return_slot;
    const std::array values{
        std::pair{stack, image + 0x452a121},
        std::pair{stack + 0xe0, image + 0x34ed787},
        std::pair{stack + 0x460, image + 0x3cec5a1},
        std::pair{stack + 0x6e0, f.inherited_guard ? std::uint64_t{0x61} : std::uint64_t{0xe5}},
        std::pair{tls_vector, tls},
        std::pair{tls + 0xfa4b0, std::uint64_t{0}},
        std::pair{stack + 0x430, owner},
        std::pair{image + 0x70ddac8, owner},
        std::pair{owner, image + 0x60e16a0},
        std::pair{owner + 0x340, context_address},
        std::pair{image + 0x70dc2f0, context_address},
        std::pair{context_address + 0x60, f.token.world}
    };
    const auto found = std::ranges::find_if(values, [address](const auto& item) { return item.first == address; });
    if (found == values.end() || bytes.size() > sizeof(found->second)) {
        return 0;
    }
    const auto matches_saved = [&](std::uint64_t expected) {
        std::uint64_t actual = 0;
        std::memcpy(&actual, reinterpret_cast<const void*>(address), bytes.size());
        return actual == expected;
    };
    if ((address == stack && !matches_saved(Fixture::address(&fixture_removal_return)))
        || (address == stack + 0xe0 && !matches_saved(Fixture::address(&fixture_removal_interpreter_return)))
        || (address == stack + 0x460 && !matches_saved(Fixture::address(&fixture_removal_manager_return)))
        || (address == stack + 0x6e0 && !matches_saved(0xe5))
        || (address == stack + 0x430 && !matches_saved(owner))) {
        return 0;
    }
    std::memcpy(bytes.data(), &found->second, bytes.size());
    return bytes.size();
}

std::optional<NativeWaterRemovalObservation> copy(
    void* context, NativeWaterRemovalPhase phase, NativeWaterRemovalArguments, NativeWaterQueuedRemovalScope) noexcept
{
    auto& f = *static_cast<Fixture*>(context);
    if (phase == NativeWaterRemovalPhase::entry) {
        ++f.entries;
        f.wrong_order = f.calls != 0;
    } else {
        ++f.returns;
        f.wrong_order |= f.calls != 1;
        if (f.skip_return) {
            return std::nullopt;
        }
    }
    return NativeWaterRemovalObservation{f.token, f.world, f.command, f.membership};
}

void native_removal(void* receiver, const std::uint64_t* tokens, std::int32_t count, std::uint32_t lane)
{
    ++fixture->calls;
    fixture->delivered = {receiver, tokens, count, lane};
    if (fixture->change_command) {
        put(fixture->record, 8, key + 1);
    }
    if (fixture->clear_active && receiver == fixture->receiver() && tokens == fixture->tokens() && count == 1
        && lane == 1) {
        fixture->body[0x8c] = 0;
    }
}

void forwarding_removal(void* receiver, const std::uint64_t* tokens, std::int32_t count, std::uint32_t lane)
{
    auto& f = *fixture;
    f.return_slot = Fixture::address(_AddressOfReturnAddress());
    f.result = forward_native_water_removal(native_removal, {receiver, tokens, count, lane},
                                            {f.return_slot, tls_vector}, f.observe ? copy : nullptr, read, &f);
}

struct DispatchTable {
    std::array<NativeWaterRemovalMethod*, 16> preceding;
    NativeWaterRemovalMethod* remove;
};

static_assert(offsetof(DispatchTable, remove) == 0x80);
#pragma section(".pyrem", read)
__declspec(allocate(".pyrem")) alignas(4096) constinit DispatchTable dispatch{{}, native_removal};

NativeWaterRemovalMethod* load_slot() noexcept
{
    return *reinterpret_cast<NativeWaterRemovalMethod* volatile*>(&dispatch.remove);
}

bool verify()
{
    Fixture f;
    fixture = &f;
    const std::array slots{WindowsImageDispatchEntry{Fixture::address(&dispatch.remove),
                                                     reinterpret_cast<void*>(native_removal),
                                                     reinterpret_cast<void*>(forwarding_removal)}};
    const auto exe = Fixture::address(GetModuleHandleW(nullptr));
    WindowsImageDispatchSlots slot(exe, slots);
    if (!slot.install() || load_slot() != forwarding_removal) {
        return false;
    }
    const auto invoke = [&](std::int32_t count, std::uint32_t lane) {
        f.reset();
        fixture_removal(f.receiver(), f.tokens(), count, lane, &dispatch, owner);
        return f.calls == 1 && !f.wrong_order && f.delivered.receiver == f.receiver()
            && f.delivered.tokens == f.tokens() && f.delivered.count == count && f.delivered.lane == lane;
    };

    if (!invoke(1, 1) || f.command_reads != 2 || f.entries != 1 || f.returns != 1 || f.result != expected_row
        || !invoke(-17, 0xf1234567u) || f.command_reads || f.entries || f.returns || f.result) {
        return false;
    }
    f.inherited_guard = true;
    if (!invoke(1, 1) || f.command_reads || f.entries || f.returns || f.result) {
        return false;
    }
    f.inherited_guard = false;
    f.short_command = true;
    if (!invoke(1, 1) || f.command_reads != 1 || f.entries || f.returns || f.result) {
        return false;
    }
    f.short_command = false;
    f.change_command = true;
    if (!invoke(1, 1) || f.command_reads != 2 || f.entries != 1 || f.returns || f.result) {
        return false;
    }
    f.change_command = false;
    put(f.record, 8, key);
    f.command.token_argument += 8;
    if (!invoke(1, 1) || f.entries != 1 || f.returns || f.result) {
        return false;
    }
    f.command.token_argument -= 8;
    f.skip_return = true;
    if (!invoke(1, 1) || f.entries != 1 || f.returns != 1 || f.result) {
        return false;
    }
    f.skip_return = false;
    f.clear_active = false;
    if (!invoke(1, 1) || f.entries != 1 || f.returns != 1 || f.result) {
        return false;
    }
    f.clear_active = true;

    const auto cached = load_slot();
    f.reset();
    cached(f.receiver(), f.tokens(), 1, 1);
    if (f.calls != 1 || f.command_reads || f.entries || f.returns || f.result || !slot.restore() || slot.needs_restore()
        || load_slot() != native_removal) {
        return false;
    }
    f.observe = false;
    f.reset();
    cached(f.receiver(), f.tokens(), 1, 1);
    return f.calls == 1 && f.entries == 0 && f.returns == 0 && !f.result
        && invoke(1, 1) && f.entries == 0 && f.returns == 0 && !f.result;
}

}  // namespace

int main()
{
    if (!verify()) {
        std::fputs("Queued water removal forwarding fixture failed.\n", stderr);
        return 1;
    }
    std::puts("Verified the Windows removal slot ABI, original call, before-and-after row replay, and restoration.");
}
