#include "native_nas_water_stage.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

using namespace pywel;
using namespace pywel::water_pami;

constexpr std::uintptr_t image = 0x140000000;
constexpr std::uintptr_t scene_type = image + 0x590d1b8, request_type = image + 0x5f66450;
constexpr std::uintptr_t mesh_type = image + 0x601c330, reference_type = image + 0x6015150;
constexpr std::uintptr_t scene = 0x200000, keeper = 0x201000, solid = 0x202000;
constexpr std::uintptr_t mesh = 0x203000, keeper_mesh = 0x204000, solid_mesh = 0x205000;
constexpr std::uintptr_t owner_cell = 0x206000, owner = 0x207000, descriptor = 0x208000;
constexpr std::uintptr_t original_parent = 0x209028, original_child = 0x20a028;
constexpr std::uintptr_t solid_parent = 0x20b028, solid_child = 0x20c028;
constexpr std::uintptr_t original_text = 0x20d000, solid_text = 0x20e000;
constexpr std::uintptr_t descriptor_table = image + 0x590bcf8;
constexpr Phase phase{0x240000, 3, 17, true};
constexpr Phase next_phase{phase.manager, phase.generation + 1, phase.thread, true};
constexpr char solid_path[] = "pywel/water/v1/0123456789abcdef/surface.pami";
constexpr Family family{solid_path, "pywel/water/v1/0123456789abcdef/river.pam", 3};

void need(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "Failed: %s\n", message);
        std::exit(1);
    }
}

template<class T>
T field(const void* bytes, std::size_t offset)
{
    T value{};
    std::memcpy(&value, static_cast<const std::uint8_t*>(bytes) + offset, sizeof(value));
    return value;
}

template<class T>
void store(void* bytes, std::size_t offset, const T& value)
{
    std::memcpy(static_cast<std::uint8_t*>(bytes) + offset, &value, sizeof(value));
}

struct Fixture {
    std::array<std::uint8_t, 0xf000> bytes{};
    NativeNasWaterStage stage;
    water_scene_lease::Lease lease;
    Owner donor;
    void* donor_storage = nullptr;
    unsigned copies = 0, clones = 0, begins = 0, ends = 0, binds = 0;
    std::vector<std::uintptr_t> destroyed;
    bool current = true, source_current = true, quiescent = true, ready = true;
    bool alias = false, wrong_binding = false, lose_phase = false;

    template<class T>
    void put(std::uintptr_t address, const T& value)
    {
        const auto offset = address - scene;
        need(offset <= bytes.size() - sizeof(value), "fixture write extent");
        store(bytes.data(), offset, value);
    }

    template<class T>
    T get(std::uintptr_t address) const
    {
        const auto offset = address - scene;
        need(offset <= bytes.size() - sizeof(T), "fixture read extent");
        return field<T>(bytes.data(), offset);
    }

    void make_scene(std::uintptr_t address, std::uintptr_t component)
    {
        put(address, scene_type);
        put(address + 0x3c, std::uint8_t{1});
        put(address + 0x210, address + 0x400);
        put(address + 0x218, std::uint32_t{1});
        put(address + 0x400, component);
    }

    void make_mesh(std::uintptr_t address)
    {
        put(address, mesh_type);
        put(address + 0x138, reference_type);
        put(address + 0x148, address);
        put(address + 0x160, original_text);
        put(address + 0x168, original_parent);
    }

    void resource(std::uintptr_t parent, std::uintptr_t child)
    {
        put(parent - 0x28, image + 0x6096520);
        put(parent + 0x30, std::uint8_t{5});
        put(parent - 0x28 + 0x90, child);
        put(child - 0x28, image + 0x610edb8);
        put(child - 0x28 + 0x394, std::array<std::uint8_t, 3>{5, 5, 5});
    }
};

Fixture* f = nullptr;

bool read(void* out, std::uintptr_t address, std::size_t size)
{
    const auto donor = reinterpret_cast<std::uintptr_t>(f->donor_storage);
    if (donor && address >= donor && size <= 0x48 && address - donor <= 0x48 - size) {
        std::memcpy(out, reinterpret_cast<const void*>(address), size);
        return true;
    }
    if (address == descriptor_table + 0x10 && size == sizeof(std::uintptr_t)) {
        return false;
    }
    if (address < scene || size > f->bytes.size() || address - scene > f->bytes.size() - size) {
        return false;
    }
    std::memcpy(out, f->bytes.data() + (address - scene), size);
    return true;
}

