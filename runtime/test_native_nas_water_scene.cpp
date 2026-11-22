#include "native_nas_water_scene.hpp"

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
    std::array<std::uint8_t, 0x7000> bytes{};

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

}  // namespace

int main()
{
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
