#include "native_nas_water_scene.hpp"
#include "native_nas_curtain_creation.hpp"
#include "nas_curtain_visibility.hpp"
#include "native_water_scene_walk.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

using namespace pywel;

constexpr std::uintptr_t image = 0x140000000;
constexpr std::uintptr_t scene = 0x200000, mesh = 0x201000, cell = 0x202000;
constexpr std::uintptr_t collection = 0x203000, components = 0x204000, text = 0x205000, chars = 0x206000;
constexpr std::uintptr_t scene_type = image + 0x590d1b8, request_type = image + 0x5f66450;
constexpr water_pami::Phase main_phase{0x220000, 1, 17, true};
constexpr water_pami::Phase next_phase{0x220000, 2, 17, true};
constexpr water_pami::Phase worker_phase{0x220000, 1, 29, true};
constexpr water_scene_graph::TiledTransform authored{
    {1, 1, 1}, {0, 0, 0, 1}, {-175.39453125f, 512.2406005859375f, -408.37255859375f}, -10, -4,
};
constexpr std::array<std::uint8_t, 16> uuid{
    0x8b, 0x87, 0xa3, 0x55, 0x54, 0, 0x6f, 0x7a, 4, 0, 0, 0, 0, 0, 0, 0,
};
constexpr char original_path[] = "leveldata/hda/hda_55a3878b7a6f005440.pami";

void need(bool value, const char* label)
{
    if (!value) {
        std::fprintf(stderr, "Failed: %s\n", label);
        std::exit(1);
    }
}

struct Memory {
    std::array<std::uint8_t, 0x1a000> bytes{};
    water_scene_graph::TiledTransform resolved_transform = authored;
    bool resolve_world = true;
    unsigned transform_reads = 0;

    Memory()
    {
        put(scene, scene_type);
        put(scene + 0x3c, std::uint8_t{1});
        put(scene + 0x1cc, authored);
        put(scene + 0x200, uuid);
        put(scene + 0x210, components);
        put(scene + 0x218, std::uint32_t{1});
        put(components, mesh);
        put(mesh, image + 0x601c330);
        put(mesh + 0x58, std::uint8_t{1});
        put(mesh + 0x138, image + 0x6015150);
        put(mesh + 0x148, mesh);
        put(mesh + 0x160, text);
        put(text, chars);
        put(chars, original_path);
        put(cell + 4, std::uint8_t{1});
        put(cell + 8, collection + 0x28);
        put(collection, image + 0x60eaba0);
    }

    template<class T>
    void put(std::uintptr_t at, const T& value)
    {
        need(at >= scene && sizeof(T) <= bytes.size()
             && at - scene <= bytes.size() - sizeof(T), "fixture write range");
        std::memcpy(bytes.data() + (at - scene), &value, sizeof(value));
    }

    static std::size_t read(void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept
    {
        const auto& memory = *static_cast<Memory*>(context);
        if (at < scene || out.size() > memory.bytes.size() || at - scene > memory.bytes.size() - out.size()) {
            return 0;
        }
        std::memcpy(out.data(), memory.bytes.data() + (at - scene), out.size());
        return out.size();
    }
};

unsigned copies = 0, releases = 0;
bool refuse_copy = false;

void* copy_request(void* target, const void* source)
{
    const auto bytes = std::span(static_cast<const std::uint8_t*>(source), 0x98);
    need(native_bytes::value_at<std::uintptr_t>(bytes, 0) == request_type, "request type");
    need(native_bytes::value_at<std::uintptr_t>(bytes, 0x10) == scene + 0x28, "request Scene header");
    for (std::size_t i = 0x18; i < bytes.size(); ++i) {
        need(bytes[i] == 0, "no auxiliary payloads retained");
    }
    std::memcpy(target, source, bytes.size());
    if (refuse_copy) {
        std::memset(static_cast<std::uint8_t*>(target) + 0x10, 0, sizeof(std::uintptr_t));
    }
    ++copies;
    return target;
}

void destroy_request(void* request)
{
    const auto bytes = std::span(static_cast<const std::uint8_t*>(request), 0x98);
    need(native_bytes::value_at<std::uintptr_t>(bytes, 0) == request_type, "destroy owned request");
    ++releases;
}

constexpr water_scene_lease::Native native{copy_request, destroy_request, request_type, scene_type};

void check_prefab_lifetime()
{
    using Prefab = NativeNasCurtainPrefab;
    static bool admitted = true, engine_ready = false;
    static unsigned paths = 0, strings_released = 0, loaded = 0, destroyed = 0;
    const Prefab::Api api{
        +[](void* slot, const char* key, std::uint8_t absolute) -> void* {
            need(absolute == 1 && std::strcmp(key, nas_curtain_prefab_names[paths]) == 0,
                 "exact authored prefab names with native prefix option");
            const auto value = std::uintptr_t{1} + paths++;
            std::memcpy(slot, &value, sizeof(value));
            return slot;
        },
        +[](void*) { ++strings_released; },
        +[](void* ref, const void*) -> void* {
            constexpr auto type = image + nas_curtain_26776744_profile.prefab_type;
            std::memcpy(ref, &type, sizeof(type));
            return ref;
        },
        +[](void*) { ++destroyed; },
        +[](void*, const void* delegate, std::uint8_t mode) {
            const std::array<std::uint8_t, 0x48> expected{};
            need(!mode && !std::memcmp(delegate, expected.data(), expected.size()), "empty native request callback");
            ++loaded;
        },
        +[](const void*) { return engine_ready; },
        +[](Prefab::Action, const Prefab::Phase& phase) { return admitted && phase.Same(main_phase); },
        image + nas_curtain_26776744_profile.prefab_type,
    };
    Prefab flowing, frozen;
    need(!flowing.prepare(api, next_phase, false) && paths == 0, "different World cannot construct a prefab");
    need(flowing.prepare(api, main_phase, false) && frozen.prepare(api, main_phase, true)
        && paths == 2 && strings_released == 2, "both refs own their typed path");
    need(!flowing.prepare(api, main_phase, true), "a flowing request cannot be reused as frozen");
    need(!flowing.advance(main_phase) && !frozen.advance(main_phase) && loaded == 2, "one request per variant");
    need(!flowing.advance(main_phase) && loaded == 2, "pending load is not resubmitted");
    engine_ready = true;
    need(flowing.advance(main_phase) && frozen.advance(main_phase), "native Ready confirms both variants");
    admitted = false;
    need(!flowing.advance(main_phase) && !flowing.release(main_phase) && destroyed == 0,
         "ownership loss blocks readiness and destruction");
    admitted = true;
    need(!frozen.release(next_phase) && flowing.release(main_phase) && frozen.release(main_phase)
        && flowing.release(main_phase) && destroyed == 2, "the owned interval releases both refs once");
    std::puts("Nas typed prefab request, readiness and balanced release replay passed.");
}

void check_resident_river_cover(const NativeNasWaterSceneTypes& types)
{
    Memory m;
    const auto& layout = types.layout;
    constexpr auto parent = cell, child = collection;
    constexpr NativeNasWaterResourcePair pair{parent + 0x28, child + 0x28};
    constexpr std::array paths{"pywel/fixture/open.pam", "pywel/fixture/thin.pam",
                               "pywel/fixture/thick.pam", "pywel/fixture/solid.pam"};
    std::array<water_pami::Family, paths.size()> families{};
    for (std::size_t i = 0; i < paths.size(); ++i) {
        families[i].child = paths[i];
        families[i].mode = static_cast<int>(i);
    }
    m.put(scene, image + types.scene);
    m.put(scene + layout.transform, authored);
    m.put(scene + layout.uuid, uuid);
    m.put(scene + layout.components, components);
    m.put(scene + layout.component_count, std::uint32_t{1});
    m.put(mesh, image + types.mesh);
    m.put(mesh + 0x138, image + types.reference);
    m.put(mesh + 0x168, pair.parent);
    m.put(parent, image + types.parent);
    m.put(pair.parent + 0x30, std::uint8_t{5});
    m.put(parent + 0x90, pair.child);
    m.put(child, image + types.child);
    m.put(child + 0x394, std::array<std::uint8_t, 3>{5,5,5});
    m.put(parent + 0x88, text + 0x100);
    m.put(text + 0x100, chars + 0x100);
    const auto bind = [&](std::string_view path) {
        m.put(text + 0x108, static_cast<std::uint32_t>(path.size()));
        std::memcpy(m.bytes.data() + chars + 0x100 - scene, path.data(), path.size());
        m.put(chars + 0x100 + path.size(), '\0');
    };
    const NativeNasWaterScene source{scene,mesh,authored};
    const auto mode = [&] {
        return read_nas_water_resident_cover(image, source, pair, families, Memory::read, &m, types);
    };
    bind(nas_water_original_mesh_path);
    need(mode() == IceCover::open, "ordinary warm load uses the exact stock surface");
    for (unsigned i = 0; i < paths.size(); ++i) {
        bind(paths[i]);
        need(mode() == static_cast<IceCover>(i), "classify the actual surface from the decoded PAMI");
    }
    bind("other/river.pam");
    need(!mode(), "foreign surface is not open water or ice");
    bind(paths[2]);
    const auto late_change = +[](void* context, std::uint64_t at, std::span<std::uint8_t> out) noexcept {
        auto result = Memory::read(context, at, out);
        if (at == chars + 0x100) static_cast<Memory*>(context)->put(chars + 0x100, 'x');
        return result;
    };
    need(!read_nas_water_resident_cover(image, source, pair, families, late_change, &m, types),
         "a replacement during the path read cannot become the current surface");
    std::puts("Nas authored river classified stock water and all four aliases, and rejected a late replacement.");
}

void check_27031466_scene_layout()
{
    Memory m;
    const auto& types = nas_water_27031466_scene_types;
    const auto& layout = types.layout;
    constexpr auto child = scene + 0x8000;
    constexpr auto children = child + 0x1000;
    m.put(scene, image + types.scene);
    m.put(scene + layout.transform, authored);
    m.put(scene + layout.uuid, uuid);
    m.put(scene + layout.components, components);
    m.put(scene + layout.component_count, std::uint32_t{1});
    // Independent stock constructor publication, not a fixture generated from
    // the profile under test. The previous inferred address was table+0x248.
    m.put(mesh, image + 0x622ab20);
    m.put(mesh + 0x138, image + types.reference);
    m.put(scene + layout.children, children);
    m.put(scene + layout.child_count, std::uint32_t{1});
    m.put(children, child);
    m.put(child, image + types.scene);
    m.put(child + 0x3c, std::uint8_t{1});
    const auto live = inspect_nas_water_scene(image, scene, Memory::read, &m, types);
    need(live && live->mesh == mesh, "2.06 river recognition uses the current UUID and transform");
    auto interior = types;
    interior.mesh = 0x622ae48;
    need(!inspect_nas_water_scene(image, scene, Memory::read, &m, interior),
         "the prior method-derived interior table cannot recognize the stock Mesh");

    const auto read = [&](void* out, std::uintptr_t at, std::size_t size) {
        return Memory::read(&m, at, {static_cast<std::uint8_t*>(out), size}) == size;
    };
    water_scene_walk::Graph graph;
    need(water_scene_walk::Inspect(scene, image + types.scene, image + types.mesh, false, read, graph, {}, layout)
        && graph.nodes.size() == 2 && graph.nodes[1].scene == child && graph.nodes[1].parent == 0
        && graph.meshes.size() == 1 && graph.meshes[0].component == mesh, "2.06 graph includes the owned child and mesh");

    auto old = types;
    old.layout = nas_water_26776744_scene_types.layout;
    need(!inspect_nas_water_scene(image, scene, Memory::read, &m, old),
         "older placement and transform layout cannot validate a current Scene");
    m.put(scene + old.layout.component_count, std::uint32_t{0xffffffff});
    need(!water_scene_walk::Inspect(scene, image + types.scene, image + types.mesh, false, read, graph, {}, old.layout),
         "older traversal cannot use the current arrays");
    m.put(scene + layout.child_count, std::uint32_t{0xffffffff});
    need(!water_scene_walk::Inspect(scene, image + types.scene, image + types.mesh, false, read, graph, {}, layout),
         "current traversal refuses a damaged child span");
    std::puts("2.06 Scene layout uses the moved placement and both arrays, and refuses stale or damaged layouts.");
}

struct CurtainCreateFixture {
    static constexpr auto target = scene + 0x8000;
    static constexpr auto effect = target + 0x1000;
    static constexpr auto list = target + 0x2000;
    static constexpr auto effect_cell = target + 0x2100;
    static constexpr auto holder = target + 0x2200;
    static constexpr auto effect_name = target + 0x2300;
    static constexpr auto resource = target + 0x3000;
    static constexpr auto emitter = target + 0x3500;
    static constexpr auto instance = target + 0x4000;
    static constexpr auto label = target + 0x5000;
    static inline CurtainCreateFixture* current = nullptr;
    const NativeNasCurtainProfile& profile;
    Memory memory;
    unsigned adds = 0, creates = 0, retained = 0, destroyed = 0;
    bool keep_source = true, divert = false, reverse = false, interrupt_source_on_retain = false;
    bool interrupt_after_add = false;
    unsigned error = 14;