bool current(const Phase& observed)
{
    return f->current && phase.Same(observed);
}

bool source_current(std::uintptr_t address, const Phase& observed)
{
    return current(observed) && f->source_current && address == scene;
}

bool quiescent(void* value)
{
    return reinterpret_cast<std::uintptr_t>(value) == scene && f->quiescent;
}

void* copy_request(void* target, const void* source)
{
    need(field<std::uintptr_t>(source, 0) == request_type, "request type");
    ++f->copies;
    std::memcpy(target, source, 0x98);
    return target;
}

void destroy_request(void* request)
{
    const auto header = field<std::uintptr_t>(request, 0x10);
    const auto cell = field<std::uintptr_t>(request, 0x18);
    need(field<std::uintptr_t>(request, 0) == request_type && bool(header) != bool(cell),
         "destroy one retained native object");
    f->destroyed.push_back(header ? header - 0x28 : cell);
}

void* metadata(void* source)
{
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    need(address == scene || address == keeper, "metadata only for source or keeper");
    return reinterpret_cast<void*>(descriptor);
}

std::uintptr_t clone(void* type, const void* source, std::uint8_t flags)
{
    need(reinterpret_cast<std::uintptr_t>(type) == descriptor && flags == 1, "exact clone ABI");
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    ++f->clones;
    if (address == scene) {
        f->make_scene(keeper, keeper_mesh);
        f->make_mesh(keeper_mesh);
        return keeper;
    }
    need(address == keeper, "Solid graph comes from pristine keeper");
    f->make_scene(solid, f->alias ? mesh : solid_mesh);
    f->make_mesh(solid_mesh);
    return solid;
}

std::size_t read_range(void*, std::uint64_t at, std::span<std::uint8_t> out) noexcept
{
    if (at == descriptor_table + 0x10 && out.size() == sizeof(std::uintptr_t)) {
        store(out.data(), 0, reinterpret_cast<std::uintptr_t>(clone));
        return out.size();
    }
    return read(out.data(), at, out.size()) ? out.size() : 0;
}

void guard_begin(void* mesh_address)
{
    const auto address = reinterpret_cast<std::uintptr_t>(mesh_address);
    need(address == solid_mesh, "guard only the fresh Solid Mesh");
    ++f->begins;
    f->put(address + 0x1a, std::uint8_t{2});
}

void guard_end(void* mesh_address)
{
    const auto address = reinterpret_cast<std::uintptr_t>(mesh_address);
    need(address == solid_mesh && f->get<std::uint8_t>(address + 0x1a) == 2, "balance guard on same Mesh");
    ++f->ends;
    f->put(address + 0x1a, std::uint8_t{0});
}

void bind(void* mesh_address, const void* donor)
{
    need(reinterpret_cast<std::uintptr_t>(mesh_address) == solid_mesh && donor == f->donor_storage
        && f->get<std::uint8_t>(solid_mesh + 0x1a) == 2, "bind the exact guarded Solid Mesh");
    ++f->binds;
    if (!f->wrong_binding) {
        f->put(solid_mesh + 0x160, solid_text);
        f->put(solid_mesh + 0x168, solid_parent);
    }
    if (f->lose_phase) {
        f->current = false;
    }
}

void* donor_ctor(void* storage)
{
    f->donor_storage = storage;
    store(storage, 0, reference_type);
    return storage;
}

void* path_ctor(void* temporary, const char* path, std::uint8_t flags)
{
    need(!flags && std::strcmp(path, solid_path) == 0, "only exact Solid donor path");
    store(temporary, 0, solid_text);
    return temporary;
}

void path_destroy(void*) {}

void path_assign(void* donor, const void* temporary)
{
    store(donor, 0x28, field<std::uintptr_t>(temporary, 0));
}

void load(void* donor, void*, std::uint8_t flags)
{
    need(!flags, "normal PAMI load");
    if (f->ready) {
        store(donor, 0x30, solid_parent);
    }
}

std::uintptr_t donor_destroy(void* donor, std::uint32_t flags)
{
    need(donor == f->donor_storage && !flags, "nondeleting donor destruction");
    f->donor_storage = nullptr;
    return 0;
}

bool admit(Action, const Phase& observed) { return current(observed); }
bool published(const Family& candidate) { return candidate.mode == 3 && std::strcmp(candidate.parent, solid_path) == 0; }

constexpr water_scene_lease::Native request{copy_request, destroy_request, request_type, scene_type};
constexpr NativeNasWaterStage::Api api{image, request, current, source_current, metadata,
                                       clone, quiescent, guard_begin, guard_end, bind};
