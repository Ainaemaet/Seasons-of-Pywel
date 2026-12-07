#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_5.h>

#include "d3d12_almanac_backend.hpp"
#include "d3d12_almanac_com.hpp"
#ifdef PYWEL_REGIONAL_SNOW
#include "nas_snow_upload_windows.hpp"
#endif

#include <cstring>
#include <limits>
#include <new>

namespace pywel::menu {
namespace {

using d3d12::acquire_com;
using d3d12::ComOwner;

using d3d12::device_of;
using d3d12::shared_device_identity;

}  // namespace

struct AlmanacD3D12Backend::Resources {
    struct Buffer {
        ComOwner<ID3D12Resource> resource;
        ComOwner<ID3D12CommandAllocator> allocator;
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
    };

    ComOwner<ID3D12CommandQueue> queue;
    ComOwner<ID3D12Device> device;
    ComOwner<ID3D12Fence> fence;
    ComOwner<ID3D12DescriptorHeap> rtv_heap;
    std::array<Buffer, DXGI_MAX_SWAP_CHAIN_BUFFERS> buffers;
    ComOwner<ID3D12GraphicsCommandList> commands;
    DXGI_SWAP_CHAIN_DESC1 desc{};
    std::optional<std::uint32_t> recorded;
    std::uint64_t last_signaled = 0;
    HANDLE completion_event = nullptr;
    std::optional<std::uint64_t> event_target;

