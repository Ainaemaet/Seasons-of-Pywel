#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_5.h>

#include "d3d12_almanac_backend.hpp"

#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

using namespace pywel::menu;

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct GraphicsDouble;

template<class Interface>
struct MockObject {
    Interface api{};
    GraphicsDouble* owner = nullptr;
    ULONG references = 1;
};

template<class Interface>
MockObject<Interface>& mock(Interface* object) noexcept
{
    return *reinterpret_cast<MockObject<Interface>*>(object);
}

template<class Interface>
HRESULT give(MockObject<Interface>& object, void** output) noexcept
{
    ++object.references;
    *output = &object.api;
    return S_OK;
}

enum class Step { reset_allocator, reset_list, to_rtv, bind, draw, to_present, close, execute, signal };

struct GraphicsDouble {
    MockObject<ID3D12Device> device, other_device;
    MockObject<IUnknown> identity, other_identity;
    MockObject<ID3D12CommandQueue> queue;
    MockObject<IDXGISwapChain4> chain;
    MockObject<ID3D12Fence> fence;
    MockObject<ID3D12DescriptorHeap> heap;
    std::array<MockObject<ID3D12Resource>, 2> buffers;
    std::array<MockObject<ID3D12CommandAllocator>, 2> allocators;
    MockObject<ID3D12GraphicsCommandList> commands;

    ID3D12DeviceVtbl device_api{};
    IUnknownVtbl unknown_api{};
    ID3D12CommandQueueVtbl queue_api{};
    IDXGISwapChain4Vtbl chain_api{};
    ID3D12FenceVtbl fence_api{};
    ID3D12DescriptorHeapVtbl heap_api{};
    ID3D12ResourceVtbl buffer_api{};
    ID3D12CommandAllocatorVtbl allocator_api{};
    ID3D12GraphicsCommandListVtbl commands_api{};

    D3D12_COMMAND_LIST_TYPE queue_type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    bool wrong_device = false;
    bool valid = true;
    AlmanacRecordResult draw_result = AlmanacRecordResult::recorded;
    bool signal_succeeds = true;
    bool device_lost = false;
    int fail_buffer = -1;
    std::uint64_t completed = 0;
    std::uint64_t last_signal = 0;
    std::uint32_t allocator_count = 0;
    std::uint32_t rtv_count = 0;
    std::uint32_t frame_index = 0;
    std::array<Step, 32> steps{};
    std::size_t step_count = 0;
    static constexpr SIZE_T first_rtv = 0x300;
    static constexpr UINT stride = 0x20;

    template<class Interface, class Vtable>
    void attach(MockObject<Interface>& object, Vtable& table)
    {
        table.AddRef = [](Interface* self) -> ULONG { return ++mock(self).references; };
        table.Release = [](Interface* self) -> ULONG { return --mock(self).references; };
        object.api.lpVtbl = &table;
        object.owner = this;
    }

    void log(Step step) noexcept
    {
        if (step_count == steps.size()) {
            valid = false;
            return;
        }
        steps[step_count++] = step;
    }

    bool all_released() const noexcept
    {
        return device.references == 1 && other_device.references == 1
            && identity.references == 1 && other_identity.references == 1
            && queue.references == 1 && chain.references == 1 && fence.references == 1
            && heap.references == 1 && commands.references == 1
            && buffers[0].references == 1 && buffers[1].references == 1
            && allocators[0].references == 1 && allocators[1].references == 1;
    }