constexpr water_pami::Api pami{donor_ctor, path_ctor, path_destroy, path_assign, load, donor_destroy,
                               read, admit, published, reference_type, image + 0x6096520,
                               image + 0x610edb8, mesh_type};
constexpr NativeNasWaterScene source{scene, mesh, {}};
using State = NativeNasWaterStage::State;

void initialize(Fixture& state)
{
    f = &state;
    f->make_scene(scene, mesh);
    f->make_mesh(mesh);
    f->put(scene + 0x58, std::uint8_t{5});
    f->put(scene + 0x78, owner_cell);
    f->put(mesh + 0x5b, std::uint8_t{1});
    f->put(mesh + 0x60, owner_cell + 0x10);
    f->put(owner_cell + 0x18, scene + 0x28);
    f->put(owner_cell + 4, std::uint8_t{1});
    f->put(owner_cell + 8, owner + 0x28);
    f->put(owner, image + 0x60eaba0);
    f->put(descriptor, descriptor_table);
    f->put(original_text, original_text + 0x80);
    f->put(original_text + 0x80, nas_water_original_path);
    f->put(solid_text, solid_text + 0x80);
    f->put(solid_text + 0x80, solid_path);
    f->resource(original_parent, original_child);
    f->resource(solid_parent, solid_child);
    need(f->lease.AcquireBorrowedScene(phase, request, scene, read), "capture natural Scene");
    need(f->donor.Init(pami, phase, family) && f->donor.Request(phase, family), "prepare Solid donor");
}

State prepare()
{
    return f->stage.prepare(api, phase, source, f->lease, f->donor, family, read_range, nullptr);
}

void finish()
{
    need(f->stage.release(phase, read_range, nullptr) && !f->stage.owned(), "release staged graph");
    need(f->lease.Release(phase) && f->donor.Release(phase), "release outer source and donor references");
}

}  // namespace

int main()
{
    {
        Fixture state;
        initialize(state);
        state.quiescent = false;
        need(prepare() == State::waiting && state.copies == 1 && state.clones == 0, "wait for a quiescent source");
        state.quiescent = true;
        state.put(scene + 0x218, std::uint32_t{2});
        need(prepare() == State::waiting && state.clones == 0, "incomplete source graph cannot clone");
        state.put(scene + 0x218, std::uint32_t{1});
        need(prepare() == State::staged && state.copies == 4 && state.clones == 2
            && state.binds == 1 && state.begins == 1 && state.ends == 1, "retain owner, keep source clone, stage Solid");
        need(state.get<std::uintptr_t>(mesh + 0x168) == original_parent
            && state.get<std::uintptr_t>(keeper_mesh + 0x168) == original_parent
            && state.get<std::uintptr_t>(solid_mesh + 0x168) == solid_parent, "only Solid candidate changed");
        need(prepare() == State::staged && state.binds == 1, "no repeated preparation while staged");
        need(!state.stage.release(next_phase, read_range, nullptr) && state.destroyed.empty(),
             "another generation cannot destroy a stage");
        finish();
        need(state.destroyed == std::vector<std::uintptr_t>{solid, keeper, owner_cell, scene}, "release in native ownership order");
    }
    {
        Fixture state;
        state.ready = false;
        initialize(state);
        need(prepare() == State::waiting && state.clones == 0, "unready donor cannot clone or bind");
        finish();
    }
    {
        Fixture state;
        initialize(state);
        state.alias = true;
        need(prepare() == State::refused && !state.stage.owned() && !state.binds, "aliased candidate cannot bind");
        finish();
    }
    {
        Fixture state;
        initialize(state);
        state.wrong_binding = true;
        need(prepare() == State::refused && !state.stage.owned() && state.binds == 1 && state.ends == 1,
             "failed native bind balances guard and releases clones");
        need(prepare() == State::refused && state.clones == 2, "refused native graph is not retried every frame");
        finish();
    }
    {
        Fixture state;
        initialize(state);
        state.lose_phase = true;
        need(prepare() == State::refused && state.stage.owned() && state.ends == 0 && state.destroyed.empty(),
             "lineage loss holds stage without touching new world");
        state.current = true;
        finish();
        need(state.ends == 1 && state.destroyed.size() == 4, "original qualified phase can unwind partial bind");
    }
    std::puts("Nas River Solid staging, detached Mesh binding, alias refusal and ordered release checks passed");
}
