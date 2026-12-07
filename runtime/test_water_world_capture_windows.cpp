#include "field_relay_windows.hpp"
#include "water_world_capture_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <latch>
#include <string_view>
#include <thread>

namespace {

using namespace pywel;
using Initialize = WindowsWaterLifetimeSource::WorldInitializer;
using Destroy = void* (*)(void*, std::uint32_t);
using WorldFactory = WindowsWaterFactoryGatewayBinding::WorldFactory;
using SceneRegistration = WindowsWaterLifetimeSource::SceneRegistration;

constexpr std::uint64_t image = 0x140000000, owner = 0x410000, context = 0x420000, world = 0x430000;
constexpr std::uint64_t extra = 0x876543219abcdef0;
constexpr std::uint64_t extra_sixth = 0x0123456789abcdef, extra_seventh = 0xfedcba9876543210;
extern "C" std::uint8_t fixture_world_call(void*, std::uint8_t, void**, std::uint64_t, void*,
                                           std::uint64_t, std::uint64_t, Initialize);
extern "C" const std::uint8_t fixture_world_return;
extern "C" std::uint64_t* fixture_factory_call(void*, std::uint64_t*, void*, std::uint64_t, WorldFactory);
extern "C" const std::uint8_t fixture_factory_return;
constexpr std::uint32_t destroy_flags = 0xf1234567;

void put(std::span<std::uint8_t> bytes, std::size_t at, std::uint64_t value) noexcept
{
    std::memcpy(bytes.data() + at, &value, sizeof(value));
}

struct Fixture {
    Fixture()
    {
        put(owner_slot, 0, owner);
        put(owner_type, 0, image + 0x60e16a0);
        put(owner_context, 0, context);
        put(context_slot, 0, context);
        put(world_slot, 0, world);
        put(context_bytes, 0x60, world);
        put(world_bytes, 0, image + 0x60df460);
        put(world_bytes, 0x18, image + 0x60df198);
        put(world_bytes, 0x20, image + 0x60def90);
    }

    static std::size_t read(void* opaque, std::uint64_t address, std::span<std::uint8_t> out) noexcept
    {
        auto& f = *static_cast<Fixture*>(opaque);
        ++f.reads;
        const std::array ranges{
            CopiedNativeBytes{image + 0x70ddac8, f.owner_slot}, CopiedNativeBytes{owner, f.owner_type},
            CopiedNativeBytes{owner + 0x340, f.owner_context}, CopiedNativeBytes{image + 0x70dc2f0, f.context_slot},
            CopiedNativeBytes{image + 0x71ac260, f.world_slot}, CopiedNativeBytes{context, f.context_bytes},
            CopiedNativeBytes{world, f.world_bytes},
        };
        for (const auto& range : ranges) {
            if (range.address == address && range.bytes.size() == out.size()) {
                std::ranges::copy(range.bytes, out.begin());
                return out.size();
            }
        }
        return 0;
    }

    std::optional<NativePhysicsWorldCopy> current() noexcept
    {
        return source->copy_world(world, storage);
    }

    std::array<std::uint8_t, 8> owner_slot{}, owner_type{}, owner_context{}, context_slot{}, world_slot{};
    std::array<std::uint8_t, 0x68> context_bytes{};
    std::array<std::uint8_t, 0x28> world_bytes{};
    NativeWaterWorldOwnerStorage storage{};
    WindowsWaterLifetimeSource* source = nullptr;
    void* transfer = nullptr;
    std::uint64_t configuration = 0;
    std::uint8_t result = 1;
    std::latch entered{1}, resume{1};
    unsigned reads = 0, initializations = 0, destructions = 0;
    bool valid = true, hold = false, fail = false, expect_retired = true;
};

Fixture* active = nullptr;

std::uint8_t native_initialize(void* receiver, std::uint8_t mode, void** transfer,
                                std::uint64_t argument, void* configuration,
                                std::uint64_t sixth, std::uint64_t seventh)
{
    auto& f = *active;
    ++f.initializations;
    f.valid &= reinterpret_cast<std::uintptr_t>(receiver) == owner && mode == 0xa5
        && transfer == &f.transfer && argument == extra && configuration == &f.configuration
        && sixth == extra_sixth && seventh == extra_seventh;
    if (transfer == &f.transfer) {
        *transfer = nullptr;
    }
    if (f.hold) {
        f.entered.count_down();
        f.resume.wait();
    }
    if (f.fail) {
        throw 73;
    }
    return f.result;
}

void* native_destroy(void* receiver, std::uint32_t flags)
{
    auto& f = *active;
    ++f.destructions;
    f.valid &= flags == destroy_flags && f.current().has_value() != f.expect_retired;
    return receiver;
}

struct FactoryFixture {
    static std::size_t read(void* opaque, std::uint64_t, std::span<std::uint8_t>) noexcept
    {
        ++static_cast<FactoryFixture*>(opaque)->reads;
        return 0;
    }