    ~Resources()
    {
        // The owner retains these resources through pending waits and releases
        // only after fence completion or confirmed device removal.
        if (completion_event) {
            CloseHandle(completion_event);
        }
    }
};

AlmanacD3D12Backend::AlmanacD3D12Backend(AlmanacD3D12Draw draw, void* context,
                                       AlmanacNativeInterface unwrap) noexcept
    : draw_(draw), context_(context), unwrap_(unwrap)
{
}

AlmanacD3D12Backend::~AlmanacD3D12Backend() = default;

bool AlmanacD3D12Backend::prepare(std::uint64_t queue_address, std::uint64_t chain_address,
                                 std::uint32_t buffer_count) noexcept
{
    if (resources_ || !draw_ || queue_address == 0 || chain_address == 0
        || buffer_count == 0 || buffer_count > DXGI_MAX_SWAP_CHAIN_BUFFERS) {
        return false;
    }

    auto* queue = reinterpret_cast<ID3D12CommandQueue*>(queue_address);
    auto* chain = reinterpret_cast<IDXGISwapChain4*>(chain_address);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    D3D12_COMMAND_QUEUE_DESC queue_desc{};
    queue->lpVtbl->GetDesc(queue, &queue_desc);
    if (queue_desc.Type != D3D12_COMMAND_LIST_TYPE_DIRECT
        || FAILED(chain->lpVtbl->GetDesc1(chain, &desc)) || desc.BufferCount != buffer_count
        || desc.Width == 0 || desc.Height == 0 || desc.Format == DXGI_FORMAT_UNKNOWN
        || desc.SampleDesc.Count != 1) {
        return false;
    }

    auto queue_device = device_of(queue);
    const auto chain_device = device_of(chain);
    if (!shared_device_identity(queue_device.get(), chain_device.get(), unwrap_)) {
        return false;
    }

    std::unique_ptr<Resources> next{new (std::nothrow) Resources};
    if (!next) {
        return false;
    }
    queue->lpVtbl->AddRef(queue);
    next->queue.reset(queue);
    next->device = std::move(queue_device);
    next->desc = desc;

    auto* device = next->device.get();
    next->fence = acquire_com<ID3D12Fence>([&](void** output) {
        return device->lpVtbl->CreateFence(device, 0, D3D12_FENCE_FLAG_NONE, IID_ID3D12Fence, output);
    });
    const D3D12_DESCRIPTOR_HEAP_DESC heap_desc{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, buffer_count,
                                             D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    next->rtv_heap = acquire_com<ID3D12DescriptorHeap>([&](void** output) {
        return device->lpVtbl->CreateDescriptorHeap(device, &heap_desc, IID_ID3D12DescriptorHeap, output);
    });
    if (!next->fence || !next->rtv_heap) {
        return false;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE first{};
    auto* heap = next->rtv_heap.get();
    heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &first);
    const auto stride = device->lpVtbl->GetDescriptorHandleIncrementSize(device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    const auto last_offset = static_cast<SIZE_T>(stride) * (buffer_count - 1);
    if (first.ptr == 0 || stride == 0 || first.ptr > std::numeric_limits<SIZE_T>::max() - last_offset) {
        return false;
    }

    for (std::uint32_t index = 0; index < buffer_count; ++index) {
        auto& buffer = next->buffers[index];
        buffer.resource = acquire_com<ID3D12Resource>([&](void** output) {
            return chain->lpVtbl->GetBuffer(chain, index, IID_ID3D12Resource, output);
        });
        buffer.allocator = acquire_com<ID3D12CommandAllocator>([&](void** output) {
            return device->lpVtbl->CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                          IID_ID3D12CommandAllocator, output);
        });
        if (!buffer.resource || !buffer.allocator) {
            return false;
        }
        buffer.rtv.ptr = first.ptr + static_cast<SIZE_T>(index) * stride;
        device->lpVtbl->CreateRenderTargetView(device, buffer.resource.get(), nullptr, buffer.rtv);
    }

    next->commands = acquire_com<ID3D12GraphicsCommandList>([&](void** output) {
        return device->lpVtbl->CreateCommandList(device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                next->buffers[0].allocator.get(), nullptr,
                                                IID_ID3D12GraphicsCommandList, output);
    });
    auto* commands = next->commands.get();
    if (!commands || FAILED(commands->lpVtbl->Close(commands))) {
        return false;
    }
#ifdef PYWEL_REGIONAL_SNOW
    observe_nas_snow_copies(commands);
#ifdef PYWEL_TERRAIN_ROUTE
    observe_nas_terrain_queue(queue);
#endif
#endif
    resources_ = std::move(next);
    return true;
}

AlmanacFrameCompletion AlmanacD3D12Backend::completion() noexcept
{
    if (!resources_) {
        return {};
    }
    auto* fence = resources_->fence.get();
    const auto value = fence->lpVtbl->GetCompletedValue(fence);
    auto* device = resources_->device.get();
    const bool lost = value == std::numeric_limits<std::uint64_t>::max()
        && FAILED(device->lpVtbl->GetDeviceRemovedReason(device));
    return {value, lost};
}

AlmanacFrameWait AlmanacD3D12Backend::wait_for_completion(
    std::uint64_t value, std::uint32_t milliseconds) noexcept
{
    if (!resources_ || value == 0 || value > resources_->last_signaled
        || milliseconds > AlmanacFrameBackend::max_wait_milliseconds) {
        return AlmanacFrameWait::failed;
    }
    auto observed = completion();
    if (observed.device_lost) {
        return AlmanacFrameWait::device_lost;
    }
    if (observed.value == std::numeric_limits<std::uint64_t>::max()) {
        return AlmanacFrameWait::failed;
    }
    if (observed.value >= value) {
        return AlmanacFrameWait::completed;
    }
    if (milliseconds == 0) {
        return AlmanacFrameWait::pending;
    }
    auto& state = *resources_;
    if (state.event_target && observed.value >= *state.event_target) {
        state.event_target.reset();
    }
    if (state.event_target && *state.event_target != value) {
        return AlmanacFrameWait::pending;
    }
    if (!state.completion_event) {
        state.completion_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!state.completion_event) {
            return AlmanacFrameWait::failed;
        }
    }
    if (!state.event_target) {
        auto* fence = state.fence.get();
        if (FAILED(fence->lpVtbl->SetEventOnCompletion(fence, value, state.completion_event))) {
            return AlmanacFrameWait::failed;
        }
        state.event_target = value;
    }
    const auto result = WaitForSingleObject(state.completion_event, milliseconds);
    observed = completion();
    if (observed.device_lost) {
        return AlmanacFrameWait::device_lost;
    }
    if (observed.value == std::numeric_limits<std::uint64_t>::max()) {
        return AlmanacFrameWait::failed;
    }
    if (observed.value >= value) {
        return AlmanacFrameWait::completed;
    }
    return result == WAIT_OBJECT_0 || result == WAIT_TIMEOUT
        ? AlmanacFrameWait::pending : AlmanacFrameWait::failed;
}

AlmanacRecordResult AlmanacD3D12Backend::record(std::uint32_t index) noexcept
{
    if (!resources_ || index >= resources_->desc.BufferCount || resources_->recorded) {
        return AlmanacRecordResult::failed;
    }
    const auto& desc = resources_->desc;
    const auto& buffer = resources_->buffers[index];
    auto* allocator = buffer.allocator.get();
    auto* commands = resources_->commands.get();
    if (FAILED(allocator->lpVtbl->Reset(allocator))
        || FAILED(commands->lpVtbl->Reset(commands, allocator, nullptr))) {
        return AlmanacRecordResult::failed;
    }

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {buffer.resource.get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                          D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET};
    commands->lpVtbl->ResourceBarrier(commands, 1, &barrier);
    commands->lpVtbl->OMSetRenderTargets(commands, 1, &buffer.rtv, FALSE, nullptr);

    const auto result = draw_(context_, {commands, index, desc.Width, desc.Height,
                                         static_cast<std::uint32_t>(desc.Format)});
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    commands->lpVtbl->ResourceBarrier(commands, 1, &barrier);
    if (FAILED(commands->lpVtbl->Close(commands))) {
        return AlmanacRecordResult::failed;
    }
    if (result == AlmanacRecordResult::recorded) {
        resources_->recorded = index;
    }
    return result;
}

void AlmanacD3D12Backend::execute(std::uint32_t index) noexcept
{
    if (!resources_ || resources_->recorded != index) {
        return;
    }
    auto* queue = resources_->queue.get();
    // ID3D12GraphicsCommandList extends the ID3D12CommandList COM ABI.
    auto* commands = reinterpret_cast<ID3D12CommandList*>(resources_->commands.get());
    queue->lpVtbl->ExecuteCommandLists(queue, 1, &commands);
    resources_->recorded.reset();
}

bool AlmanacD3D12Backend::signal(std::uint64_t value) noexcept
{
    if (!resources_ || value <= resources_->last_signaled
        || value == std::numeric_limits<std::uint64_t>::max()) {
        return false;
    }
    auto* queue = resources_->queue.get();
    if (FAILED(queue->lpVtbl->Signal(queue, resources_->fence.get(), value))) {
        return false;
    }
    resources_->last_signaled = value;
    return true;
}

void AlmanacD3D12Backend::release() noexcept
{
    resources_.reset();
}

std::optional<AlmanacD3D12Context> AlmanacD3D12Backend::prepared_context() const noexcept
{
    if (!resources_) {
        return std::nullopt;
    }
    return AlmanacD3D12Context{resources_->queue.get(), resources_->device.get(),
                              static_cast<std::uint32_t>(resources_->desc.Format), resources_->desc.BufferCount};
}

struct AlmanacD3D12FontUpload::Resources {
    ComOwner<ID3D12CommandQueue> queue;
    ComOwner<ID3D12Device> device;
    ComOwner<ID3D12Resource> texture;
    ComOwner<ID3D12DescriptorHeap> descriptors;
    ComOwner<ID3D12Resource> staging;
    ComOwner<ID3D12Fence> fence;
    ComOwner<ID3D12CommandAllocator> allocator;
    ComOwner<ID3D12GraphicsCommandList> commands;
    D3D12_GPU_DESCRIPTOR_HANDLE gpu_descriptor{};
    bool fenced = false;
    bool ready = false;
    bool retiring = false;
    bool retirement_fenced = false;
};

AlmanacD3D12FontUpload::AlmanacD3D12FontUpload() noexcept = default;
AlmanacD3D12FontUpload::~AlmanacD3D12FontUpload() = default;

AlmanacFontSubmission AlmanacD3D12FontUpload::submit(ID3D12CommandQueue* queue, std::uint32_t width,
                                                  std::uint32_t height, std::span<const std::byte> rgba) noexcept
{
    constexpr std::uint32_t bytes_per_pixel = 4;
    constexpr std::uint32_t alignment = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
    if (resources_ || !queue || width == 0 || height == 0 || width > max_dimension || height > max_dimension
        || rgba.size() != static_cast<std::size_t>(width) * height * bytes_per_pixel) {
        return AlmanacFontSubmission::rejected;
    }
    D3D12_COMMAND_QUEUE_DESC queue_desc{};
    queue->lpVtbl->GetDesc(queue, &queue_desc);
    if (queue_desc.Type != D3D12_COMMAND_LIST_TYPE_DIRECT || queue_desc.NodeMask > 1) {
        return AlmanacFontSubmission::rejected;
    }

    std::unique_ptr<Resources> next{new (std::nothrow) Resources};
    if (!next) {
        return AlmanacFontSubmission::rejected;
    }
    next->device = device_of(queue);
    if (!next->device) {
        return AlmanacFontSubmission::rejected;
    }
    queue->lpVtbl->AddRef(queue);
    next->queue.reset(queue);
    auto* device = next->device.get();

    constexpr auto format = DXGI_FORMAT_R8G8B8A8_UNORM;
    const std::uint32_t row_bytes = width * bytes_per_pixel;
    const std::uint32_t pitch = ((row_bytes + alignment - 1) / alignment) * alignment;
    const auto staging_bytes = static_cast<std::size_t>(pitch) * height;
    const D3D12_RESOURCE_DESC texture_desc{
        D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, width, height, 1, 1, format, {1, 0},
        D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_NONE};
    const D3D12_RESOURCE_DESC staging_desc{
        D3D12_RESOURCE_DIMENSION_BUFFER, 0, staging_bytes, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0},
        D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};