    GraphicsDouble()
    {
        attach(device, device_api);
        attach(other_device, device_api);
        attach(identity, unknown_api);
        attach(other_identity, unknown_api);
        attach(queue, queue_api);
        attach(chain, chain_api);
        attach(fence, fence_api);
        attach(heap, heap_api);
        attach(commands, commands_api);
        for (auto& buffer : buffers) {
            attach(buffer, buffer_api);
        }
        for (auto& allocator : allocators) {
            attach(allocator, allocator_api);
        }

        queue_api.GetDesc = [](ID3D12CommandQueue* self, D3D12_COMMAND_QUEUE_DESC* result) {
            *result = {};
            result->Type = mock(self).owner->queue_type;
            return result;
        };
        queue_api.GetDevice = [](ID3D12CommandQueue* self, REFIID iid, void** result) -> HRESULT {
            auto& d = *mock(self).owner;
            d.valid &= IsEqualIID(iid, IID_ID3D12Device) != 0;
            return give(d.device, result);
        };
        chain_api.GetDevice = [](IDXGISwapChain4* self, REFIID iid, void** result) -> HRESULT {
            auto& d = *mock(self).owner;
            d.valid &= IsEqualIID(iid, IID_ID3D12Device) != 0;
            return give(d.wrong_device ? d.other_device : d.device, result);
        };
        chain_api.GetDesc1 = [](IDXGISwapChain4*, DXGI_SWAP_CHAIN_DESC1* desc) -> HRESULT {
            *desc = {};
            desc->Width = 1920;
            desc->Height = 1080;
            desc->Format = DXGI_FORMAT_R10G10B10A2_UNORM;
            desc->SampleDesc.Count = 1;
            desc->BufferCount = 2;
            return S_OK;
        };
        device_api.QueryInterface = [](ID3D12Device* self, REFIID iid, void** result) -> HRESULT {
            auto& d = *mock(self).owner;
            d.valid &= IsEqualIID(iid, IID_IUnknown) != 0;
            return give(self == &d.device.api ? d.identity : d.other_identity, result);
        };
        device_api.CreateFence = [](ID3D12Device* self, UINT64 initial, D3D12_FENCE_FLAGS flags,
                                    REFIID iid, void** result) -> HRESULT {
            auto& d = *mock(self).owner;
            d.valid &= initial == 0 && flags == D3D12_FENCE_FLAG_NONE && IsEqualIID(iid, IID_ID3D12Fence);
            return give(d.fence, result);
        };
        device_api.CreateDescriptorHeap = [](ID3D12Device* self, const D3D12_DESCRIPTOR_HEAP_DESC* desc,
                                             REFIID iid, void** result) -> HRESULT {
            auto& d = *mock(self).owner;
            d.valid &= desc->Type == D3D12_DESCRIPTOR_HEAP_TYPE_RTV && desc->NumDescriptors == 2
                && desc->Flags == D3D12_DESCRIPTOR_HEAP_FLAG_NONE && IsEqualIID(iid, IID_ID3D12DescriptorHeap);
            return give(d.heap, result);
        };
        heap_api.GetCPUDescriptorHandleForHeapStart = [](ID3D12DescriptorHeap*, D3D12_CPU_DESCRIPTOR_HANDLE* out) {
            out->ptr = first_rtv;
            return out;
        };
        device_api.GetDescriptorHandleIncrementSize = [](ID3D12Device* self, D3D12_DESCRIPTOR_HEAP_TYPE type) {
            mock(self).owner->valid &= type == D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            return stride;
        };
        chain_api.GetBuffer = [](IDXGISwapChain4* self, UINT index, REFIID iid, void** result) -> HRESULT {
            auto& d = *mock(self).owner;
            if (index >= d.buffers.size() || !IsEqualIID(iid, IID_ID3D12Resource)) {
                d.valid = false;
                return E_INVALIDARG;
            }
            return static_cast<int>(index) == d.fail_buffer ? E_FAIL : give(d.buffers[index], result);
        };
        device_api.CreateCommandAllocator = [](ID3D12Device* self, D3D12_COMMAND_LIST_TYPE type,
                                               REFIID iid, void** result) -> HRESULT {
            auto& d = *mock(self).owner;
            if (d.allocator_count >= d.allocators.size() || type != D3D12_COMMAND_LIST_TYPE_DIRECT
                || !IsEqualIID(iid, IID_ID3D12CommandAllocator)) {
                d.valid = false;
                return E_INVALIDARG;
            }
            return give(d.allocators[d.allocator_count++], result);
        };
        device_api.CreateRenderTargetView = [](ID3D12Device* self, ID3D12Resource* resource,
                                               const D3D12_RENDER_TARGET_VIEW_DESC* desc,
                                               D3D12_CPU_DESCRIPTOR_HANDLE handle) {
            auto& d = *mock(self).owner;
            const auto index = d.rtv_count++;
            d.valid &= index < d.buffers.size() && resource == &d.buffers[index].api && !desc
                && handle.ptr == first_rtv + index * stride;
        };
        device_api.CreateCommandList = [](ID3D12Device* self, UINT node, D3D12_COMMAND_LIST_TYPE type,
                                          ID3D12CommandAllocator* allocator, ID3D12PipelineState* pipeline,
                                          REFIID iid, void** result) -> HRESULT {
            auto& d = *mock(self).owner;
            d.valid &= node == 0 && type == D3D12_COMMAND_LIST_TYPE_DIRECT && allocator == &d.allocators[0].api
                && !pipeline && IsEqualIID(iid, IID_ID3D12GraphicsCommandList);
            return give(d.commands, result);
        };
        allocator_api.Reset = [](ID3D12CommandAllocator* self) -> HRESULT {
            auto& d = *mock(self).owner;
            d.frame_index = self == &d.allocators[0].api ? 0u : 1u;
            d.log(Step::reset_allocator);
            return S_OK;
        };
        commands_api.Reset = [](ID3D12GraphicsCommandList* self, ID3D12CommandAllocator* allocator,
                                ID3D12PipelineState* pipeline) -> HRESULT {
            auto& d = *mock(self).owner;
            d.valid &= !pipeline && allocator == &d.allocators[d.frame_index].api;
            d.log(Step::reset_list);
            return S_OK;
        };
        commands_api.Close = [](ID3D12GraphicsCommandList* self) -> HRESULT {
            mock(self).owner->log(Step::close);
            return S_OK;
        };
        commands_api.ResourceBarrier = [](ID3D12GraphicsCommandList* self, UINT count,
                                           const D3D12_RESOURCE_BARRIER* barrier) {
            auto& d = *mock(self).owner;
            const bool to_rtv = barrier->Transition.StateBefore == D3D12_RESOURCE_STATE_PRESENT;
            d.valid &= count == 1 && barrier->Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION
                && barrier->Flags == D3D12_RESOURCE_BARRIER_FLAG_NONE
                && barrier->Transition.Subresource == D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES
                && barrier->Transition.pResource == &d.buffers[d.frame_index].api
                && (to_rtv ? barrier->Transition.StateAfter == D3D12_RESOURCE_STATE_RENDER_TARGET
                           : barrier->Transition.StateBefore == D3D12_RESOURCE_STATE_RENDER_TARGET
                             && barrier->Transition.StateAfter == D3D12_RESOURCE_STATE_PRESENT);
            d.log(to_rtv ? Step::to_rtv : Step::to_present);
        };
        commands_api.OMSetRenderTargets = [](ID3D12GraphicsCommandList* self, UINT count,
                                            const D3D12_CPU_DESCRIPTOR_HANDLE* handles, BOOL single,
                                            const D3D12_CPU_DESCRIPTOR_HANDLE* depth) {
            auto& d = *mock(self).owner;
            d.valid &= count == 1 && !single && !depth && handles->ptr == first_rtv + d.frame_index * stride;
            d.log(Step::bind);
        };
        queue_api.ExecuteCommandLists = [](ID3D12CommandQueue* self, UINT count, ID3D12CommandList* const* lists) {
            auto& d = *mock(self).owner;
            d.valid &= count == 1 && lists[0] == reinterpret_cast<ID3D12CommandList*>(&d.commands.api);
            d.log(Step::execute);
        };
        queue_api.Signal = [](ID3D12CommandQueue* self, ID3D12Fence* fence_argument, UINT64 value) -> HRESULT {
            auto& d = *mock(self).owner;
            d.valid &= fence_argument == &d.fence.api;
            d.last_signal = value;
            d.log(Step::signal);
            return d.signal_succeeds ? S_OK : E_FAIL;
        };
        fence_api.GetCompletedValue = [](ID3D12Fence* self) { return mock(self).owner->completed; };
        device_api.GetDeviceRemovedReason = [](ID3D12Device* self) -> HRESULT {
            return mock(self).owner->device_lost ? DXGI_ERROR_DEVICE_REMOVED : S_OK;
        };
    }