    explicit CurtainCreateFixture(bool frozen, const NativeNasCurtainProfile& sites) : profile(sites)
    {
        current = this;
        const auto& types = profile.scene.scene;
        memory.put(scene, image + types.scene);
        memory.put(collection, image + types.collection);
        memory.put(scene + 0x78, cell);
        memory.put(target, image + types.scene);
        memory.put(target + 0x3c, std::uint8_t{1});
        memory.put(target + types.layout.components, list);
        memory.put(target + types.layout.component_count, std::uint32_t{1});
        memory.put(list, effect);
        memory.put(effect, image + profile.scene.effect);
        memory.put(effect + 0x10, target);
        memory.put(effect + 0x58, std::uint8_t{1});
        memory.put(effect + 0xa8, image + profile.scene.reference);
        memory.put(effect + 0xd0, holder);
        memory.put(holder, effect_name);
        memory.put(effect_cell + 8, target + 0x28);
        const auto name = nas_curtain_effect_references[frozen];
        std::memcpy(memory.bytes.data() + effect_name - scene, name.data(), name.size() + 1);
    }

    static bool phase(const water_pami::Phase& phase) { return phase.Same(main_phase); }

    void prepare_emitter()
    {
        memory.put(target + 0x58, std::uint8_t{5});
        memory.put(target + 0xfd, std::uint8_t{0x18});
        memory.put(effect + 0x5b, std::uint8_t{1});
        memory.put(effect + 0x5c, std::uint8_t{1});
        memory.put(effect + 0xd8, resource);
        memory.put(effect + 0x250, instance);
        memory.put(effect + 0x268, std::uint64_t{54});
        memory.put(resource, image + profile.scene.resource);
        memory.put(resource + 0x190, std::uint8_t{3});
        memory.put(resource + 0x50, label);
        memory.put(label, label + 0x18);
        memory.put(label + 0x18, "fx/bg/fx_waterfall_20m_a");
        memory.put(instance, image + profile.scene.instance);
        memory.put(instance + 0x28, effect);
        memory.put(instance + 0x48, resource);
        memory.put(instance + 0x80, std::uint64_t{54});
        memory.put(instance + 0x2b8, emitter);
        memory.put(instance + 0x2c0, std::uint32_t{1});
    }
    static std::size_t read(void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept
    {
        if (address >= 0x10000000) {
            // Owned inline fixture requests and their retained weak slots.
            std::memcpy(out.data(), reinterpret_cast<const void*>(address), out.size());
            return out.size();
        }
        return Memory::read(context, address, out);
    }
    static void* retain(void* dst, const void* src)
    {
        std::memcpy(dst, src, 0x98);
        ++current->retained;
        if (current->interrupt_source_on_retain) current->keep_source = false;
        return dst;
    }
    static void destroy(void*) { ++current->destroyed; }
    static bool add(void* manager, void* opaque)
    {
        const auto request = std::span{static_cast<const std::uint8_t*>(opaque), std::size_t{0x98}};
        need(reinterpret_cast<std::uintptr_t>(manager) == main_phase.manager, "Add manager");
        ++current->adds;
        if (native_bytes::value_at<std::uintptr_t>(request, 0x10) != target + 0x28)
            return true;
        need(native_bytes::value_at<std::uintptr_t>(request, 0x18) == cell, "replacement Add uses source collection");
        current->memory.put(target + 0x78, cell);
        current->memory.put(effect + 0x60, effect_cell);
        current->error = 18;
        return true;
    }
    static std::uintptr_t create(void* manager, void* zero, const void* callback, const void* descriptor,
                                  void* prefab, const float* transform, std::uint8_t a, std::uint8_t b, std::uint8_t c)
    {
        auto& f = *current;
        ++f.creates;
        need(!zero && callback && descriptor && prefab && a == 0 && b == 1 && c == 0
             && transform[7] == -10201.4228515625f && transform[8] == 525.065673828125f
             && transform[9] == -4413.2626953125f, "factory receives the original waterfall transform");
        const NativeNasCurtainCreation::Forwarding forwarding{
            add, +[] { return current->error; }, +[](unsigned value) { current->error = value; }};
        std::array<std::uint8_t, 0x98> request{};
        const auto put = [&](std::size_t at, std::uintptr_t value) {
            std::memcpy(request.data() + at, &value, sizeof(value));
        };
        put(0, request_type);
        if (f.divert) {
            put(0x10, scene + 0x28);
            need(NativeNasCurtainCreation::dispatch(forwarding, image + 0x1000, manager,
                                                    request.data(), read, &f.memory),
                 "ordinary Add forwards inside a private prefab factory");
        }
        put(0x10, target + 0x28);
        if (f.reverse) f.keep_source = false;
        const auto caller = image + f.profile.add_return;
        const bool added = NativeNasCurtainCreation::dispatch(forwarding, caller, manager, request.data(), read, &f.memory);
        need(native_bytes::value_at<std::uintptr_t>(request, 0x18) == 0, "original Add request remains borrowed");
        if (added && f.interrupt_after_add) f.keep_source = false;
        return added ? target : 0;
    }
};

void check_curtain_creation(bool frozen, bool correct_effect, bool kept_source, bool streamed = false,
                           bool interrupt_after_add = false,
                           const NativeNasCurtainProfile& profile = nas_curtain_26776744_profile)
{
    using Fixture = CurtainCreateFixture;
    Fixture f(correct_effect ? frozen : !frozen, profile);
    f.divert = correct_effect && kept_source;
    f.reverse = !kept_source;
    f.interrupt_after_add = interrupt_after_add;
    const auto& types = profile.scene.scene;
    const water_scene_lease::Native native_scene{Fixture::retain, Fixture::destroy, request_type, image + types.scene};
    const auto read = [&](void* out, std::uintptr_t at, std::size_t n) {
        return Fixture::read(&f.memory, at, {static_cast<std::uint8_t*>(out), n}) == n;
    };
    water_scene_lease::Lease source;
    need(source.AcquireBorrowedScene(main_phase, native_scene, scene, read), "hold the authored source");
    NativeNasCurtainPrefab prefab;
    const NativeNasCurtainPrefab::Api prefabs{
        +[](void* out, const char*, std::uint8_t) -> void* {
            constexpr std::uintptr_t witness = 1;
            std::memcpy(out, &witness, sizeof(witness));
            return out;
        },
        +[](void*) {},
        +[](void* out, const void*) -> void* {
            const auto type = image + Fixture::current->profile.prefab_type;
            std::memcpy(out, &type, sizeof(type));
            return out;
        },
        +[](void*) {}, +[](void*, const void*, std::uint8_t) {},
        +[](const void*) { return true; },
        +[](water_pami::Action, const water_pami::Phase& p) { return Fixture::phase(p); },
        image + profile.prefab_type,
    };
    need(prefab.prepare(prefabs, main_phase, frozen), "own the selected prefab");
    const NativeNasCurtainCreation::Api api{image,
        {native_scene, Fixture::phase, image + types.collection},
        +[](std::uintptr_t address, const water_pami::Phase& p) {
            return address == scene && Fixture::phase(p) && Fixture::current->keep_source;
        }, Fixture::create, &profile};
    constexpr NativeNasCurtainScene original{scene, mesh, {
        {1,1,1}, {0,0,0,1}, {-201.4228515625f,525.065673828125f,-413.2626953125f}, -10,-4}};
    if (correct_effect && kept_source) {
        {
            NativeNasCurtainCreation interrupted;
            f.interrupt_source_on_retain = true;
            need(!interrupted.submit(api, main_phase, original, source, prefab, frozen, Fixture::read, &f.memory)
                && !f.creates && f.destroyed + 1 == f.retained,
                 "an interrupted pre-create releases only its temporary collection reference");
            need(interrupted.can_discard_unstarted(),
                 "a curtain slot refused before Create must admit a fresh attempt");
        }
        f.interrupt_source_on_retain = false;
        f.keep_source = true;
    }
    NativeNasCurtainCreation creation;
    const bool submitted = creation.submit(api, main_phase, original, source, prefab, frozen, Fixture::read, &f.memory);
    need(!creation.can_discard_unstarted(), "a native Create cannot be recycled as an unstarted slot");
    need(submitted == (correct_effect && kept_source && !interrupt_after_add),
         "only a replacement with a current source may become active");
    if (submitted) {
        const auto owner = creation.active_scene(main_phase, Fixture::read, &f.memory);
        need(f.adds == 2 && f.error == 18 && owner && owner->scene == Fixture::target && owner->effect == Fixture::effect,
             "ready registration needs the native success and exact callback, collection and effect");
        const auto instance = [&] {
            return read_nas_curtain_instance(image, Fixture::target, Fixture::effect, collection,
                                             nas_curtain_effect_references[frozen], Fixture::read, &f.memory,
                                             profile.scene);
        };
        need(!instance(), "an accepted Add alone cannot suppress the source");
        f.prepare_emitter();
        need(instance() && instance()->usable, "owned typed visible variant has a usable native emitter");
        const auto& other = profile.prefab_type == nas_curtain_27031466_profile.prefab_type
            ? nas_curtain_26776744_profile : nas_curtain_27031466_profile;
        need(!prefab.borrow_ready(main_phase, frozen, image + other.prefab_type),
             "another build's type cannot borrow the ready prefab");
        f.memory.put(Fixture::resource, image + other.scene.resource);
        need(!instance(), "another build's resource table cannot qualify the effect");
        f.memory.put(Fixture::resource, image + profile.scene.resource);
        f.memory.put(Fixture::instance + 0x2c0, std::uint32_t{0});
        need(!instance(), "no emitter cannot qualify this curtain");
        f.memory.put(Fixture::instance + 0x2c0, std::uint32_t{1});
        f.memory.put(Fixture::instance + 0x88, std::uint32_t{0x100});
        need(instance() && !instance()->usable, "pending timed stop cannot qualify as active");
        f.memory.put(Fixture::instance + 0x80, std::uint64_t{55});
        need(!instance(), "a rebuilt instance cannot borrow the previous identity");
    } else if (interrupt_after_add) {
        need(f.adds == 2 && f.error == 18 && !creation.active_scene(main_phase, Fixture::read, &f.memory),
             "Add succeeded before the source was lost, but the replacement never became active");
    } else {
        need(f.adds == 0 && f.error == 14, "refused private Add neither forwards nor changes the incoming error");
    }
    const auto recycle = [&](const water_pami::Phase& phase) {
        return creation.release_after_streaming(phase, Fixture::read, &f.memory);
    };
    if (streamed) {
        f.memory.put(Fixture::target + 0x3d, std::uint8_t{1});
        need(!recycle(main_phase), "a lifetime marker alone cannot release an owned curtain");
        f.memory.put(Fixture::target + 0x78, std::uintptr_t{0});
        f.memory.put(Fixture::target + 0x3d, std::uint8_t{0});
        need(!recycle(main_phase), "an unset collection alone cannot release a live curtain");
        f.memory.put(Fixture::target + 0x3d, std::uint8_t{1});
        f.memory.put(Fixture::target, image + types.mesh);
        need(!recycle(main_phase), "foreign type cannot recycle an otherwise dead slot");
        f.memory.put(Fixture::target, image + types.scene);
        need(!recycle(next_phase), "another World cannot retire a curtain");
        need(recycle(main_phase), "the current World releases even an interrupted Add after exact retirement");
        need(!recycle(main_phase), "a streamed curtain is released once");
        std::puts(interrupt_after_add
            ? "Nas accepted Add with a lost original recovered after typed native retirement."
            : "Nas retired curtain slots recycle on matching Scene type, native detach and current World.");
    } else {
        f.memory.put(Fixture::target + 0x78, std::uintptr_t{0});
        if (!submitted) {
            f.memory.put(Fixture::target + 0x3d, std::uint8_t{1});
            need(!recycle(main_phase), "a refused Add still needs drain even with dead/detached bytes");
        }
    }
    need(!creation.active_scene(main_phase, Fixture::read, &f.memory), "lost owner is not a usable replacement");
    need(!creation.submit(api, main_phase, original, source, prefab, frozen, Fixture::read, &f.memory)
         && f.creates == 1, "ambiguous outcome must not submit again");
    need(!creation.release_before_world(next_phase, Fixture::phase)
         && creation.release_before_world(main_phase, Fixture::phase) && source.Release(main_phase)
         && f.destroyed == f.retained, "only the qualifying world releases all retained references");
    need(prefab.release(main_phase), "release prefab at drain");
}

void check_curtain_visibility()
{
    using Layer = NasCurtainLayer;
    std::array<std::optional<NativeNasCurtainInstance>, 3> effects{
        NativeNasCurtainInstance{10, 12, 14, 0, true, true},
        std::nullopt,
        std::nullopt,
    };
    NasCurtainVisibility visibility;
    std::array exists{true, false, true};
    unsigned stops = 0, starts = 0;
    bool delay_start = false;
    const auto index = [](Layer layer) { return static_cast<unsigned>(layer); };
    const auto read = [&](Layer layer) { return effects[index(layer)]; };
    const auto set = [&](Layer layer, const NativeNasCurtainInstance& before, bool enabled) {
        auto& effect = effects[index(layer)];
        need(effect && *effect == before && effect->enabled != enabled, "one admitted setter on the exact emitter");
        if (enabled) {
            ++starts;
            if (delay_start) return true;
        } else {
            ++stops;
        }
        effect->enabled = enabled;
        effect->usable = false;
        effect->flags = enabled ? 0 : 0x100;
        return true;
    };
    const auto apply = [&](Layer layer) { return visibility.advance(layer, exists, read, set); };
    need(!apply(Layer::frozen) && !stops, "stock stays enabled while frozen Scene is initializing");
    effects[2] = NativeNasCurtainInstance{20, 22, 24, 0, true, false};
    need(!apply(Layer::frozen) && !stops, "loaded frozen variant without a usable emitter does not stop stock");
    effects[2]->usable = true;
    need(!apply(Layer::frozen) && stops == 1 && !effects[0]->enabled, "ready frozen effect permits a timed stock stop");
    effects[0]->flags = 0x500;
    need(apply(Layer::frozen) && stops == 1, "settled stock stop confirms frozen layer");

    exists[1] = true;
    effects[1] = NativeNasCurtainInstance{30, 32, 34, 0, true, true};
    need(!apply(Layer::flowing) && stops == 2, "flowing variant resumes before suppressing frozen");
    // Change the requested setting before the previous timed stop finishes.
    need(!apply(Layer::frozen) && starts == 1 && effects[1]->enabled, "superseded thaw keeps flowing until frozen resumes");
    effects[2]->usable = true;
    need(!apply(Layer::frozen) && stops == 3 && !effects[1]->enabled, "refreeze waits for the resumed frozen emitter");
    effects[1]->flags = 0x500;
    need(apply(Layer::frozen), "confirmed refreeze after flow");
    need(!apply(Layer::flowing) && starts == 2 && effects[2]->enabled, "thaw can resume a retained flowing instance again");
    effects[1]->usable = true;
    need(!apply(Layer::flowing) && stops == 4, "resumed flowing permits frozen to stop");
    effects[2]->flags = 0x500;
    need(apply(Layer::flowing), "repeatable thaw settles");
    effects[2]->identity = 25;
    need(!apply(Layer::frozen) && starts == 2 && effects[1]->enabled,
         "an externally replaced disabled emitter cannot inherit the old restore command");
    std::puts("Nas curtain visibility replay passed for delayed readiness, thaw, interrupted thaw and refreeze.");

    // The native source streams out while its two private Scenes remain in
    // the same collection. Parking must preserve the resume receipt.
    effects[2]->identity = 24;
    visibility.clear_layer(Layer::original);
    effects[0].reset();
    exists[0] = false;
    need(!visibility.park(Layer::original, read, set) && stops == 4,
         "parking never targets a naturally owned original");
    need(!visibility.park(Layer::flowing, read, set) && stops == 5 && !effects[1]->enabled,
         "park the live flowing emitter with one tracked Stop");
    need(!visibility.park(Layer::flowing, read, set) && stops == 5,
         "a second update cannot repeat the parked Stop");
    effects[1]->flags = 0x500;
    need(visibility.park(Layer::flowing, read, set), "parked emitter records completed stop");

    effects[0] = NativeNasCurtainInstance{10, 99, 14, 0, true, true};
    exists[0] = true;
    need(!apply(Layer::flowing) && starts == 3 && effects[0]->enabled,
         "returning original survives until the retained flowing emitter restarts");
    effects[1]->usable = true;
    need(!apply(Layer::flowing) && stops == 6 && !effects[0]->enabled,
         "new original at reused address gets its own Stop receipt");
    effects[0]->flags = 0x500;
    need(apply(Layer::flowing), "returning waterfall settles under the retained collection");
    std::puts("Nas curtain replay passed tracked parking and resume after an original placement restream.");

    // The native Start can remain queued without publishing enabled yet.
    delay_start = true;
    need(!apply(Layer::frozen) && starts == 4 && !effects[2]->enabled,
         "queued native Start has no ready effect yet");
    need(!apply(Layer::flowing) && stops == 6 && effects[1]->usable,
         "delayed curtain Start cannot be counted as settled after a reversal");
    need(!apply(Layer::frozen) && starts == 4, "waiting for native Start cannot submit it twice");
    effects[2]->enabled = true;
    effects[2]->flags = 0x100;
    need(!apply(Layer::flowing) && stops == 6, "queued layer remains unusable during its native transition");
    effects[2]->flags = 0;
    effects[2]->usable = true;
    need(!apply(Layer::flowing) && stops == 7 && !effects[2]->enabled,
         "alternate ready emitter may stop once the native Start has completed");
    effects[2]->flags = 0x500;
    need(apply(Layer::flowing) && starts == 4 && stops == 7,
         "a reversed delayed Start settles to one flowing layer");
    std::puts("Nas primary curtain replay passed queued Start, rapid reversal and single-layer settlement.");

    // The resolved Scene and Effect can stay in place while the renderer
    // swaps the emitter occupying the same native address.
    effects[0] = NativeNasCurtainInstance{10, 99, 100, 0, true, false};
    need(!apply(Layer::flowing) && stops == 7,
         "replacement original stays pending before becoming usable");
    effects[0]->usable = true;
    need(!apply(Layer::flowing) && stops == 8 && !effects[0]->enabled,
         "ready replacement original gets its own Stop while chosen flow stays usable");
    effects[0]->flags = 0x500;
    need(apply(Layer::flowing) && stops == 8, "only replacement Stop can settle the transition");

    // Lose the old receipt even if the replacement was already disabled.
    // No Start may be sent based on the old emitter's ownership.
    effects[2] = NativeNasCurtainInstance{20, 22, 101, 0, false, false};
    need(apply(Layer::flowing) && starts == 4 && stops == 8,
         "an already-disabled replacement clears stale Stop without a native command");
    need(!apply(Layer::frozen) && starts == 4 && effects[1]->usable,
         "never starts an emitter the mod did not stop");
    std::puts("Nas main curtain replay passed emitter reuse, replacement Stop and refusal of stale Start.");

    const auto recreate_frozen = [&] { return visibility.ready_for_replacement(Layer::frozen, read, set); };
    need(recreate_frozen() && starts == 4, "a live alternate curtain stays available for replacement");
    visibility.clear_layer(Layer::flowing);
    visibility.clear_layer(Layer::frozen);
    effects[1].reset();
    effects[2].reset();
    exists[1] = exists[2] = false;
    need(!recreate_frozen() && starts == 5 && !effects[0]->enabled,
         "loss of the replacements must start the still-owned original before recreating a curtain");
    need(!recreate_frozen() && starts == 5, "one pending original Start keeps recreation on hold");
    effects[0]->enabled = effects[0]->usable = true;
    effects[0]->flags = 0;
    need(recreate_frozen(), "the original is ready to cover the detached replacement");
    exists[2] = true;
    effects[2] = NativeNasCurtainInstance{20, 22, 102, 0, true, false};
    need(!apply(Layer::frozen) && effects[0]->enabled, "the original stays ready until the new instance is usable");
    effects[2]->usable = true;
    need(!apply(Layer::frozen) && stops == 9 && !effects[0]->enabled,
         "only the new ready frozen emitter can stop the original again");
    effects[0]->flags = 0x500;
    need(apply(Layer::frozen), "the recreated frozen curtain settles");
    effects[0]->identity = 103;
    need(!recreate_frozen() && starts == 5, "an unrelated disabled emitter cannot be used as the original fallback");
    std::puts("Nas detached curtain replay restored the old owned original until the replacement was ready.");


}

}  // namespace

int main()
{
    check_prefab_lifetime();
    check_resident_river_cover(nas_water_26776744_scene_types);
    check_resident_river_cover(nas_water_27031466_scene_types);
    check_27031466_scene_layout();
    check_curtain_creation(false, true, true, true);
    check_curtain_creation(true, true, true);
    check_curtain_creation(true, false, true);
    check_curtain_creation(true, true, false);
    check_curtain_creation(true, true, true, true, true);
    check_curtain_creation(false, true, true, true, false, nas_curtain_27031466_profile);
    check_curtain_creation(true, true, true, true, false, nas_curtain_27031466_profile);
    check_curtain_creation(true, false, true, false, false, nas_curtain_27031466_profile);
    check_curtain_creation(true, true, true, true, true, nas_curtain_27031466_profile);
    std::puts("2.06 curtain creation and native emitter replay passed, including foreign types and interrupted retirement.");
    std::puts("Nas curtain pre-create retry replay preserved both paths and retained attempted native work.");
    std::puts("Nas prefab Create, exact Add ownership and emitter readiness replay passed.");
    check_curtain_visibility();
    for (const auto* selected : {&nas_curtain_26776744_scene, &nas_curtain_27031466_scene}) {
        using Result = NasCurtainSceneObservation;
        const auto& sites = *selected;
        const auto& types = sites.scene;
        const auto& layout = types.layout;
        const auto scene_vt = image + types.scene;
        Memory m;
        constexpr std::array<std::uint8_t, 16> falls_uuid{
            0x77,0x45,0xdc,0x8a,0x64,0x09,0xd8,0x5e,0xd3,0xdb,0x60,0x8f,0,0,0,0};
        constexpr water_scene_graph::TiledTransform falls_transform{
            {1,1,1}, {0,0,0,1}, {-201.4228515625f,525.065673828125f,-413.2626953125f}, -10,-4};
        const auto observe = [&] { return inspect_initialized_nas_curtain(image, scene, Memory::read, &m, sites); };
        m.put(scene, scene_vt);
        m.put(scene + layout.transform, falls_transform);
        m.put(scene + layout.components, components);
        m.put(scene + layout.component_count, std::uint32_t{1});
        need(observe() == Result::unrelated, "same coordinates with another placement UUID");
        m.put(scene + layout.uuid, falls_uuid);
        need(observe() == Result::placement, "Nas falls placement with a non-effect component");
        m.put(mesh, image + sites.effect);
        m.put(mesh + 0xa8, image + sites.reference);
        m.put(mesh + 0x60, cell);
        m.put(mesh + 0xd0, text);
        m.put(chars, "fx_waterfall_20m_a__waterfall1.action.effect");
        need(observe() == Result::placement, "source effect on a foreign Scene");
        m.put(cell + 8, scene + 0x28);
        need(observe() == Result::original_effect, "stable typed original curtain at the exact placement");
        if (selected == &nas_curtain_27031466_scene) {
            need(sites.effect == 0x616c4c0, "Effect identity matches the independent stock constructor publication");
            m.put(mesh, image + 0x616c5a8);
            need(observe() == Result::placement, "the prior Effect interior pointer cannot qualify an original");
            m.put(mesh, image + 0x616c4c0);
            need(observe() == Result::original_effect, "stock Effect primary table qualifies the same exact original");
        }
        m.put(scene + layout.component_count, std::uint32_t{2});
        m.put(components + 8, mesh);
        need(observe() == Result::placement, "ambiguous typed originals do not authorize a capture");
        m.put(scene + layout.component_count, std::uint32_t{1});
        const auto replaced = +[](void* ctx, std::uint64_t at, std::span<std::uint8_t> out) noexcept {
            auto n = Memory::read(ctx, at, out);
            if (at == chars) static_cast<Memory*>(ctx)->put(components, std::uintptr_t{0});
            return n;
        };
        need(inspect_initialized_nas_curtain(image, scene, replaced, &m, sites) == Result::placement,
             "component removed during the typed path copy");
        m.put(scene + 0x3d, std::uint8_t{1});
        need(observe() == Result::unrelated, "retired curtain Scene");
        std::puts("Nas curtain initializer distinguished exact placement, original component, another owner and retirement.");

        constexpr auto level_cell = cell + 0x30;
        const water_scene_lease::Native curtain_native{copy_request, destroy_request, request_type, scene_vt};
        NativeNasWaterSceneCapture capture;
        const auto retain = [&] {
            return capture.capture_curtain(main_phase, worker_phase.thread, image, scene, curtain_native,
                                           Memory::read, &m, sites);
        };
        need(!retain(), "dead curtain cannot be retained");
        m.put(scene + 0x3d, std::uint8_t{0});
        m.put(components, mesh);
        m.put(level_cell + 4, std::uint8_t{1});
        m.put(level_cell + 8, collection + 0x28);
        m.put(collection, image + types.collection);
        need(retain() && !retain(), "retain exactly one initialized curtain");
        need(capture.refresh(next_phase, Memory::read, &m) == NativeNasWaterSceneCapture::State::empty,
             "new World cannot borrow an old curtain");
        need(capture.refresh(main_phase, Memory::read, &m) == NativeNasWaterSceneCapture::State::waiting_for_owner,
             "retain while waiting for its collection");
        m.put(scene + 0x78, level_cell);
        need(capture.refresh(main_phase, Memory::read, &m) == NativeNasWaterSceneCapture::State::ready,
             "same phase acquires ready typed curtain");
        const auto* source = capture.ready_curtain(main_phase);
        need(source && source->scene == scene && source->effect == mesh && !capture.ready_scene(main_phase),
             "curtain remains distinct from river mesh");
        constexpr auto child_list = std::uintptr_t{0x207800};
        constexpr std::array child_scenes{std::uintptr_t{0x208000}, std::uintptr_t{0x209000}, std::uintptr_t{0x20a000}};
        constexpr std::array child_effects{std::uintptr_t{0x20b000}, std::uintptr_t{0x20c000}, std::uintptr_t{0x20d000}};
        constexpr auto ripple_chars = std::uintptr_t{0x20e100};
        constexpr auto ripple_text = std::uintptr_t{0x20e000};
        const auto set_child = [&](std::size_t i, std::uint8_t id) {
            const auto child = child_scenes[i], component = child_effects[i];
            const auto binding = cell + 0x100 + i * 0x20;
            auto child_id = falls_uuid;
            child_id[12] = id;
            m.put(child, scene_vt);
            m.put(child + 0x3c, std::uint8_t{1});
            m.put(child + 0x78, level_cell);
            m.put(child + layout.uuid, child_id);
            m.put(child + layout.components, child + 0x400);
            m.put(child + layout.component_count, std::uint32_t{1});
            m.put(child + 0x400, component);
            m.put(component, image + sites.effect);
            m.put(component + 0x60, binding);
            m.put(component + 0xa8, image + sites.reference);
            m.put(component + 0xd0, ripple_text);
            m.put(binding + 8, child + 0x28);
        };
        m.put(ripple_text, ripple_chars);
        m.put(ripple_chars, "fx_water_decal_a__decal2_1.action.effect");
        m.put(scene + layout.children, child_list);
        m.put(scene + layout.child_count, std::uint32_t{3});
        m.put(child_list, child_scenes);
        set_child(0, 2);
        set_child(1, 4);
        set_child(2, 9);
        // Retained children UID 413 and 466 are separate spray trigger Scenes.
        // They coexist with the Effects on their owners' own component lists.
        constexpr std::array spray_scenes{std::uintptr_t{0x217000}, std::uintptr_t{0x218000}};
        constexpr char spray_path[] = "object/01_nature/water/waterfall_effect_spray_0001.pami";
        for (std::size_t i = 0; i < spray_scenes.size(); ++i) {
            const auto child = child_scenes[i], spray = spray_scenes[i];
            const auto spray_mesh = spray + 0x500;
            auto id = falls_uuid;
            id[12] = static_cast<std::uint8_t>(3 + 2 * i);
            m.put(spray, scene_vt);
            m.put(spray + 0x78, level_cell);
            m.put(spray + layout.uuid, id);
            m.put(child + layout.children, child + 0x420);
            m.put(child + layout.child_count, std::uint32_t{1});
            m.put(child + 0x420, spray);
            m.put(spray + layout.components, spray + 0x420);
            m.put(spray + layout.component_count, std::uint32_t{1});
            m.put(spray + 0x420, spray_mesh);
            m.put(spray_mesh, image + types.mesh);
            m.put(spray_mesh + 0x60, spray + 0x440);
            m.put(spray + 0x448, spray + 0x28);
            m.put(spray_mesh + 0x138, image + types.reference);
            m.put(spray_mesh + 0x148, spray_mesh);
            m.put(spray_mesh + 0x160, spray_mesh + 0x200);
            m.put(spray_mesh + 0x200, spray_mesh + 0x210);
            m.put(spray_mesh + 0x210, spray_path);
        }
        need(!inspect_nas_private_curtain(image, child_scenes[0], "fx_water_decal_a__decal2_1.action.effect",
                                         false, Memory::read, &m, sites),
             "the private curtain creation path can never take ownership of a non-leaf ripple");
        const auto ripples = [&] {
            return read_nas_curtain_ripples(image, *source, collection, Memory::read, &m, sites);
        };
        need(ripples().has_value(), "exact Nas ripple Effects admit with authentic spray children while a neighboring Effect is ignored");
        const auto sprays = [&](NativeRangeReader reader = Memory::read) {
            return observe_nas_curtain_spray_meshes(image, *source, collection, reader, &m, sites);
        };
        need(sprays(), "both exact Nas spray meshes under the correct ripple placements must qualify");
        m.put(child_scenes[0] + 0x420,spray_scenes[1]);
        need(!sprays(), "the same shared spray asset under the wrong ripple is not sufficient");
        m.put(child_scenes[0] + 0x420,spray_scenes[0]);
        m.put(spray_scenes[0] + 0x448,spray_scenes[1] + 0x28);
        need(!sprays(), "a spray mesh must be owned by its own Scene");
        m.put(spray_scenes[0] + 0x448,spray_scenes[0] + 0x28);
        m.put(spray_scenes[0] + 0x710,"object/01_nature/water/waterfall_effect_20_20_01a_00_cutoff.pami");
        need(!sprays(), "the nearby contact mesh cannot be reported as spray");
        m.put(spray_scenes[0] + 0x710,spray_path);
        const auto reparented_spray = +[](void* ctx, std::uint64_t at, std::span<std::uint8_t> out) noexcept {
            const auto count = Memory::read(ctx,at,out);
            if (at == spray_scenes[1] + 0x710)
                static_cast<Memory*>(ctx)->put(child_scenes[0] + 0x420,std::uintptr_t{0});
            return count;
        };
        need(!sprays(reparented_spray), "late spray detachment revokes the pair observation");
        m.put(child_scenes[0] + 0x420,spray_scenes[0]);
        need(sprays(), "both exact spray meshes still qualify after restoring the owner");
        std::puts("Nas spray mesh replay qualified both exact descendants and refused shared, detached or foreign meshes.");
        constexpr auto contact_scene = std::uintptr_t{0x219000};
        constexpr auto contact_members = contact_scene + 0x400;
        constexpr std::array contact_meshes{contact_scene + 0x600, contact_scene + 0xa00};
        auto contact_uuid = falls_uuid;
        contact_uuid[12] = 1;
        m.put(scene + layout.child_count, std::uint32_t{4});
        m.put(child_list + sizeof(child_scenes), contact_scene);
        m.put(contact_scene, scene_vt);
        m.put(contact_scene + 0x78, level_cell);
        m.put(contact_scene + layout.uuid, contact_uuid);
        m.put(contact_scene + layout.components, contact_members);
        m.put(contact_scene + layout.component_count, std::uint32_t{2});
        m.put(contact_members, contact_meshes);
        for (auto component : contact_meshes) {
            m.put(component, image + types.mesh);
            m.put(component + 0x60, component + 0x180);
            m.put(component + 0x188, contact_scene + 0x28);
            m.put(component + 0x138, image + types.reference);
            m.put(component + 0x148, component);
            m.put(component + 0x160, component + 0x1a0);
            m.put(component + 0x1a0, component + 0x1c0);
        }
        constexpr char regular_mesh[] = "object/01_nature/water/waterfall_effect_20_20_01a_00.pami";
        constexpr char cutoff_mesh[] = "object/01_nature/water/waterfall_effect_20_20_01a_00_cutoff.pami";
        m.put(contact_meshes[0] + 0x1c0, regular_mesh);
        m.put(contact_meshes[1] + 0x1c0, cutoff_mesh);
        const auto contacts = [&](NativeRangeReader reader = Memory::read) {
            return observe_nas_west_curtain_contact_meshes(image, *source, collection, reader, &m, sites);
        };
        need(contacts() && sprays(), "UID 411 contact meshes and nested spray meshes each qualify independently");
        m.put(contact_members, std::array{contact_meshes[1], contact_meshes[0]});
        need(contacts(), "stock contact meshes can appear in either component order");
        m.put(contact_members, contact_meshes);
        m.put(contact_scene + 0x78, std::uintptr_t{0});
        need(!contacts(), "a contact outside the current collection cannot qualify");
        m.put(contact_scene + 0x78, level_cell);
        m.put(contact_scene + layout.uuid, falls_uuid);
        need(!contacts(), "a matching shared path cannot substitute for the authored contact placement");
        m.put(contact_scene + layout.uuid, contact_uuid);
        m.put(contact_meshes[1] + 0x188, child_scenes[0] + 0x28);
        need(!contacts(), "a foreign component owner cannot qualify");
        m.put(contact_meshes[1] + 0x188, contact_scene + 0x28);
        m.put(contact_meshes[0] + 0x1c0, spray_path);
        need(!contacts() && sprays(), "a spray reference cannot substitute for the main contact mesh");
        m.put(contact_meshes[0] + 0x1c0, regular_mesh);
        m.put(child_list + 2 * sizeof(std::uintptr_t), contact_scene);
        need(!contacts(), "duplicate authored contact UUID is ambiguous");
        m.put(child_list + 2 * sizeof(std::uintptr_t), child_scenes[2]);
        const auto detached_contact = +[](void* ctx, std::uint64_t at, std::span<std::uint8_t> out) noexcept {
            const auto count = Memory::read(ctx, at, out);
            if (at == contact_meshes[1] + 0x1c0)
                static_cast<Memory*>(ctx)->put(child_list + sizeof(child_scenes), std::uintptr_t{0});
            return count;
        };
        need(!contacts(detached_contact), "a main contact detached during the read is no longer owned");
        m.put(child_list + sizeof(child_scenes), contact_scene);
        need(contacts(), "valid contact membership qualifies again after restoration");
        m.put(scene + layout.child_count, std::uint32_t{3});
        std::puts("Nas west contact mesh replay qualified the placed pair and rejected shared and stale owners.");
        m.put(child_scenes[1] + 0x78, std::uintptr_t{0});
        need(!ripples(), "a ripple from another owner cannot qualify");
        m.put(child_scenes[1] + 0x78, level_cell);
        set_child(2, 4);
        need(!ripples(), "ambiguous duplicate placement cannot qualify");
        set_child(2, 9);
        m.put(child_list + 8, child_scenes[2]);
        const auto partial = ripples();
        need(partial && (*partial)[0].scene == child_scenes[0] && !(*partial)[1].effect,
             "identical neighboring effect cannot substitute for the second placement");
        m.put(child_list + 8, child_scenes[1]);
        const auto owned = *ripples();
        constexpr auto resource = std::uintptr_t{0x210000};
        constexpr auto instance = std::uintptr_t{0x211000};
        constexpr auto native_label = std::uintptr_t{0x212000};
        constexpr auto emitters = std::uintptr_t{0x213000};
        for (std::size_t i = 0; i < owned.size(); ++i) {
            const auto placement = owned[i];
            const auto data = instance + i * 0x400;
            const std::uint64_t identity = 10 + i;
            m.put(placement.scene + 0x58, std::uint8_t{5});
            m.put(placement.scene + 0xfd, std::uint8_t{0x18});
            m.put(placement.effect + 0x58, std::uint8_t{1});
            m.put(placement.effect + 0x5b, std::uint8_t{1});
            m.put(placement.effect + 0x5c, std::uint8_t{1});
            m.put(placement.effect + 0xd8, resource);
            m.put(placement.effect + 0x250, data);
            m.put(placement.effect + 0x268, identity);
            m.put(data, image + sites.instance);
            m.put(data + 0x28, placement.effect);
            m.put(data + 0x48, resource);
            m.put(data + 0x80, identity);
            m.put(data + 0x2b8, emitters + i * 0x1000);
            m.put(data + 0x2c0, std::uint32_t{3});
        }
        m.put(resource, image + sites.resource);
        m.put(resource + 0x190, std::uint8_t{3});
        m.put(resource + 0x50, native_label);
        m.put(native_label, native_label + 0x18);
        m.put(native_label + 0x18, "fx/bg/fx_water_decal_a");
        const auto read_ripple = [&](std::size_t i) {
            return read_nas_curtain_ripple_instance(image, *source, collection, owned, i, Memory::read, &m, sites);
        };
        const auto first = [&] { return read_ripple(0); };
        const auto second = [&] { return read_ripple(1); };
        need(first() && first()->usable && second() && second()->usable && !read_ripple(2),
             "only in-range exact authored ripples can qualify ready emitters");
        m.put(native_label + 0x18, "fx/bg/fx_waterfall_20m_a");
        need(!first(), "an instance carrying the curtain label cannot stand in for the ripple");
        m.put(native_label + 0x18, "fx/bg/fx_water_decal_a");
        m.put(child_list + 8, child_scenes[2]);
        need(first() && !second(), "a replacement only revokes the affected ripple slot");
        m.put(child_list + 8, child_scenes[1]);

        NasEffectPlayback playback;
        unsigned stops = 0, starts = 0;
        const auto set = [&](const NativeNasCurtainInstance& before, bool enabled) {
            need(first() == before, "qualify the current emitter again before invoking its setter");
            if (enabled) {
                ++starts;  // Native Start can take several updates to become usable.
            } else {
                ++stops;
                m.put(owned[0].effect + 0x58, std::uint8_t{0});
                m.put(instance + 0x88, std::uint32_t{0x100});
            }
            return true;
        };
        const auto apply = [&](bool frozen) {
            const auto current = first();
            return current && playback.reconcile_owned(*current, frozen, first, set);
        };
        const auto enabled = [&](bool ready) {
            m.put(owned[0].effect + 0x58, std::uint8_t{1});
            m.put(instance + 0x88, std::uint32_t{ready ? 0u : 0x100u});
        };
        const auto settle_stop = [&] { m.put(instance + 0x88, std::uint32_t{0x500}); };
        const auto change_identity = [&](std::uint64_t identity) {
            m.put(owned[0].effect + 0x268, identity);
            m.put(instance + 0x80, identity);
        };
        const auto restore_ready = [&] {
            const auto current = first();
            return current && playback.restore_ready(*current);
        };
        m.put(owned[0].effect + 0x58, std::uint8_t{0});
        need(!restore_ready(), "a stock-disabled ripple yields no owned Start evidence");
        need(apply(true) && apply(false) && !playback.has_stop() && !stops && !starts,
             "native disabled ripple never receives a Start");
        enabled(true);
        need(!apply(true) && stops == 1 && playback.has_stop(), "one owned timed stop on the ready ripple");
        need(!apply(true) && stops == 1, "pending native stop cannot send a duplicate");
        settle_stop();
        need(apply(true), "timing transition confirms native stop");

        need(!restore_ready(), "a settled Stop does not report a thaw Start");
        m.put(child_list + 8,std::uintptr_t{0});
        need(!apply(false) && starts == 1 && playback.has_stop(),
             "the surviving Nas ripple must submit its owned Start while the sibling is streamed out");
        need(!apply(false) && starts == 1, "the survivor retains one pending Start while its sibling is absent");
        m.put(child_list + 8,child_scenes[1]);
        need(!apply(false) && !apply(false) && starts == 1 && playback.has_stop(),
             "submitted Start remains pending until the owned emitter becomes usable");
        need(!restore_ready(), "a queued Start has no ready emitter to report");
        need(!apply(true) && stops == 1, "refreeze waits for the pending Start");
        enabled(false);
        need(!restore_ready(), "an enabled but unready ripple has no positive observation");
        need(!apply(true) && stops == 1, "enabled without native readiness cannot be stopped again");
        enabled(true);
        need(!apply(true) && stops == 2 && playback.has_stop(), "ready emitter can be stopped for refreeze");
        settle_stop();
        need(apply(true) && !apply(false) && starts == 2, "refrozen ripple schedules another restore");
        enabled(true);
        auto other_identity = first().value();
        ++other_identity.identity;
        need(restore_ready() && !playback.restore_ready(other_identity) && !playback.restore_ready(*second()),
             "only the exact ready instance from the owned Start can be reported");
        m.put(child_list + 8,std::uintptr_t{0});
        need(apply(false) && apply(false) && starts == 2 && !playback.has_stop() && !restore_ready(),
             "same owned Start retires after its ready sample even while the sibling is absent");
        m.put(child_list + 8,child_scenes[1]);
        std::puts("Nas ripple replay submitted and confirmed the surviving owned Start with its sibling streamed out.");
        std::puts("Nas lip Effect observations distinguish a ready owned Start from queued and foreign instances.");

        need(!apply(true) && stops == 3 && playback.has_stop(), "new cold period owns its Stop");
        settle_stop();
        change_identity(99);
        need(apply(false) && !playback.has_stop() && starts == 2,
             "new native identity at the old address cannot receive a stale Start");
        need(apply(true), "new disabled emitter needs no Stop yet");
        enabled(true);
        need(!apply(true) && stops == 4, "a later-ready emitter may be frozen under its new identity");
        need(second()->usable && second()->enabled, "unmodified second ripple retains its native state");
        std::puts("Nas ripple stop and restore replay passed exact emitter identity and native-disabled cases.");
        std::puts("Nas ripple replay observed delayed readiness, pending refreeze and current replacement ownership.");

        NasLipPlayback lip_playback;
        const auto lip = [&](const water_pami::Phase& phase, std::uintptr_t owner, bool frozen) {
            const auto current = first();
            return current && lip_playback.for_collection(phase, owner)[0].reconcile_owned(*current, frozen, first, set);
        };
        enabled(true);
        need(!lip(main_phase, collection, true) && stops == 5, "stop the independently owned lip");
        settle_stop();
        need(lip(main_phase, collection, true), "the independent lip Stop settled");
        // The next curtain in the same collection must still own the earlier Stop.
        need(!lip(main_phase, collection, false) && starts == 3,
             "restreamed curtain lost the surviving lip's owned Start");
        enabled(true);
        need(lip(main_phase, collection, false) && starts == 3, "confirm the surviving lip exactly once");

        need(!lip(main_phase, collection, true) && stops == 6, "stop before a foreign collection arrives");
        settle_stop();
        need(lip(main_phase, collection + 8, false) && starts == 3,
             "a new collection received the previous lip's Start");
        enabled(true);
        need(!lip(main_phase, collection, true) && stops == 7, "stop before a reused collection address arrives");
        settle_stop();
        need(lip(next_phase, collection, false) && starts == 3,
             "a reused collection address received a Start from a retired generation");
        std::puts("Curtain restream preserved a surviving lip Stop in the same collection and discarded foreign receipts.");

        const auto removed_ripple = +[](void* ctx, std::uint64_t at, std::span<std::uint8_t> out) noexcept {
            const auto count = Memory::read(ctx,at,out);
            if (at == ripple_chars) static_cast<Memory*>(ctx)->put(child_list + 8,std::uintptr_t{0});
            return count;
        };
        need(!read_nas_curtain_ripples(image, *source, collection, removed_ripple, &m, sites),
             "late child removal revokes the complete pair");
        std::puts("Nas ripple pair replay qualified only the two authored children and revoked late owner loss.");
        std::puts("Nas ripple replay admitted exact Effect owners with their separate spray trigger children.");

        capture.owner_changing(scene, level_cell + 8);
        need(capture.refresh(main_phase, Memory::read, &m) == NativeNasWaterSceneCapture::State::invalidated,
             "collection change revokes the curtain before retirement");
        need(!capture.ready_curtain(main_phase) && !capture.release(next_phase) && capture.release(main_phase),
             "exact generation releases the revoked curtain");
        need(retain(), "later initializer may recapture after retirement");
        m.put(components, std::uintptr_t{0});
        need(capture.refresh(main_phase, Memory::read, &m) == NativeNasWaterSceneCapture::State::invalidated
             && capture.release(main_phase), "resident curtain revoked when component leaves");
        need(copies == 2 && releases == 2, "owned curtain copies balance");
        if (selected == &nas_curtain_27031466_scene)
            std::puts("2.06 authored curtain, ripple playback and separate spray ownership replay passed.");
        copies = releases = 0;
        std::puts("Nas curtain owner and generation replay passed.");
    }
    {
        const auto& types = nas_water_27031466_scene_types;
        Memory parented;
        parented.put(scene, image + types.scene);
        parented.put(mesh, image + types.mesh);
        parented.put(mesh + 0x138, image + types.reference);
        parented.put(collection, image + types.collection);
        auto local = authored;
        local.position[0] = local.position[1] = local.position[2] = 0;
        local.tileX = local.tileZ = 0;
        parented.put(scene + types.layout.transform, local);
        parented.put(scene + types.layout.uuid, uuid);
        parented.put(scene + types.layout.components, components);
        parented.put(scene + types.layout.component_count, std::uint32_t{1});
        const auto resolve = +[](void* context, std::uintptr_t object,
                                 water_scene_graph::TiledTransform& output) noexcept {
            auto& m = *static_cast<Memory*>(context);
            ++m.transform_reads;
            if (object != scene || !m.resolve_world) return false;
            output = m.resolved_transform;
            return true;
        };
        const auto inspect_world = [&] {
            return inspect_nas_water_scene(image, scene, Memory::read, &parented, types, resolve);
        };
        need(!inspect_nas_water_scene(image, scene, Memory::read, &parented, types),
             "stored local transform cannot stand in for this authored world placement");
        need(inspect_world().has_value(), "native world transform resolves the parented authored river");
        const auto reads = parented.transform_reads;
        parented.put(scene + types.layout.uuid, std::uint8_t{0});
        need(!inspect_world() && parented.transform_reads == reads,
             "a foreign placement cannot reach the native transform accessor");
        parented.put(scene + types.layout.uuid, uuid);
        parented.resolve_world = false;
        need(!inspect_world(), "failed world transform never falls back to local coordinates");
        parented.resolve_world = true;
        parented.transform_reads = 0;
        const water_scene_lease::Native current_native{copy_request, destroy_request, request_type, image + types.scene};
        NativeNasWaterSceneCapture current_capture;
        need(current_capture.capture(main_phase, worker_phase.thread, image, scene, current_native,
                                     Memory::read, &parented, types, resolve) && parented.transform_reads == 0,
             "parented river retained without native world access during its initializer");
        need(current_capture.refresh(main_phase, Memory::read, &parented)
                 == NativeNasWaterSceneCapture::State::waiting_for_owner && parented.transform_reads == 0,
             "native world coordinates preserve deferred collection ownership");
        parented.put(scene + 0x78, cell);
        need(current_capture.refresh(main_phase, Memory::read, &parented)
                 == NativeNasWaterSceneCapture::State::ready,
             "owned parented river reaches the existing main update");
        parented.resolved_transform.position[1] += 1;
        need(current_capture.refresh(main_phase, Memory::read, &parented)
                 == NativeNasWaterSceneCapture::State::invalidated,
             "changed resolved world height revokes the retained source");
        need(current_capture.release(main_phase) && copies == releases,
             "parented source releases through the original lease path");
        parented.resolved_transform = authored;
        const auto drop_owner = +[](void* context, std::uintptr_t object,
                                   water_scene_graph::TiledTransform& output) noexcept {
            auto& fixture = *static_cast<Memory*>(context);
            if (object != scene) return false;
            output = fixture.resolved_transform;
            fixture.put(scene + 0x78, std::uintptr_t{0});
            return true;
        };
        NativeNasWaterSceneCapture changed_owner;
        need(changed_owner.capture(main_phase, worker_phase.thread, image, scene, current_native,
                                   Memory::read, &parented, types, drop_owner),
             "owner-race fixture captures only the exact retained candidate");
        need(changed_owner.refresh(main_phase, Memory::read, &parented)
                 == NativeNasWaterSceneCapture::State::invalidated && !changed_owner.ready_scene(main_phase)
                 && changed_owner.release(main_phase), "native world access cannot authorize an owner lost during the call");
        parented.put(scene + 0x78, cell);
        parented.resolve_world = false;
        NativeNasWaterSceneCapture refused_transform;
        need(refused_transform.capture(main_phase, worker_phase.thread, image, scene, current_native,
                                       Memory::read, &parented, types, resolve),
             "world-read refusal does not prevent initializer ownership retention");
        need(refused_transform.refresh(main_phase, Memory::read, &parented)
                 == NativeNasWaterSceneCapture::State::invalidated && refused_transform.release(main_phase)
                 && copies == releases, "unresolved world transform refuses publication and balances the retained lease");
        copies = releases = 0;
        std::puts("Native world transform reuse passed parented placement, owned handoff and invalidation.");
    }
    using State = NativeNasWaterSceneCapture::State;
    Memory memory;
    {
        const auto& current = nas_water_26776744_scene_types;
        Memory updated;
        updated.put(scene, image + current.scene);
        updated.put(mesh, image + current.mesh);
        updated.put(mesh + 0x138, image + current.reference);
        const auto inspect_updated = [&] {
            return inspect_nas_water_scene(image, scene, Memory::read, &updated, current);
        };
        need(!inspect_updated(), "current build rejects the preceding build's placement layout");
        // The current game's transform accessor copies 32+8+4 bytes from
        // Scene +0x1d0, +0x1f0 and +0x1f8. Keep the fixture independent of the profile.
        updated.put(scene + 0x1cc, -1.0f);
        updated.put(scene + 0x1d0, authored);
        const auto actual = inspect_updated();
        need(actual && actual->mesh == mesh && actual->transform.tileZ == -4,
             "current build recognizes the authored placement at native height");
        updated.put(scene + 0x1d0 + offsetof(water_scene_graph::TiledTransform, position) + sizeof(float),
                    511.0f);
        need(!inspect_updated(), "current build still rejects a different waterline");
    }
    const auto inspect = [&] { return inspect_nas_water_scene(image, scene, Memory::read, &memory); };
    need(inspect() && inspect()->mesh == mesh, "exact authored Nas Scene and Mesh");
    memory.put(scene + 0x200, std::uint8_t{0});
    need(!inspect(), "different UUID rejected even with identical path");
    memory.put(scene + 0x200, uuid);
    memory.put(chars + sizeof(original_path) - 1, '.');
    need(!inspect(), "path prefix is not an exact path");
    memory.put(chars, original_path);
    auto changed = authored;
    changed.position[1] += 0.0001f;
    memory.put(scene + 0x1cc, changed);
    need(!inspect(), "changed authored height rejected");
    memory.put(scene + 0x1cc, authored);
    memory.put(scene + 0x218, std::uint32_t{2});
    memory.put(components + 8, mesh);
    need(!inspect(), "ambiguous Mesh rejected");
    memory.put(scene + 0x218, std::uint32_t{1});
    memory.put(mesh + 0x152, std::uint8_t{8});
    need(!inspect(), "retired PAMI reference rejected");
    memory.put(mesh + 0x152, std::uint8_t{0});

    NativeNasWaterSceneCapture capture;
    auto retain = [&] {
        return capture.capture(main_phase, worker_phase.thread, image, scene, native, Memory::read, &memory);
    };
    auto refresh = [&](const auto& phase) { return capture.refresh(phase, Memory::read, &memory); };
    refuse_copy = true;
    need(!retain() && copies == 1 && releases == 1, "failed native retention destroys the constructed request");
    refuse_copy = false;
    need(retain() && copies == 2 && !retain(), "initializer retains exactly once");
    need(refresh(worker_phase) == State::empty && refresh(next_phase) == State::empty, "wrong thread and epoch refused");
    need(refresh(main_phase) == State::waiting_for_owner && !capture.ready_lease(main_phase), "owner may arrive later");

    memory.put(scene + 0x78, cell);
    need(refresh(main_phase) == State::ready, "typed live owner allows transfer");
    const auto* lease = capture.ready_lease(main_phase);
    auto read = [&](void* out, std::uintptr_t at, std::size_t size) {
        return Memory::read(&memory, at, {static_cast<std::uint8_t*>(out), size}) == size;
    };
    need(lease && lease->Scene(main_phase, read) == scene && !lease->Scene(worker_phase, read), "retained Scene transferred to main");
    float global[10]{};
    need(water_scene_graph::ToCreateTransform(capture.ready_scene(main_phase)->transform, global)
        && global[8] == authored.position[1], "height preserved on the creation ABI");
    capture.owner_changing(scene, cell);
    need(refresh(main_phase) == State::ready, "same owner remains usable");
    capture.owner_changing(scene, cell + 0x10);
    need(refresh(main_phase) == State::invalidated && !capture.ready_lease(main_phase), "owner change revokes access");
    need(!capture.release(next_phase) && releases == 1, "replacement generation cannot release");
    need(capture.release(main_phase) && capture.release(main_phase) && releases == 2, "original main queue releases once");

    need(retain(), "can retain again after release");
    memory.put(cell + 8, collection + 0x30);
    need(refresh(main_phase) == State::invalidated, "owner-header change invalidates a retained Scene");
    need(capture.release(main_phase) && releases == 3, "untransferred worker lease is released by same generation");
    memory.put(cell + 8, collection + 0x28);
    need(retain() && refresh(main_phase) == State::ready, "live owner qualified on capture");
    capture.removed(scene + 0x10);
    need(refresh(main_phase) == State::ready, "unrelated removal ignored");
    capture.removed(scene);
    need(!capture.ready_scene(main_phase) && capture.release(main_phase) && releases == 4,
         "native removal revokes before releasing");
    std::puts("Nas River exact Scene, authored height, worker lease, owner change and drain checks passed");
}
