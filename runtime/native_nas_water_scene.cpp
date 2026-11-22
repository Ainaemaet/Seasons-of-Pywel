#include "native_nas_water_scene.hpp"

#include <array>
#include <cmath>
#include <cstring>

namespace pywel {
namespace {

constexpr std::uintptr_t address_limit = 0x00007fffffff0000;
constexpr std::array<std::uint8_t, 16> placement{
    0x8b, 0x87, 0xa3, 0x55, 0x54, 0x00, 0x6f, 0x7a, 0x04, 0, 0, 0, 0, 0, 0, 0,
};

struct Reader {
    NativeRangeReader read;
    void* context;

    static bool contains(std::uintptr_t address, std::size_t size) noexcept
    {
        return address >= 0x10000 && size && size <= address_limit && address <= address_limit - size;
    }

    bool operator()(void* out, std::uintptr_t address, std::size_t size) const noexcept
    {
        return read && contains(address, size)
            && read(context, address, {static_cast<std::uint8_t*>(out), size}) == size;
    }

    template<class T>
    bool at(std::uintptr_t address, T& out) const noexcept
    {
        return (*this)(&out, address, sizeof(out));
    }
};

bool matches_transform(const water_scene_graph::TiledTransform& transform) noexcept
{
    float global[10]{};
    if (!water_scene_graph::ToCreateTransform(transform, global)) {
        return false;
    }
    return global[0] == 1 && global[1] == 1 && global[2] == 1
        && global[3] == 0 && global[4] == 0 && global[5] == 0 && std::abs(global[6]) == 1
        && std::abs(global[7] - (-10175.39453125f)) <= .005f && global[8] == 512.2406005859375f
        && std::abs(global[9] - (-4408.37255859375f)) <= .005f;
}

enum class OwnerState { waiting, live, invalid };

OwnerState observe_owner(Reader read, std::uintptr_t image, std::uintptr_t scene,
                         std::uintptr_t& cell, std::uintptr_t& header,
                         const NativeNasWaterSceneTypes& types) noexcept
{
    if (!read.at(scene + 0x78, cell)) {
        return OwnerState::invalid;
    }
    if (!cell) {
        return OwnerState::waiting;
    }
    if (!Reader::contains(cell, 16) || !read.at(cell + 8, header)) {
        return OwnerState::invalid;
    }
    if (!header) {
        return OwnerState::waiting;
    }
    std::uint8_t atomic = 0, dead = 1;
    std::uintptr_t type = 0;
    return header >= 0x10028 && Reader::contains(header, 0x16)
        && read.at(cell + 4, atomic) && atomic == 1
        && read.at(header + 0x15, dead) && !dead
        && read.at(header - 0x28, type) && type == image + types.collection
        ? OwnerState::live : OwnerState::invalid;
}

}  // namespace

bool matches_nas_water_mesh_reference(
    std::uintptr_t image, std::uintptr_t mesh, std::string_view path,
    NativeRangeReader provider, void* context, const NativeNasWaterSceneTypes& types) noexcept
{
    const Reader read{provider, context};
    std::uintptr_t type = 0, back = 0, text = 0, chars = 0;
    std::uint8_t flags = 0;
    char actual[240]{};
    return !path.empty() && path.size() < sizeof(actual)
        && Reader::contains(image, 0x13cc4000) && Reader::contains(mesh, 0x168)
        && read.at(mesh, type) && type == image + types.mesh
        && read.at(mesh + 0x138, type) && type == image + types.reference
        && read.at(mesh + 0x148, back) && back == mesh
        && read.at(mesh + 0x152, flags) && !(flags & 8)
        && read.at(mesh + 0x160, text) && read.at(text, chars)
        && read(actual, chars, path.size() + 1) && !actual[path.size()]
        && std::string_view(actual, path.size()) == path;
}

std::optional<NativeNasWaterScene> inspect_nas_water_scene(
    std::uintptr_t image, std::uintptr_t scene, NativeRangeReader provider, void* context,
    const NativeNasWaterSceneTypes& types) noexcept
{
    const Reader read{provider, context};
    std::uintptr_t type = 0, components = 0;
    std::uint8_t atomic = 0, dead = 1;
    std::uint32_t count = 0;
    std::array<std::uint8_t, 16> uuid{};
    std::array<std::uintptr_t, 64> entries{};
    NativeNasWaterScene source{scene, 0, {}};
    if (!Reader::contains(image, 0x13cc4000) || !Reader::contains(scene, 0x21c)
        || !read.at(scene, type) || type != image + types.scene
        || !read.at(scene + 0x200, uuid) || uuid != placement
        || !read.at(scene + 0x3c, atomic) || atomic != 1
        || !read.at(scene + 0x3d, dead) || dead
        || !read.at(scene + types.transform_offset, source.transform) || !matches_transform(source.transform)
        || !read.at(scene + 0x218, count) || !count || count > entries.size()
        || !read.at(scene + 0x210, components)
        || !read(entries.data(), components, count * sizeof(entries.front()))) {
        return std::nullopt;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto component = entries[i];
        if (!component) {
            continue;
        }
        if (!read.at(component, type)) {
            return std::nullopt;
        }
        if (type == image + types.mesh) {
            std::uint8_t initialized = 0;
            if (source.mesh || !matches_nas_water_mesh_reference(image, component, nas_water_original_path,
                                                                 provider, context, types)
                || !read.at(component + 0x58, initialized) || !initialized) {
                return std::nullopt;
            }
            source.mesh = component;
        }
    }
    return source.mesh ? std::optional{source} : std::nullopt;
}

bool NativeNasWaterSceneCapture::capture(
    const water_pami::Phase& main, std::uint32_t initializer_thread, std::uintptr_t image,
    std::uintptr_t scene, const water_scene_lease::Native& native, NativeRangeReader read, void* context,
    const NativeNasWaterSceneTypes& types)
{
    if (lease_.Owned() || !main.Same(main) || !initializer_thread) {
        return false;
    }
    const auto source = inspect_nas_water_scene(image, scene, read, context, types);
    if (!source || native.sceneVt != image + types.scene) {
        return false;
    }
    std::uintptr_t cell = 0, header = 0;
    const auto owner = observe_owner({read, context}, image, scene, cell, header, types);
    if (owner == OwnerState::invalid) {
        return false;
    }
    auto holding = main;
    holding.thread = initializer_thread;
    if (!lease_.AcquireBorrowedScene(holding, native, scene, Reader{read, context})) {
        return false;
    }
    main_ = main;
    holding_ = holding;
    source_ = *source;
    types_ = types;
    image_ = image;
    if (owner == OwnerState::live) {
        owner_cell_ = cell;
        owner_header_ = header;
    }
    state_ = State::waiting_for_owner;
    return true;
}

NativeNasWaterSceneCapture::State NativeNasWaterSceneCapture::refresh(
    const water_pami::Phase& main, NativeRangeReader read, void* context)
{
    if (!main_.Same(main) || !lease_.Owned()) {
        return State::empty;
    }
    if (state_ == State::invalidated) {
        return state_;
    }
    const Reader reader{read, context};
    const auto scene = lease_.Scene(holding_, reader);
    const auto observed = inspect_nas_water_scene(image_, scene, read, context, types_);
    if (!observed || observed->mesh != source_.mesh
        || std::memcmp(&observed->transform, &source_.transform, sizeof(source_.transform)) != 0) {
        return state_ = State::invalidated;
    }
    std::uintptr_t cell = 0, header = 0;
    const auto owner = observe_owner(reader, image_, scene, cell, header, types_);
    if (owner == OwnerState::waiting && !owner_cell_) {
        return state_ = State::waiting_for_owner;
    }
    if (owner != OwnerState::live || (owner_cell_ && (owner_cell_ != cell || owner_header_ != header))) {
        return state_ = State::invalidated;
    }
    if (!holding_.Same(main) && !lease_.Transfer(holding_, main, reader)) {
        return state_ = State::invalidated;
    }
    holding_ = main;
    owner_cell_ = cell;
    owner_header_ = header;
    return state_ = State::ready;
}

const water_scene_lease::Lease* NativeNasWaterSceneCapture::ready_lease(
    const water_pami::Phase& main) const noexcept
{
    return state_ == State::ready && main_.Same(main) ? &lease_ : nullptr;
}

const NativeNasWaterScene* NativeNasWaterSceneCapture::ready_scene(
    const water_pami::Phase& main) const noexcept
{
    return ready_lease(main) ? &source_ : nullptr;
}

void NativeNasWaterSceneCapture::owner_changing(std::uintptr_t scene, std::uintptr_t next_cell) noexcept
{
    if (owner_cell_ && owner_cell_ != next_cell) {
        removed(scene);
    }
}

void NativeNasWaterSceneCapture::removed(std::uintptr_t scene) noexcept
{
    if (lease_.Owned() && source_.scene == scene) {
        state_ = State::invalidated;
    }
}

bool NativeNasWaterSceneCapture::release(const water_pami::Phase& main)
{
    if (!lease_.Owned()) {
        return true;
    }
    if (!main_.Same(main) || !lease_.Release(holding_)) {
        return false;
    }
    main_ = holding_ = {};
    source_ = {};
    types_ = {};
    image_ = owner_cell_ = owner_header_ = 0;
    state_ = State::empty;
    return true;
}

}  // namespace pywel
