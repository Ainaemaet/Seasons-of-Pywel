#include "native_nas_water_stage.hpp"
#include "native_nas_water_profile.hpp"
#include "native_nas_water_removal.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

namespace {

using namespace pywel;
using namespace pywel::water_pami;

constexpr std::uintptr_t image = 0x140000000;
constexpr std::uintptr_t scene_type = image + 0x590d1b8, request_type = image + 0x5f66450;
constexpr std::uintptr_t mesh_type = image + 0x601c330, reference_type = image + 0x6015150;
constexpr std::uintptr_t original_scene = 0x200000, keeper = 0x201000, solid = 0x202000;
constexpr std::uintptr_t mesh = 0x203000, keeper_mesh = 0x204000, solid_mesh = 0x205000;
constexpr std::uintptr_t owner_cell = 0x206000, original_collection = 0x207000, descriptor = 0x208000;
constexpr std::uintptr_t original_parent = 0x209028, original_child = 0x20a028;
constexpr std::uintptr_t solid_parent = 0x20b028, solid_child = 0x20c028;
constexpr std::uintptr_t original_text = 0x20d000, solid_text = 0x20e000;
constexpr std::uintptr_t descriptor_table = image + 0x590bcf8;
constexpr std::uintptr_t actual_request = 0x20e400, unrelated_request = 0x20e500;
constexpr std::uintptr_t completion_args = 0x20e600, completion_list = 0x20e640, completion_value = 0x20e680;
constexpr std::uintptr_t solid_scene_cell = 0x206080, solid_mesh_cell = 0x2060a0;
constexpr std::uintptr_t core = 0x211000, consumer = 0x212400, source_weak_cell = 0x2060c0;
constexpr std::uintptr_t guard_global = image + 0x719cb28, guard_table = image + 0x7000000;
constexpr std::uintptr_t collision_container = 0x20d600, collision_members = 0x20d700;
constexpr std::uintptr_t cold = 0x20f000, summer = 0x210000, summer_tokens = 0x210500;
constexpr std::uintptr_t baseline_attachment = 0x213900, solid_weak_cell = 0x2060e0;
constexpr std::uintptr_t liquid = 0x216000, liquid_mesh = 0x217000, liquid_container = 0x218000;
constexpr std::uintptr_t liquid_members = 0x218080, liquid_attachment = 0x219000;
constexpr std::uintptr_t liquid_scene_cell = 0x206100, liquid_mesh_cell = 0x206120;
constexpr std::uint64_t cold_token = 0x1234567800000777, summer_token = 0x1234567800000888;
constexpr water_scene_graph::TiledTransform authored_transform{
    {1, 1, 1}, {0, 0, 0, 1}, {-175.39453125f, 512.2406005859375f, -408.37255859375f}, -10, -4,
};
constexpr Phase phase{0x240000, 3, 17, true};
constexpr Phase next_phase{phase.manager, phase.generation + 1, phase.thread, true};
constexpr char solid_path[] = "pywel/water/v1/0123456789abcdef/surface.pami";
constexpr Family solid_family{solid_path, "pywel/water/v1/0123456789abcdef/river.pam", 3};
constexpr Family thick_family{solid_path, "pywel/water/v1/0123456789abcdef/river.pam", 2};
constexpr Family thin_family{solid_path, "pywel/water/v1/0123456789abcdef/river.pam", 1};
constexpr char open_path[] = "pywel/water/v1/abcdef0123456789/surface.pami";
constexpr Family open_family{open_path, "pywel/water/v1/abcdef0123456789/river.pam", 0};
constexpr std::uintptr_t open_parent = 0x21a028, open_child = 0x21b028, open_text = 0x21c000;
constexpr std::uintptr_t liquid_weak_cell = 0x206140;
Family family = solid_family;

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
    std::array<std::uint8_t, 0x1d000> bytes{};
    NativeNasWaterStage stage;
    water_scene_lease::Lease lease;
    Owner donor;
    void* donor_storage = nullptr;
    std::uintptr_t donor_parent = solid_parent, donor_text = solid_text;
    std::uintptr_t resident_source = 0, resident_source_mesh = 0;
    std::uintptr_t resident_target = 0, resident_target_mesh = 0;
    std::uintptr_t held_weak_slot = 0;
    std::uint32_t last_error = 0;
    unsigned add_calls = 0, creates = 0, copied_add_destroys = 0, passthroughs = 0;
    unsigned copies = 0, clones = 0, begins = 0, ends = 0, binds = 0;
    std::vector<std::uintptr_t> destroyed;
    bool current = true, source_current = true, quiescent = true, ready = true;
    Phase active_phase = phase;
    bool alias = false, wrong_binding = false, lose_phase = false;
    std::uint32_t registration_add_return = nas_water_add_return;
    const NativeNasWaterRetirementSites* retirement_sites = &nas_water_retained_retirement;
    bool wrong_add_caller = false, corrupt_copy = false, reject_add = false, skip_add = false;
    bool completion_current = true, skip_completion = false, wrong_uuid = false;
    bool move_token_during_transform = false, transform_loses_phase = false, transform_available = true;
    unsigned transform_calls = 0;
    water_scene_graph::TiledTransform observed_transform = authored_transform;
    std::uintptr_t guard_thread = phase.thread;
    std::int32_t guard_recursion = 1;
    unsigned removal_calls = 0;
    bool removal_eligible = true, removal_quiescent = true, lose_guard_on_ready = false;
    std::uint32_t observer_thread = phase.thread;
    NativeNasWaterRetirement* active_retirement = nullptr;
    std::uintptr_t removal_target = original_scene;
    std::size_t expected_attachments = 2, expected_tokens = 3;

    template<class T>
    void put(std::uintptr_t address, const T& value)
    {
        const auto offset = address - original_scene;
        need(offset <= bytes.size() - sizeof(value), "fixture write extent");
        store(bytes.data(), offset, value);
    }

