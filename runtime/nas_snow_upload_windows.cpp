#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "nas_snow_upload_windows.hpp"
#include "d3d12_almanac_com.hpp"
#include <MinHook.h>

#include <atomic>
#include <mutex>

namespace pywel {
namespace {

using menu::d3d12::acquire_com;
using menu::d3d12::ComOwner;
constexpr UINT side = NasSnowTextureRows::side;
constexpr UINT cells = side * side;
constexpr UINT stock_strip = 256;
constexpr UINT atlas_width = (stock_strip + 1) * side;
constexpr UINT alignment = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
constexpr UINT pitch = (atlas_width * 4 + alignment - 1) / alignment * alignment;
constexpr UINT atlas_bytes = pitch * side;
constexpr auto format = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr GUID atlas_key{0x2f09bc03,0x0fca,0x4279,{0xb9,0x73,0x51,0x7b,0x47,0xcd,0x5a,0x5b}};
using CopyMethod = decltype(ID3D12GraphicsCommandListVtbl::CopyTextureRegion);
using BarrierMethod = decltype(ID3D12GraphicsCommandListVtbl::ResourceBarrier);
std::atomic<CopyMethod> forward_copy{};
std::atomic<BarrierMethod> forward_barrier{};
std::atomic<bool> recorded{}, shader_refresh_recorded{};
std::mutex atlas_mutex, install_mutex;
NasSnowCadence cadence;
std::mutex cadence_mutex;
std::atomic<bool> observers_ready{};
std::atomic<unsigned> cadence_reports{};
thread_local bool inside_snow_copy = false;

void observe_terrain_command(std::uint64_t resource, unsigned event) noexcept
{
    const std::lock_guard lock(cadence_mutex);
    cadence.command(resource, event);
}

std::uint32_t stock_pixel(std::span<const std::uint32_t> stock, UINT cell) noexcept
{
    const auto row = climate_side - 1 - NasSnowTextureRows::top - cell / side;
    return stock[row * climate_side + NasSnowTextureRows::left + cell % side];
}

// One immutable upload buffer per terrain texture. Its private COM reference
// lives on the destination, so a later weather update or command-list reset
// cannot overwrite or retire data still in use by an earlier submission.
ComOwner<ID3D12Resource> upload_atlas(ID3D12Resource* target, std::span<const std::uint32_t> stock) noexcept
{
    const std::unique_lock lock(atlas_mutex, std::try_to_lock);
    if (!lock) return {};
    ID3D12Resource* existing = nullptr;
    UINT size = sizeof(existing);
    const auto lookup = target->lpVtbl->GetPrivateData(target, atlas_key, &size, &existing);
    if (SUCCEEDED(lookup)) return ComOwner<ID3D12Resource>{existing};
    if (lookup != DXGI_ERROR_NOT_FOUND) return {};

    const auto device = menu::d3d12::device_of(target);
    if (!device) return {};
    D3D12_HEAP_PROPERTIES destination_heap{};
    D3D12_HEAP_FLAGS flags{};
    if (FAILED(target->lpVtbl->GetHeapProperties(target, &destination_heap, &flags))
        || destination_heap.CreationNodeMask != 1 || destination_heap.VisibleNodeMask != 1) return {};
    const D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_UPLOAD, D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
        D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
    const D3D12_RESOURCE_DESC buffer{D3D12_RESOURCE_DIMENSION_BUFFER, 0, atlas_bytes, 1, 1, 1,
        DXGI_FORMAT_UNKNOWN, {1,0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
    auto atlas = acquire_com<ID3D12Resource>([&](void** out) {
        return device->lpVtbl->CreateCommittedResource(device.get(), &heap, D3D12_HEAP_FLAG_NONE, &buffer,
            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_ID3D12Resource, out);
    });
    if (!atlas) return {};
    void* mapped = nullptr;
    const D3D12_RANGE unread{};
    if (FAILED(atlas->lpVtbl->Map(atlas.get(), 0, &unread, &mapped))) return {};
    if (!mapped) {
        atlas->lpVtbl->Unmap(atlas.get(), 0, &unread);
        return {};
    }
    auto* bytes = static_cast<std::uint8_t*>(mapped);
    // Each horizontal strip keeps the original green, blue and alpha for a
    // complete row. The last strip also keeps its varying original red.
    for (UINT y = 0; y < side; ++y) {
        auto* row = bytes + y * pitch;
        for (UINT strip = 0; strip <= stock_strip; ++strip) {
            for (UINT x = 0; x < side; ++x) {
                const auto word = stock_pixel(stock, y * side + x);
                *row++ = static_cast<std::uint8_t>(strip == stock_strip ? word >> 24 : strip);
                *row++ = static_cast<std::uint8_t>(word >> 16);
                *row++ = static_cast<std::uint8_t>(word >> 8);
                *row++ = static_cast<std::uint8_t>(word);
            }
        }
    }
    const D3D12_RANGE written{0, atlas_bytes};
    atlas->lpVtbl->Unmap(atlas.get(), 0, &written);
    if (FAILED(target->lpVtbl->SetPrivateDataInterface(target, atlas_key,
        reinterpret_cast<IUnknown*>(atlas.get())))) return {};
    return atlas;
}

void STDMETHODCALLTYPE after_game_copy(ID3D12GraphicsCommandList* list,
    const D3D12_TEXTURE_COPY_LOCATION* dst, UINT x, UINT y, UINT z,
    const D3D12_TEXTURE_COPY_LOCATION* src, const D3D12_BOX* box) noexcept
{
    const auto original = forward_copy.load(std::memory_order_acquire);
    const auto named = inside_snow_copy ? 0 : nas_snow_texture_hint();
    auto* target = nas_snow_write_target(dst, src, named);
    if (!target) {
        original(list, dst, x, y, z, src, box);
        return;
    }
    inside_snow_copy = true;
    const auto incoming_error = GetLastError();
    if (list->lpVtbl->GetType(list) == D3D12_COMMAND_LIST_TYPE_DIRECT)
        observe_terrain_command(named, NasSnowCadence::upload);
    SetLastError(incoming_error);
    original(list, dst, x, y, z, src, box);
    const auto error = GetLastError();
    auto rows = copy_nas_snow_texture_rows(named);
    if (rows) limit_nas_snow_to_upload(*rows, x, y, z, src->PlacedFootprint.Footprint, box);
    if (rows && record_nas_snow_copy(list, target, *rows, nas_snow_stock_grid()))
        recorded.store(true, std::memory_order_relaxed);
    inside_snow_copy = false;
    SetLastError(error);
}

void STDMETHODCALLTYPE before_shader_read(ID3D12GraphicsCommandList* list,
    UINT count, const D3D12_RESOURCE_BARRIER* barriers) noexcept
{
    const auto original = forward_barrier.load(std::memory_order_acquire);
    const auto named = inside_snow_copy ? 0 : nas_snow_texture_hint();
    if (auto* target = nas_snow_shader_target(count, barriers, named)) {
        const auto error = GetLastError();
        inside_snow_copy = true;
        if (list->lpVtbl->GetType(list) == D3D12_COMMAND_LIST_TYPE_DIRECT)
            observe_terrain_command(named, NasSnowCadence::shader_transition);
        const auto rows = copy_nas_snow_texture_rows(named);
        if (rows && record_nas_snow_copy(list, target, *rows, nas_snow_stock_grid()))
            shader_refresh_recorded.store(true, std::memory_order_relaxed);
        inside_snow_copy = false;
        SetLastError(error);
    }
    original(list, count, barriers);
}

template<class Method>
void observe_method(Method entry, Method observer, std::atomic<Method>& forward) noexcept
{
    if (!entry || forward.load(std::memory_order_acquire)) return;
    auto* method = reinterpret_cast<void*>(entry);
    void* original = nullptr;
    if (MH_CreateHook(method, reinterpret_cast<void*>(observer), &original) != MH_OK) return;
    forward.store(reinterpret_cast<Method>(original), std::memory_order_release);
    if (MH_EnableHook(method) != MH_OK) {
        MH_RemoveHook(method);
        forward.store(nullptr, std::memory_order_release);
    }
}

} // namespace

ID3D12Resource* nas_snow_write_target(const D3D12_TEXTURE_COPY_LOCATION* dst,
    const D3D12_TEXTURE_COPY_LOCATION* src, std::uintptr_t named) noexcept
{
    if (!named || !dst || reinterpret_cast<std::uintptr_t>(dst->pResource) != named ||
        dst->Type != D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX || dst->SubresourceIndex != 0 ||
        !src || !src->pResource || src->pResource == dst->pResource ||
        src->Type != D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT) return nullptr;
    return dst->pResource;
}

ID3D12Resource* nas_snow_shader_target(UINT count, const D3D12_RESOURCE_BARRIER* barriers,
    std::uintptr_t named) noexcept
{
    if (!named || !barriers) return nullptr;
    ID3D12Resource* target = nullptr;
    constexpr UINT shader_states = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE
        | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    for (UINT i = 0; i < count; ++i) {
        const auto& barrier = barriers[i];
        // Preserve alias and ordering dependencies in mixed batches.
        if (barrier.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION) return nullptr;
        const auto& step = barrier.Transition;
        if (reinterpret_cast<std::uintptr_t>(step.pResource) != named) continue;
        if (target || barrier.Flags != D3D12_RESOURCE_BARRIER_FLAG_NONE
            || (step.Subresource != 0 && step.Subresource != D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES)
            || step.StateBefore != D3D12_RESOURCE_STATE_COPY_DEST
            || !step.StateAfter || (static_cast<UINT>(step.StateAfter) & ~shader_states)) return nullptr;
        target = step.pResource;
    }
    return target;
}

void limit_nas_snow_to_upload(NasSnowTextureRows& rows, UINT x, UINT y, UINT z,
    const D3D12_SUBRESOURCE_FOOTPRINT& footprint, const D3D12_BOX* box) noexcept
{
    const auto area = box ? *box : D3D12_BOX{0,0,0,footprint.Width,footprint.Height,footprint.Depth};
    if (z || x >= climate_side || y >= climate_side || area.front || area.back != 1 ||
        area.left >= area.right || area.right > footprint.Width ||
        area.top >= area.bottom || area.bottom > footprint.Height || !footprint.Depth ||
        footprint.Format != format || area.right - area.left > climate_side - x ||
        area.bottom - area.top > climate_side - y) {
        rows.covered.reset();
        return;
    }
    for (UINT i = 0; i < cells; ++i) {
        const auto px = rows.left + i % side, py = rows.top + i / side;
        if (px < x || px >= x + (area.right-area.left) || py < y || py >= y + (area.bottom-area.top))
            rows.covered.reset(i);
    }
}

bool record_nas_snow_copy(ID3D12GraphicsCommandList* list, ID3D12Resource* target,
    const NasSnowTextureRows& rows, std::span<const std::uint32_t> stock) noexcept
{
    if (!list || !target || rows.covered.none() || stock.size() != climate_texels
        || list->lpVtbl->GetType(list) != D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
    D3D12_RESOURCE_DESC desc{};
    target->lpVtbl->GetDesc(target, &desc);
    if (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width != climate_side
        || desc.Height != climate_side || desc.DepthOrArraySize != 1 || desc.MipLevels != 1
        || (desc.Format != format && desc.Format != DXGI_FORMAT_R8G8B8A8_TYPELESS)
        || desc.SampleDesc.Count != 1 || desc.SampleDesc.Quality != 0) return false;
    std::array<UINT16, cells> strips{};
    for (UINT i = 0; i < cells; ++i) {
        if (!rows.covered[i]) continue;
        const auto& c = rows.rgba[i];
        const auto word = stock_pixel(stock, i);
        const auto gba = (UINT{c[1]} << 16) | (UINT{c[2]} << 8) | c[3];
        if (gba != (word & 0xffffff)) return false;
        strips[i] = static_cast<UINT16>(c[0] == word >> 24 ? stock_strip : c[0]);
    }
    const auto atlas = upload_atlas(target, stock);
    if (!atlas) return false;
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = atlas.get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint.Footprint = {format, atlas_width, side, 1, pitch};
    dst.pResource = target;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    for (UINT y = 0; y < side; ++y) {
        const UINT start = y * side;
        for (UINT x = 0; x < side;) {
            const auto first = x++;
            if (!rows.covered[start + first]) continue;
            const auto strip = strips[start + first];
            while (x < side && rows.covered[start + x] && strips[start + x] == strip) ++x;
            const UINT offset = strip * side;
            const D3D12_BOX run{offset + first, y, 0, offset + x, y + 1, 1};
            list->lpVtbl->CopyTextureRegion(list, &dst, rows.left + first, rows.top + y, 0, &src, &run);
        }
    }
    return true;
}

void observe_nas_snow_copies(ID3D12GraphicsCommandList* list) noexcept
{
    if (!list) return;
    const std::lock_guard lock(install_mutex);
    observe_method<CopyMethod>(list->lpVtbl->CopyTextureRegion, after_game_copy, forward_copy);
    observe_method<BarrierMethod>(list->lpVtbl->ResourceBarrier, before_shader_read, forward_barrier);
    observers_ready.store(forward_copy.load() && forward_barrier.load(), std::memory_order_release);
}

void sample_nas_snow_cadence(const std::optional<NasSnowPosition>& position,
    const std::optional<ResidentClimateTexture>& texture, const std::optional<FieldClockInstant>& time,
    std::uint64_t revision, std::uint64_t wall_ms) noexcept
{
    const std::lock_guard lock(cadence_mutex);
    if (!position || !texture || !time || !observers_ready.load(std::memory_order_acquire)) {
        cadence.clear();
        return;
    }
    if (const auto result = cadence.sample(*position, *texture, *time, revision, wall_ms))
        cadence_reports.fetch_or(1u << *result, std::memory_order_relaxed);
}

unsigned nas_snow_cadence_reports() noexcept { return cadence_reports.load(std::memory_order_relaxed); }

bool nas_snow_copy_recorded() noexcept { return recorded.load(std::memory_order_relaxed); }
bool nas_snow_shader_refresh_recorded() noexcept { return shader_refresh_recorded.load(std::memory_order_relaxed); }

} // namespace pywel