    std::uint64_t output = 0;
    std::uint64_t descriptor = 0;
    unsigned calls = 0;
    unsigned reads = 0;
    bool valid = true;
    bool fail = false;
    bool hold = false;
    std::latch entered{1}, resume{1};
};

FactoryFixture* active_factory = nullptr;

std::uint64_t* native_factory(void* receiver, std::uint64_t* output, void* descriptor, std::uint64_t requested)
{
    auto& f = *active_factory;
    ++f.calls;
    f.valid &= reinterpret_cast<std::uintptr_t>(receiver) == world + 0x18 && output == &f.output
        && descriptor == &f.descriptor && requested == UINT64_MAX;
    if (f.hold) {
        f.entered.count_down();
        f.resume.wait();
    }
    if (f.fail) {
        throw 29;
    }
    f.output = extra;
    return output;
}

struct SceneFixture {
    unsigned calls = 0;
    bool valid = true;
    bool fail = false;
    bool hold = false;
    std::latch entered{1}, resume{1};
};

SceneFixture* active_scene = nullptr;
constexpr std::uint64_t scene = 0x510000, attachment = 0x520000;
constexpr std::uint8_t first_flag = 0xa5, second_flag = 0x38;

void native_scene(void* receiver, void* attached, std::uint8_t flag0, std::uint8_t flag1)
{
    auto& f = *active_scene;
    ++f.calls;
    f.valid &= reinterpret_cast<std::uintptr_t>(receiver) == scene
        && reinterpret_cast<std::uintptr_t>(attached) == attachment && flag0 == first_flag && flag1 == second_flag;
    if (f.hold) {
        f.entered.count_down();
        f.resume.wait();
    }
    if (f.fail) {
        throw 41;
    }
}

#pragma section(".pyworld", read)
__declspec(allocate(".pyworld")) constinit Initialize initialize_slot = native_initialize;
__declspec(allocate(".pyworld")) constinit Destroy destroy_slot = native_destroy;
__declspec(allocate(".pyworld")) constinit WorldFactory factory_slot = native_factory;
__declspec(allocate(".pyworld")) constinit SceneRegistration scene_slot = native_scene;

template<class Method>
Method load(const Method& slot) noexcept
{
    return *static_cast<const volatile Method*>(&slot);
}

bool read_only(const void* slot) noexcept
{
    MEMORY_BASIC_INFORMATION info{};
    return VirtualQuery(slot, &info, sizeof(info)) == sizeof(info)
        && info.Type == MEM_IMAGE && info.Protect == PAGE_READONLY;
}

bool verify_factory_slot(bool reject, bool with_scene)
{
    FactoryFixture fixture;
    active_factory = &fixture;
    const WaterFactoryGatewaySource callbacks{
        &fixture, FactoryFixture::read,
        [](void*, NativeWaterFactoryAttachmentScope) noexcept -> std::optional<ObservedWaterAttachment> {
            return std::nullopt;
        },
        [](void*, std::uint64_t) noexcept -> std::optional<NativeWaterWorldIdentity> { return std::nullopt; },
        [](void*, const BoundNativeWaterToken&) noexcept {},
    };
    WindowsWaterFactoryGatewayBinding binding(image, GetCurrentThreadId(), callbacks);
    WindowsWaterFactorySlot slot;
    const auto backend = slot.backend(with_scene ? WindowsWaterSlotSet::factory_and_scene : WindowsWaterSlotSet::factory);
    const NativeWaterWorldFactoryRoute route{
        reinterpret_cast<std::uintptr_t>(&factory_slot),
        reject && !with_scene ? reinterpret_cast<std::uintptr_t>(native_destroy)
                              : reinterpret_cast<std::uintptr_t>(native_factory),
        reinterpret_cast<std::uintptr_t>(&fixture_factory_return),
    };
    SceneFixture scene_fixture;
    active_scene = &scene_fixture;
    WindowsWaterLifetimeSource scene_source(image, {WaterArchiveRoot::base, "leveldata/hda/fixture.pami", {}},
        {}, {}, FactoryFixture::read, &fixture, WindowsWaterLifetimeSource::WorldEntry::inline_relay);
    const auto paired = with_scene ? std::optional{WindowsWaterSceneSlotSource{
        {reinterpret_cast<std::uintptr_t>(&scene_slot),
         reject ? reinterpret_cast<std::uintptr_t>(native_destroy) : reinterpret_cast<std::uintptr_t>(native_scene)},
        &scene_source,
    }} : std::nullopt;
    if (!read_only(&factory_slot) || !read_only(&scene_slot)) {
        return false;
    }
    const bool staged = backend.stage(backend.context, image, route, binding, paired);
    if (reject) {
        return !staged && !backend.open(backend.context) && backend.retire(backend.context)
            && load(factory_slot) == native_factory && load(scene_slot) == native_scene
            && read_only(&factory_slot) && read_only(&scene_slot) && !fixture.calls && !fixture.reads && !scene_fixture.calls;
    }
    const auto forward = load(factory_slot);
    const auto scene_forward = load(scene_slot);
    const auto invoke_scene = [&] {
        scene_forward(reinterpret_cast<void*>(scene), reinterpret_cast<void*>(attachment), first_flag, second_flag);
    };
    const auto invoke = [&] {
        return fixture_factory_call(reinterpret_cast<void*>(world + 0x18), &fixture.output, &fixture.descriptor,
                                    UINT64_MAX, forward);
    };
    if (!staged || forward == native_factory || !read_only(&factory_slot) || !read_only(&scene_slot)
        || with_scene != (scene_forward != native_scene) || invoke() != &fixture.output
        || fixture.output != extra || fixture.reads || !backend.open(backend.context)
        || backend.open(backend.context) || invoke() != &fixture.output) {
        return false;
    }
    WindowsWaterFactorySlot duplicate;
    const auto other = duplicate.backend();
    if (other.stage(other.context, image, route, binding, std::nullopt) || !other.retire(other.context)
        || load(factory_slot) != forward || load(scene_slot) != scene_forward) {
        return false;
    }
    if (with_scene) {
        invoke_scene();
        scene_fixture.fail = true;
        try {
            invoke_scene();
            return false;
        } catch (int error) {
            if (error != 41) {
                return false;
            }
        }
        scene_fixture.fail = false;
        scene_fixture.hold = true;
        std::jthread worker(invoke_scene);
        scene_fixture.entered.wait();
        const bool blocked = !backend.retire(backend.context) && load(factory_slot) == native_factory
            && load(scene_slot) == native_scene && read_only(&factory_slot) && read_only(&scene_slot);
        scene_fixture.resume.count_down();
        worker.join();
        scene_fixture.hold = false;
        if (!blocked || !backend.retire(backend.context)) {
            return false;
        }
        invoke_scene();
        return scene_fixture.valid && scene_fixture.calls == 4 && !fixture.reads && invoke() == &fixture.output;
    }
    fixture.fail = true;
    try {
        invoke();
        return false;
    } catch (int error) {
        if (error != 29) {
            return false;
        }
    }
    fixture.fail = false;
    fixture.hold = true;
    std::uint64_t* result = nullptr;
    std::jthread worker([&] { result = invoke(); });
    fixture.entered.wait();
    const bool blocked = !backend.retire(backend.context) && load(factory_slot) == native_factory
        && read_only(&factory_slot);
    fixture.resume.count_down();
    worker.join();
    fixture.hold = false;
    return blocked && result == &fixture.output && backend.retire(backend.context)
        && invoke() == &fixture.output && fixture.valid && fixture.calls == 5 && !fixture.reads
        && load(factory_slot) == native_factory && backend.retire(backend.context);
}

}  // namespace