    template<class T>
    T get(std::uintptr_t address) const
    {
        const auto offset = address - original_scene;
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
    if (f->held_weak_slot && address == f->held_weak_slot && size == sizeof(std::uintptr_t)) {
        std::memcpy(out, reinterpret_cast<const void*>(address), size);
        return true;
    }
    if (address == descriptor_table + 0x10 && size == sizeof(std::uintptr_t)) {
        return false;
    }
    if (address < original_scene || size > f->bytes.size() || address - original_scene > f->bytes.size() - size) {
        return false;
    }
    std::memcpy(out, f->bytes.data() + (address - original_scene), size);
    return true;
}

bool current(const Phase& observed)
{
    return f->current && f->active_phase.Same(observed);
}

bool source_current(std::uintptr_t address, const Phase& observed)
{
    return current(observed) && f->source_current && address == (f->resident_source ? f->resident_source : original_scene);
}

bool quiescent(void* value)
{
    const auto address = reinterpret_cast<std::uintptr_t>(value);
    return (address == original_scene || address == solid || address == liquid) && f->quiescent;
}

void* copy_request(void* target, const void* source)
{
    need(field<std::uintptr_t>(source, 0) == request_type, "request type");
    ++f->copies;
    std::memcpy(target, source, 0x98);
    const auto header = field<std::uintptr_t>(source, 0x10);
    const auto cell = field<std::uintptr_t>(source, 0x18);
    if (cell == owner_cell && !header) {
        f->held_weak_slot = reinterpret_cast<std::uintptr_t>(target) + 0x18;
    }
    if (cell && header && f->corrupt_copy) {
        store(target, 0x18, std::uintptr_t{0});
    }
    f->last_error = 400;
    return target;
}

void destroy_request(void* request)
{
    const auto header = field<std::uintptr_t>(request, 0x10);
    const auto cell = field<std::uintptr_t>(request, 0x18);
    need(field<std::uintptr_t>(request, 0) == request_type, "destroy typed request");
    f->last_error = 500;
    if (header && (cell || f->corrupt_copy)) {
        need((header == solid + 0x28 || header == liquid + 0x28) && (!cell || cell == owner_cell),
             "destroy the copied Add request");
        ++f->copied_add_destroys;
        return;
    }
    need(bool(header) != bool(cell), "destroy one retained native object");
    f->destroyed.push_back(header ? header - 0x28 : cell);
}

void* metadata(void* source)
{
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    need(address == original_scene || address == keeper || address == f->resident_source, "metadata only for source or keeper");
    return reinterpret_cast<void*>(descriptor);
}

std::uintptr_t clone(void* type, const void* source, std::uint8_t flags)
{
    need(reinterpret_cast<std::uintptr_t>(type) == descriptor && flags == 1, "exact clone ABI");
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    ++f->clones;
    if (f->resident_source) {
        need(address == f->resident_source || address == keeper, "clone the current resident or its keeper");
        const bool from_resident = address == f->resident_source;
        const auto target = from_resident ? keeper : f->resident_target;
        const auto target_mesh = from_resident ? keeper_mesh : f->resident_target_mesh;
        const auto source_mesh = from_resident ? f->resident_source_mesh : keeper_mesh;
        need(target != address && source_mesh != target_mesh, "private clone never aliases the active source");
        std::fill_n(f->bytes.begin() + (target - original_scene), 0x800, std::uint8_t{0});
        std::fill_n(f->bytes.begin() + (target_mesh - original_scene), 0x800, std::uint8_t{0});
        f->make_scene(target, target_mesh);
        f->make_mesh(target_mesh);
        f->put(target_mesh + 0x160, f->get<std::uintptr_t>(source_mesh + 0x160));
        f->put(target_mesh + 0x168, f->get<std::uintptr_t>(source_mesh + 0x168));
        return target;
    }
    if (address == original_scene) {
        f->make_scene(keeper, keeper_mesh);
        f->make_mesh(keeper_mesh);
        return keeper;
    }
    need(address == keeper, "replacement graph comes from pristine keeper");
    if (f->clones == 3) {
        f->make_scene(liquid, liquid_mesh);
        f->make_mesh(liquid_mesh);
        return liquid;
    }
    f->make_scene(solid, f->alias ? mesh : solid_mesh);
    f->make_mesh(solid_mesh);
    return solid;
}

std::uintptr_t removal_owner(void* source)
{
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    return address == f->removal_target && (address != original_scene || f->source_current) ? original_collection : 0;
}

std::size_t read_range(void*, std::uint64_t at, std::span<std::uint8_t> out) noexcept
{
    if (at == descriptor_table + 0x10 && out.size() == sizeof(std::uintptr_t)) {
        store(out.data(), 0, reinterpret_cast<std::uintptr_t>(clone));
        return out.size();
    }
    if (out.size() == sizeof(std::uintptr_t)) {
        std::uintptr_t value = 0;
        switch (at) {
        case scene_type + 0x410: value = reinterpret_cast<std::uintptr_t>(removal_owner); break;
        case scene_type + 0x400: value = image + 0x38ea9e0; break;
        case guard_global: value = guard_table; break;
        case guard_table + 8: value = image + 0x1554290; break;
        case guard_table + 0x10: value = image + 0x15542a0; break;
        case guard_global + 0x18: value = f->guard_thread; break;
        default: return read(out.data(), at, out.size()) ? out.size() : 0;
        }
        store(out.data(), 0, value);
        return out.size();
    }
    if (at == guard_global + 0x14 && out.size() == sizeof(std::int32_t)) {
        store(out.data(), 0, f->guard_recursion);
        return out.size();
    }
    return read(out.data(), at, out.size()) ? out.size() : 0;
}

void guard_begin(void* mesh_address)
{
    const auto address = reinterpret_cast<std::uintptr_t>(mesh_address);
    need(address == (f->resident_target ? f->resident_target_mesh : solid_mesh), "guard only the fresh candidate Mesh");
    ++f->begins;
    f->put(address + 0x1a, std::uint8_t{2});
}

void guard_end(void* mesh_address)
{
    const auto address = reinterpret_cast<std::uintptr_t>(mesh_address);
    need(address == (f->resident_target ? f->resident_target_mesh : solid_mesh)
        && f->get<std::uint8_t>(address + 0x1a) == 2, "balance guard on same Mesh");
    ++f->ends;
    f->put(address + 0x1a, std::uint8_t{0});
}

void bind(void* mesh_address, const void* donor)
{
    const auto target = f->resident_target ? f->resident_target_mesh : solid_mesh;
    need(reinterpret_cast<std::uintptr_t>(mesh_address) == target && donor == f->donor_storage
        && f->get<std::uint8_t>(target + 0x1a) == 2, "bind the exact guarded candidate Mesh");
    ++f->binds;
    if (!f->wrong_binding) {
        f->put(target + 0x160, f->donor_text);
        f->put(target + 0x168, f->donor_parent);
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
    need(!flags && std::strcmp(path, family.parent) == 0, "only the current donor path");
    store(temporary, 0, f->donor_text);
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
        store(donor, 0x30, f->donor_parent);
    }
}

std::uintptr_t donor_destroy(void* donor, std::uint32_t flags)
{
    need(donor == f->donor_storage && !flags, "nondeleting donor destruction");
    f->donor_storage = nullptr;
    return 0;
}

bool admit(Action, const Phase& observed) { return current(observed); }
bool published(const Family& candidate) { return candidate.mode == family.mode && std::strcmp(candidate.parent, family.parent) == 0; }

bool completion_observer(const NativeNasWaterRegistration::Target& target)
{
    return f->completion_current && phase.Same(target.phase) && (target.scene == solid || target.scene == liquid)
        && target.collection == original_collection;
}

std::uint32_t get_error() { return f->last_error; }
void set_error(std::uint32_t value) { f->last_error = value; }

bool forward_add(void* manager, void* raw)
{
    need(reinterpret_cast<std::uintptr_t>(manager) == phase.manager && get_error() == 200,
         "native Add receives the original error state");
    const auto pointer = reinterpret_cast<std::uintptr_t>(raw);
    if (pointer == unrelated_request || pointer == actual_request) {
        ++f->passthroughs;
        set_error(201);
        return true;
    }
    ++f->add_calls;
    const auto candidate = field<std::uintptr_t>(raw, 0x10) - 0x28;
    need(field<std::uintptr_t>(raw, 0) == request_type && (candidate == solid || candidate == liquid)
        && field<std::uintptr_t>(raw, 0x18) == owner_cell
        && field<std::uint32_t>(raw, 0x38) == 0xdeadbeef, "Add receives retained original collection and caller payload");
    if (!f->skip_completion) {
        auto& registration = candidate == solid || f->resident_target
            ? f->stage.registration() : f->stage.liquid_registration();
        const auto entry = registration.completion_enter(completion_args, f->reject_add ? 0 : 1, completion_observer,
                                                          read_range, nullptr);
        need(entry && !registration.receipt().completion, "completion entry alone grants no returned receipt");
        f->put(candidate + 0x58, std::uint8_t{5});
        registration.completion_return(*entry, completion_observer, read_range, nullptr);
    }
    set_error(202);
    return !f->reject_add;
}

constexpr NativeNasWaterRegistration::Forwarding forwarding{forward_add, get_error, set_error};

void* uuid(void* destination)
{
    std::memset(destination, 0x61, 16);
    return f->wrong_uuid ? nullptr : destination;
}

std::uintptr_t create(void* manager, void* unused, const void* callback, const void* descriptor_data, void* candidate,
                      std::uint8_t clone_flag, const void* identifier, const float* transform,
                      std::uint8_t mode, std::uint8_t add_flag, std::uint8_t option)
{
    ++f->creates;
    const auto address = reinterpret_cast<std::uintptr_t>(candidate);
    need(reinterpret_cast<std::uintptr_t>(manager) == phase.manager
        && (address == solid || address == liquid) && !unused && callback && descriptor_data
        && !clone_flag && !mode && add_flag == 1 && !option && field<std::uint8_t>(identifier, 15) == 0x61,
        "internal create receives the exact manager, fresh Scene and UUID");
    need(transform[0] == 1 && transform[6] == 1 && transform[7] == -10175.39453125f
        && transform[8] == 512.2406005859375f && transform[9] == -4408.37255859375f,
        "native creation receives the original authored world transform");
    if (f->skip_add) {
        return address;
    }
    f->put(actual_request + 0x10, address + 0x28);
    f->put(completion_value + 0x10, address);
    set_error(200);
    need(NativeNasWaterRegistration::dispatch(forwarding, image + 0x100, manager,
        reinterpret_cast<void*>(unrelated_request), read_range, nullptr) && get_error() == 201,
        "unrelated Add remains pass-through inside private route");
    set_error(200);
    const auto foreign_return = f->registration_add_return == nas_water_add_return
        ? nas_water_26776744_registration.add_return : nas_water_add_return;
    const auto caller = image + (f->wrong_add_caller ? foreign_return : f->registration_add_return);
    const bool added = NativeNasWaterRegistration::dispatch(forwarding, caller, manager,
        reinterpret_cast<void*>(actual_request), read_range, nullptr);
    const bool should_forward = !f->wrong_add_caller && !f->corrupt_copy;
    need(added == (should_forward && !f->reject_add) && get_error() == (should_forward ? 202u : 200u),
         "forwarded Add result and error survive temporary request cleanup");
    need(f->get<std::uintptr_t>(actual_request + 0x18) == 0x210000
        && f->get<std::uint32_t>(actual_request + 0x38) == 0xdeadbeef,
        "borrowed caller request remains untouched");
    set_error(200);
    need(!NativeNasWaterRegistration::dispatch(forwarding, image + f->registration_add_return, manager,
        reinterpret_cast<void*>(actual_request), read_range, nullptr) && get_error() == 200,
        "the scoped native request can be forwarded at most once");
    // The pinned factory does not branch on the Add result before destruction.
    return address;
}

void* get_transform(void* scene_address, void* output)
{
    const auto address = reinterpret_cast<std::uintptr_t>(scene_address);
    need((address == original_scene || address == solid || address == liquid) && current(phase),
         "measure only a retained exact Scene");
    ++f->transform_calls;
    if (f->move_token_during_transform) {
        f->put(cold + 0x1b0, cold_token + 1);
    }
    if (f->transform_loses_phase) {
        f->current = false;
    }
    if (!f->transform_available) {
        return nullptr;
    }
    std::memcpy(output, &f->observed_transform, sizeof(f->observed_transform));
    return output;
}

constexpr water_scene_lease::Native request{copy_request, destroy_request, request_type, scene_type};
constexpr NativeNasWaterStage::Api api{image, request, current, source_current, metadata,
                                       clone, quiescent, guard_begin, guard_end, bind, create, uuid, get_transform};
constexpr water_pami::Api pami{donor_ctor, path_ctor, path_destroy, path_assign, load, donor_destroy,
                               read, admit, published, reference_type, image + 0x6096520,
                               image + 0x610edb8, mesh_type};
constexpr NativeNasWaterScene original_source{original_scene, mesh, authored_transform};
using State = NativeNasWaterStage::State;

void initialize(Fixture& state, const Phase& observed = phase)
{
    f = &state;
    state.active_phase = observed;
    f->make_scene(original_scene, mesh);
    f->make_mesh(mesh);
    f->put(original_scene + 0x58, std::uint8_t{5});
    f->put(original_scene + 0x78, owner_cell);
    f->put(mesh + 0x5b, std::uint8_t{1});
    f->put(mesh + 0x60, owner_cell + 0x10);
    f->put(owner_cell + 0x18, original_scene + 0x28);
    f->put(owner_cell + 4, std::uint8_t{1});
    f->put(owner_cell + 8, original_collection + 0x28);
    f->put(original_collection, image + 0x60eaba0);
    f->put(descriptor, descriptor_table);
    f->put(original_text, original_text + 0x80);
    f->put(original_text + 0x80, nas_water_original_path);
    f->put(solid_text, solid_text + 0x80);
    f->put(solid_text + 0x80, solid_path);
    f->resource(original_parent, original_child);
    f->resource(solid_parent, solid_child);
    f->put(actual_request, request_type);
    f->put(actual_request + 0x10, solid + 0x28);
    f->put(actual_request + 0x18, std::uintptr_t{0x210000});
    f->put(actual_request + 0x38, std::uint32_t{0xdeadbeef});
    f->put(completion_args + 4, std::uint32_t{1});
    f->put(completion_args + 0x10, completion_list);
    f->put(completion_list, completion_value);
    f->put(completion_value + 0x10, solid);
    need(f->lease.AcquireBorrowedScene(observed, request, original_scene, read), "capture natural Scene");
    need(f->donor.Init(pami, observed, family) && f->donor.Request(observed, family), "prepare Solid donor");
}

State prepare()
{
    auto selected = api;
    selected.registration_add_return = f->registration_add_return;
    return f->stage.prepare(selected, phase, original_source, f->lease, f->donor, family, read_range, nullptr);
}

void finish()
{
    need(f->stage.release(phase, read_range, nullptr) && !f->stage.owned(), "release staged graph");
    need(f->lease.Release(phase) && f->donor.Release(phase), "release outer source and donor references");
}

void verify_pinned_image(const char* filename, std::string_view build)
{
    const bool current = build == "27031466";
    const bool updated = build == "26776744";
    std::ifstream exe(filename, std::ios::binary);
    std::array<std::uint8_t, 0x40> dos{};
    need(static_cast<bool>(exe.read(reinterpret_cast<char*>(dos.data()), dos.size())), "read DOS header");
    const auto nt = native_bytes::value_at<std::uint32_t>(dos, 0x3c);
    std::array<std::uint8_t, 24> header{};
    exe.seekg(nt);
    need(static_cast<bool>(exe.read(reinterpret_cast<char*>(header.data()), header.size()))
         && native_bytes::value_at<std::uint32_t>(header, 0) == 0x4550, "read PE header");
    const auto section_count = native_bytes::value_at<std::uint16_t>(header, 6);
    const auto optional_size = native_bytes::value_at<std::uint16_t>(header, 20);
    need(section_count > 0 && section_count <= 64 && optional_size >= 112 && optional_size <= 4096,
         "bounded PE section table");
    std::vector<std::array<std::uint32_t, 3>> sections;
    exe.seekg(static_cast<std::streamoff>(nt) + header.size() + optional_size);
    for (unsigned i = 0; i < section_count; ++i) {
        std::array<std::uint8_t, 40> section{};
        need(static_cast<bool>(exe.read(reinterpret_cast<char*>(section.data()), section.size())), "read section header");
        sections.push_back({native_bytes::value_at<std::uint32_t>(section, 12),
                            native_bytes::value_at<std::uint32_t>(section, 16),
                            native_bytes::value_at<std::uint32_t>(section, 20)});
    }
    struct DiskImage {
        std::ifstream& file;
        const std::vector<std::array<std::uint32_t, 3>>& sections;
        std::uintptr_t altered_rva = 0;
    } disk{exe, sections};
    const auto read_disk = [](void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept -> std::size_t {
        auto& image_file = *static_cast<DiskImage*>(context);
        auto& file = image_file.file;
        file.clear();
        if (at < image) return 0;
        const auto rva = at - image;
        const auto section = std::find_if(image_file.sections.begin(), image_file.sections.end(), [&](const auto& s) {
            return rva >= s[0] && rva - s[0] < s[1] && out.size() <= s[1] - (rva - s[0]);
        });
        if (section == image_file.sections.end()) return 0;
        file.seekg(static_cast<std::streamoff>((*section)[2] + rva - (*section)[0]));
        if (!file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()))) return 0;
        if (image_file.altered_rva >= rva && image_file.altered_rva - rva < out.size()) {
            out[image_file.altered_rva - rva] ^= 1u;
        }
        return out.size();
    };
    const auto& registration = current ? nas_water_27031466_registration
        : updated ? nas_water_26776744_registration : nas_water_retained_registration;
    need(matches_nas_water_registration_image(image, read_disk, &disk, registration),
         "pinned create, UUID, Add, completion and caller bytes");
    for (const auto* other : {&nas_water_retained_registration, &nas_water_26776744_registration,
                              &nas_water_27031466_registration}) {
        if (other != &registration) {
            need(!matches_nas_water_registration_image(image, read_disk, &disk, *other),
                 "other game's registration sites are refused");
        }
    }
    const auto& cleanup = current ? nas_water_27031466_retirement
        : updated ? nas_water_26776744_retirement : nas_water_retained_retirement;
    need(matches_nas_water_retirement_image(image, read_disk, &disk, cleanup),
         "pinned concrete cleanup and destruction call chain");
    for (const auto* other : {&nas_water_retained_retirement, &nas_water_26776744_retirement,
                              &nas_water_27031466_retirement}) {
        if (other != &cleanup) {
            need(!matches_nas_water_retirement_image(image, read_disk, &disk, *other),
                 "other game's cleanup sites are refused");
        }
    }
    const auto& removal = current ? nas_water_27031466_removal
        : updated ? nas_water_26776744_removal : nas_water_retained_removal;
    need(matches_nas_water_removal_image(image, read_disk, &disk, removal),
         "pinned guarded removal, queue receiver, lock methods, and owner getter slot");
    for (const auto* other : {&nas_water_retained_removal, &nas_water_26776744_removal,
                              &nas_water_27031466_removal}) {
        if (other != &removal) {
            need(!matches_nas_water_removal_image(image, read_disk, &disk, *other),
                 "other game's guarded removal sites are refused");
        }
    }
    const auto& profile = current ? nas_water_27031466_profile
        : updated ? nas_water_26776744_profile : nas_water_retained_profile;
    if (current) {
        auto reflected_setter = profile;
        reflected_setter.mesh_bind.rva = 0x38c2590;
        need(!matches_nas_water_scene_image(image, reflected_setter, read_disk, &disk),
             "the reflected pointer-value setter cannot satisfy the direct PAMI reference Bind ABI");
        disk.altered_rva = 0x38c2485;
        need(!matches_nas_water_scene_image(image, profile, read_disk, &disk),
             "a changed typed reference copy call revokes Mesh Bind admission");
        disk.altered_rva = 0x38c2479;
        need(!matches_nas_water_scene_image(image, profile, read_disk, &disk),
             "a changed direct-reference argument route revokes Mesh Bind admission");
        disk.altered_rva = 0;
        std::puts("2.06 direct PAMI setter matches; the crash's reflected setter and altered argument/copy routes are refused.");
        disk.altered_rva = 0x4019a37;
        need(!matches_nas_water_removal_image(image, read_disk, &disk, removal),
             "an altered 2.06 Core context load is refused");
        disk.altered_rva = 0;
        auto obsolete_slot = cleanup;
        obsolete_slot.cleanup_slot = nas_water_26776744_retirement.cleanup_slot;
        need(!matches_nas_water_retirement_image(image, read_disk, &disk, obsolete_slot),
             "the 2.06 token query cannot be admitted as a release");
        need(matches_nas_water_resident_cover_route(image, read_disk, &disk, AlmanacGameBuild::steam_27031466)
            && !matches_nas_water_resident_cover_route(image, read_disk, &disk, AlmanacGameBuild::steam_26776744),
             "the 2.06 PAMI path is allowed and the previous build's parser is refused");
        std::puts("2.06 stock UUID, factory, Add and completion sites matched the pinned image.");
        std::puts("2.06 Cold/Summer retirement and World destroy match the pinned image. The old cleanup slot is refused.");
        std::puts("2.06 authored PAMI route and guarded streaming removal sites match the pinned image.");
    }
    need(matches_nas_water_scene_image(image, profile, read_disk, &disk),
         "pinned Scene lifecycle, donor requests, clone, mesh binding and transform");
    for (const auto* other : {&nas_water_retained_profile, &nas_water_26776744_profile, &nas_water_27031466_profile}) {
        if (other != &profile) {
            need(!matches_nas_water_scene_image(image, *other, read_disk, &disk),
                 "other game's scene and resource sites are refused");
        }
    }
    if (current) {
        auto interior_mesh = profile.types;
        interior_mesh.mesh = 0x622ae48;
        need(!matches_nas_water_206_mesh_primary(image, interior_mesh, read_disk, &disk),
             "the prior inferred Mesh interior table is refused by its constructor publication");
        need(matches_nas_curtain_effect_206(image, read_disk, &disk, nas_curtain_27031466_scene),
             "the stock Effect constructor, native setter slots and typed inline reference match");
        auto interior_effect = nas_curtain_27031466_scene;
        interior_effect.effect = 0x616c5a8;
        need(!matches_nas_curtain_effect_206(image, read_disk, &disk, interior_effect),
             "the prior Effect interior table is refused by its constructor publication");
        disk.altered_rva = 0x38b339b;
        need(!matches_nas_water_scene_image(image, profile, read_disk, &disk),
             "a changed Mesh primary publication cannot qualify the current profile");
        disk.altered_rva = 0x3415878;
        need(!matches_nas_curtain_effect_206(image, read_disk, &disk, nas_curtain_27031466_scene),
             "a changed Effect primary publication cannot qualify the current curtain");
        disk.altered_rva = 0;
        std::puts("2.06 primary Mesh and Effect publications match; old interior tables and changed constructors are refused.");
        disk.altered_rva = 0x3ac2d73;
        need(!matches_nas_water_scene_image(image, profile, read_disk, &disk),
             "a changed child array access cannot qualify the current Scene profile");
        std::puts("2.06 Scene request and mesh bindings pass the pinned image with all Scene fields checked.");
    }
}