    const auto allocate = [&](const D3D12_RESOURCE_DESC& desc, D3D12_HEAP_TYPE type,
                              D3D12_RESOURCE_STATES initial) {
        const D3D12_HEAP_PROPERTIES props{type, D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
                                         D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
        return acquire_com<ID3D12Resource>([&](void** output) {
            return device->lpVtbl->CreateCommittedResource(device, &props, D3D12_HEAP_FLAG_NONE, &desc,
                                                            initial, nullptr, IID_ID3D12Resource, output);
        });
    };
    next->texture = allocate(texture_desc, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST);
    next->staging = allocate(staging_desc, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ);
    const D3D12_DESCRIPTOR_HEAP_DESC heap_desc{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1,
                                             D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    next->descriptors = acquire_com<ID3D12DescriptorHeap>([&](void** output) {
        return device->lpVtbl->CreateDescriptorHeap(device, &heap_desc, IID_ID3D12DescriptorHeap, output);
    });
    if (!next->texture || !next->staging || !next->descriptors) {
        return AlmanacFontSubmission::rejected;
    }

    auto* heap = next->descriptors.get();
    D3D12_CPU_DESCRIPTOR_HANDLE cpu_descriptor{};
    heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &cpu_descriptor);
    heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(heap, &next->gpu_descriptor);
    if (cpu_descriptor.ptr == 0 || next->gpu_descriptor.ptr == 0) {
        return AlmanacFontSubmission::rejected;
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = format;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    device->lpVtbl->CreateShaderResourceView(device, next->texture.get(), &srv, cpu_descriptor);

    auto* staging = next->staging.get();
    const D3D12_RANGE unread{0, 0};
    void* mapped = nullptr;
    if (FAILED(staging->lpVtbl->Map(staging, 0, &unread, &mapped))) {
        return AlmanacFontSubmission::rejected;
    }
    if (!mapped) {
        staging->lpVtbl->Unmap(staging, 0, &unread);
        return AlmanacFontSubmission::rejected;
    }
    for (std::size_t row = 0; row < height; ++row) {
        std::memcpy(static_cast<std::byte*>(mapped) + row * pitch, rgba.data() + row * row_bytes, row_bytes);
    }
    const D3D12_RANGE written{0, staging_bytes};
    staging->lpVtbl->Unmap(staging, 0, &written);

    next->fence = acquire_com<ID3D12Fence>([&](void** output) {
        return device->lpVtbl->CreateFence(device, 0, D3D12_FENCE_FLAG_NONE, IID_ID3D12Fence, output);
    });
    next->allocator = acquire_com<ID3D12CommandAllocator>([&](void** output) {
        return device->lpVtbl->CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                      IID_ID3D12CommandAllocator, output);
    });
    if (!next->fence || !next->allocator) {
        return AlmanacFontSubmission::rejected;
    }
    next->commands = acquire_com<ID3D12GraphicsCommandList>([&](void** output) {
        return device->lpVtbl->CreateCommandList(device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, next->allocator.get(),
                                                nullptr, IID_ID3D12GraphicsCommandList, output);
    });
    auto* commands = next->commands.get();
    if (!commands) {
        return AlmanacFontSubmission::rejected;
    }

    D3D12_TEXTURE_COPY_LOCATION from{};
    from.pResource = staging;
    from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    from.PlacedFootprint.Footprint = {format, width, height, 1, pitch};
    D3D12_TEXTURE_COPY_LOCATION to{};
    to.pResource = next->texture.get();
    to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    commands->lpVtbl->CopyTextureRegion(commands, &to, 0, 0, 0, &from, nullptr);

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition = {next->texture.get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                          D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
    commands->lpVtbl->ResourceBarrier(commands, 1, &barrier);
    if (FAILED(commands->lpVtbl->Close(commands))) {
        return AlmanacFontSubmission::rejected;
    }

    resources_ = std::move(next);
    auto* list = reinterpret_cast<ID3D12CommandList*>(commands);
    queue->lpVtbl->ExecuteCommandLists(queue, 1, &list);
    resources_->fenced = SUCCEEDED(queue->lpVtbl->Signal(queue, resources_->fence.get(), 1));
    return resources_->fenced ? AlmanacFontSubmission::queued : AlmanacFontSubmission::queued_without_fence;
}

AlmanacFontStatus AlmanacD3D12FontUpload::poll() noexcept
{
    if (!resources_) {
        return AlmanacFontStatus::empty;
    }
    auto& r = *resources_;
    if (r.retiring) {
        return AlmanacFontStatus::pending;
    }
    auto* device = r.device.get();
    auto* fence = r.fence.get();
    const auto completed = fence->lpVtbl->GetCompletedValue(fence);
    if (completed == std::numeric_limits<std::uint64_t>::max()
        && FAILED(device->lpVtbl->GetDeviceRemovedReason(device))) {
        r.ready = false;
        return AlmanacFontStatus::device_lost;
    }
    if (!r.fenced) {
        auto* queue = r.queue.get();
        r.fenced = SUCCEEDED(queue->lpVtbl->Signal(queue, fence, 1));
        return r.fenced ? AlmanacFontStatus::pending : AlmanacFontStatus::unfenced;
    }
    if (completed != 1) {
        r.ready = false;
        return AlmanacFontStatus::pending;
    }
    r.commands.reset();
    r.allocator.reset();
    r.staging.reset();
    r.ready = true;
    return AlmanacFontStatus::ready;
}

std::optional<AlmanacFontBinding> AlmanacD3D12FontUpload::binding() const noexcept
{
    if (!resources_ || !resources_->ready) {
        return std::nullopt;
    }
    return AlmanacFontBinding{resources_->descriptors.get(), resources_->gpu_descriptor.ptr};
}

bool AlmanacD3D12FontUpload::try_release() noexcept
{
    if (resources_ && resources_->retiring) {
        return try_release_after_draws();
    }
    const auto status = poll();
    if (status == AlmanacFontStatus::pending || status == AlmanacFontStatus::unfenced) {
        return false;
    }
    resources_.reset();
    return true;
}

bool AlmanacD3D12FontUpload::try_release_after_draws() noexcept
{
    if (!resources_) {
        return true;
    }
    auto& r = *resources_;
    if (!r.retiring && !r.ready) {
        return false;
    }
    r.ready = false;
    r.retiring = true;
    auto* fence = r.fence.get();
    auto* device = r.device.get();
    const auto completed = fence->lpVtbl->GetCompletedValue(fence);
    const bool lost = completed == std::numeric_limits<std::uint64_t>::max()
        && FAILED(device->lpVtbl->GetDeviceRemovedReason(device));
    if (lost || (r.retirement_fenced && completed == 2)) {
        resources_.reset();
        return true;
    }
    if (!r.retirement_fenced) {
        auto* queue = r.queue.get();
        r.retirement_fenced = SUCCEEDED(queue->lpVtbl->Signal(queue, fence, 2));
    }
    return false;
}

}  // namespace pywel::menu