int main(int argc, char** argv)
{
    const std::string_view mode = argc > 1 ? argv[1] : "";
    const bool with_scene = mode == "scene" || mode == "scene-reject";
    const bool reject = mode == "reject" || mode == "scene-reject";
    if (reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) != image
        || !read_only(&initialize_slot) || !read_only(&destroy_slot)) {
        return 1;
    }
    if (!verify_factory_slot(reject, with_scene)) {
        std::puts("The typed slots did not preserve forwarding and retirement.");
        return 12;
    }
    if (with_scene) {
        std::puts(reject ? "A mismatched Scene original refused both slots."
                         : "Verified paired read-only Scene and World slots, unwind, drain, and cached forwarding.");
        return 0;
    }
    std::puts("Verified the read-only World factory slot, native forwarding, and cached calls after retirement.");
    Fixture f;
    active = &f;
    WindowsWaterLifetimeSource source(image, {WaterArchiveRoot::base, {}, {}}, {}, {}, Fixture::read, &f,
                                       WindowsWaterLifetimeSource::WorldEntry::typed_initializer);
    f.source = &source;
    const NativeWaterWorldOwnerRoute route{
        {reinterpret_cast<std::uintptr_t>(&initialize_slot), reinterpret_cast<std::uintptr_t>(native_initialize)},
        reinterpret_cast<std::uintptr_t>(&destroy_slot), reinterpret_cast<std::uintptr_t>(native_destroy),
        reinterpret_cast<std::uintptr_t>(&fixture_world_return),
    };
    if (reject) {
        auto changed = route;
        changed.destroy_original = route.initialize.original;
        if (install_windows_water_world_capture(image, changed, source) || !stop_windows_water_world_capture()
            || load(initialize_slot) != native_initialize || load(destroy_slot) != native_destroy
            || !read_only(&initialize_slot) || !read_only(&destroy_slot) || f.reads) {
            return 2;
        }
        std::puts("Mismatched destructor slot refused the pair without publishing the initializer.");
        return 0;
    }

    if (!install_windows_water_world_capture(image, route, source)
        || !read_only(&initialize_slot) || !read_only(&destroy_slot)) {
        return 3;
    }
    const auto initialize = load(initialize_slot);
    const auto destroy = load(destroy_slot);
    const auto receiver = reinterpret_cast<void*>(owner);
    const auto invoke = [&] {
        return fixture_world_call(receiver, 0xa5, &f.transfer, extra, &f.configuration,
                                  extra_sixth, extra_seventh, initialize);
    };
    if (initialize(receiver, 0xa5, &f.transfer, extra, &f.configuration, extra_sixth, extra_seventh) != 1
        || f.reads || f.current()) {
        return 4;
    }
    f.transfer = &f.configuration;
    if (initialize == native_initialize || destroy == native_destroy || invoke() != 1 || f.transfer
        || !f.current() || f.current()->generation != 1 || !f.valid) {
        return 4;
    }

    f.expect_retired = false;
    auto* const other = reinterpret_cast<void*>(owner + 8);
    if (destroy(other, destroy_flags) != other || !f.current() || !f.valid) {
        return 5;
    }
    f.expect_retired = true;
    if (destroy(receiver, destroy_flags) != receiver || f.current() || !f.valid) {
        return 6;
    }
    f.result = 2;
    const auto reads_after_destroy = f.reads;
    if (invoke() != 2 || f.current() || f.reads != reads_after_destroy) {
        return 7;
    }
    f.fail = true;
    try {
        invoke();
        return 8;
    } catch (int error) {
        if (error != 73 || f.current()) {
            return 8;
        }
    }
    f.fail = false;
    f.result = 1;
    if (invoke() != 1 || !f.current() || f.current()->generation != 2) {
        return 9;
    }

    f.hold = true;
    std::uint8_t worker_result = 0;
    std::jthread worker([&] { worker_result = invoke(); });
    f.entered.wait();
    const auto reads_before_close = f.reads;
    const bool waiting = !stop_windows_water_world_capture() && load(initialize_slot) == native_initialize
        && load(destroy_slot) == native_destroy && read_only(&initialize_slot) && read_only(&destroy_slot);
    f.resume.count_down();
    worker.join();
    f.hold = false;
    if (!waiting || worker_result != 1 || !stop_windows_water_world_capture() || f.current()
        || f.reads != reads_before_close) {
        return 10;
    }
    const auto reads_after_stop = f.reads;
    if (invoke() != 1 || destroy(receiver, destroy_flags) != receiver || f.reads != reads_after_stop
        || f.current() || f.initializations != 7 || f.destructions != 3 || !f.valid
        || !stop_windows_water_world_capture()) {
        return 11;
    }
    std::puts("Verified both typed World slots, original arguments and returns, owner retirement, unwind, and sealed cached forwards.");
    return 0;
}