void verify_registration(std::uint32_t add_return)
{
    using Add = NativeNasWaterRegistration::Add;
    for (unsigned scenario = 0; scenario < 6; ++scenario) {
        Fixture state;
        state.registration_add_return = add_return;
        state.wrong_add_caller = scenario == 1;
        state.corrupt_copy = scenario == 2;
        state.reject_add = scenario == 3;
        state.skip_add = scenario == 4;
        state.wrong_uuid = scenario == 5;
        initialize(state);
        need(prepare() == State::staged, "ready detached stage");
        need(!state.stage.submit(next_phase, family, read_range, nullptr) && !state.creates, "stale generation cannot create");
        need(state.stage.submit(phase, family, read_range, nullptr) == (scenario == 0), "native route exact verdict");
        auto& registration = state.stage.registration();
        const auto receipt = registration.receipt();
        need(receipt.scene == solid && receipt.factory_attempted == !state.wrong_uuid
            && receipt.factory_returned_scene == !state.wrong_uuid, "factory receipt is independent of Add");
        const auto expected = scenario == 0 ? Add::accepted : scenario == 3 ? Add::rejected
            : scenario >= 4 ? Add::none : Add::refused;
        need(receipt.add == expected && bool(receipt.completion) == (scenario == 0 || scenario == 3)
            && !receipt.initialization_completed, "factory, Add, completion and natural Init are distinct");
        if (receipt.completion) {
            need(receipt.completion->status == (state.reject_add ? 0 : 1)
                && receipt.completion->scene_before == 0 && receipt.completion->scene_after == 5,
                "completion records exact native status and returned Scene state");
        }
        const unsigned copies = scenario == 0 || scenario == 2 || scenario == 3 ? 1 : 0;
        need(state.copied_add_destroys == copies, "balance every constructed temporary request");
        need(!state.stage.submit(phase, family, read_range, nullptr), "one-shot staged candidate");
        set_error(200);
        need(NativeNasWaterRegistration::dispatch(forwarding, image + add_return,
            reinterpret_cast<void*>(phase.manager), reinterpret_cast<void*>(actual_request), read_range, nullptr)
            && get_error() == 201, "native Add forwards normally after private route exits");
        if (state.wrong_uuid) {
            finish();
        } else {
            need(!state.stage.release_unselected_graph(phase, std::nullopt, read_range, nullptr)
                 && state.stage.owned() && state.destroyed.empty(),
                "attempted graph awaits a real retirement receipt");
        }
    }
    {
        Fixture state;
        state.skip_completion = true;
        initialize(state);
        need(prepare() == State::staged && state.stage.submit(phase, family, read_range, nullptr), "Add can return before completion");
        auto& reg = state.stage.registration();
        need(!reg.receipt().completion, "accepted Add is not completion");
        reg.initialized(keeper, completion_observer);
        state.completion_current = false;
        reg.initialized(solid, completion_observer);
        need(!reg.receipt().initialization_completed, "unrelated or stale Init cannot witness the candidate");
        state.completion_current = true;
        reg.initialized(solid, completion_observer);
        need(reg.receipt().initialization_completed && !reg.receipt().completion,
             "natural initializer return is independent of native completion");
        state.put(completion_args + 4, std::uint32_t{17});
        need(!reg.completion_enter(completion_args, 1, completion_observer, read_range, nullptr), "malformed callback args refused");
        state.put(completion_args + 4, std::uint32_t{1});
        state.put(completion_value + 0x10, keeper);
        need(!reg.completion_enter(completion_args, 1, completion_observer, read_range, nullptr), "unrelated Scene ignored");
        state.put(completion_value + 0x10, solid);
        const auto first = reg.completion_enter(completion_args, 0, completion_observer, read_range, nullptr);
        const auto second = reg.completion_enter(completion_args, 1, completion_observer, read_range, nullptr);
        need(first && second, "retain separate completion entry serials");
        state.completion_current = false;
        reg.completion_return(*second, completion_observer, read_range, nullptr);
        need(!reg.receipt().completion, "stale native World refused after forwarding");
        state.completion_current = true;
        state.put(solid + 0x58, std::uint8_t{5});
        reg.completion_return(*second, completion_observer, read_range, nullptr);
        reg.completion_return(*first, completion_observer, read_range, nullptr);
        need(reg.receipt().completion->status == 1 && reg.receipt().completion->serial == second->serial,
             "older callback return cannot replace the current receipt");
    }
}

void active_attachment(Fixture& state, std::uintptr_t address, std::uintptr_t type)
{
    state.put(address, type);
    state.put(address + 0x20, solid_scene_cell);
    state.put(address + 0x28, solid_mesh_cell);
    state.put(address + 0x64, std::uint32_t{0x100});
    state.put(address + 0x180, std::uint8_t{1});
    state.put(address + 0x190, std::uint8_t{2});
}

void verify_stage_retirement(Fixture& state);

