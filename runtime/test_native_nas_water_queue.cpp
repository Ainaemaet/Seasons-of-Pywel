#include "native_nas_water_queue.hpp"
#include "nas_river_cover.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <vector>

namespace {

using namespace pywel;
using namespace pywel::water_pami;

constexpr std::uint64_t image = 0x140000000;
constexpr std::uint64_t physics = 0x200000;
constexpr std::uint64_t queue = 0x300000;
constexpr std::uint64_t physics_context = 0x400000;
constexpr std::uint64_t world = 0x500000;
constexpr std::uint64_t tls = 0x600000;
constexpr std::uint32_t thread = 17;
constexpr std::uintptr_t reference_type = image + 0x6015150;
constexpr NativeNasWaterOwner first{0x700000, thread, {physics, queue, world}};
constexpr NativeNasWaterOwner next{0x700000, thread, {physics, queue, world + 0x1000}};
constexpr Family liquid{"pywel/water/v1/0123456789abcdef/surface.pami",
                        "pywel/water/v1/0123456789abcdef/river.pam", 0};
constexpr Family solid{"pywel/water/v1/1123456789abcdef/surface.pami",
                       "pywel/water/v1/1123456789abcdef/river.pam", 3};
constexpr Family thick{"pywel/water/v1/2123456789abcdef/surface.pami",
                       "pywel/water/v1/2123456789abcdef/river.pam", 2};

constexpr Family thin{"pywel/water/v1/3123456789abcdef/surface.pami",
                      "pywel/water/v1/3123456789abcdef/river.pam", 1};

void need(bool value, const char* label)
{
    if (!value) {
        std::fprintf(stderr, "Failed: %s\n", label);
        std::exit(1);
    }
}

struct Memory {
    std::map<std::uint64_t, std::vector<std::uint8_t>> fields;

    template<class T>
    void put(std::uint64_t at, T value)
    {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&value);
        fields[at].assign(bytes, bytes + sizeof(value));
    }