    static AlmanacRecordResult draw(void* context, const AlmanacD3D12Target& target) noexcept
    {
        auto& d = *static_cast<GraphicsDouble*>(context);
        d.valid &= target.commands == &d.commands.api && target.buffer_index == d.frame_index
            && target.width == 1920 && target.height == 1080 && target.dxgi_format == DXGI_FORMAT_R10G10B10A2_UNORM;
        d.log(Step::draw);
        return d.draw_result;
    }

    bool prepare(AlmanacD3D12Backend& backend, std::uint32_t count = 2) noexcept
    {
        return backend.prepare(reinterpret_cast<std::uint64_t>(&queue.api),
                               reinterpret_cast<std::uint64_t>(&chain.api), count);
    }
};

void check_bound_backend()
{
    GraphicsDouble graphics;
    AlmanacD3D12Backend backend{GraphicsDouble::draw, &graphics};
    require(graphics.prepare(backend) && graphics.valid && graphics.rtv_count == 2
            && graphics.queue.references == 2 && graphics.chain.references == 1, "wrong prepared D3D12 objects");
    require(!graphics.prepare(backend), "second preparation replaced the active resources");
    graphics.step_count = 0;
    require(backend.record(2) == AlmanacRecordResult::failed && graphics.step_count == 0, "out-of-range buffer was recorded");
    require(backend.record(1) == AlmanacRecordResult::recorded, "buffer 1 was not recorded");
    backend.execute(0);
    require(graphics.step_count == 7, "recorded list executed against another buffer");
    backend.execute(1);
    require(backend.signal(1) && graphics.last_signal == 1, "private fence was not signaled on the bound queue");
    constexpr std::array expected{Step::reset_allocator, Step::reset_list, Step::to_rtv, Step::bind,
                                 Step::draw, Step::to_present, Step::close, Step::execute, Step::signal};
    require(graphics.valid && graphics.step_count == expected.size()
            && std::equal(expected.begin(), expected.end(), graphics.steps.begin()), "D3D12 submission order differed");
    graphics.completed = 1;
    require(backend.completion().value == 1 && !backend.completion().device_lost, "completed fence was misread");
    backend.release();
    require(graphics.all_released(), "retired backend leaked COM references");
}