void verify_firm_readiness()
{
    using Gate = NativeNasWaterCollisionGate;
    Fixture state;
    state.skip_completion = true;
    initialize(state);
    need(prepare() == State::staged && state.stage.submit(phase, family, read_range, nullptr), "register collision fixture");
    const auto observe = [&](const Phase& observed = phase) {
        return state.stage.ice_readiness(observed, state.donor, family, read_range, nullptr);
    };
    need(observe().gate == Gate::registration && !state.transform_calls, "Add without natural initialization waits");
    state.stage.registration().initialized(solid, completion_observer);
    need(observe().gate == Gate::scene && !state.transform_calls, "init receipt alone cannot prove collision");
    state.put(solid + 0x58, std::uint8_t{5});
    state.put(solid + 0xfd, std::uint8_t{0x18});
    state.put(solid + 0x78, owner_cell);
    state.put(solid + 0x108, collision_container);
    state.put(solid_mesh + 0x58, std::uint8_t{1});
    state.put(solid_mesh + 0x5b, std::uint8_t{1});
    state.put(solid_mesh + 0x60, solid_scene_cell);
    state.put(solid_scene_cell + 8, solid + 0x28);
    state.put(solid_mesh_cell + 8, solid_mesh + 0x28);
    state.put(collision_container, image + 0x5f93900);
    state.put(collision_container + 0x20, collision_members);
    state.put(collision_container + 0x28, std::uint32_t{1});
    state.put(collision_members, cold);
    state.put(solid_mesh + 0x240, cold);
    active_attachment(state, cold, image + nas_water_cold_vtable_rva);
    state.put(cold + 0x1b0, UINT64_MAX);
    state.put(cold + 0x1b8, std::uint64_t{0x3f8000003f800000});
    need(observe().gate == Gate::physical_role && !state.transform_calls, "Cold float lane cannot stand in for its token");
    state.put(cold + 0x1b0, cold_token);
    state.put(cold + 0x190, std::uint8_t{1});
    need(observe().gate == Gate::lifecycle, "pending activation cannot attest collision");
    state.put(cold + 0x190, std::uint8_t{2});
    state.put(cold + 0x28, solid_scene_cell);
    need(observe().gate == Gate::attachment_owner, "exact Mesh backlink required");
    state.put(cold + 0x28, solid_mesh_cell);
    state.put(collision_members, summer);
    need(observe().gate == Gate::membership, "attachment must belong to the registered container");
    state.put(collision_members, cold);

    const auto child_selector = solid_child - 0x28 + 0x39e;
    state.put(child_selector, std::uint8_t{1});
    need(observe().gate == Gate::physical_role, "requested Summer companion must have a physical token");
    state.put(collision_members + 8, summer);
    state.put(collision_container + 0x28, std::uint32_t{2});
    state.put(solid_mesh + 0x248, summer);
    active_attachment(state, summer, image + nas_water_summer_vtable_rva);
    state.put(summer + 0x1b8, summer_tokens);
    state.put(summer + 0x1c0, std::uint32_t{2});
    state.put(summer_tokens, summer_token);
    state.put(summer_tokens + 8, UINT64_MAX);
    need(observe().gate == Gate::token, "incomplete Summer array refused");
    state.put(summer_tokens + 8, summer_token + 1);
    state.put(cold + 0x1b0, UINT64_MAX);
    need(observe().gate == Gate::physical_role && !state.transform_calls, "Summer cannot replace the Solid Cold token");
    state.put(cold + 0x1b0, cold_token);

    constexpr std::uintptr_t activation_owner = 0x21c800;
    state.put(cold + 0x178,activation_owner);
    state.put(activation_owner + 0x10,std::uint8_t{0});
    const auto found = observe();
    need(found.gate == Gate::ready && found.height_delta == 0 && found.container == collision_container
        && found.attachments[0].first_token == cold_token && found.attachments[0].token_count == 1
        && found.attachments[1].first_token == summer_token && found.attachments[1].token_count == 2,
        "exact native collision role and authored height ready");
    need(found.attachments[0].lifecycle_flags == 0x100 && found.attachments[0].enabled == 1
        && found.attachments[0].state == 2 && found.attachments[0].activation_owner == activation_owner
        && found.attachments[0].activation_enabled == 0 && (found.attachments[0].read_mask & 127) == 127,
        "diagnostic preserves raw readiness and disabled activation prerequisite without changing admission");
    need(!state.stage.registration().receipt().completion && state.transform_calls == 1,
        "physical readiness uses the retained Init and attachment checks independently of completion diagnostics");
    auto completed_types=nas_water_retained_scene_types;
    completed_types.completed_firm_cold=true;
    const NativeNasWaterCollisionTarget completed_target{image,solid,solid_mesh,original_collection,
        family.parent,{solid_parent,solid_child},completed_types};
    state.put(cold+0x64,std::uint32_t{0x300});
    for (unsigned raw=0;raw<256;++raw) {
        state.put(cold+0x190,static_cast<std::uint8_t>(raw));
        const auto gate=inspect_nas_water_solid_collision(completed_target,read_range,nullptr).gate;
        if ((gate==Gate::ready)!=(raw==2 || raw==3)) std::fprintf(stderr,"raw %u gate %u\n",raw,static_cast<unsigned>(gate));
        need((gate==Gate::ready)==(raw==2 || raw==3),"new native Cold completion requires 2/3; prepared zero stays pending");
    }
    state.put(cold+0x190,std::uint8_t{2});
    state.put(cold+0x64,std::uint32_t{0x100});
    need(inspect_nas_water_solid_collision(completed_target,read_range,nullptr).gate==Gate::lifecycle,
        "current native enable lifecycle bit must remain present");
    std::puts("Current Cold completion rejects every prepared/disabled/unknown state; preserves completed 2/3.");
    need(observe(next_phase).gate == Gate::registration && state.transform_calls == 1, "stale epoch cannot call GetTransform");

    state.observed_transform.position[1] += .25f;
    const auto displaced = observe();
    need(displaced.gate == Gate::transform && displaced.height_delta == .25, "raised ice fails native-height check");
    state.observed_transform = authored_transform;
    state.observed_transform.position[0] += 1.0f;
    need(observe().gate == Gate::transform, "sideways movement cannot attest authored placement");
    state.observed_transform = authored_transform;
    state.observed_transform.rotation[3] = -1;
    state.observed_transform.position[0] += 1000;
    --state.observed_transform.tileX;
    need(observe().gate == Gate::ready, "equivalent quaternion sign and X tile are preserved");

    state.move_token_during_transform = true;
    need(observe().gate == Gate::changed, "token movement during native transform read revokes readiness");
    state.move_token_during_transform = false;
    state.put(cold + 0x1b0, cold_token);
    state.transform_loses_phase = true;
    need(observe().gate == Gate::changed, "World loss during GetTransform revokes readiness");
    state.current = true;
    state.transform_loses_phase = false;
    state.transform_available = false;
    need(observe().gate == Gate::transform, "unavailable native transform leaves collision pending");
    state.transform_available = true;
    state.source_current = false;
    need(observe().gate == Gate::ready, "current candidate and retained collection remain measurable after original removal");
    state.source_current = true;
    verify_stage_retirement(state);
}

void verify_thin_readiness()
{
    using Gate = NativeNasWaterCollisionGate;
    Fixture state;
    state.skip_completion = true;
    initialize(state);
    need(prepare() == State::staged && state.stage.submit(phase, family, read_range, nullptr),
        "register Thin with its own donor");
    state.stage.registration().initialized(solid, completion_observer);
    state.put(solid + 0x58, std::uint8_t{5});
    state.put(solid + 0xfd, std::uint8_t{0});
    state.put(solid + 0x78, owner_cell);
    state.put(solid + 0x108, collision_container);
    state.put(solid_mesh + 0x58, std::uint8_t{1});
    state.put(solid_mesh + 0x5b, std::uint8_t{1});
    state.put(solid_mesh + 0x60, solid_scene_cell);
    state.put(solid_scene_cell + 8, solid + 0x28);
    state.put(solid_mesh_cell + 8, solid_mesh + 0x28);
    state.put(collision_container, image + 0x5f93900);
    state.put(collision_container + 0x20, collision_members);
    state.put(collision_container + 0x28, std::uint32_t{1});
    state.put(collision_members, cold);
    state.put(solid_mesh + 0x240, cold);
    active_attachment(state, cold, image + nas_water_cold_vtable_rva);
    state.put(cold + 0x1b0, cold_token);
    const NativeNasWaterCollisionTarget target{image, solid, solid_mesh, original_collection,
        family.parent, {solid_parent, solid_child}};
    const auto check_roles = [&](bool cold_role, bool summer_role) {
        return inspect_nas_water_thin_collision(
            target, {{original_parent, original_child}, cold_role, summer_role}, read_range, nullptr).gate;
    };
    need(check_roles(false, false) == Gate::physical_role && check_roles(false, true) == Gate::physical_role
        && check_roles(true, true) == Gate::physical_role && check_roles(true, false) == Gate::ready,
        "Thin requires the original nonempty set of fluid roles");
    need(inspect_nas_water_solid_collision(target, read_range, nullptr).gate == Gate::scene,
        "fluid readiness is independent of Firm scene flags");
    const auto replace_after_token = +[](void* context, std::uint64_t address,
        std::span<std::uint8_t> bytes) noexcept {
        const auto copied = read_range(nullptr, address, bytes);
        auto& site = *static_cast<std::uintptr_t*>(context);
        if (copied && site && address == cold + 0x1b0) {
            f->put(site, std::uintptr_t{0});
            site = 0;
        }
        return copied;
    };
    for (const auto site : {cold, cold + 0x20, cold + 0x28}) {
        auto changed_slot = site;
        const auto original = state.get<std::uintptr_t>(site);
        const auto observed = inspect_nas_water_thin_collision(target,
            {{original_parent, original_child}, true, false}, replace_after_token, &changed_slot);
        state.put(site, original);
        need(!changed_slot && observed.gate == Gate::changed,
             "resident readiness cannot inherit a token from a retyped or detached attachment");
        need(check_roles(true, false) == Gate::ready, "a fresh physical attachment requalifies");
    }
    std::puts("Resident water refuses late changes to attachment type and Scene or mesh owner.");
    verify_stage_retirement(state);
}

std::uintptr_t expected_weak(std::uintptr_t scene)
{
    return scene == solid ? solid_weak_cell : scene == liquid ? liquid_weak_cell : source_weak_cell;
}

void* removal_weak(void* header)
{
    const auto address = f->removal_target;
    if (reinterpret_cast<std::uintptr_t>(header) != address + 0x28) {
        return nullptr;
    }
    return reinterpret_cast<void*>(expected_weak(address));
}

bool removal_ready(void* source)
{
    if (f->lose_guard_on_ready) {
        f->guard_recursion = 0;
    }
    return f->removal_quiescent && reinterpret_cast<std::uintptr_t>(source) == f->removal_target;
}

constexpr NativeNasWaterRetirement::Context retirement_phase{
    phase, 0x230018, 0x234000, 0x235000, phase.generation, phase.thread,
};

NativeNasWaterRetirement::Context observer_context()
{
    auto result = retirement_phase;
    result.observerThread = f->observer_thread;
    return result;
}

bool retirement_current(const water_retirement::Lineage& lineage, const NativeNasWaterRetirement::Context& observed)
{
    return observed.Same(retirement_phase) && observed.observerThread == f->observer_thread
        && lineage.sourceRoot == f->removal_target && lineage.collection == original_collection && f->current;
}

NativeNasWaterRetirement::Result terminal_owner(void* opaque)
{
    auto& state = *static_cast<Fixture*>(opaque);
    need(NativeNasWaterRetirement::observing_cleanup(), "exact owner call opens cleanup scope");
    const auto observed = observer_context();
    const auto target_mesh = state.removal_target == solid ? solid_mesh
        : state.removal_target == liquid ? liquid_mesh : mesh;
    const std::array attachments{state.get<std::uintptr_t>(target_mesh + 0x240),
                                 state.get<std::uintptr_t>(target_mesh + 0x248)};
    state.put(target_mesh + 0x240, std::uintptr_t{0});
    const auto caller = state.retirement_sites->cleanup_return;
    const auto other = caller == nas_water_retained_retirement.cleanup_return
        ? nas_water_26776744_retirement.cleanup_return : nas_water_retained_retirement.cleanup_return;
    NativeNasWaterRetirement::collect_cleanup(observed, attachments.front(), other);
    need(!state.active_retirement->status().observed, "another build's cleanup caller cannot publish tokens");
    for (const auto attachment : attachments) {
        if (attachment) {
            NativeNasWaterRetirement::collect_cleanup(observed, attachment, caller);
        }
    }
    const auto journal = state.active_retirement->status();
    need(journal.observed == state.expected_attachments && journal.tokens == state.expected_tokens,
         "retained attachment layout publishes exact pre-forward tokens");
    state.put(state.removal_target + 0x78, std::uintptr_t{0});
    state.put(state.removal_target + 0x3d, std::uint8_t{1});
    if (state.removal_target == (state.resident_source ? state.resident_source : original_scene)) {
        state.source_current = false;
    }
    return {0x123456789abcdef0, 551};
}

std::uintptr_t remove_scene(void* manager, const void* options, std::uint8_t pending, std::uint8_t force)
{
    ++f->removal_calls;
    need(reinterpret_cast<std::uintptr_t>(manager) == phase.manager && !pending && !force
        && field<std::uintptr_t>(options, 0) == expected_weak(f->removal_target)
        && field<std::uint8_t>(options, 8) == 1
        && field<std::uint8_t>(options, 9) == 1, "exact ready-owner removal options");
    if (f->active_retirement) {
        const auto returned = f->active_retirement->forward_owner(observer_context(), original_collection, f->removal_target, terminal_owner, f);
        need(returned.value == 0x123456789abcdef0 && returned.error == 551, "full native owner result and error preserved");
    }
    return 0;
}

bool removal_eligible(std::uintptr_t source, std::uintptr_t collection, const Phase& observed)
{
    return current(observed) && source == f->removal_target && collection == original_collection && f->removal_eligible;
}

bool removal_guarded(std::uintptr_t source, std::uintptr_t collection, const Phase& observed)
{
    return removal_eligible(source, collection, observed) && in_nas_water_removal_window(
        image, image + nas_water_guarded_consumer_return, consumer, collection, observed, read_range, nullptr);
}

