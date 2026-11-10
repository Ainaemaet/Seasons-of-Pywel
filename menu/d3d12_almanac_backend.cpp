#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_5.h>

#include "d3d12_almanac_backend.hpp"

#include <limits>
#include <new>

namespace pywel::menu {
namespace {

struct ReleaseCom {
    template<class Interface>
    void operator()(Interface* object) const noexcept
    {
        object->lpVtbl->Release(object);
    }
};

template<class Interface>
using ComOwner = std::unique_ptr<Interface, ReleaseCom>;

template<class Interface, class Acquire>
ComOwner<Interface> acquire_com(Acquire acquire) noexcept
{
    Interface* object = nullptr;
    const auto result = acquire(reinterpret_cast<void**>(&object));
    ComOwner<Interface> owned{object};
    if (FAILED(result)) {
        return {};
    }
    return owned;
}

template<class Interface>
ComOwner<ID3D12Device> device_of(Interface* object) noexcept
{
    return acquire_com<ID3D12Device>([&](void** output) {
        return object->lpVtbl->GetDevice(object, IID_ID3D12Device, output);
    });
}

ComOwner<IUnknown> identity_of(ID3D12Device* device) noexcept
{
    return acquire_com<IUnknown>([&](void** output) {
        return device->lpVtbl->QueryInterface(device, IID_IUnknown, output);
    });
}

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
};

AlmanacD3D12Backend::AlmanacD3D12Backend(AlmanacD3D12Draw draw, void* context) noexcept
    : draw_(draw), context_(context)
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
    if (!queue_device || !chain_device) {
        return false;
    }
    const auto queue_identity = identity_of(queue_device.get());
    const auto chain_identity = identity_of(chain_device.get());
    if (!queue_identity || queue_identity.get() != chain_identity.get()) {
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
    if (!resources_) {
        return false;
    }
    auto* queue = resources_->queue.get();
    return SUCCEEDED(queue->lpVtbl->Signal(queue, resources_->fence.get(), value));
}

void AlmanacD3D12Backend::release() noexcept
{
    resources_.reset();
}

}  // namespace pywel::menu