void check_refusals()
{
    GraphicsDouble graphics;
    AlmanacD3D12Backend backend{GraphicsDouble::draw, &graphics};
    require(!graphics.prepare(backend, 1) && graphics.all_released(), "mismatched buffer count admitted");
    graphics.queue_type = D3D12_COMMAND_LIST_TYPE_COPY;
    require(!graphics.prepare(backend) && graphics.all_released(), "copy queue admitted");
    graphics.queue_type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    graphics.wrong_device = true;
    require(!graphics.prepare(backend) && graphics.all_released(), "unrelated device was retained");
    graphics.wrong_device = false;
    graphics.fail_buffer = 1;
    require(!graphics.prepare(backend) && graphics.valid && graphics.all_released(),
            "partial preparation leaked COM references");
}

void check_recording_and_loss()
{
    GraphicsDouble graphics;
    AlmanacD3D12Backend backend{GraphicsDouble::draw, &graphics};
    require(graphics.prepare(backend), "recording failure fixture could not prepare");
    graphics.draw_result = AlmanacRecordResult::deferred;
    graphics.step_count = 0;
    require(backend.record(0) == AlmanacRecordResult::deferred && graphics.step_count == 7,
            "deferred draw did not close the unsubmitted list");
    backend.execute(0);
    require(graphics.step_count == 7, "deferred draw submitted an unready list");

    graphics.draw_result = AlmanacRecordResult::failed;
    graphics.step_count = 0;
    require(backend.record(0) == AlmanacRecordResult::failed && graphics.step_count == 7,
            "failed draw did not close the unsubmitted list");
    backend.execute(0);
    require(graphics.step_count == 7, "failed drawing was submitted");
    graphics.signal_succeeds = false;
    require(!backend.signal(1), "failed native signal was reported as complete");
    graphics.completed = std::numeric_limits<std::uint64_t>::max();
    require(!backend.completion().device_lost, "unconfirmed loss was treated as terminal");
    graphics.device_lost = true;
    require(backend.completion().device_lost, "confirmed device removal was lost");
    backend.release();
    require(graphics.valid && graphics.all_released(), "failure path leaked resources");
}

}  // namespace

int main()
try {
    check_bound_backend();
    check_refusals();
    check_recording_and_loss();
    std::cout << "Verified Almanac D3D12 resources, command recording, queue fence and COM retirement with CPU doubles\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