void prepare_original_removal_fields(Fixture& state)
{
    state.put(original_collection + 0x58, core);
    state.put(core, image + 0x60ed268);
    state.put(core + 0xf38, std::uintptr_t{0x280000}); // A different native field.
    state.put(core + 0xf40, phase.manager);
    state.put(core + 0xf50, consumer);
    state.put(consumer + 0x38, core);
    state.put(original_scene + 0x30, source_weak_cell);
    state.put(source_weak_cell + 4, std::uint8_t{1});
    state.put(source_weak_cell + 8, original_scene + 0x28);
    state.put(original_scene + 0xfc, std::uint8_t{0x40});
}

void verify_updated_scene_and_guard(
    const NativeNasWaterSceneTypes& types, const NativeNasWaterRemovalSites& sites)
{
    Fixture state;
    initialize(state);
    prepare_original_removal_fields(state);
    constexpr std::array<std::uint8_t, 16> placement{
        0x8b, 0x87, 0xa3, 0x55, 0x54, 0, 0x6f, 0x7a, 4,
    };
    state.put(original_scene, image + types.scene);
    state.put(original_scene + types.layout.transform, authored_transform);
    state.put(original_scene + types.layout.uuid, placement);
    state.put(original_scene + types.layout.components, original_scene + 0x400);
    state.put(original_scene + types.layout.component_count, std::uint32_t{1});
    state.put(mesh, image + types.mesh);
    state.put(mesh + 0x58, std::uint8_t{1});
    state.put(mesh + 0x138, image + types.reference);
    state.put(original_parent - 0x28, image + types.parent);
    state.put(original_child - 0x28, image + types.child);
    state.put(original_collection, image + types.collection);
    state.put(core, image + sites.core_table);
    state.put(core + sites.manager_offset, phase.manager);
    state.put(core + sites.context_offset, consumer);
    need(inspect_nas_water_scene(image, original_scene, read_range, nullptr, types).has_value()
        && !inspect_nas_water_scene(image, original_scene, read_range, nullptr),
         "current Scene and embedded Mesh reference require matching types");
    need(read_nas_water_baseline(image, mesh, read_range, nullptr, types).has_value()
        && !read_nas_water_baseline(image, mesh, read_range, nullptr),
         "current resource pair passes through to collision admission");
    state.put(mesh + 0x240, baseline_attachment);
    state.put(baseline_attachment, image + types.cold);
    state.put(baseline_attachment + 0x1b0, cold_token);
    const auto baseline = read_nas_water_baseline(image, mesh, read_range, nullptr, types);
    need(baseline && baseline->cold_physical, "the current authored baseline sees its cold attachment");
    const auto replace_attachment = +[](void* argument, std::uint64_t at,
        std::span<std::uint8_t> bytes) noexcept -> std::size_t {
        const auto copied = read_range(nullptr, at, bytes);
        if (copied && at == baseline_attachment + 0x1b0) {
            auto& selected = *static_cast<std::uintptr_t*>(argument);
            if (selected) {
                f->put(selected, std::uintptr_t{0});
                selected = 0;
            }
        }
        return copied;
    };
    for (auto address : {mesh + 0x240, original_parent - 0x28 + 0x90, baseline_attachment}) {
        const auto original = state.get<std::uintptr_t>(address);
        auto trigger = address;
        const auto unavailable = read_nas_water_baseline(image, mesh, replace_attachment, &trigger, types);
        state.put(address, original);
        need(!trigger && !unavailable, "baseline must refuse an attachment or resource replaced during token capture");
        need(read_nas_water_baseline(image, mesh, read_range, nullptr, types) == baseline,
             "a fresh unchanged baseline must still qualify");
    }
    state.put(mesh + 0x248, baseline_attachment);
    need(!read_nas_water_baseline(image, mesh, read_range, nullptr, types),
         "duplicate attachment cannot establish baseline roles");
    state.put(mesh + 0x240, std::uintptr_t{0});
    state.put(mesh + 0x248, std::uintptr_t{0});
    std::puts("Authored water baseline refuses late slot, type and resource changes and duplicate attachments.");
    state.put(original_child - 0x28, image + nas_water_retained_scene_types.child);
    need(!read_nas_water_baseline(image, mesh, read_range, nullptr, types),
         "refuse a stale mesh resource type");
    const auto read_guard = +[](void* context, std::uint64_t at, std::span<std::uint8_t> bytes) noexcept -> std::size_t {
        const auto& selected = *static_cast<NativeNasWaterRemovalSites*>(context);
        const auto guard = image + selected.guard;
        if (at == guard + 0x14 && bytes.size() == sizeof(std::int32_t)) {
            store(bytes.data(), 0, f->guard_recursion);
            return bytes.size();
        }
        if (bytes.size() == sizeof(std::uintptr_t)) {
            const auto value = at == guard ? guard_table : at == guard_table + 8 ? image + selected.enter
                : at == guard_table + 0x10 ? image + selected.leave : at == guard + 0x18 ? f->guard_thread : 0;
            if (value) {
                store(bytes.data(), 0, value);
                return bytes.size();
            }
        }
        return read_range(nullptr, at, bytes);
    };
    auto selected = sites;
    const auto admitted = [&] {
        return in_nas_water_removal_window(image, image + sites.consumer_return, consumer,
                                           original_collection, phase, read_guard, &selected, selected);
    };
    need(admitted(), "the updated caller can retire a Scene inside the typed collection and lock");
    state.put(core + sites.manager_offset, std::uintptr_t{0});
    need(!admitted(), "the current Core must own the manager at its exact slot");
    state.put(core + sites.manager_offset, phase.manager);
    state.put(core + sites.context_offset, std::uintptr_t{0});
    need(!admitted(), "the current Core must own the streaming context at its exact slot");
    state.put(core + sites.context_offset, consumer);
    state.guard_thread = phase.thread + 1;
    need(!admitted(), "the updated caller must own the streaming lock");
    state.guard_thread = phase.thread;
    state.put(consumer + 0x38, std::uintptr_t{0x280000});
    need(!admitted(), "the updated consumer must retain the collection's core");
    state.put(original_scene, scene_type);
    finish();
}

void verify_guarded_removal()
{
    Fixture state;
    initialize(state);
    prepare_original_removal_fields(state);
    need(!in_nas_water_removal_window(image, image + nas_water_guarded_consumer_return + 1, consumer,
        original_collection, phase, read_range, nullptr), "only the native streaming consumer caller qualifies");
    need(removal_guarded(original_scene, original_collection, phase), "typed core and actual queue manager under streaming lock");

    water_scene_graph::Owner level;
    const water_scene_graph::OwnerApi owner_api{request, current, image + 0x60eaba0};
    need(level.Acquire(owner_api, phase, state.lease, read), "retain original level");
    const NativeNasWaterRemoval::Api removal_api{image, request, removal_weak, removal_ready, removal_owner,
                                                 remove_scene, current, removal_eligible, removal_guarded};
    NativeNasWaterRemoval removal;
    need(removal.prepare(removal_api, phase, state.lease, level, read_range, nullptr) && removal.owned(),
         "prepare using Scene getter slot +410 and Core manager +f40");
    const auto submit = [&] { return removal.submit(phase, state.lease, level, read_range, nullptr); };
    state.guard_thread = phase.thread + 1;
    need(!submit() && !removal.attempted(), "foreign streaming lock owner refused");
    state.guard_thread = phase.thread;
    state.put(consumer + 0x38, std::uintptr_t{0x280000});
    need(!submit() && !removal.attempted(), "different native consumer core refused");
    state.put(consumer + 0x38, core);
    state.removal_eligible = false;
    need(!submit() && !removal.attempted(), "replacement readiness and journal are host gates");
    state.removal_eligible = true;
    state.lose_guard_on_ready = true;
    need(!submit() && !removal.attempted() && state.removal_calls == 0, "guard rechecked immediately before call");
    state.lose_guard_on_ready = false;
    state.guard_recursion = 1;
    state.removal_quiescent = false;
    need(!submit(), "native source quiescence checked");
    state.removal_quiescent = true;
    need(submit() && removal.attempted() && state.removal_calls == 1 && !submit(), "one qualified producer call");
    need(!removal.release(next_phase) && removal.release(phase), "release weak-only request in its owning phase");
    need(level.Release(phase) && state.lease.Release(phase) && state.donor.Release(phase), "release retained fixture");
}

NativeNasWaterRetirement::Api retirement_api()
{
    const auto& sites = *f->retirement_sites;
    return {
        {image, request, removal_weak, removal_ready, removal_owner, remove_scene,
         current, removal_eligible, removal_guarded},
        {read, retirement_current, scene_type, mesh_type, image + sites.cold_table,
         image + sites.summer_table, nullptr, retirement_current,
         water_cold_tokens::Layout::SingleToken20405, sites.cleanup_return},
        &sites,
    };
}

void verify_resident_replacement(IceCover original, const Family& replacement)
{
    using Gate = NativeNasWaterCollisionGate;
    family = replacement;
    Fixture state;
    initialize(state);
    prepare_original_removal_fields(state);

    const auto original_container = baseline_attachment + 0x300;
    const auto original_members = original_container + 0x80;
    state.put(mesh + 0x58, std::uint8_t{1});
    state.put(original_scene + 0xfd, static_cast<std::uint8_t>(original >= IceCover::thick ? 0x18 : 0));
    state.put(original_scene + 0x108, original_container);
    state.put(original_container, image + 0x5f93900);
    state.put(original_container + 0x20, original_members);
    state.put(original_container + 0x28, std::uint32_t{1});
    state.put(original_members, baseline_attachment);
    state.put(mesh + 0x240, baseline_attachment);
    active_attachment(state, baseline_attachment, image + nas_water_cold_vtable_rva);
    state.put(baseline_attachment + 0x20, owner_cell + 0x10);
    state.put(baseline_attachment + 0x28, owner_cell + 0x20);
    state.put(owner_cell + 0x28, mesh + 0x28);
    state.put(baseline_attachment + 0x1b0, cold_token + 2);

    NativeNasWaterStage::Resident resident{original, nas_water_original_path, {original_parent, original_child}};
    const auto prepare_resident = [&] {
        return state.stage.prepare(api, phase, original_source, state.lease, state.donor, family,
                                   read_range, nullptr, &resident);
    };
    resident.resources.child = solid_child;
    need(prepare_resident() == State::waiting && !state.binds,
        "a different resident resource pair cannot start replacement");
    resident.resources.child = original_child;
    need(prepare_resident() == State::staged && state.stage.submit(phase, family, read_range, nullptr),
        "stage and register a donor for the exact current resident");
    state.stage.registration().initialized(solid, completion_observer);
    state.put(solid + 0x58, std::uint8_t{5});
    state.put(solid + 0xfd, static_cast<std::uint8_t>(family.mode >= 2 ? 0x18 : 0));
    state.put(solid + 0x78, owner_cell);
    state.put(solid + 0x108, collision_container);
    state.put(solid_mesh + 0x58, std::uint8_t{1});
    state.put(solid_mesh + 0x5b, std::uint8_t{1});
    state.put(solid_mesh + 0x60, solid_scene_cell);
    state.put(solid_scene_cell + 8, solid + 0x28);
    state.put(solid_mesh_cell + 8, solid_mesh + 0x28);
    state.put(collision_container, image + 0x5f93900);
    state.put(collision_container + 0x20, collision_members);
    state.put(collision_container + 0x28, std::uint32_t{1});
    state.put(collision_members, cold);
    state.put(solid_mesh + 0x240, cold);
    active_attachment(state, cold, image + nas_water_cold_vtable_rva);
    state.put(cold + 0x1b0, UINT64_MAX);
    const auto ready = [&] { return state.stage.ice_readiness(phase, state.donor, family, read_range, nullptr).gate; };
    const auto configure = [&] {
        return state.stage.prepare_original_retirement(retirement_api(), retirement_phase, state.lease,
                                                       state.donor, family, read_range, nullptr);
    };
    const auto submit = [&] {
        return state.stage.submit_original_retirement(retirement_phase, state.lease, state.donor,
                                                      family, read_range, nullptr);
    };
    need(ready() == Gate::physical_role && !configure(), "missing replacement physics holds the source in place");
    state.put(cold + 0x1b0, cold_token);
    need(ready() == Gate::ready && configure(), "candidate and current physical owners are ready");
    state.put(mesh + 0x168, solid_parent);
    need(!submit() && !state.removal_calls, "a resident rebind after preparation cancels removal");
    state.put(mesh + 0x168, original_parent);
    state.put(cold + 0x20, owner_cell + 0x10);
    need(!submit() && !state.removal_calls, "attachment owned by the old Scene cannot commit");
    state.put(cold + 0x20, solid_scene_cell);
    state.active_retirement = &state.stage.original_retirement();
    state.expected_attachments = state.expected_tokens = 1;
    need(submit() && state.removal_calls == 1 && !state.stage.finish_original_retirement(retirement_phase),
        "wait for actual source-body destruction before calling the replacement current");
    water_scene_lease::Lease destination;
    NativeNasWaterScene adopted{};
    NativeNasWaterStage::Resident adopted_identity{};
    const auto adopt = [&] {
        return state.stage.adopt_replacement(retirement_phase, state.donor, family, destination,
                                            adopted, adopted_identity, read_range, nullptr);
    };
    need(!adopt() && !destination.Owned(), "adoption waits for actual source-body destruction");
    const std::array retired{cold_token + 2};
    state.active_retirement->destroyed(retirement_phase, retirement_phase, retirement_phase.world, retired);
    need(state.stage.finish_original_retirement(retirement_phase) && ready() == Gate::ready
        && !state.stage.prepare_liquid(phase, read_range, nullptr),
        "replacement remains ready and a former cover cannot be cloned as liquid");
    const auto completion = state.stage.registration().completion_enter(
        completion_args, 1, completion_observer, read_range, nullptr);
    need(completion.has_value(), "hold a late completion for the previous registration");
    need(adopt() && adopted.scene == solid && adopted.mesh == solid_mesh
        && adopted_identity.cover == static_cast<IceCover>(family.mode) && adopted_identity.parent_path == family.parent
        && adopted_identity.resources == NativeNasWaterResourcePair{solid_parent, solid_child}
        && destination.Scene(phase, read) == solid && !state.stage.owned() && state.stage.ice_mode() == -1
        && !state.stage.original_retirement().attempted()
        && state.stage.original_retirement().origin() == NativeNasWaterRetirement::Origin::none,
        "adopt the exact registered graph and recycle the attempt with its original source gone");
    state.stage.registration().completion_return(*completion, completion_observer, read_range, nullptr);
    need(!state.stage.registration().receipt().scene && !state.stage.registration().receipt().completion,
        "a late completion cannot repopulate the recycled slot");
    need(destination.Release(phase) && state.lease.Release(phase) && state.donor.Release(phase),
        "release fixture references");
}