    static std::size_t read(void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept
    {
        const auto& fields = static_cast<Memory*>(context)->fields;
        const auto found = fields.find(at);
        if (found == fields.end() || found->second.size() != out.size()) {
            return 0;
        }
        std::ranges::copy(found->second, out.begin());
        return out.size();
    }
};

void verify_lineage(const NativeNasWaterLayout& layout)
{
    NativeNasWaterDonors startup;
    startup.close();
    need(!startup.enter_drain(thread, first.lineage), "an empty startup drain has nothing to release");
    need(startup.observe_queue(first).has_value(), "a drain before any owned World must allow the first owner");
    startup.close();
    need(!startup.observe_queue(first), "an unqualified drain with a retained owner must close admission");
    Memory memory;
    memory.put(image + layout.main_thread_global, thread);
    memory.put(tls + layout.tls_initialized, std::uint32_t{1});
    memory.put(tls + layout.tls_context + 0xd4, std::uint32_t{0});
    memory.put(image + layout.owner_global, physics);
    memory.put(physics, image + layout.owner_table);
    memory.put(physics + 0x10750, queue);
    memory.put(image + layout.context_global, physics_context);
    memory.put(physics_context + 0x60, world);
    memory.put(image + layout.fallback_global, world);
    memory.put(world, image + layout.world_table);
    memory.put(world + 0x18, image + layout.interface_table);
    auto inspect = [&](auto id) { return inspect_nas_water_lineage(image, id, tls, Memory::read, &memory, layout); };
    need(inspect(thread) == first.lineage, "typed default world");
    need(inspect_nas_water_observer_lineage(image, tls, Memory::read, &memory, layout) == first.lineage,
         "native observer can qualify the same World without main-thread mutation rights");
    need(!inspect(thread + 1), "game main thread required");
    need(inspect_nas_water_default_lineage(image, Memory::read, &memory, layout) == first.lineage,
         "typed default world is independently observable by the Scene initializer");
    struct LateReplacement {
        Memory& memory;
        std::uint64_t site, next;
    };
    const auto swap_during_type_read = [](void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept {
        auto& swap = *static_cast<LateReplacement*>(context);
        const auto copied = Memory::read(&swap.memory, at, out);
        if (copied && at == world + 0x18) {
            auto& slot = swap.memory.fields.at(swap.site);
            std::memcpy(slot.data(), &swap.next, slot.size());
        }
        return copied;
    };
    for (const auto& [site, previous] : std::array{
             std::pair{image + layout.owner_global, physics}, std::pair{physics + 0x10750, queue},
             std::pair{image + layout.context_global, physics_context}, std::pair{physics_context + 0x60, world},
             std::pair{image + layout.fallback_global, world}}) {
        LateReplacement swap{memory, site, previous + 0x1000};
        need(!inspect_nas_water_observer_lineage(image, tls, swap_during_type_read, &swap, layout),
             "reject World lineage retired during the native interface read");
        memory.put(site, previous);
        need(inspect(thread) == first.lineage, "restoring an unchanged typed World admits it");
    }
    const auto selection = tls + layout.tls_context + 0x98;
    const auto scope_depth = tls + layout.tls_context + 0xd4;
    memory.put(scope_depth, std::uint32_t{1});
    memory.put(selection, world + 0x1000);
    LateReplacement switched_to_default{memory, selection, world};
    need(!inspect_nas_water_observer_lineage(image, tls, swap_during_type_read, &switched_to_default, layout),
         "a different initial thread selection cannot borrow the newly observed default World");
    need(inspect(thread) == first.lineage, "stable selected World admitted on next read");
    LateReplacement switched_to_foreign{memory, selection, world + 0x1000};
    need(!inspect_nas_water_observer_lineage(image, tls, swap_during_type_read, &switched_to_foreign, layout),
         "a selected World must remain current throughout the observation");
    memory.put(scope_depth, std::uint32_t{0});
    LateReplacement entered_scope{memory, scope_depth, 1};
    need(!inspect_nas_water_observer_lineage(image, tls, swap_during_type_read, &entered_scope, layout),
         "entering another thread scope invalidates a default World observation");
    memory.put(scope_depth, std::uint32_t{0});
    const auto& other = layout.owner_global == nas_water_retained_layout.owner_global
        ? nas_water_26776744_layout : nas_water_retained_layout;
    need(!inspect_nas_water_lineage(image, thread, tls, Memory::read, &memory, other),
         "a different executable layout cannot qualify these roots");
    memory.put(image + layout.fallback_global, world + 8);
    need(!inspect(thread), "published fallback and context World must agree");
    memory.put(image + layout.fallback_global, world);
    memory.put(physics + 0x10750, std::uint64_t{0});
    need(!inspect(thread), "an uninitialized physics queue cannot admit changes");
    memory.put(physics + 0x10750, queue);
    memory.put(tls + layout.tls_initialized, std::uint32_t{0});
    need(!inspect(thread), "uninitialized TLS cannot select a World");
    memory.put(tls + layout.tls_initialized, std::uint32_t{1});
    memory.put(tls + layout.tls_context + 0xd4, std::uint32_t{1});
    memory.put(tls + layout.tls_context + 0x98, world + 8);
    need(!inspect(thread), "different TLS world refused");
    need(!inspect_nas_water_observer_lineage(image, tls, Memory::read, &memory, layout),
         "native observer refuses a worker with a different selected World");
    memory.put(tls + layout.tls_context + 0x98, world);
    need(inspect(thread) == first.lineage, "matching TLS world");
    memory.fields.erase(world + 0x18);
    need(!inspect(thread), "missing typed world interface");
}

struct Fixture {
    NativeNasWaterDonors donors;
    NativeNasWaterOwner current = first;
    std::array<void*, 3> refs{};
    std::array<const char*, 3> paths{};
    std::array<std::uintptr_t, 3> path_slots{};
    unsigned ctors = 0, loads = 0, releases = 0;
    bool allow = true;
    Phase last_phase{};
};

Fixture* fixture = nullptr;

template<class T>
void put(void* object, std::size_t offset, T value)
{
    std::memcpy(static_cast<std::uint8_t*>(object) + offset, &value, sizeof(value));
}

void* construct(void* target)
{
    const auto index = fixture->ctors++ % fixture->refs.size();
    fixture->refs[index] = target;
    put(target, 0, reference_type);
    return target;
}

void* path(void* temporary, const char* text, std::uint8_t mode)
{
    need(!mode, "path constructor mode");
    const auto index = (fixture->ctors - 1) % fixture->paths.size();
    fixture->paths[index] = text;
    fixture->path_slots[index] = reinterpret_cast<std::uintptr_t>(&fixture->paths[index]);
    put(temporary, 0, fixture->path_slots[index]);
    return temporary;
}

void destroy_path(void* temporary)
{
    put(temporary, 0, std::uintptr_t{0});
}

void assign(void* target, const void* temporary)
{
    std::uintptr_t address = 0;
    std::memcpy(&address, temporary, sizeof(address));
    put(target, 0x28, address);
}

void load(void*, void*, std::uint8_t mode)
{
    need(!mode, "ordinary PAMI load");
    ++fixture->loads;
}

std::uintptr_t destroy(void*, std::uint32_t flags)
{
    need(!flags, "nondeleting destruction");
    ++fixture->releases;
    return 0;
}

bool read(void* out, std::uintptr_t from, std::size_t bytes)
{
    auto contains = [&](const void* start, std::size_t size) {
        const auto at = reinterpret_cast<std::uintptr_t>(start);
        return at && from >= at && bytes <= size && from - at <= size - bytes;
    };
    for (std::size_t i = 0; i < fixture->refs.size(); ++i) {
        if (contains(fixture->refs[i], 0x48)
            || contains(&fixture->paths[i], sizeof(fixture->paths[i]))
            || (fixture->paths[i] && contains(fixture->paths[i], std::strlen(fixture->paths[i]) + 1))) {
            std::memcpy(out, reinterpret_cast<const void*>(from), bytes);
            return true;
        }
    }
    return false;
}

bool admit(Action action, const Phase& phase)
{
    fixture->last_phase = phase;
    return fixture->allow && fixture->donors.admits(action, phase, fixture->current);
}

bool published(const Family& family)
{
    constexpr std::array variants{liquid, thin, thick, solid};
    const auto mode = static_cast<std::size_t>(family.mode);
    if (mode >= variants.size()) {
        return false;
    }
    const auto& expected = variants[mode];
    return family.mode == expected.mode && family.role == expected.role
        && std::strcmp(family.parent, expected.parent) == 0 && std::strcmp(family.child, expected.child) == 0;
}

constexpr Api api{construct, path, destroy_path, assign, load, destroy, read, admit, published,
                  reference_type, image + 0x6096520, image + 0x610edb8, image + 0x601c330};

void verify_donors(const Family& ice)
{
    Fixture state;
    fixture = &state;
    auto& donors = state.donors;
    need(!donors.enter_queue(first, next), "matching before and after needed");
    const auto observed = donors.observe_queue(first);
    need(observed && observed->thread == thread && observed->manager == first.manager,
         "publish a generation before forwarding the native queue");
    need(!donors.admits(Action::Construct, *observed, first), "observation grants no PAMI calls");
    donors.prepare(api, liquid, ice);
    need(state.ctors == 0, "no calls outside queue");
    need(!donors.enter_drain(thread, next.lineage), "unrelated drain cannot close the first World");
    need(donors.enter_queue(first, first) && !donors.enter_queue(first, first), "serialized queue entry");
    donors.prepare(api, liquid, ice);
    need(state.ctors == 2 && state.loads == 2, "both exact resources loaded once");
    donors.prepare(api, liquid, ice);
    need(state.ctors == 2 && state.loads == 2, "no duplicate load");
    const auto initial = state.last_phase;
    need(initial.Same(*observed), "post-forward mutation interval uses the same generation");
    donors.leave();
    need(!donors.admits(Action::Inspect, initial, first), "owner interval expires");
    need(!donors.abandon_unentered_queue(first), "an established owner needs a native drain");

    auto stale = initial;
    ++stale.generation;
    need(!donors.enter_guarded(first, stale) && !donors.enter_guarded(next, initial),
         "guarded interval requires the observed queue generation and owner");
    need(donors.enter_guarded(first, initial) && !donors.enter_guarded(first, initial)
         && donors.surface_donor(initial, ice.mode) && donors.surface_donor(initial, 0)
         && !donors.surface_donor(initial, -1) && donors.admits(Action::Inspect, initial, first),
         "guarded interval admits donor inspection only");
    need(!donors.admits(Action::Release, initial, first) && !donors.admits(Action::Load, initial, first),
         "guarded readiness cannot prepare or release donors");
    donors.leave();

    need(donors.enter_drain(thread, first.lineage), "matched pre-shutdown drain");
    need(!donors.admits(Action::Load, initial, first), "drain permits release only");
    need(donors.draining_phase().Same(initial), "Scene release uses the original captured generation");
    need(donors.release() && state.releases == 2, "exact paired release");
    donors.leave();
    need(!donors.enter_queue(next, next), "native drain must return");
    donors.drain_forwarded();
    need(!donors.enter_queue(first, first), "same address lifetime remains closed");
    state.current = next;
    need(donors.enter_queue(next, next), "fresh lineage after forwarded drain");
    donors.prepare(api, liquid, ice);
    need(state.ctors == 4 && state.loads == 4 && state.last_phase.generation == initial.generation + 1,
         "fresh generation creates new references");
    donors.leave();
    need(donors.enter_drain(thread, next.lineage), "second native drain");
    state.allow = false;
    need(!donors.release() && state.releases == 2, "failed release retains ownership");
    donors.leave();
    donors.drain_forwarded();
    need(!donors.enter_queue(first, first), "failed release cannot rearm");
}

void verify_unconfirmed_world_change()
{
    NativeNasWaterDonors donors;
    const auto prior = donors.observe_queue(first);
    need(prior && !donors.enter_queue(first, next), "a change during native update never admits mutation");
    need(donors.abandon_unentered_queue(first), "abandon an observation that acquired no native references");
    const auto replacement = donors.observe_queue(next);
    need(replacement && replacement->generation > prior->generation && donors.enter_queue(next, next),
         "confirm the replacement World in a fresh phase");
}

void verify_both_firm_donors()
{
    Fixture state;
    fixture = &state;
    auto& donors = state.donors;
    const auto phase = donors.observe_queue(first);
    need(phase && donors.enter_queue(first, first), "enter the native donor queue");
    donors.prepare(api, liquid, solid);
    donors.prepare(api, liquid, thick);
    donors.prepare(api, liquid, solid);
    need(state.ctors == 3 && state.loads == 3, "one liquid and two distinct Firm loads");
    const auto* solid_owner = donors.surface_donor(*phase, solid.mode);
    const auto* thick_owner = donors.surface_donor(*phase, thick.mode);
    need(solid_owner && thick_owner && solid_owner != thick_owner
        && solid_owner->Requested() && thick_owner->Requested(),
        "changing the request cannot overwrite the prior donor");
    donors.leave();
    need(donors.enter_drain(thread, first.lineage) && donors.release() && state.releases == 3,
        "all retained variants release in the original drain");
}

void verify_resident_cover_phase()
{
    const Phase departing{first.manager,1,thread,true};
    const Phase replacement{next.manager,2,thread,true};
    NasResidentRiverCover cover;
    const auto before_queue = cover.observation();
    cover.set_phase(departing);
    const auto loading = cover.observation();
    need(!loading.cover && loading.revision > before_queue.revision,
         "a newly qualified queue must revoke a fallback captured with no queue");
    cover.set_phase(departing);
    cover.publish(departing, std::nullopt);
    need(cover.observation() == loading, "repeated unknown samples on the same queue remain usable");
    cover.publish(departing, IceCover::thick);
    const auto original = cover.observation();
    need(original.cover == IceCover::thick, "the qualified river publishes its real cover");
    cover.set_phase(departing);
    need(cover.observation() == original, "the same queue retains its qualified cover");
    cover.set_phase(std::nullopt);
    const auto lost = cover.observation();
    need(!lost.cover && lost.revision > original.revision, "a closed queue must revoke the last resident cover");
    cover.publish(departing, IceCover::solid);
    need(cover.observation() == lost, "a late old queue cannot republish after closure");
    cover.set_phase(std::nullopt);
    need(cover.observation() == lost, "closing an already absent queue does not revoke twice");
    cover.set_phase(replacement);
    const auto replacing = cover.observation();
    need(!replacing.cover && replacing.revision > lost.revision, "travel changes the snapshot before cover is known");
    cover.publish(departing, IceCover::open);
    need(cover.observation() == replacing, "the replacement queue rejects the old generation");
    cover.set_phase(departing);
    need(!cover.observation().cover && cover.observation().revision > replacing.revision,
         "changing queues while neither has established cover revokes the preceding fallback");
    cover.set_phase(replacement);
    cover.publish(replacement, IceCover::thick);
    const auto current = cover.observation();
    need(current.cover == IceCover::thick && current.revision > lost.revision,
         "the replacement queue must qualify even an unchanged cover from scratch");
    cover.set_phase(departing);
    need(!cover.observation().cover, "a different phase cannot inherit the last cover");
    std::puts("Resident ice cover replay revoked stale fallbacks on World queue changes, including unknown cover.");
}

void verify_disk(const char* name, const NativeNasWaterLayout& layout)
{
    struct DiskFixture {
        std::ifstream file;
        std::uint64_t corrupt = 0;
    } disk_fixture{std::ifstream(name, std::ios::binary)};
    auto read = [](void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept -> std::size_t {
        auto& disk = *static_cast<DiskFixture*>(context);
        auto& image_file = disk.file;
        image_file.clear();
        image_file.seekg(static_cast<std::streamoff>(address - image - 0xc00));
        if (!image_file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()))) return 0;
        if (disk.corrupt == address) out[2] ^= 1;
        return out.size();
    };
    need(matches_nas_water_queue_image(image, read, &disk_fixture, layout), "exact pinned queue and shutdown instructions");
    for (const auto* other : {&nas_water_retained_layout, &nas_water_26776744_layout, &nas_water_27031466_layout}) {
        if (other != &layout) {
            need(!matches_nas_water_queue_image(image, read, &disk_fixture, *other), "different build's code sites are refused");
        }
    }
    if (&layout == &nas_water_27031466_layout) {
        auto wrong_thread = layout;
        wrong_thread.main_thread_global = 0x70d3f74;
        need(!matches_nas_water_queue_image(image, read, &disk_fixture, wrong_thread), "adjacent thread slot is refused");
        disk_fixture.corrupt = image + 0x402748b;
        need(!matches_nas_water_queue_image(image, read, &disk_fixture, layout), "altered thread compare is refused");
        std::puts("2.06 World and queue use the verified game-thread slot. Adjacent and altered references refused.");
    }
}

}  // namespace

int main(int argc, char** argv)
{
    const auto build = argc == 3 ? std::string_view(argv[2]) : std::string_view{};
    if (argc != 2 && build != "26776744" && build != "27031466") {
        return 2;
    }
    verify_lineage(nas_water_retained_layout);
    verify_lineage(nas_water_26776744_layout);
    verify_lineage(nas_water_27031466_layout);
    std::puts("World lineage refuses late owner, queue, context, fallback and thread selection changes.");
    verify_unconfirmed_world_change();
    verify_donors(solid);
    verify_donors(thick);
    verify_donors(thin);
    {
        NativeNasWaterDonors donors;
        // No native load or donor access outside a qualified main queue.
        need(!donors.surface_donor({}, 0), "open donor requires a queue generation");
    }
    verify_both_firm_donors();
    verify_resident_cover_phase();
    const auto& layout = build == "27031466" ? nas_water_27031466_layout
        : build == "26776744" ? nas_water_26776744_layout : nas_water_retained_layout;
    verify_disk(argv[1], layout);
    std::puts("Verified native queue and drain code, typed World lineage, paired donors and teardown.");
}