void publish_resident_collision(Fixture& state, const NativeNasWaterScene& sample, IceCover cover, std::uint64_t token)
{
    const bool first = sample.scene == original_scene;
    const bool second = sample.scene == solid;
    const auto scene_cell = first ? owner_cell + 0x10 : second ? solid_scene_cell : liquid_scene_cell;
    const auto mesh_cell = first ? owner_cell + 0x20 : second ? solid_mesh_cell : liquid_mesh_cell;
    const auto attachment = first ? baseline_attachment : second ? cold : liquid_attachment;
    const auto container = first ? baseline_attachment + 0x300 : second ? collision_container : liquid_container;
    const auto members = container + 0x80;
    const auto weak = expected_weak(sample.scene);

    state.put(sample.scene + 0x58, std::uint8_t{5});
    state.put(sample.scene + 0xfc, std::uint8_t{0x40});
    state.put(sample.scene + 0xfd, static_cast<std::uint8_t>(cover >= IceCover::thick ? 0x18 : 0));
    state.put(sample.scene + 0x30, weak);
    state.put(weak + 4, std::uint8_t{1});
    state.put(weak + 8, sample.scene + 0x28);
    state.put(sample.scene + 0x78, owner_cell);
    state.put(sample.scene + 0x108, container);
    state.put(sample.mesh + 0x58, std::uint8_t{1});
    state.put(sample.mesh + 0x5b, std::uint8_t{1});
    state.put(sample.mesh + 0x60, scene_cell);
    state.put(scene_cell + 8, sample.scene + 0x28);
    state.put(mesh_cell + 8, sample.mesh + 0x28);
    state.put(container, image + 0x5f93900);
    state.put(container + 0x20, members);
    state.put(container + 0x28, std::uint32_t{1});
    state.put(members, attachment);
    state.put(sample.mesh + 0x240, attachment);
    active_attachment(state, attachment, image + nas_water_cold_vtable_rva);
    state.put(attachment + 0x20, scene_cell);
    state.put(attachment + 0x28, mesh_cell);
    state.put(attachment + 0x1b0, token);
}

void verify_same_bank_sequence(IceCover startup)
{
    using Gate = NativeNasWaterCollisionGate;
    Fixture state;
    family = thick_family;
    initialize(state);
    need(state.donor.Release(phase), "switch from fixture setup to exact selected donor");
    prepare_original_removal_fields(state);
    state.resource(open_parent, open_child);
    state.put(open_text, open_text + 0x80);
    state.put(open_text + 0x80, open_path);
    state.expected_attachments = state.expected_tokens = 1;

    NativeNasWaterScene source = original_source;
    NativeNasWaterStage::Resident identity{startup, nas_water_original_path, {original_parent, original_child}};
    water_scene_lease::Lease adopted_leases[2];
    auto* held = &state.lease;
    std::optional<NativeNasWaterRegistration::CompletionEntry> first_add;
    publish_resident_collision(state, source, identity.cover, cold_token);
    for (std::uint64_t step = 0; step < 3; ++step) {
        const bool turn = step % 2 != 0;
        family = identity.cover == IceCover::open ? thick_family : open_family;
        const auto next_cover = static_cast<IceCover>(family.mode);
        const auto target_parent = next_cover == IceCover::open ? open_parent : solid_parent;
        const auto target_child = next_cover == IceCover::open ? open_child : solid_child;
        const NativeNasWaterScene target{turn ? liquid : solid, turn ? liquid_mesh : solid_mesh, authored_transform};
        state.resident_source = source.scene;
        state.resident_source_mesh = source.mesh;
        state.removal_target = source.scene;
        state.resident_target = target.scene;
        state.resident_target_mesh = target.mesh;
        state.donor_parent = target_parent;
        state.donor_text = next_cover == IceCover::open ? open_text : solid_text;
        state.source_current = true;
        state.skip_completion = step == 2;
        need(state.donor.Init(pami, phase, family) && state.donor.Request(phase, family),
            "new save requests the opposite independently named donor");
        need(state.stage.prepare(api, phase, source, *held, state.donor, family,
                                 read_range, nullptr, &identity) == State::staged
             && state.stage.submit(phase, family, read_range, nullptr),
             "the same stage can register again from a previously adopted resident");

        auto& registration = state.stage.registration();
        if (state.skip_completion) {
            need(first_add.has_value() && first_add->target.scene == target.scene,
                "fixture reuses the first allocation for a newer request");
            registration.completion_return(*first_add, completion_observer, read_range, nullptr);
            need(!registration.receipt().completion, "same address from an older Add cannot satisfy newer registration");
        }
        registration.initialized(target.scene, completion_observer);
        publish_resident_collision(state, target, next_cover, cold_token + step + 1);
        if (step == 0) {
            first_add = registration.completion_enter(completion_args, 1, completion_observer, read_range, nullptr);
        }

        const auto configure = [&] {
            return state.stage.prepare_original_retirement(retirement_api(), retirement_phase, *held, state.donor,
                                                           family, read_range, nullptr);
        };
        const auto remove_previous = [&] {
            return state.stage.submit_original_retirement(retirement_phase, *held, state.donor,
                                                          family, read_range, nullptr);
        };
        need(configure(), "exact registered replacement admits guarded removal of the previous resident");
        state.current = false;
        need(!remove_previous() && state.removal_calls == step, "a World replacement holds the previous body");
        state.current = true;
        state.active_retirement = &state.stage.original_retirement();
        need(remove_previous() && state.removal_calls == step + 1, "one guarded removal for this resident");
        const std::array wrong_token{cold_token + step + 1};
        state.active_retirement->destroyed(retirement_phase, retirement_phase, retirement_phase.world, wrong_token);
        need(!state.stage.finish_original_retirement(retirement_phase), "replacement collision does not retire source collision");
        const std::array retired{cold_token + step};
        state.active_retirement->destroyed(retirement_phase, retirement_phase, retirement_phase.world, retired);
        need(state.stage.finish_original_retirement(retirement_phase), "receive original body destruction in the same World");

        auto& next = adopted_leases[turn];
        need(state.stage.ice_readiness(phase, state.donor, family, read_range, nullptr).gate == Gate::ready
            && state.stage.adopt_replacement(retirement_phase, state.donor, family, next,
                                             source, identity, read_range, nullptr),
            "handoff to the alternate lease without changing World, collection or waterline");
        need(source.scene == target.scene && source.mesh == target.mesh && identity.cover == next_cover
            && identity.resources == NativeNasWaterResourcePair{target_parent, target_child}
            && next.Scene(phase, read) == target.scene && !state.stage.owned(),
            "handoff publishes the donor pair of the newly active resident");
        need(held->Release(phase) && state.donor.Release(phase), "release the previous lease after adoption");
        held = &next;
    }
    need(held->Release(phase) && state.removal_calls == 3 && state.creates == 3,
        "three successive transitions in one World each have one Add and one old-body removal");
}

void verify_stage_retirement(Fixture& state)
{
    prepare_original_removal_fields(state);
    state.put(mesh + 0x240, baseline_attachment);
    state.put(baseline_attachment, image + nas_water_cold_vtable_rva);
    state.put(baseline_attachment + 0x1b0, cold_token + 2);
    const auto configure = [&] {
        return state.stage.prepare_original_retirement(retirement_api(), retirement_phase, state.lease,
                                                       state.donor, family, read_range, nullptr);
    };
    const auto submit = [&] {
        return state.stage.submit_original_retirement(retirement_phase, state.lease, state.donor,
                                                      family, read_range, nullptr);
    };
    state.put(cold + 0x1b0, UINT64_MAX);
    need(!configure() && !state.stage.original_retirement().tracking(), "no original retirement without ready ice");
    state.put(cold + 0x1b0, cold_token);
    need(configure() && state.stage.original_retirement().tracks(original_scene), "ready ice admits exact original journal");
    const auto baseline = state.stage.baseline();
    need(baseline && baseline->resources == NativeNasWaterResourcePair{original_parent, original_child}
        && baseline->cold_physical && !baseline->summer_physical,
        "thaw baseline preserves the original resource pair and original collision roles");
    state.observed_transform.position[1] += .25f;
    need(!submit() && !state.removal_calls, "candidate height is rechecked before guarded retirement");
    state.observed_transform = authored_transform;
    state.guard_recursion = 0;
    need(!submit() && !state.removal_calls, "ready candidate alone supplies no guarded removal window");
    state.guard_recursion = 1;
    state.active_retirement = &state.stage.original_retirement();
    state.expected_attachments = state.expected_tokens = 1;
    need(submit() && state.removal_calls == 1 && !state.stage.finish_original_retirement(retirement_phase),
         "original owner return is not physical retirement");
    need(!state.stage.prepare_liquid(phase, read_range, nullptr), "liquid clone waits for original token destruction");
    const std::array old_token{cold_token + 2};
    state.active_retirement->destroyed(retirement_phase, retirement_phase, retirement_phase.world, old_token);
    need(state.stage.finish_original_retirement(retirement_phase) && !state.source_current,
         "original retirement leaves the native keeper and collection intact");

    const auto restored = [&] { return state.stage.liquid_readiness(phase, read_range, nullptr); };
    need(!state.stage.prepare_liquid(next_phase, read_range, nullptr), "wrong epoch cannot clone liquid");
    need(state.stage.prepare_liquid(phase, read_range, nullptr) && state.clones == 3 && state.binds == 1
        && state.get<std::uintptr_t>(liquid_mesh + 0x168) == original_parent, "liquid retains original PAMI without rebinding");
    need(state.stage.submit_liquid(phase, read_range, nullptr) && state.stage.liquid_registration().receipt().scene == liquid
        && state.stage.registration().receipt().scene == solid && state.creates == 2,
        "liquid registers with the retained collection after the natural original is gone");
    need(restored().gate == NativeNasWaterCollisionGate::registration
        && !state.stage.prepare_solid_retirement(retirement_api(), retirement_phase, read_range, nullptr),
        "liquid Add is not sufficient to retire the ice");
    state.stage.liquid_registration().initialized(liquid, completion_observer);
    state.put(liquid + 0x58, std::uint8_t{5});
    state.put(liquid + 0x78, owner_cell);
    state.put(liquid + 0x108, liquid_container);
    state.put(liquid_mesh + 0x58, std::uint8_t{1});
    state.put(liquid_mesh + 0x5b, std::uint8_t{1});
    state.put(liquid_mesh + 0x60, liquid_scene_cell);
    state.put(liquid_scene_cell + 8, liquid + 0x28);
    state.put(liquid_mesh_cell + 8, liquid_mesh + 0x28);
    state.put(liquid_container, image + 0x5f93900);
    state.put(liquid_container + 0x20, liquid_members);
    state.put(liquid_container + 0x28, std::uint32_t{1});
    state.put(liquid_members, liquid_attachment);
    state.put(liquid_mesh + 0x240, liquid_attachment);
    active_attachment(state, liquid_attachment, image + nas_water_cold_vtable_rva);
    state.put(liquid_attachment + 0x20, liquid_scene_cell);
    state.put(liquid_attachment + 0x28, liquid_mesh_cell);
    state.put(liquid_attachment + 0x1b0, UINT64_MAX);
    need(restored().gate == NativeNasWaterCollisionGate::physical_role, "liquid must restore the original physical role");
    state.put(liquid_attachment + 0x1b0, cold_token + 4);
    state.put(liquid_mesh + 0x168, solid_parent);
    need(restored().gate == NativeNasWaterCollisionGate::resource, "restoration cannot use the Solid resource");
    state.put(liquid_mesh + 0x168, original_parent);
    need(restored().gate == NativeNasWaterCollisionGate::ready, "registered liquid role and height are current");

    state.removal_target = solid;
    state.put(solid + 0x30, solid_weak_cell);
    state.put(solid_weak_cell + 4, std::uint8_t{1});
    state.put(solid_weak_cell + 8, solid + 0x28);
    state.put(solid + 0xfc, std::uint8_t{0x40});
    state.active_retirement = &state.stage.solid_retirement();
    state.expected_attachments = family.mode == 1 ? 1 : 2;
    state.expected_tokens = family.mode == 1 ? 1 : 3;
    need(state.stage.prepare_solid_retirement(retirement_api(), retirement_phase, read_range, nullptr),
         "ready restored liquid admits ice retirement");
    state.observed_transform.position[1] += .25f;
    need(!state.stage.submit_solid_retirement(retirement_phase, read_range, nullptr) && state.removal_calls == 1,
        "guarded thaw rechecks the restored liquid height");
    state.observed_transform = authored_transform;
    need(state.stage.submit_solid_retirement(retirement_phase, read_range, nullptr) && state.removal_calls == 2
        && !state.stage.finish_solid_retirement(retirement_phase), "ice references wait for all native token receipts");
    const std::array ice_tokens{cold_token, summer_token, summer_token + 1};
    state.active_retirement->destroyed(retirement_phase, retirement_phase, retirement_phase.world,
        std::span(ice_tokens).first(state.expected_tokens));
    need(state.stage.finish_solid_retirement(retirement_phase) && restored().gate == NativeNasWaterCollisionGate::ready
        && std::ranges::find(state.destroyed, solid) != state.destroyed.end()
        && std::ranges::find(state.destroyed, liquid) == state.destroyed.end(),
        "thaw completes only after ice retirement and keeps the liquid graph resident");

    const auto observed_collection = state.stage.observe_collection(phase, read_range, nullptr);
    need(observed_collection.Collection(read) == original_collection,
         "retained collection outlives the original Scene's owner slot");
    state.put(observed_collection.cell + 8, std::uintptr_t{0});
    need(!observed_collection.Collection(read), "the witness refuses a replaced weak cell");
    state.put(observed_collection.cell + 8, observed_collection.header);
    const auto release = [&](const NativeNasWaterRetirement::Context& context, water_scene_graph::Current allow) {
        return state.stage.release_before_shutdown(context, allow, read_range, nullptr);
    };
    const auto other_thread = [&] {
        auto context = retirement_phase;
        ++context.observerThread;
        return context;
    }();
    need(!release(other_thread, current) && !release(retirement_phase, +[](const Phase&) { return false; })
        && state.stage.owned(), "unqualified drain preserves the resident graph");
    need(release(retirement_phase, current) && !state.stage.owned() && state.removal_calls == 2,
         "qualified pre-World drain releases plugin leases without another native removal");
    const auto released = state.destroyed.size();
    need(release(retirement_phase, current) && state.destroyed.size() == released,
         "replayed pre-World drain cannot release any native request twice");
}

void verify_rearm_after_pre_world()
{
    family = thick_family;
    Fixture old;
    initialize(old);
    prepare_original_removal_fields(old);
    publish_resident_collision(old, original_source, IceCover::open, cold_token);
    const NativeNasWaterStage::Resident initial{IceCover::open, nas_water_original_path, {original_parent, original_child}};
    need(old.stage.prepare(api, phase, original_source, old.lease, old.donor, family, read_range, nullptr, &initial)
        == State::staged && old.stage.submit(phase, family, read_range, nullptr), "first World entered live river update");
    const NativeNasWaterScene target{solid, solid_mesh, authored_transform};
    old.stage.registration().initialized(solid, completion_observer);
    publish_resident_collision(old, target, IceCover::thick, cold_token + 1);
    need(old.stage.prepare_original_retirement(retirement_api(), retirement_phase, old.lease, old.donor,
                                              family, read_range, nullptr),
         "old World has an armed pending source journal");
    old.active_retirement = &old.stage.original_retirement();
    old.expected_attachments = old.expected_tokens = 1;
    need(old.stage.submit_original_retirement(retirement_phase, old.lease, old.donor, family, read_range, nullptr)
        && !old.stage.finish_original_retirement(retirement_phase),
         "pre-World may occur while source-token destruction is still pending");
    const auto late = old.stage.registration().completion_enter(completion_args, 1, completion_observer, read_range, nullptr);
    need(late.has_value(), "hold an old-generation completion");
    need(old.stage.release_before_shutdown(retirement_phase, current, read_range, nullptr)
        && !old.stage.owned() && !old.stage.original_retirement().tracking()
        && !old.stage.original_retirement().status().armed && !old.stage.registration().receipt().scene
        && old.removal_calls == 1, "qualified drain discards incomplete receipts after releasing all owned references");
    need(old.lease.Release(phase) && old.donor.Release(phase), "release outer references in the first World");

    Fixture next;
    initialize(next, next_phase);
    need(old.stage.prepare(api, phase, original_source, next.lease, next.donor, family, read_range, nullptr, &initial)
        == State::waiting && !next.clones, "stale World cannot reuse the drained stage");
    old.stage.registration().completion_return(*late, completion_observer, read_range, nullptr);
    need(!old.stage.registration().receipt().completion, "late old-World completion cannot arm a new stage");
    need(old.stage.prepare(api, next_phase, original_source, next.lease, next.donor, family, read_range, nullptr, &initial)
        == State::staged && next.clones == 2,
         "the same stage prepares in a new World generation while native addresses are reused");
    need(old.stage.release(next_phase, read_range, nullptr) && next.lease.Release(next_phase) && next.donor.Release(next_phase),
         "new generation drains independently");
    std::puts("Nas river stage recovered after a qualified World drain with an unfinished retirement.");
}

void verify_precommit_rollback()
{
    for (const bool registered : {false, true}) {
        Fixture state;
        state.reject_add = !registered;
        state.skip_completion = true;
        initialize(state);
        prepare_original_removal_fields(state);
        constexpr std::uintptr_t baseline_container = 0x213b00, baseline_members = 0x213c00;
        constexpr std::uintptr_t baseline_mesh_cell = 0x206140;
        state.put(original_scene + 0x108, baseline_container);
        state.put(baseline_container, image + 0x5f93900);
        state.put(baseline_container + 0x20, baseline_members);
        state.put(baseline_container + 0x28, std::uint32_t{1});
        state.put(baseline_members, baseline_attachment);
        state.put(mesh + 0x58, std::uint8_t{1});
        state.put(mesh + 0x240, baseline_attachment);
        active_attachment(state, baseline_attachment, image + nas_water_cold_vtable_rva);
        state.put(baseline_mesh_cell + 8, mesh + 0x28);
        state.put(baseline_attachment + 0x20, owner_cell + 0x10);
        state.put(baseline_attachment + 0x28, baseline_mesh_cell);
        state.put(baseline_attachment + 0x1b0, cold_token + 2);
        need(prepare() == State::staged && state.stage.submit(phase, family, read_range, nullptr) == registered,
             "stage one known Solid candidate without removing the original");
        const auto discard = [&] { return state.stage.discard_detached_solid(phase, state.lease, read_range, nullptr); };
        if (!registered) {
            state.put(solid + 0x78, owner_cell);
            need(!discard(), "an Add refusal with a native owner is not a detached candidate");
            state.put(solid + 0x78, std::uintptr_t{0});
            state.observed_transform.position[1] += .25f;
            need(!discard(), "rollback checks that original water stays at authored height");
            state.observed_transform = authored_transform;
            need(discard() && state.stage.finish_solid_retirement(retirement_phase) && !state.removal_calls,
                 "detached rejected Solid releases without native removal");
        } else {
            need(!discard(), "accepted registration requires guarded retirement");
            state.removal_target = solid;
            state.put(solid + 0x78, owner_cell);
            state.put(solid + 0x30, solid_weak_cell);
            state.put(solid_weak_cell + 4, std::uint8_t{1});
            state.put(solid_weak_cell + 8, solid + 0x28);
            state.put(solid + 0xfc, std::uint8_t{0x40});
            state.put(solid_mesh + 0x240, cold);
            state.put(cold, image + nas_water_cold_vtable_rva);
            state.put(cold + 0x1b0, cold_token);
            state.active_retirement = &state.stage.solid_retirement();
            state.expected_attachments = state.expected_tokens = 1;
            need(state.stage.prepare_solid_rollback(retirement_api(), retirement_phase, state.lease, read_range, nullptr),
                 "still-resident original is the rollback target");
            state.put(baseline_attachment + 0x1b0, UINT64_MAX);
            need(!state.stage.submit_solid_rollback(retirement_phase, state.lease, read_range, nullptr) && !state.removal_calls,
                 "guarded rollback refuses a changed original collision role");
            state.put(baseline_attachment + 0x1b0, cold_token + 2);
            need(state.stage.submit_solid_rollback(retirement_phase, state.lease, read_range, nullptr)
                && !state.stage.finish_solid_retirement(retirement_phase), "registered rollback waits for the actual ice token");
            const std::array retired{cold_token};
            state.active_retirement->destroyed(retirement_phase, retirement_phase, retirement_phase.world, retired);
            need(state.stage.finish_solid_retirement(retirement_phase) && state.removal_calls == 1,
                 "registered rollback retires the ice alone");
        }
        need(state.source_current && state.get<std::uintptr_t>(original_scene + 0x78) == owner_cell
            && state.get<std::uint64_t>(baseline_attachment + 0x1b0) == cold_token + 2,
            "original water, collection, and collision remain resident");
    }
}

void verify_resident_rollback_rearm()
{
    family = thick_family;
    for (const bool registered : {false,true}) {
        Fixture state;
        state.reject_add = !registered;
        state.skip_completion = true;
        initialize(state);
        prepare_original_removal_fields(state);
        state.resident_source = original_scene;
        state.resident_source_mesh = mesh;
        state.resident_target = solid;
        state.resident_target_mesh = solid_mesh;
        publish_resident_collision(state, original_source, IceCover::open, cold_token + 2);
        const NativeNasWaterStage::Resident baseline{IceCover::open, nas_water_original_path, {original_parent, original_child}};
        const auto prepare_resident = [&] {
            return state.stage.prepare(api, phase, original_source, state.lease, state.donor, family,
                                       read_range, nullptr, &baseline);
        };
        const auto rearm = [&] {
            return state.stage.rearm_resident_after_rollback(retirement_phase, state.lease, read_range, nullptr);
        };
        need(prepare_resident() == State::staged && state.stage.submit(phase, family, read_range, nullptr) == registered,
             "stage the failing replacement against a qualified resident baseline");
        const auto late = state.stage.registration().completion_enter(
            completion_args, 1, completion_observer, read_range, nullptr);
        need(late.has_value(), "hold one completion from the failed replacement");
        need(!rearm(), "an unresolved registration must keep its stage");
        if (registered) {
            const NativeNasWaterScene target{solid, solid_mesh, authored_transform};
            publish_resident_collision(state, target, IceCover::thick, cold_token);
            state.active_retirement = &state.stage.solid_retirement();
            state.removal_target = solid;
            state.expected_attachments = state.expected_tokens = 1;
            need(state.stage.prepare_solid_rollback(retirement_api(), retirement_phase, state.lease, read_range, nullptr)
                && state.stage.submit_solid_rollback(retirement_phase, state.lease, read_range, nullptr)
                && !state.stage.finish_solid_retirement(retirement_phase) && !rearm(),
                 "do not recycle an attached candidate before its native destruction receipt");
            const std::array retired{cold_token};
            state.active_retirement->destroyed(retirement_phase, retirement_phase, retirement_phase.world, retired);
            need(state.stage.finish_solid_retirement(retirement_phase), "the rolled-back candidate is retired");
        } else {
            need(state.stage.discard_detached_solid(phase, state.lease, read_range, nullptr),
                 "the rejected, detached candidate is released");
        }
        state.put(baseline_attachment + 0x1b0, UINT64_MAX);
        need(!rearm(), "a completed rollback cannot rearm against a changed baseline");
        state.put(baseline_attachment + 0x1b0, cold_token + 2);
        need(rearm() && !state.stage.owned() && state.stage.ice_mode() == -1
             && !state.stage.registration().receipt().scene && !state.stage.solid_retirement().attempted(),
             "completed resident rollback must free the stage while the same baseline is current");
        need(state.get<std::uintptr_t>(original_scene + 0x78) == owner_cell
             && state.get<std::uint64_t>(baseline_attachment + 0x1b0) == cold_token + 2,
             "rearming never retires the preserved resident");
        state.reject_add = false;
        need(prepare_resident() == State::staged && state.stage.submit(phase, family, read_range, nullptr),
             "the same resident can accept a fresh registration after rollback");
        state.stage.registration().completion_return(*late, completion_observer, read_range, nullptr);
        need(!state.stage.registration().receipt().completion,
             "a late rolled-back completion cannot alter the new registration at the same address");
        need(state.stage.release_before_shutdown(retirement_phase, current, read_range, nullptr)
             && state.lease.Release(phase) && state.donor.Release(phase), "release the replay's owned references");
    }
    std::puts("Nas resident rollback preserved the original and recycled both detached and retired candidates.");
}

void verify_retirement(const NativeNasWaterRetirementSites& sites)
{
    for (const bool requested : {false, true}) {
        Fixture state;
        state.retirement_sites = &sites;
        initialize(state);
        prepare_original_removal_fields(state);
        state.put(mesh + 0x240, cold);
        state.put(mesh + 0x248, summer);
        state.put(cold, image + sites.cold_table);
        state.put(cold + 0x1b0, cold_token);
        state.put(cold + 0x1b8, std::uint64_t{0x3f8000003f800000});
        state.put(summer, image + sites.summer_table);
        state.put(summer + 0x1b8, summer_tokens);
        state.put(summer + 0x1c0, std::uint32_t{2});
        state.put(summer_tokens, summer_token);
        state.put(summer_tokens + 8, summer_token + 1);

        NativeNasWaterRetirement retirement;
        state.active_retirement = &retirement;
        water_scene_graph::Owner level;
        const water_scene_graph::OwnerApi owner_api{request, current, image + 0x60eaba0};
        need(level.Acquire(owner_api, phase, state.lease, read), "retain retirement collection");
        const auto selected = retirement_api();
        auto mixed = selected;
        mixed.journal.summerVt = image + (sites.cleanup_return == nas_water_retained_retirement.cleanup_return
            ? nas_water_26776744_retirement.summer_table : nas_water_retained_retirement.summer_table);
        need(!retirement.prepare(mixed, retirement_phase, state.lease, level, read_range, nullptr),
             "mixed cleanup profile cannot arm retirement");
        need(retirement.prepare(selected, retirement_phase, state.lease, level, read_range, nullptr)
            && retirement.tracks(original_scene) && retirement.status().armed, "journal armed before requesting removal");
        const std::array tokens{cold_token, summer_token, summer_token + 1};
        retirement.destroyed(retirement_phase, retirement_phase, retirement_phase.world, tokens);
        need(!retirement.status().destroyed, "early destruction before cleanup publication does not attest a token");
        if (requested) {
            need(retirement.submit(retirement_phase, state.lease, level, read_range, nullptr)
                && retirement.origin() == NativeNasWaterRetirement::Origin::requested,
                "synchronous guarded producer owns the requested retirement receipt");
        } else {
            state.observer_thread = phase.thread + 1;
            const auto returned = retirement.forward_owner(observer_context(), original_collection, original_scene, terminal_owner, &state);
            need(returned.value == 0x123456789abcdef0 && returned.error == 551
                && retirement.origin() == NativeNasWaterRetirement::Origin::native && !retirement.attempted(),
                "worker natural retirement retains its own lineage without submitting native removal");
            state.observer_thread = phase.thread;
        }
        need(retirement.status().terminal && !retirement.complete(retirement_phase)
            && !retirement.finish(retirement_phase) && !NativeNasWaterRetirement::observing_cleanup(),
            "terminal owner alone cannot release while tokens are still outstanding");
        auto stale = retirement_phase;
        ++stale.epoch;
        retirement.destroyed(retirement_phase, stale, stale.world, tokens);
        retirement.destroyed(retirement_phase, retirement_phase, retirement_phase.world - 0x18, tokens);
        need(!retirement.status().destroyed, "wrong World interface or epoch cannot retire a token");
        retirement.destroyed(retirement_phase, retirement_phase, retirement_phase.world, std::span{tokens}.first(2));
        need(retirement.status().destroyed == 2 && !retirement.complete(retirement_phase),
             "every published token must be destroyed");
        state.observer_thread = phase.thread + 1;
        const auto worker = observer_context();
        retirement.destroyed(worker, worker, worker.world, std::span{tokens}.last(1));
        need(!retirement.complete(worker) && !retirement.finish(worker), "worker observes but cannot finish");
        state.observer_thread = phase.thread;
        need(retirement.complete(retirement_phase) && retirement.finish(retirement_phase)
            && !retirement.tracking(), "same-World main phase releases the completed weak request exactly once");
        need(!retirement.finish(retirement_phase) && level.Release(phase) && state.lease.Release(phase)
            && state.donor.Release(phase), "terminal scope has no implicit second release");
    }
    {
        Fixture state;
        f = &state;
        constexpr std::uintptr_t entries = 0x212800;
        std::array<std::uint64_t, 513> observed{};
        state.put(entries, cold_token);
        state.put(entries + 512 * 8, summer_token);
        need(copy_nas_water_destroy_tokens(entries, observed, read_range, nullptr)
            && observed.front() == cold_token && observed.back() == summer_token,
            "destruction batch copied in bounded native read chunks");
    }
}

}  // namespace

int main(int argc, char** argv)
{
    {
        Fixture state;
        initialize(state);
        state.quiescent = false;
        need(prepare() == State::waiting && state.copies == 1 && state.clones == 0, "wait for a quiescent source");
        state.quiescent = true;
        state.put(original_scene + 0x218, std::uint32_t{2});
        need(prepare() == State::waiting && state.clones == 0, "incomplete source graph cannot clone");
        state.put(original_scene + 0x218, std::uint32_t{1});
        need(prepare() == State::staged && state.copies == 4 && state.clones == 2
            && state.binds == 1 && state.begins == 1 && state.ends == 1, "retain owner, keep source clone, stage Solid");
        need(state.get<std::uintptr_t>(mesh + 0x168) == original_parent
            && state.get<std::uintptr_t>(keeper_mesh + 0x168) == original_parent
            && state.get<std::uintptr_t>(solid_mesh + 0x168) == solid_parent, "only Solid candidate changed");
        need(prepare() == State::staged && state.binds == 1, "no repeated preparation while staged");
        need(state.stage.release_unselected_graph(phase, IceCover::solid, read_range, nullptr)
             && state.stage.owned() && state.destroyed.empty(), "an unchanged choice keeps the unsubmitted graph");
        need(!state.stage.release_unselected_graph(next_phase, std::nullopt, read_range, nullptr)
             && state.destroyed.empty(),
             "another generation cannot destroy a stage");
        need(state.stage.release_unselected_graph(phase, std::nullopt, read_range, nullptr)
             && !state.stage.owned() && state.stage.ice_mode() == -1 && state.creates == 0
             && state.lease.Scene(phase, read) == original_scene,
             "reverting to the resident state releases only the unsubmitted graph");
        finish();
        need(state.destroyed == std::vector<std::uintptr_t>{solid, keeper, owner_cell, original_scene}, "release in native ownership order");
    }
    {
        Fixture state;
        initialize(state);
        need(prepare() == State::staged
             && state.stage.release_unselected_graph(phase, IceCover::thin, read_range, nullptr)
             && !state.stage.owned() && state.creates == 0 && state.lease.Scene(phase, read) == original_scene,
             "a different requested cover releases the old plan while keeping the resident river");
        finish();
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
    const auto build = argc == 3 ? std::string_view(argv[2]) : std::string_view{};
    need(argc == 2 || build == "26776744" || build == "27031466", "pinned executable with optional build");
    verify_pinned_image(argv[1], build);
    verify_updated_scene_and_guard(nas_water_26776744_scene_types, nas_water_26776744_removal);
    verify_updated_scene_and_guard(nas_water_27031466_scene_types, nas_water_27031466_removal);
    for (const auto& variant : {solid_family, thick_family, thin_family}) {
        family = variant;
        {
            Fixture state;
            initialize(state);
            const auto other = family.mode == 2 ? solid_family : thick_family;
            need(prepare() == State::staged && state.stage.ice_mode() == variant.mode,
                 "stage keeps the selected Firm family");
            need(!state.stage.submit(phase, other, read_range, nullptr) && !state.creates,
                 "a different Firm mode cannot submit the staged graph");
            finish();
        }
        verify_registration(nas_water_add_return);
        verify_registration(nas_water_26776744_registration.add_return);
        verify_registration(nas_water_27031466_registration.add_return);
        if (family.mode == 1) {
            verify_thin_readiness();
        } else {
            verify_firm_readiness();
        }
        verify_guarded_removal();
        verify_retirement(nas_water_retained_retirement);
        verify_retirement(nas_water_26776744_retirement);
        verify_retirement(nas_water_27031466_retirement);
        verify_precommit_rollback();
    }
    verify_resident_rollback_rearm();
    constexpr Family open_fixture{solid_path, "pywel/water/v1/0123456789abcdef/river.pam", 0};
    verify_resident_replacement(IceCover::thick, open_fixture);
    verify_resident_replacement(IceCover::open, thick_family);
    verify_resident_replacement(IceCover::solid, thin_family);
    verify_resident_replacement(IceCover::thin, solid_family);
    verify_rearm_after_pre_world();
    verify_same_bank_sequence(IceCover::thick);
    verify_same_bank_sequence(IceCover::open);
    std::puts("Nas resident river replay passed from warm and cold starts across successive switches and reused addresses.");
    std::puts("Nas resident river replacement passed in both directions with physical-owner and retirement checks.");
    std::puts("Nas pre-submission reversal released abandoned graphs while retaining the current river and attempted registrations.");
    std::puts("Nas River native freeze, thaw, guarded retirement, and rollback replay passed");
}
