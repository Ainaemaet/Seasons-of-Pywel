#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_5.h>

#include "almanac_font_atlas.hpp"
#include "almanac_frame_source_windows.hpp"
#ifdef PYWEL_ALMANAC_HOST_REPLAY
#include "almanac_host_windows.hpp"
#endif
#include "d3d12_almanac_geometry.hpp"
#include "native_almanac.hpp"
#include "almanac_resize_source.hpp"
#include "almanac_native_bridge_windows.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstring>
#include <fstream>
#include <future>
#include <latch>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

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

enum class Step { reset_allocator, reset_list, to_rtv, bind, draw, to_present, close, execute, signal, copy_atlas, atlas_shader_read };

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
    UINT queue_node_mask = 0;
    bool wrong_device = false;
    bool paired_proxy_devices = false;
    bool valid = true;
    AlmanacRecordResult draw_result = AlmanacRecordResult::recorded;
    bool signal_succeeds = true;
    bool device_lost = false;
    int fail_buffer = -1;
    std::uint64_t completed = 0;
    HANDLE wait_event = nullptr;
    std::uint64_t event_value = 0;
    unsigned event_registrations = 0;
    bool event_registration_fails = false;
    bool complete_on_registration = false;
    std::uint64_t last_signal = 0;
    std::uint32_t allocator_count = 0;
    std::uint32_t rtv_count = 0;
    std::uint32_t frame_index = 0;
    std::array<Step, 128> steps{};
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

    static std::int32_t unwrap_device(void* pointer, void** output) noexcept
    {
        auto& observed = mock(static_cast<ID3D12Device*>(pointer));
        auto& d = *observed.owner;
        return give(d.paired_proxy_devices ? d.device : observed, output);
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
            result->NodeMask = mock(self).owner->queue_node_mask;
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
        fence_api.SetEventOnCompletion = [](ID3D12Fence* self, UINT64 value, HANDLE event) -> HRESULT {
            auto& d = *mock(self).owner;
            ++d.event_registrations;
            if (d.event_registration_fails) {
                return E_FAIL;
            }
            d.wait_event = event;
            d.event_value = value;
            if (d.complete_on_registration) {
                d.completed = value;
                d.valid &= SetEvent(event) != FALSE; // CPU event only; this is a COM double.
            }
            return S_OK;
        };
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

void check_native_device_identity()
{
    GraphicsDouble graphics;
    graphics.wrong_device = true;
    AlmanacD3D12Backend backend{GraphicsDouble::draw, &graphics, GraphicsDouble::unwrap_device};
    require(!graphics.prepare(backend) && graphics.all_released(),
            "native resolution admitted two unrelated devices");
    graphics.paired_proxy_devices = true;
    require(graphics.prepare(backend) && graphics.valid,
            "the backend refused different wrappers of the same device");
    backend.release();
    require(graphics.all_released(), "native device resolution leaked an acquired interface");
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

void check_frame_completion_wait()
{
    using Wait = AlmanacFrameWait;
    GraphicsDouble d;
    AlmanacD3D12Backend backend{GraphicsDouble::draw, &d};
    require(backend.wait_for_completion(1, 1) == Wait::failed && d.prepare(backend)
            && backend.wait_for_completion(1, 1) == Wait::failed,
            "an absent/unqueued fence was waited");
    require(backend.signal(1) && !backend.signal(1) && !backend.signal(0)
            && !backend.signal(std::numeric_limits<std::uint64_t>::max()),
            "private fence markers were not monotonic");
    require(backend.wait_for_completion(1, 0) == Wait::pending
            && backend.wait_for_completion(1, 1001) == Wait::failed
            && backend.wait_for_completion(1, INFINITE) == Wait::failed
            && d.event_registrations == 0, "polling or oversized waits registered an event");
    d.event_registration_fails = true;
    require(backend.wait_for_completion(1, 1) == Wait::failed && d.event_registrations == 1
            && d.buffers[0].references == 2, "event-registration failure released the buffer");
    d.event_registration_fails = false;
    require(backend.wait_for_completion(1, 1) == Wait::pending && d.event_registrations == 2
            && d.event_value == 1 && d.wait_event, "unfinished frame did not retain one wait event");
    require(backend.wait_for_completion(1, 1) == Wait::pending && d.event_registrations == 2,
            "a retry accumulated fence event registrations");
    require(SetEvent(d.wait_event) != FALSE && backend.wait_for_completion(1, 1) == Wait::pending
            && d.buffers[0].references == 2, "a spurious event wake was treated as completion");
    d.completed = 1;
    require(backend.wait_for_completion(1, 1) == Wait::completed && backend.signal(2),
            "independently completed marker was not recognized");
    d.complete_on_registration = true;
    require(backend.wait_for_completion(2, 1) == Wait::completed && d.event_value == 2
            && d.event_registrations == 3 && backend.wait_for_completion(3, 1) == Wait::failed,
            "the next queued marker did not use its own completion target");
    backend.release();
    require(d.valid && d.all_released(), "completion-wait fixture left live references");

    GraphicsDouble lost;
    AlmanacD3D12Backend removed{GraphicsDouble::draw, &lost};
    require(lost.prepare(removed) && removed.signal(1)
            && removed.wait_for_completion(1, 1) == Wait::pending, "loss wait fixture could not queue");
    lost.completed = std::numeric_limits<std::uint64_t>::max();
    require(removed.wait_for_completion(1, 1) == Wait::failed && lost.buffers[0].references == 2,
            "unconfirmed device loss released the buffer");
    lost.device_lost = true;
    require(removed.wait_for_completion(1, 1) == Wait::device_lost,
            "confirmed device loss was mistaken for an ordinary completion");
    removed.release();
    require(lost.valid && lost.all_released(), "removed wait fixture left references");
}

struct FontDouble : GraphicsDouble {
    MockObject<ID3D12Resource> texture, staging;
    MockObject<ID3D12Fence> replacement_fence;
    MockObject<ID3D12DescriptorHeap> replacement_heap;
    bool distinct_replacement = false;
    unsigned heaps = 0;
    unsigned fences = 0;
    std::uint64_t replacement_completed = 0;
    std::vector<std::byte> mapped = std::vector<std::byte>(512);
    UINT atlas_width = 3;
    UINT atlas_height = 2;
    UINT atlas_pitch = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
    bool variable_size = false;
    bool map_fails = false;
    bool close_fails = false;
    bool descriptor_available = true;
    bool mapped_atlas = false;
    bool srv_created = false;

    static constexpr UINT width = 3;
    static constexpr UINT height = 2;
    static constexpr UINT row_bytes = width * 4;
    static constexpr UINT pitch = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
    static constexpr UINT64 descriptor = 0x700;

    template<class Interface>
    static FontDouble& font(Interface* self) noexcept
    {
        return static_cast<FontDouble&>(*mock(self).owner);
    }

    FontDouble()
    {
        attach(texture, buffer_api);
        attach(staging, buffer_api);
        attach(replacement_fence, fence_api);
        attach(replacement_heap, heap_api);
        device_api.CreateFence = [](ID3D12Device* self, UINT64 initial, D3D12_FENCE_FLAGS flags,
                                    REFIID iid, void** out) -> HRESULT {
            auto& d = font(self);
            d.valid &= initial == 0 && flags == D3D12_FENCE_FLAG_NONE && IsEqualIID(iid, IID_ID3D12Fence);
            return give(d.distinct_replacement && d.fences++ == 1 ? d.replacement_fence : d.fence, out);
        };
        fence_api.GetCompletedValue = [](ID3D12Fence* self) -> UINT64 {
            auto& d = font(self);
            return self == &d.replacement_fence.api ? d.replacement_completed : d.completed;
        };
        queue_api.Signal = [](ID3D12CommandQueue* self, ID3D12Fence* target, UINT64 value) -> HRESULT {
            auto& d = font(self);
            d.valid &= (target == &d.fence.api || target == &d.replacement_fence.api)
                && (value == 1 || value == 2);
            d.last_signal = value;
            d.log(Step::signal);
            return d.signal_succeeds ? S_OK : E_FAIL;
        };
        device_api.CreateCommandList = [](ID3D12Device* self, UINT node, D3D12_COMMAND_LIST_TYPE type,
                                          ID3D12CommandAllocator* allocator, ID3D12PipelineState* pipeline,
                                          REFIID iid, void** out) -> HRESULT {
            auto& d = font(self);
            d.valid &= node == 0 && type == D3D12_COMMAND_LIST_TYPE_DIRECT
                && (allocator == &d.allocators[0].api || allocator == &d.allocators[1].api)
                && !pipeline && IsEqualIID(iid, IID_ID3D12GraphicsCommandList);
            return give(d.commands, out);
        };
        device_api.CreateCommittedResource = [](ID3D12Device* self, const D3D12_HEAP_PROPERTIES* props,
                                                D3D12_HEAP_FLAGS flags, const D3D12_RESOURCE_DESC* desc,
                                                D3D12_RESOURCE_STATES initial, const D3D12_CLEAR_VALUE* clear,
                                                REFIID iid, void** out) -> HRESULT {
            auto& d = font(self);
            d.valid &= IsEqualIID(iid, IID_ID3D12Resource) && !clear && flags == D3D12_HEAP_FLAG_NONE
                && props->CreationNodeMask == 1 && props->VisibleNodeMask == 1 && desc->DepthOrArraySize == 1
                && desc->MipLevels == 1 && desc->SampleDesc.Count == 1;
            if (props->Type == D3D12_HEAP_TYPE_DEFAULT) {
                if (d.variable_size) {
                    if (desc->Width == 0 || desc->Width > AlmanacD3D12FontUpload::max_dimension
                        || desc->Height == 0 || desc->Height > AlmanacD3D12FontUpload::max_dimension) {
                        return E_INVALIDARG;
                    }
                    d.atlas_width = static_cast<UINT>(desc->Width);
                    d.atlas_height = desc->Height;
                    d.atlas_pitch = ((d.atlas_width * 4 + pitch - 1) / pitch) * pitch;
                    try {
                        d.mapped.resize(static_cast<std::size_t>(d.atlas_pitch) * d.atlas_height);
                    } catch (...) {
                        return E_OUTOFMEMORY;
                    }
                }
                d.valid &= desc->Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc->Width == d.atlas_width
                    && desc->Height == d.atlas_height && desc->Format == DXGI_FORMAT_R8G8B8A8_UNORM
                    && initial == D3D12_RESOURCE_STATE_COPY_DEST;
                return give(d.texture, out);
            }
            d.valid &= props->Type == D3D12_HEAP_TYPE_UPLOAD && desc->Dimension == D3D12_RESOURCE_DIMENSION_BUFFER
                && desc->Width == d.mapped.size() && desc->Height == 1 && desc->Layout == D3D12_TEXTURE_LAYOUT_ROW_MAJOR
                && desc->Format == DXGI_FORMAT_UNKNOWN && initial == D3D12_RESOURCE_STATE_GENERIC_READ;
            return give(d.staging, out);
        };
        device_api.CreateDescriptorHeap = [](ID3D12Device* self, const D3D12_DESCRIPTOR_HEAP_DESC* desc,
                                             REFIID iid, void** out) -> HRESULT {
            auto& d = font(self);
            d.valid &= desc->Type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV && desc->NumDescriptors == 1
                && desc->Flags == D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE && IsEqualIID(iid, IID_ID3D12DescriptorHeap);
            if (!d.descriptor_available) {
                return E_FAIL;
            }
            return give(d.distinct_replacement && d.heaps++ == 1 ? d.replacement_heap : d.heap, out);
        };
        heap_api.GetGPUDescriptorHandleForHeapStart = [](ID3D12DescriptorHeap* self, D3D12_GPU_DESCRIPTOR_HANDLE* out) {
            out->ptr = self == &font(self).replacement_heap.api ? descriptor + 0x20 : descriptor;
            return out;
        };
        device_api.CreateShaderResourceView = [](ID3D12Device* self, ID3D12Resource* res,
                                                 const D3D12_SHADER_RESOURCE_VIEW_DESC* desc,
                                                 D3D12_CPU_DESCRIPTOR_HANDLE handle) {
            auto& d = font(self);
            d.valid &= res == &d.texture.api && desc && desc->Format == DXGI_FORMAT_R8G8B8A8_UNORM
                && desc->ViewDimension == D3D12_SRV_DIMENSION_TEXTURE2D && desc->Texture2D.MipLevels == 1
                && desc->Shader4ComponentMapping == D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING
                && handle.ptr == first_rtv;
            d.srv_created = true;
        };
        buffer_api.Map = [](ID3D12Resource* self, UINT subresource, const D3D12_RANGE* reads, void** out) -> HRESULT {
            auto& d = font(self);
            d.valid &= self == &d.staging.api && subresource == 0 && reads && reads->Begin == 0 && reads->End == 0;
            if (d.map_fails) {
                return E_FAIL;
            }
            d.mapped_atlas = true;
            *out = d.mapped.data();
            return S_OK;
        };
        buffer_api.Unmap = [](ID3D12Resource* self, UINT subresource, const D3D12_RANGE* writes) {
            auto& d = font(self);
            d.valid &= self == &d.staging.api && subresource == 0 && d.mapped_atlas
                && writes && writes->Begin == 0 && writes->End == d.mapped.size();
            d.mapped_atlas = false;
        };
        commands_api.CopyTextureRegion = [](ID3D12GraphicsCommandList* self, const D3D12_TEXTURE_COPY_LOCATION* to,
                                            UINT x, UINT y, UINT z, const D3D12_TEXTURE_COPY_LOCATION* from,
                                            const D3D12_BOX* box) {
            auto& d = font(self);
            d.valid &= to->pResource == &d.texture.api && to->Type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX
                && to->SubresourceIndex == 0 && x == 0 && y == 0 && z == 0 && !box
                && from->pResource == &d.staging.api && from->Type == D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT
                && from->PlacedFootprint.Offset == 0;
            const auto& f = from->PlacedFootprint.Footprint;
            d.valid &= f.Width == d.atlas_width && f.Height == d.atlas_height && f.Depth == 1 && f.RowPitch == d.atlas_pitch
                && f.Format == DXGI_FORMAT_R8G8B8A8_UNORM && !d.mapped_atlas;
            d.log(Step::copy_atlas);
        };
        commands_api.ResourceBarrier = [](ID3D12GraphicsCommandList* self, UINT count,
                                           const D3D12_RESOURCE_BARRIER* barrier) {
            auto& d = font(self);
            d.valid &= count == 1 && barrier->Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION
                && barrier->Flags == D3D12_RESOURCE_BARRIER_FLAG_NONE
                && barrier->Transition.pResource == &d.texture.api
                && barrier->Transition.Subresource == D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES
                && barrier->Transition.StateBefore == D3D12_RESOURCE_STATE_COPY_DEST
                && barrier->Transition.StateAfter == D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            d.log(Step::atlas_shader_read);
        };
        commands_api.Close = [](ID3D12GraphicsCommandList* self) -> HRESULT {
            auto& d = font(self);
            d.log(Step::close);
            return d.close_fails ? E_FAIL : S_OK;
        };
    }

    bool all_released() const noexcept
    {
        return GraphicsDouble::all_released() && texture.references == 1 && staging.references == 1 && !mapped_atlas
            && replacement_heap.references == 1 && replacement_fence.references == 1;
    }
};

void check_font_upload()
{
    using Submission = AlmanacFontSubmission;
    using Status = AlmanacFontStatus;
    FontDouble d;
    AlmanacD3D12FontUpload upload;
    std::array<std::byte, FontDouble::row_bytes * FontDouble::height> pixels{};
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        pixels[i] = static_cast<std::byte>(i + 1);
    }
    require(upload.poll() == Status::empty && !upload.binding(), "empty upload published a binding");
    require(upload.submit(&d.queue.api, FontDouble::width, FontDouble::height, {}) == Submission::rejected,
            "wrong byte count reached upload");
    d.queue_type = D3D12_COMMAND_LIST_TYPE_COPY;
    require(upload.submit(&d.queue.api, FontDouble::width, FontDouble::height, pixels) == Submission::rejected,
            "copy queue accepted a pixel-shader transition");
    d.queue_type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    d.queue_node_mask = 2;
    require(upload.submit(&d.queue.api, FontDouble::width, FontDouble::height, pixels) == Submission::rejected,
            "a different device node accepted the node-zero atlas");
    d.queue_node_mask = 0;
    require(d.all_released() && d.step_count == 0, "rejected upload retained or recorded resources");
    require(upload.submit(&d.queue.api, FontDouble::width, FontDouble::height, pixels) == Submission::queued,
            "font atlas did not queue");
    constexpr std::array steps{Step::copy_atlas, Step::atlas_shader_read, Step::close, Step::execute, Step::signal};
    require(d.valid && d.srv_created && d.step_count == steps.size() && d.last_signal == 1
            && std::equal(steps.begin(), steps.end(), d.steps.begin()), "atlas upload order or copy metadata differed");
    require(std::memcmp(pixels.data(), d.mapped.data(), FontDouble::row_bytes) == 0
            && std::memcmp(pixels.data() + FontDouble::row_bytes, d.mapped.data() + FontDouble::pitch,
                           FontDouble::row_bytes) == 0, "packed atlas rows were copied with the wrong pitch");
    require(upload.submit(&d.queue.api, FontDouble::width, FontDouble::height, pixels) == Submission::rejected
            && upload.poll() == Status::pending && !upload.binding() && !upload.try_release()
            && d.staging.references == 2 && d.texture.references == 2, "in-flight upload was reused or released");
    d.completed = 1;
    require(upload.poll() == Status::ready && d.staging.references == 1 && d.commands.references == 1,
            "staging resources did not retire after the upload fence");
    const auto binding = upload.binding();
    require(binding && binding->heap == &d.heap.api && binding->gpu_descriptor == FontDouble::descriptor
            && d.texture.references == 2 && d.heap.references == 2, "draw binding did not retain its texture and heap");
    require(upload.try_release() && !upload.binding() && d.all_released(), "retired atlas leaked COM references");
}

void check_font_upload_failures()
{
    using Submission = AlmanacFontSubmission;
    using Status = AlmanacFontStatus;
    FontDouble d;
    AlmanacD3D12FontUpload upload;
    const std::array<std::byte, FontDouble::row_bytes * FontDouble::height> pixels{};
    const auto submit = [&] { return upload.submit(&d.queue.api, FontDouble::width, FontDouble::height, pixels); };

    d.descriptor_available = false;
    require(submit() == Submission::rejected && d.all_released() && d.step_count == 0,
            "descriptor failure leaked or recorded resources");
    d.descriptor_available = true;
    d.map_fails = true;
    require(submit() == Submission::rejected && d.all_released() && d.step_count == 0,
            "mapping failure leaked or recorded resources");
    d.map_fails = false;
    d.close_fails = true;
    require(submit() == Submission::rejected && d.all_released() && d.step_count == 3,
            "closing failure leaked or executed resources");
    d.close_fails = false;
    d.allocator_count = 0;

    d.signal_succeeds = false;
    require(submit() == Submission::queued_without_fence && !upload.try_release() && !upload.binding()
            && d.staging.references == 2 && d.texture.references == 2, "unfenced upload released resources");
    d.signal_succeeds = true;
    require(upload.poll() == Status::pending && !upload.binding(), "signal retry published before observation");
    d.completed = 1;
    require(upload.poll() == Status::ready && upload.try_release() && d.all_released(),
            "recovered upload did not retire");
    d.allocator_count = 0;
    d.completed = 0;

    require(submit() == Submission::queued, "device-loss fixture could not queue");
    d.completed = std::numeric_limits<std::uint64_t>::max();
    require(upload.poll() == Status::pending && !upload.binding(), "unconfirmed device loss released resources");
    d.device_lost = true;
    require(upload.poll() == Status::device_lost && !upload.binding() && upload.try_release()
            && d.valid && d.all_released(), "confirmed device removal did not release the atlas");
}

void check_atlas_bridge()
{
    FontDouble d;
    d.distinct_replacement = true;
    AlmanacFontAtlas atlas{d.queue.api};
    ImTextureData texture;
    texture.UniqueID = 1;
    texture.Create(ImTextureFormat_RGBA32, FontDouble::width, FontDouble::height);
    texture.Pixels[0] = 13;
    texture.SetTexID(0xbad);
    const std::array unowned{&texture};
    require(!atlas.observe(unowned) && d.step_count == 0, "unowned descriptor was adopted");
    texture.SetTexID(ImTextureID_Invalid);
    const std::array requests{&texture};

    require(atlas.observe(requests) && d.step_count == 0 && texture.GetTexID() == ImTextureID_Invalid,
            "frame observation did GPU work or published the font before uploading");
    texture.Pixels[0] = 33;
    require(atlas.maintain() && d.mapped[0] == std::byte{13}, "maintenance used mutable ImGui pixels");
    d.completed = 1;
    require(atlas.maintain() && atlas.observe(requests) && texture.Status == ImTextureStatus_WantCreate,
            "stale snapshot was published after glyph data changed");
    require(atlas.maintain() && d.mapped[0] == std::byte{33}, "new glyph snapshot was lost");
    d.replacement_completed = 1;
    require(atlas.maintain() && atlas.observe(requests) && texture.Status == ImTextureStatus_OK,
            "matching snapshot did not publish after upload");
    const auto original_id = texture.GetTexID();
    const auto original = atlas.binding(original_id);
    require(original && original->heap == &d.replacement_heap.api && d.replacement_heap.references == 2,
            "uploaded descriptor could not be resolved");

    texture.Pixels[FontDouble::row_bytes] = 91;
    texture.SetStatus(ImTextureStatus_WantUpdates);
    const auto before_update = d.step_count;
    require(atlas.observe(requests) && d.step_count == before_update && texture.GetTexID() == original_id
            && texture.Status == ImTextureStatus_WantUpdates, "update prematurely replaced the descriptor");
    d.completed = 0;
    d.allocator_count = 0;
    require(atlas.maintain() && d.mapped[FontDouble::pitch] == std::byte{91}, "updated glyph row did not queue");
    d.completed = 1;
    require(atlas.maintain() && atlas.observe(requests) && texture.GetTexID() != original_id
            && texture.Status == ImTextureStatus_OK, "ready replacement did not publish");
    require(!atlas.binding(original_id) && d.replacement_heap.references == 2,
            "superseded descriptor leaked into new draws or was released too early");
    d.signal_succeeds = false;
    require(atlas.maintain() && d.last_signal == 2 && d.replacement_heap.references == 2,
            "failed retirement marker released the old descriptor");
    d.signal_succeeds = true;
    require(atlas.maintain() && d.replacement_heap.references == 2, "retirement was released after signal alone");
    d.replacement_completed = 2;
    require(atlas.maintain() && d.replacement_heap.references == 1 && d.heap.references == 2,
            "retirement did not free only the superseded descriptor");

    texture.WantDestroyNextFrame = true;
    texture.SetStatus(ImTextureStatus_WantDestroy);
    const auto before_destroy = d.step_count;
    require(atlas.observe(requests) && texture.Status == ImTextureStatus_Destroyed
            && texture.GetTexID() == ImTextureID_Invalid && d.step_count == before_destroy,
            "frame observation did not acknowledge destruction without queue operations");
    require(!atlas.try_shutdown() && d.last_signal == 2 && d.heap.references == 2,
            "shutdown dropped the descriptor before prior draws retired");
    d.completed = 2;
    require(atlas.try_shutdown() && !atlas.observe(requests) && d.valid && d.all_released(),
            "shutdown did not finish after the retirement marker");
}

void check_abandoned_atlas()
{
    FontDouble d;
    AlmanacFontAtlas atlas{d.queue.api};
    {
        ImTextureData texture;
        texture.UniqueID = 1;
        texture.Create(ImTextureFormat_RGBA32, FontDouble::width, FontDouble::height);
        const std::array requests{&texture};
        require(atlas.observe(requests) && atlas.maintain(), "unpublished atlas did not queue");
    }
    require(atlas.observe({}) && atlas.maintain() && d.staging.references == 2 && d.last_signal == 1,
            "abandoned in-flight snapshot was released too early");
    d.completed = 1;
    require(atlas.maintain() && atlas.try_shutdown() && d.valid && d.all_released() && d.last_signal == 1,
            "abandoned snapshot did not release after upload without a draw retirement marker");
}

struct GeometryDouble : GraphicsDouble {
    MockObject<ID3D12RootSignature> root;
    MockObject<ID3D12PipelineState> pipeline;
    MockObject<ID3D12DescriptorHeap> second_heap;
    ID3D12RootSignatureVtbl root_api{};
    ID3D12PipelineStateVtbl pipeline_api{};
    std::array<std::vector<std::byte>, 2> storage;
    std::array<float, 4> transform{};
    D3D12_VIEWPORT viewport{};
    D3D12_VERTEX_BUFFER_VIEW vertex_view{};
    D3D12_INDEX_BUFFER_VIEW index_view{};
    D3D12_RECT scissor{};
    UINT64 texture = 0;
    ID3D12DescriptorHeap* active_heap = nullptr;
    struct Draw {
        D3D12_RECT clip;
        UINT count;
        UINT first_index;
        INT base_vertex;
        UINT64 texture;
    };
    std::array<Draw, 256> draws{};
    ID3D12DescriptorHeap* composed_font_heap = nullptr;
    std::size_t created_buffers = 0;
    unsigned commands_seen = 0;
    unsigned draw_count = 0;
    int fail_map = -1;
    static constexpr UINT64 address = 0x10000000;
    static constexpr UINT64 stride = 0x1000000;
    static constexpr UINT64 font_1 = 0x500;
    static constexpr UINT64 font_2 = 0x600;

    template<class Interface>
    static GeometryDouble& fixture(Interface* self) noexcept
    {
        return static_cast<GeometryDouble&>(*mock(self).owner);
    }

    GeometryDouble()
    {
        attach(root, root_api);
        attach(pipeline, pipeline_api);
        attach(second_heap, heap_api);
        device_api.CreateRootSignature = [](ID3D12Device* self, UINT node, const void* data, SIZE_T size,
                                             REFIID iid, void** out) -> HRESULT {
            auto& d = fixture(self);
            d.valid &= node == 0 && data && size > 0 && IsEqualIID(iid, IID_ID3D12RootSignature);
            return give(d.root, out);
        };
        device_api.CreateGraphicsPipelineState = [](ID3D12Device* self, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* pso,
                                                    REFIID iid, void** out) -> HRESULT {
            auto& d = fixture(self);
            d.valid &= IsEqualIID(iid, IID_ID3D12PipelineState) && pso->pRootSignature == &d.root.api
                && pso->NumRenderTargets == 1 && pso->RTVFormats[0] == DXGI_FORMAT_R10G10B10A2_UNORM
                && pso->VS.BytecodeLength && pso->PS.BytecodeLength && pso->InputLayout.NumElements == 3
                && pso->InputLayout.pInputElementDescs[0].AlignedByteOffset == offsetof(ImDrawVert, pos)
                && pso->InputLayout.pInputElementDescs[1].AlignedByteOffset == offsetof(ImDrawVert, uv)
                && pso->InputLayout.pInputElementDescs[2].AlignedByteOffset == offsetof(ImDrawVert, col)
                && pso->SampleDesc.Count == 1 && pso->PrimitiveTopologyType == D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE
                && pso->BlendState.RenderTarget[0].BlendEnable
                && pso->BlendState.RenderTarget[0].DestBlend == D3D12_BLEND_INV_SRC_ALPHA
                && !pso->DepthStencilState.DepthEnable && !pso->DepthStencilState.StencilEnable;
            return give(d.pipeline, out);
        };
        device_api.CreateCommittedResource = [](ID3D12Device* self, const D3D12_HEAP_PROPERTIES* props,
                                                D3D12_HEAP_FLAGS flags, const D3D12_RESOURCE_DESC* desc,
                                                D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear,
                                                REFIID iid, void** out) -> HRESULT {
            auto& d = fixture(self);
            const auto index = d.created_buffers++;
            if (index >= d.buffers.size() || desc->Width < 4096 || desc->Width > stride) {
                return E_INVALIDARG;
            }
            d.valid &= props->Type == D3D12_HEAP_TYPE_UPLOAD && props->CreationNodeMask == 1
                && flags == D3D12_HEAP_FLAG_NONE && state == D3D12_RESOURCE_STATE_GENERIC_READ && !clear
                && IsEqualIID(iid, IID_ID3D12Resource) && desc->Dimension == D3D12_RESOURCE_DIMENSION_BUFFER
                && desc->Layout == D3D12_TEXTURE_LAYOUT_ROW_MAJOR && desc->Height == 1;
            try {
                d.storage[index].resize(static_cast<std::size_t>(desc->Width));
            } catch (...) {
                return E_OUTOFMEMORY;
            }
            return give(d.buffers[index], out);
        };
        buffer_api.GetGPUVirtualAddress = [](ID3D12Resource* self) -> D3D12_GPU_VIRTUAL_ADDRESS {
            auto& d = fixture(self);
            return self == &d.buffers[0].api ? address : address + stride;
        };
        buffer_api.Map = [](ID3D12Resource* self, UINT index, const D3D12_RANGE* reads, void** out) -> HRESULT {
            auto& d = fixture(self);
            const auto buffer = self == &d.buffers[0].api ? 0 : 1;
            d.valid &= index == 0 && reads && reads->Begin == 0 && reads->End == 0;
            if (d.fail_map == buffer) {
                return E_FAIL;
            }
            *out = d.storage[buffer].data();
            return S_OK;
        };
        commands_api.SetGraphicsRootSignature = [](ID3D12GraphicsCommandList* self, ID3D12RootSignature* input) {
            auto& d = fixture(self);
            ++d.commands_seen;
            d.valid &= input == &d.root.api;
        };
        commands_api.SetPipelineState = [](ID3D12GraphicsCommandList* self, ID3D12PipelineState* input) {
            auto& d = fixture(self);
            ++d.commands_seen;
            d.valid &= input == &d.pipeline.api;
        };
        commands_api.SetGraphicsRoot32BitConstants = [](ID3D12GraphicsCommandList* self, UINT root_index,
                                                        UINT count, const void* values, UINT offset) {
            auto& d = fixture(self);
            ++d.commands_seen;
            d.valid &= root_index == 0 && count == d.transform.size() && offset == 0;
            if (values && count == d.transform.size()) {
                std::memcpy(d.transform.data(), values, sizeof(d.transform));
            }
        };
        commands_api.RSSetViewports = [](ID3D12GraphicsCommandList* self, UINT count, const D3D12_VIEWPORT* data) {
            auto& d = fixture(self);
            ++d.commands_seen;
            d.valid &= count == 1;
            d.viewport = *data;
        };
        commands_api.IASetPrimitiveTopology = [](ID3D12GraphicsCommandList* self, D3D12_PRIMITIVE_TOPOLOGY topology) {
            auto& d = fixture(self);
            ++d.commands_seen;
            d.valid &= topology == D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
        };
        commands_api.IASetVertexBuffers = [](ID3D12GraphicsCommandList* self, UINT first, UINT count,
                                            const D3D12_VERTEX_BUFFER_VIEW* view) {
            auto& d = fixture(self);
            ++d.commands_seen;
            d.valid &= first == 0 && count == 1 && view->StrideInBytes == sizeof(ImDrawVert);
            d.vertex_view = *view;
        };
        commands_api.IASetIndexBuffer = [](ID3D12GraphicsCommandList* self, const D3D12_INDEX_BUFFER_VIEW* view) {
            auto& d = fixture(self);
            ++d.commands_seen;
            d.valid &= view->Format == (sizeof(ImDrawIdx) == 2 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT);
            d.index_view = *view;
        };
        commands_api.SetDescriptorHeaps = [](ID3D12GraphicsCommandList* self, UINT count,
                                            ID3D12DescriptorHeap* const* heaps) {
            auto& d = fixture(self);
            ++d.commands_seen;
            d.valid &= count == 1;
            d.active_heap = heaps[0];
        };
        commands_api.SetGraphicsRootDescriptorTable = [](ID3D12GraphicsCommandList* self, UINT index,
                                                         D3D12_GPU_DESCRIPTOR_HANDLE handle) {
            auto& d = fixture(self);
            ++d.commands_seen;
            const auto expected = d.composed_font_heap ? d.composed_font_heap
                : (handle.ptr == font_1 ? &d.heap.api : &d.second_heap.api);
            d.valid &= index == 1 && handle.ptr != 0 && d.active_heap == expected;
            d.texture = handle.ptr;
        };
        commands_api.RSSetScissorRects = [](ID3D12GraphicsCommandList* self, UINT count, const D3D12_RECT* rect) {
            auto& d = fixture(self);
            ++d.commands_seen;
            d.valid &= count == 1;
            d.scissor = *rect;
        };
        commands_api.DrawIndexedInstanced = [](ID3D12GraphicsCommandList* self, UINT count, UINT instances,
                                               UINT first, INT base, UINT instance) {
            auto& d = fixture(self);
            ++d.commands_seen;
            if (d.draw_count >= d.draws.size() || instances != 1 || instance != 0) {
                d.valid = false;
                return;
            }
            d.draws[d.draw_count++] = {d.scissor, count, first, base, d.texture};
        };
    }

    bool all_released() const noexcept
    {
        return GraphicsDouble::all_released() && root.references == 1 && pipeline.references == 1
            && second_heap.references == 1;
    }

    static std::optional<AlmanacFontBinding> lookup(void* context, std::uint64_t texture_id) noexcept
    {
        auto& d = *static_cast<GeometryDouble*>(context);
        if (texture_id == font_1) {
            return AlmanacFontBinding{&d.heap.api, font_1};
        }
        if (texture_id == font_2) {
            return AlmanacFontBinding{&d.second_heap.api, font_2};
        }
        return std::nullopt;
    }
};

std::vector<std::byte> read_compiled_shader(const char* path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    require(input.good(), "compiled shader could not be opened");
    const auto size = input.tellg();
    require(size >= 32 && size <= 65536, "compiled shader size was invalid");
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    require(input.good() && std::memcmp(bytes.data(), "DXBC", 4) == 0, "compiled shader header was invalid");
    return bytes;
}

void check_geometry_recording(const AlmanacGeometryBytecode& bytecode)
{
    GeometryDouble d;
    AlmanacD3D12Geometry geometry{GeometryDouble::lookup, &d};
    constexpr auto format = DXGI_FORMAT_R10G10B10A2_UNORM;
    require(!geometry.prepare(d.device.api, DXGI_FORMAT_UNKNOWN, 2, bytecode)
            && !geometry.prepare(d.device.api, format, 0, bytecode)
            && d.created_buffers == 0, "invalid geometry preparation allocated resources");
    require(geometry.prepare(d.device.api, format, 2, bytecode) && d.created_buffers == 2,
            "valid geometry preparation failed");

    ImDrawList first{nullptr};
    ImDrawList second{nullptr};
    for (int i = 0; i < 4; ++i) {
        first.VtxBuffer.push_back({{static_cast<float>(i), 1}, {0.25f, 0.5f}, 0xff123456});
    }
    for (int i = 0; i < 3; ++i) {
        second.VtxBuffer.push_back({{9, static_cast<float>(i)}, {0.5f, 0.25f}, 0xffabdef1});
        first.IdxBuffer.push_back(static_cast<ImDrawIdx>(i));
        second.IdxBuffer.push_back(static_cast<ImDrawIdx>(i));
    }
    for (ImDrawIdx i = 0; i < 3; ++i) {
        first.IdxBuffer.push_back(i);
    }
    ImDrawCmd command;
    command.TexRef = ImTextureRef(GeometryDouble::font_1);
    command.ClipRect = {-100, -100, 0, 0};
    command.ElemCount = 3;
    first.CmdBuffer.push_back(command);
    command.ClipRect = {12.25f, 21.25f, 1000, 1000};
    command.IdxOffset = 3;
    command.VtxOffset = 1;
    first.CmdBuffer.push_back(command);
    command.TexRef = ImTextureRef(GeometryDouble::font_2);
    command.ClipRect = {10, 20, 22, 32};
    command.IdxOffset = 0;
    command.VtxOffset = 0;
    second.CmdBuffer.push_back(command);
    ImDrawData data;
    data.Valid = true;
    data.DisplayPos = {10, 20};
    data.DisplaySize = {60, 40};
    data.FramebufferScale = {2, 2};
    data.CmdLists.push_back(&first);
    data.CmdLists.push_back(&second);
    data.CmdListsCount = data.CmdLists.Size;
    data.TotalVtxCount = 7;
    data.TotalIdxCount = 9;
    const AlmanacD3D12Target target{&d.commands.api, 1, 120, 80, format};
    require(geometry.record(target, data) && d.valid && d.draw_count == 2,
            "valid geometry did not record exactly two visible draws");
    require(d.viewport.Width == 120 && d.viewport.Height == 80
            && std::abs(d.transform[0] * 10 + d.transform[2] + 1) < 0.0001f
            && std::abs(d.transform[1] * 20 + d.transform[3] - 1) < 0.0001f,
            "projection or viewport did not match the origin and scale");
    const auto& a = d.draws[0];
    const auto& b = d.draws[1];
    require(a.count == 3 && a.first_index == 3 && a.base_vertex == 1 && a.texture == GeometryDouble::font_1
            && a.clip.left == 4 && a.clip.top == 2 && a.clip.right == 120 && a.clip.bottom == 80
            && b.count == 3 && b.first_index == 6 && b.base_vertex == 4 && b.texture == GeometryDouble::font_2
            && b.clip.left == 0 && b.clip.top == 0 && b.clip.right == 24 && b.clip.bottom == 24,
            "scissors, list offsets, or per-draw atlas binding differed");
    const auto gpu = GeometryDouble::address + GeometryDouble::stride;
    require(d.vertex_view.BufferLocation == gpu && d.vertex_view.SizeInBytes == 7 * sizeof(ImDrawVert)
            && d.index_view.BufferLocation > gpu && d.index_view.SizeInBytes == 9 * sizeof(ImDrawIdx),
            "geometry used the wrong back-buffer upload allocation");
    const auto* first_buffer = d.storage[1].data();
    const auto* index_data = first_buffer + (d.index_view.BufferLocation - gpu);
    require(std::memcmp(first_buffer, first.VtxBuffer.Data, 4 * sizeof(ImDrawVert)) == 0
            && std::memcmp(first_buffer + 4 * sizeof(ImDrawVert), second.VtxBuffer.Data, 3 * sizeof(ImDrawVert)) == 0
            && std::memcmp(index_data, first.IdxBuffer.Data, 6 * sizeof(ImDrawIdx)) == 0
            && std::memcmp(index_data + 6 * sizeof(ImDrawIdx), second.IdxBuffer.Data, 3 * sizeof(ImDrawIdx)) == 0
            && std::all_of(d.storage[0].begin(), d.storage[0].end(), [](std::byte value) { return value == std::byte{}; }),
            "geometry copy corrupted a list or touched another back buffer");

    const auto before = d.commands_seen;
    second.CmdBuffer[0].TexRef = ImTextureRef(ImTextureID{0xdead});
    require(!geometry.record(target, data) && d.commands_seen == before, "unowned descriptor recorded commands");
    second.CmdBuffer[0].TexRef = ImTextureRef(GeometryDouble::font_2);
    second.IdxBuffer[2] = 3;
    require(!geometry.record(target, data) && d.commands_seen == before, "out-of-range index recorded commands");
    second.IdxBuffer[2] = 2;
    ++data.TotalIdxCount;
    require(!geometry.record(target, data) && d.commands_seen == before, "inconsistent list totals recorded commands");
    geometry.release();
    require(d.all_released(), "geometry retirement retained COM references");
}

void check_geometry_prepare_failure(const AlmanacGeometryBytecode& bytecode)
{
    GeometryDouble d;
    d.fail_map = 1;
    AlmanacD3D12Geometry geometry{GeometryDouble::lookup, &d};
    require(!geometry.prepare(d.device.api, DXGI_FORMAT_R10G10B10A2_UNORM, 2, bytecode)
            && d.created_buffers == 2 && d.valid && d.all_released(),
            "partial geometry preparation retained COM references");
}

// The outward queue and device are shared by all production components.
// The mock delegates font and geometry allocation to their focused fixtures.
struct ComposedGraphics : GeometryDouble {
    // A test-only CPU handoff; no native command queue is created or invoked.
    std::latch* submit_entered = nullptr;
    std::latch* submit_release = nullptr;

    ID3D12DeviceVtbl frame_device_api = device_api;
    ID3D12CommandQueueVtbl frame_queue_api = queue_api;
    FontDouble font;
    bool font_maintenance = false;
    bool fail_frame_signal = false;
    bool fail_frame_reset = false;
    unsigned frame_executes = 0;
    unsigned atlas_executes = 0;

    template<class Interface>
    static ComposedGraphics& composed(Interface* self) noexcept
    {
        return static_cast<ComposedGraphics&>(*mock(self).owner);
    }

    ComposedGraphics()
    {
        font.variable_size = true;
        composed_font_heap = &font.heap.api;
        allocator_api.Reset = [](ID3D12CommandAllocator* self) -> HRESULT {
            auto& d = composed(self);
            d.frame_index = self == &d.allocators[0].api ? 0u : 1u;
            d.log(Step::reset_allocator);
            return d.fail_frame_reset ? E_FAIL : S_OK;
        };
        device_api.CreateCommittedResource = [](ID3D12Device* self, const D3D12_HEAP_PROPERTIES* props,
                                                D3D12_HEAP_FLAGS flags, const D3D12_RESOURCE_DESC* desc,
                                                D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear,
                                                REFIID iid, void** out) -> HRESULT {
            auto& d = composed(self);
            return d.font_maintenance
                ? d.font.device_api.CreateCommittedResource(&d.font.device.api, props, flags, desc, state, clear, iid, out)
                : d.frame_device_api.CreateCommittedResource(self, props, flags, desc, state, clear, iid, out);
        };
        device_api.CreateDescriptorHeap = [](ID3D12Device* self, const D3D12_DESCRIPTOR_HEAP_DESC* desc,
                                             REFIID iid, void** out) -> HRESULT {
            auto& d = composed(self);
            return desc->Type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV
                ? d.font.device_api.CreateDescriptorHeap(&d.font.device.api, desc, iid, out)
                : d.frame_device_api.CreateDescriptorHeap(self, desc, iid, out);
        };
        device_api.CreateShaderResourceView = [](ID3D12Device* self, ID3D12Resource* resource,
                                                 const D3D12_SHADER_RESOURCE_VIEW_DESC* desc,
                                                 D3D12_CPU_DESCRIPTOR_HANDLE handle) {
            auto& d = composed(self);
            d.valid &= d.font_maintenance;
            d.font.device_api.CreateShaderResourceView(&d.font.device.api, resource, desc, handle);
        };
        device_api.CreateFence = [](ID3D12Device* self, UINT64 initial, D3D12_FENCE_FLAGS flags,
                                    REFIID iid, void** out) -> HRESULT {
            auto& d = composed(self);
            return d.font_maintenance
                ? d.font.device_api.CreateFence(&d.font.device.api, initial, flags, iid, out)
                : d.frame_device_api.CreateFence(self, initial, flags, iid, out);
        };
        device_api.CreateCommandAllocator = [](ID3D12Device* self, D3D12_COMMAND_LIST_TYPE type,
                                               REFIID iid, void** out) -> HRESULT {
            auto& d = composed(self);
            return d.font_maintenance
                ? d.font.device_api.CreateCommandAllocator(&d.font.device.api, type, iid, out)
                : d.frame_device_api.CreateCommandAllocator(self, type, iid, out);
        };
        device_api.CreateCommandList = [](ID3D12Device* self, UINT node, D3D12_COMMAND_LIST_TYPE type,
                                          ID3D12CommandAllocator* allocator, ID3D12PipelineState* state,
                                          REFIID iid, void** out) -> HRESULT {
            auto& d = composed(self);
            return d.font_maintenance
                ? d.font.device_api.CreateCommandList(&d.font.device.api, node, type, allocator, state, iid, out)
                : d.frame_device_api.CreateCommandList(self, node, type, allocator, state, iid, out);
        };
        queue_api.ExecuteCommandLists = [](ID3D12CommandQueue* self, UINT count, ID3D12CommandList* const* lists) {
            auto& d = composed(self);
            if (count == 1 && lists[0] == reinterpret_cast<ID3D12CommandList*>(&d.font.commands.api)) {
                d.valid &= d.font_maintenance;
                ++d.atlas_executes;
                d.font.queue_api.ExecuteCommandLists(&d.font.queue.api, count, lists);
            } else {
                if (d.submit_entered && d.submit_release) {
                    d.submit_entered->count_down();
                    d.submit_release->wait();
                }
                ++d.frame_executes;
                d.frame_queue_api.ExecuteCommandLists(self, count, lists);
            }
        };
        queue_api.Signal = [](ID3D12CommandQueue* self, ID3D12Fence* target, UINT64 value) -> HRESULT {
            auto& d = composed(self);
            if (target == &d.font.fence.api) {
                d.valid &= d.font_maintenance;
                return d.font.queue_api.Signal(&d.font.queue.api, target, value);
            }
            d.signal_succeeds = !d.fail_frame_signal;
            return d.frame_queue_api.Signal(self, target, value);
        };
    }

    bool advance_fonts(NativeAlmanac& menu) noexcept
    {
        font_maintenance = true;
        const bool ok = menu.maintain();
        font_maintenance = false;
        return ok;
    }

    bool retire(NativeAlmanac& menu) noexcept
    {
        font_maintenance = true;
        const bool ok = menu.try_release_retired();
        font_maintenance = false;
        return ok;
    }
};

struct ComposedEvents {
    static constexpr std::uint64_t window = 0x1100;
    std::array<std::uint8_t, 0xb0> wrapper{};
    std::array<std::uint8_t, 0x3f0> queue_owner{};
    std::array<std::uint8_t, 0x958> graphics_owner{};
    NativeAlmanacFrameCreation creation{};
    NativeAlmanacPresent present{};
    NativeAlmanacTeardown teardown{};

    explicit ComposedEvents(ComposedGraphics& d)
    {
        const auto write = [](auto& buffer, std::size_t offset, std::uint64_t address) {
            std::memcpy(buffer.data() + offset, &address, sizeof(address));
        };
        const auto chain = reinterpret_cast<std::uint64_t>(&d.chain.api);
        const auto queue = reinterpret_cast<std::uint64_t>(&d.queue.api);
        const auto device = reinterpret_cast<std::uint64_t>(&d.identity.api);
        constexpr std::uint64_t factory = 0x5500;
        constexpr std::uint64_t chain1 = 0x6600;
        write(wrapper, 0x8, window);
        write(wrapper, 0x38, 0x2200);
        write(wrapper, 0x40, 0x3300);
        write(wrapper, 0xa8, chain);
        write(queue_owner, 0x3e8, queue);
        write(graphics_owner, 0x950, factory);
        creation = {{{1, {0x4400, wrapper}}, {0x2200, queue_owner}},
                    {0x3300, graphics_owner}, 0x40f62fc, 0, factory, window, queue, chain1,
                    0x40f6378, 0, chain1, chain, 0, device, device};
        present = {creation.frame, 0x40f6b0b, chain, 0};
        teardown = {creation.frame.chain, 0x40f6780};
    }
};

void check_composed_menu(const AlmanacGeometryBytecode& bytecode, bool lose_frame_signal)
{
    ComposedGraphics d;
    ComposedEvents events{d};
    NativeAlmanac menu{events.window};
    using Result = AlmanacFrameResult;
    require(!menu.prepare(GetModuleHandleW(nullptr), bytecode) && !menu.maintain()
            && menu.draw(events.present, 0) == Result::skipped, "unowned frame touched the renderer");
    require(menu.accept_creation(events.creation, 2) && menu.prepare(GetModuleHandleW(nullptr), bytecode)
            && d.valid && d.created_buffers == 2 && d.queue.references == 3, "owned renderer did not prepare");
    require(!menu.prepare(GetModuleHandleW(nullptr), bytecode), "duplicate preparation replaced the renderer");
    require(menu.draw(events.present, 0) == Result::skipped && d.frame_executes == 0
            && !menu.input().set_open(events.window, true), "closed or unfocused menu submitted a frame");
    require(menu.input().set_focus(events.window, true) && menu.input().set_open(events.window, true),
            "the prepared menu could not open");
    const AlmanacKeyboardEvent shift_down{AlmanacKey::shift, 0x2a, true, false};
    const AlmanacKeyboardEvent shift_up{std::nullopt, 0x2a, false, false};
    require(!menu.input().keyboard(events.window + 1, shift_down)
            && menu.input().keyboard(events.window, shift_down)
            && menu.input().keyboard(events.window, shift_up)
            && menu.input().controller(events.window, 0) == 0,
            "the composed owner's copied input adapters did not preserve window ownership");

    require(menu.draw(events.present, 0) == Result::skipped && d.commands_seen == 0
            && d.frame_executes == 0 && d.atlas_executes == 0, "first frame drew or uploaded inside Present");
    require(d.advance_fonts(menu) && d.atlas_executes == 1 && d.font.valid && d.font.srv_created,
            "maintenance did not upload the real ImGui font");
    require(menu.draw(events.present, 0) == Result::skipped && d.frame_executes == 0,
            "draw ignored the unfinished atlas fence");
    d.font.completed = 1;
    require(d.advance_fonts(menu), "atlas completion maintenance failed");

    d.fail_frame_signal = lose_frame_signal;
    const auto first = menu.draw(events.present, 0);
    require(first == (lose_frame_signal ? Result::submitted_without_fence : Result::submitted)
            && d.valid && d.draw_count > 0 && d.frame_executes == 1
            && d.vertex_view.BufferLocation == GeometryDouble::address, "real Almanac geometry did not submit");
    const auto after_first = d.draw_count;
    require(menu.draw(events.present, 0) == Result::skipped && d.draw_count == after_first,
            "in-flight geometry storage was overwritten");
    if (!lose_frame_signal) {
        require(menu.draw(events.present, 1) == Result::submitted && d.frame_executes == 2
                && d.vertex_view.BufferLocation == GeometryDouble::address + GeometryDouble::stride,
                "second back buffer did not have independent geometry");
    }

    if (!lose_frame_signal) {
        require(menu.input().keyboard(events.window, {AlmanacKey::down, 0x150, true, false}), "visible renderer did not own the key");
    }
    require(!d.retire(menu) && menu.begin_teardown(events.teardown) && !d.advance_fonts(menu)
            && menu.draw(events.present, 1) == Result::skipped, "teardown admitted a new frame");
    require(!menu.input().visible() && !menu.input().set_open(events.window, true)
            && (lose_frame_signal || menu.input().keyboard(events.window, {std::nullopt, 0x150, false, false})),
            "teardown left input capture active or lost the paired release");
    require(!d.retire(menu) && d.font.last_signal == 2 && d.font.heap.references == 2
            && d.buffers[0].references == 3, "teardown released resources before atlas retirement");
    d.font.completed = 2;
    d.fail_frame_signal = false;
    require(!d.retire(menu) && d.font.heap.references == 1 && d.queue.references == 3
            && d.buffers[0].references == 3, "frame retirement released an unfenced or unfinished geometry buffer");
    d.completed = lose_frame_signal ? 1 : 2;
    require(d.retire(menu) && d.valid && d.font.valid && d.all_released() && d.font.all_released(),
            "combined renderer did not release after the matching queue fences");
}

void check_composed_recording_failure(const AlmanacGeometryBytecode& bytecode)
{
    ComposedGraphics d;
    ComposedEvents events{d};
    NativeAlmanac menu{events.window};
    using Result = AlmanacFrameResult;
    require(menu.accept_creation(events.creation, 2) && menu.prepare(GetModuleHandleW(nullptr), bytecode)
            && menu.input().set_focus(events.window, true) && menu.input().set_open(events.window, true),
            "recording failure fixture could not prepare");
    d.fail_frame_reset = true;
    require(menu.draw(events.present, 0) == Result::skipped && d.frame_executes == 0
            && !d.advance_fonts(menu) && d.atlas_executes == 0,
            "failed command recording left the renderer active");
    require(menu.begin_teardown(events.teardown) && d.retire(menu) && d.valid && d.all_released(),
            "failed command recording did not retire");
}

void check_composed_resize_serialization(const AlmanacGeometryBytecode& bytecode)
{
    ComposedGraphics d;
    ComposedEvents events{d};
    NativeAlmanac menu{events.window};
    using Result = AlmanacFrameResult;
    require(menu.accept_creation(events.creation, 2)
            && menu.prepare(GetModuleHandleW(nullptr), bytecode)
            && menu.input().set_focus(events.window, true) && menu.input().set_open(events.window, true)
            && menu.draw(events.present, 0) == Result::skipped && d.advance_fonts(menu),
            "concurrent resize fixture could not prepare");
    d.font.completed = 1;
    require(d.advance_fonts(menu), "concurrent resize atlas did not complete");

    std::latch submitted{1}, release_submission{1};
    d.submit_entered = &submitted;
    d.submit_release = &release_submission;
    auto draw = std::async(std::launch::async, [&] { return menu.draw(events.present, 0); });
    submitted.wait();
    const auto busy_draw = menu.draw(events.present, 1);
    const NativeAlmanacResizeBegin begin{events.creation.frame, 0x40f5ad0, 1, 1};
    std::promise<void> resize_entered;
    auto entered = resize_entered.get_future();
    auto resize = std::async(std::launch::async, [&] {
        resize_entered.set_value();
        return menu.begin_resize(begin);
    });
    entered.wait();
    const bool blocked = resize.wait_for(std::chrono::milliseconds{50}) == std::future_status::timeout;
    // Always release/join before asserting, including when the regression returns early.
    release_submission.count_down();
    const auto drawn = draw.get();
    const auto resizing = resize.get();
    d.submit_entered = nullptr;
    d.submit_release = nullptr;
    require(busy_draw == Result::skipped && blocked && drawn == Result::submitted && resizing,
            "resize overlapped an unfinished overlay submission");
    require(menu.draw(events.present, 1) == Result::skipped && !d.advance_fonts(menu)
            && !menu.prepare(GetModuleHandleW(nullptr), bytecode) && d.frame_executes == 1,
            "a later renderer callback submitted work after resize began");
    require(!d.retire(menu) && d.buffers[0].references == 3,
            "CPU serialization was mistaken for GPU completion");
    d.completed = 1;
    const NativeAlmanacResizeDispatch call{0x40f5bb0, events.present.receiver, 1};
    require(d.retire(menu) && menu.observe_resize_call(call)
            && d.buffers[0].references == 1 && d.buffers[1].references == 1,
            "serialized resize did not release old buffers after its own fence");
    require(menu.begin_teardown(events.teardown) && !d.retire(menu),
            "serialized fixture lost atlas retirement");
    d.font.completed = 2;
    require(d.retire(menu) && d.valid && d.font.valid && d.all_released() && d.font.all_released(),
            "serialized fixture left live resources");
}

enum class ResizeSourceMode { complete, failed_hresult, wrong_call, duplicate_call };

struct ResizeSourceDouble {
    ComposedGraphics& graphics;
    ComposedEvents& events;
    AlmanacResizeSource& source;
    NativeAlmanac& menu;
    const AlmanacGeometryBytecode& bytecode;
    ResizeSourceMode mode;
    unsigned wrapper_calls = 0, dxgi_calls = 0, refreshes = 0;
    std::uint64_t pending_calls = 0;
    bool valid = true;
    bool nested_refused = false;
    bool pending_reentry_refused = false;
    bool refresh_reentry_refused = false;
    std::int32_t actual = S_OK;
    AlmanacResizeArguments arguments{};
    AlmanacResizeArguments forwarded{};

    static void pending(void* context, std::uint64_t count) noexcept
    {
        auto& d = *static_cast<ResizeSourceDouble*>(context);
        d.valid &= d.wrapper_calls == 0 && d.dxgi_calls == 0
            && d.graphics.buffers[0].references == 3
            && d.menu.draw(d.events.present, 1) == AlmanacFrameResult::skipped;
        d.pending_calls = count;
        if (count == 1) {
            const NativeAlmanacResizeBegin nested{d.events.creation.frame, 0x40f5ad0, 1, 2};
            d.pending_reentry_refused = !d.source.run_owned(nested, wrapper, refresh, context,
                GetModuleHandleW(nullptr), d.bytecode, pending).original_called;
        }
        if (count == 3) {
            d.graphics.completed = d.graphics.last_signal;
        }
    }

    static std::int32_t dxgi(void* context, const AlmanacResizeArguments& args) noexcept
    {
        auto& d = *static_cast<ResizeSourceDouble*>(context);
        d.valid &= d.graphics.buffers[0].references == 1 && d.graphics.buffers[1].references == 1;
        ++d.dxgi_calls;
        d.forwarded = args;
        return d.actual;
    }

    struct ForwardProbe {
        AlmanacResizeArguments expected;
        bool valid = false;
        unsigned calls = 0;
        static std::int32_t forward(void* context, const AlmanacResizeArguments& arguments) noexcept
        {
            auto& probe = *static_cast<ForwardProbe*>(context);
            probe.valid = arguments == probe.expected;
            ++probe.calls;
            return -123;
        }
    };

    static bool wrapper(void* context) noexcept
    {
        auto& d = *static_cast<ResizeSourceDouble*>(context);
        ++d.wrapper_calls;
        d.valid &= d.pending_calls == 3 && !d.menu.input().visible();
        const NativeAlmanacResizeBegin nested{d.events.creation.frame, 0x40f5ad0, 1, 2};
        const auto refused = d.source.run_owned(nested, wrapper, refresh, context,
            GetModuleHandleW(nullptr), d.bytecode, pending);
        d.nested_refused = !refused.original_called;
        if (d.mode == ResizeSourceMode::complete) {
            ForwardProbe probe{d.arguments};
            const NativeAlmanacResizeDispatch same_call{0x40f5bb0, d.arguments.receiver, 1};
            auto foreign = std::async(std::launch::async, [&] {
                return d.source.resize_buffers(same_call, d.arguments, ForwardProbe::forward, &probe);
            });
            d.valid &= foreign.get() == std::optional<std::int32_t>{-123}
                && probe.valid && probe.calls == 1;
        }
        const NativeAlmanacResizeDispatch call{
            d.mode == ResizeSourceMode::wrong_call ? 0x40f680du : 0x40f5bb0u,
            d.arguments.receiver, 1};
        const auto result = d.source.resize_buffers(call, d.arguments, dxgi, context);
        d.valid &= result && *result == d.actual;
        if (d.mode == ResizeSourceMode::duplicate_call) {
            const auto second = d.source.resize_buffers(call, d.arguments, dxgi, context);
            d.valid &= second && *second == d.actual;
        }
        return true; // Deliberately true even for the failed DXGI result.
    }

    static std::optional<AlmanacResizeCompletion> refresh(void* context) noexcept
    {
        auto& d = *static_cast<ResizeSourceDouble*>(context);
        ++d.refreshes;
        const NativeAlmanacResizeBegin nested{d.events.creation.frame, 0x40f5ad0, 1, 2};
        d.refresh_reentry_refused = !d.source.run_owned(nested, wrapper, refresh, context,
            GetModuleHandleW(nullptr), d.bytecode, pending).original_called;
        if (d.actual >= 0) {
            ++d.events.present.frame.chain.generation;
            d.events.teardown.chain = d.events.present.frame.chain;
            d.graphics.completed = 0;
            d.graphics.allocator_count = 0;
            d.graphics.created_buffers = 0;
            d.graphics.rtv_count = 0;
        }
        return AlmanacResizeCompletion{d.events.present.frame, 2};
    }
};

void check_resize_source(const AlmanacGeometryBytecode& bytecode)
{
    for (const auto mode : {ResizeSourceMode::complete, ResizeSourceMode::failed_hresult,
                           ResizeSourceMode::wrong_call, ResizeSourceMode::duplicate_call}) {
        ComposedGraphics graphics;
        ComposedEvents events{graphics};
        NativeAlmanac menu{events.window};
        AlmanacResizeSource source{menu};
        require(menu.accept_creation(events.creation, 2)
                && menu.prepare(GetModuleHandleW(nullptr), bytecode)
                && menu.input().set_focus(events.window, true) && menu.input().set_open(events.window, true)
                && menu.draw(events.present, 0) == AlmanacFrameResult::skipped
                && graphics.advance_fonts(menu), "resize source fixture could not prepare");
        graphics.font.completed = 1;
        require(graphics.advance_fonts(menu) && menu.draw(events.present, 0) == AlmanacFrameResult::submitted,
                "resize source fixture did not submit its initial draw");
        ResizeSourceDouble d{graphics, events, source, menu, bytecode, mode};
        d.actual = mode == ResizeSourceMode::failed_hresult ? E_FAIL : S_OK;
        d.arguments = {events.present.receiver, 2, 1920, 1080, DXGI_FORMAT_R10G10B10A2_UNORM, 0x80};
        require(!source.resize_buffers({0x40f5bb0, events.present.receiver, 1},
                    d.arguments, nullptr, nullptr), "missing bridge fabricated a native HRESULT");
        NativeAlmanacResizeBegin begin{events.creation.frame, 0x40f5ad0, 0, 1};
        const auto invalid = source.run_owned(begin, ResizeSourceDouble::wrapper, ResizeSourceDouble::refresh,
            &d, GetModuleHandleW(nullptr), bytecode, ResizeSourceDouble::pending);
        require(!invalid.original_called && d.wrapper_calls == 0 && graphics.buffers[0].references == 3,
                "non-resize admission forwarded an original call");
        begin.operation = 1;
        const auto result = source.run_owned(begin, ResizeSourceDouble::wrapper, ResizeSourceDouble::refresh,
            &d, GetModuleHandleW(nullptr), bytecode, ResizeSourceDouble::pending);
        const bool single = mode == ResizeSourceMode::complete || mode == ResizeSourceMode::failed_hresult;
        require(result.original_called && result.original_result && d.wrapper_calls == 1 && d.valid
                && d.nested_refused && d.pending_reentry_refused
                && d.refresh_reentry_refused == single && d.forwarded == d.arguments
                && d.dxgi_calls == (mode == ResizeSourceMode::duplicate_call ? 2u : 1u)
                && d.refreshes == (single ? 1u : 0u)
                && result.dxgi_result == (single ? std::optional<std::int32_t>{d.actual} : std::nullopt)
                && result.renderer_resumed == (mode == ResizeSourceMode::complete),
                "resize source forwarded early, changed a result/argument or resumed an unqualified attempt");
        require(menu.begin_teardown(events.teardown) && !graphics.retire(menu),
                "resize source fixture lost atlas retirement");
        graphics.font.completed = 2;
        require(graphics.retire(menu) && graphics.valid && graphics.font.valid
                && graphics.all_released() && graphics.font.all_released(),
                "resize source fixture retained resources after final retirement");
    }
}

struct NativeBridgeDouble {
    ComposedGraphics& graphics;
    ComposedEvents& events;
    NativeAlmanac& menu;
    AlmanacNativeBridge& bridge;
    const AlmanacGeometryBytecode& bytecode;
    HRESULT result;
    bool valid = true;
    unsigned wrapper_calls = 0, buffer_calls = 0, teardown_calls = 0;
    unsigned pending_resize = 0, pending_teardown = 0;
    static thread_local NativeBridgeDouble* current;

    void* wrapper_address() const noexcept
    {
        return reinterpret_cast<void*>(events.creation.frame.chain.wrapper.address);
    }

    static HRESULT STDMETHODCALLTYPE buffers(IDXGISwapChain4* receiver, UINT count,
        UINT width, UINT height, DXGI_FORMAT format, UINT flags) noexcept
    {
        auto& d = *current;
        ++d.buffer_calls;
        d.valid &= reinterpret_cast<std::uint64_t>(receiver) == d.events.present.receiver
            && count == 2 && width == 1920 && height == 1080
            && format == DXGI_FORMAT_R10G10B10A2_UNORM && flags == 0x80000100u
            && d.graphics.buffers[0].references == 1 && d.graphics.buffers[1].references == 1;
        return d.result;
    }

    static bool WINAPI wrapper(void* receiver, std::uint8_t operation) noexcept
    {
        auto& d = *current;
        ++d.wrapper_calls;
        d.valid &= receiver == d.wrapper_address() && operation == 1 && d.pending_resize == 2;
        const auto result = d.bridge.resize_buffers({0x40f5bb0, d.events.present.receiver, 1},
            reinterpret_cast<IDXGISwapChain4*>(d.events.present.receiver), 2, 1920, 1080,
            DXGI_FORMAT_R10G10B10A2_UNORM, 0x80000100u, buffers);
        d.valid &= result && *result == d.result;
        return true;
    }

    static void WINAPI teardown(void* receiver) noexcept
    {
        auto& d = *current;
        ++d.teardown_calls;
        d.valid &= receiver == d.wrapper_address() && d.pending_teardown != 0
            && d.graphics.all_released() && d.graphics.font.all_released()
            && d.menu.draw(d.events.present, 0) == AlmanacFrameResult::skipped;
    }

    static void resize_pending(void* context, std::uint64_t count) noexcept
    {
        auto& d = *static_cast<NativeBridgeDouble*>(context);
        ++d.pending_resize;
        d.valid &= d.wrapper_calls == 0 && d.buffer_calls == 0
            && !d.bridge.teardown_owned(d.events.teardown, d.wrapper_address(), teardown, context);
        if (count == 2) {
            d.graphics.completed = d.graphics.last_signal;
        }
    }

    static void teardown_pending(void* context, std::uint64_t) noexcept
    {
        auto& d = *static_cast<NativeBridgeDouble*>(context);
        ++d.pending_teardown;
        d.valid &= d.teardown_calls == 0 && !d.graphics.font.all_released()
            && !d.bridge.teardown_owned(d.events.teardown, d.wrapper_address(), teardown, context);
        d.graphics.font.completed = d.graphics.font.last_signal;
    }

    static std::optional<AlmanacResizeCompletion> refresh(void* context) noexcept
    {
        auto& d = *static_cast<NativeBridgeDouble*>(context);
        d.valid &= !d.bridge.teardown_owned(d.events.teardown, d.wrapper_address(), teardown, context);
        if (SUCCEEDED(d.result)) {
            ++d.events.present.frame.chain.generation;
            d.events.teardown.chain = d.events.present.frame.chain;
            d.graphics.completed = 0;
            d.graphics.allocator_count = 0;
            d.graphics.created_buffers = 0;
            d.graphics.rtv_count = 0;
        }
        return AlmanacResizeCompletion{d.events.present.frame, 2};
    }
};

thread_local NativeBridgeDouble* NativeBridgeDouble::current = nullptr;

void check_native_resize_bridge(const AlmanacGeometryBytecode& bytecode)
{
    for (const auto actual : {S_OK, E_FAIL}) {
        ComposedGraphics graphics;
        ComposedEvents events{graphics};
        NativeAlmanac menu{events.window};
        AlmanacResizeSource source{menu};
        AlmanacNativeBridge bridge{source};
        NativeBridgeDouble d{graphics, events, menu, bridge, bytecode, actual};
        NativeBridgeDouble::current = &d;
        require(menu.accept_creation(events.creation, 2)
                && menu.prepare(GetModuleHandleW(nullptr), bytecode)
                && menu.input().set_focus(events.window, true) && menu.input().set_open(events.window, true)
                && menu.draw(events.present, 0) == AlmanacFrameResult::skipped
                && graphics.advance_fonts(menu), "typed bridge fixture could not prepare");
        graphics.font.completed = 1;
        require(graphics.advance_fonts(menu) && menu.draw(events.present, 0) == AlmanacFrameResult::submitted,
                "typed bridge fixture did not submit");
        const NativeAlmanacResizeBegin begin{events.creation.frame, 0x40f5ad0, 1, 1};
        const auto wrong = bridge.resize_owned(begin, reinterpret_cast<void*>(0x4401), 1,
            NativeBridgeDouble::wrapper, NativeBridgeDouble::refresh, &d,
            GetModuleHandleW(nullptr), bytecode, NativeBridgeDouble::resize_pending);
        const auto wrong_mode = bridge.resize_owned(begin, d.wrapper_address(), 2,
            NativeBridgeDouble::wrapper, NativeBridgeDouble::refresh, &d,
            GetModuleHandleW(nullptr), bytecode, NativeBridgeDouble::resize_pending);
        require(!wrong.original_called && !wrong_mode.original_called && d.wrapper_calls == 0,
                "typed bridge changed or admitted the wrong native receiver/mode");
        const auto result = bridge.resize_owned(begin, d.wrapper_address(), 1,
            NativeBridgeDouble::wrapper, NativeBridgeDouble::refresh, &d,
            GetModuleHandleW(nullptr), bytecode, NativeBridgeDouble::resize_pending);
        require(result.original_called && result.original_result && d.valid
                && result.dxgi_result == std::optional<std::int32_t>{actual}
                && result.renderer_resumed == SUCCEEDED(actual)
                && d.wrapper_calls == 1 && d.buffer_calls == 1,
                "typed bridge changed an ABI argument/result or trusted the wrapper bool");
        require(graphics.valid && graphics.font.valid, "typed resize broke the CPU provider contract");
        require(!bridge.teardown_owned(events.teardown, reinterpret_cast<void*>(0x4401),
                    NativeBridgeDouble::teardown, &d), "typed teardown admitted the wrong receiver");
        // The composed double routes atlas operations through this maintenance
        // lane, as in its existing retire() helper.
        graphics.font_maintenance = true;
        const bool retired = bridge.teardown_owned(events.teardown, d.wrapper_address(),
            NativeBridgeDouble::teardown, &d, NativeBridgeDouble::teardown_pending);
        graphics.font_maintenance = false;
        require(retired && d.teardown_calls == 1 && d.valid,
                "typed teardown ran early or changed its callback arguments");
        require(graphics.valid && graphics.font.valid, "typed teardown broke the CPU provider contract");
        NativeBridgeDouble::current = nullptr;
    }
}

void check_composed_resize(const AlmanacGeometryBytecode& bytecode)
{
    ComposedGraphics d;
    ComposedEvents events{d};
    NativeAlmanac menu{events.window};
    using Result = AlmanacFrameResult;
    const auto module = GetModuleHandleW(nullptr);
    require(menu.accept_creation(events.creation, 2) && menu.prepare(module, bytecode)
            && menu.input().set_focus(events.window, true) && menu.input().set_open(events.window, true)
            && menu.draw(events.present, 0) == Result::skipped && d.advance_fonts(menu),
            "composed resize fixture could not schedule its first atlas");
    d.font.completed = 1;
    require(d.advance_fonts(menu) && menu.draw(events.present, 0) == Result::submitted,
            "composed resize fixture did not submit");
    const NativeAlmanacResizeBegin begin{events.creation.frame, 0x40f5ad0, 1, 1};
    const NativeAlmanacResizeDispatch call{0x40f5bb0, events.present.receiver, 1};
    require(menu.begin_resize(begin) && menu.draw(events.present, 1) == Result::skipped
            && !menu.wait_for_resize(1) && d.event_registrations == 1
            && d.buffers[0].references == 3 && !menu.input().visible(),
            "bounded composed wait did not suspend input or retain the outstanding draw");
    d.completed = 1;
    require(menu.wait_for_resize(1) && menu.observe_resize_call(call) && d.buffers[0].references == 1
            && d.buffers[1].references == 1 && d.font.heap.references == 2 && d.queue.references == 3,
            "resize kept old back-buffer references or lost the existing atlas");

    const auto stale = events.present;
    ++events.present.frame.chain.generation;
    events.teardown.chain = events.present.frame.chain;
    const NativeAlmanacResizeEnd end{events.present.frame, 0x40f5bb3, 0x40f5d2f, 0, events.present.receiver, 1};
    d.completed = 0;
    d.allocator_count = 0;
    d.created_buffers = 0;
    d.rtv_count = 0;
    require(menu.accept_resize(end, 2) && menu.prepare(module, bytecode)
            && menu.input().set_open(events.window, true)
            && menu.draw(stale, 1) == Result::skipped
            && menu.draw(events.present, 1) == Result::submitted
            && d.frame_executes == 2 && d.atlas_executes == 1,
            "replacement buffers did not reuse the prepared Almanac view and atlas");
    require(menu.begin_teardown(events.teardown) && !d.retire(menu), "new generation did not enter final retirement");
    d.font.completed = 2;
    d.completed = 1;
    require(d.retire(menu) && d.valid && d.font.valid && d.all_released() && d.font.all_released(),
            "final teardown leaked resized resources");
}

struct FrameSourceDouble : ComposedGraphics {
    struct Wrapper {
        FrameSourceDouble* fixture;
        std::array<std::uint8_t, 0xa8 - sizeof(fixture)> prefix;
        void* chain4 = nullptr;
    } wrapper{this, {}};
    static_assert(offsetof(Wrapper, chain4) == 0xa8);

    enum class Fault { none, wrapped_device, wrong_factory_site, duplicate_factory, failed_query, short_read,
                       failed_wrapper, wrong_device, unavailable_sdk };
    Fault fault;
    MockObject<IDXGISwapChain1> chain1_view;
    IDXGISwapChain1Vtbl chain1_api{};
    ComposedEvents events{*this};
    NativeAlmanac menu{events.window, unwrap_device};
    AlmanacFrameSource source{menu, reinterpret_cast<HWND>(events.window), read, this, unwrap_device};
    DXGI_SWAP_CHAIN_DESC1 original_desc{};
    DXGI_SWAP_CHAIN_FULLSCREEN_DESC original_fullscreen{};
    unsigned wrapper_calls = 0;
    unsigned factory_calls = 0;
    unsigned query_calls = 0;
    unsigned index_calls = 0;
    unsigned present_calls = 0;
    UINT last_flags = 0;
    unsigned executions_at_present = 0;

    explicit FrameSourceDouble(Fault injected) : fault(injected)
    {
        attach(chain1_view, chain1_api);
        wrong_device = fault == Fault::wrong_device || fault == Fault::wrapped_device;
        paired_proxy_devices = fault == Fault::wrapped_device;
        std::memcpy(wrapper.prefix.data(), events.wrapper.data() + sizeof(wrapper.fixture), wrapper.prefix.size());
        const auto factory_address = reinterpret_cast<std::uint64_t>(factory());
        std::memcpy(events.graphics_owner.data() + 0x950, &factory_address, sizeof(factory_address));
        events.teardown.chain.wrapper = {reinterpret_cast<std::uint64_t>(&wrapper), wrapper_bytes()};

        queue_api.QueryInterface = [](ID3D12CommandQueue* self, REFIID iid, void** output) -> HRESULT {
            return IsEqualIID(iid, IID_ID3D12CommandQueue) ? give(mock(self).owner->queue, output) : E_NOINTERFACE;
        };
        chain_api.GetHwnd = [](IDXGISwapChain4*, HWND* window) -> HRESULT {
            *window = reinterpret_cast<HWND>(ComposedEvents::window);
            return S_OK;
        };
        chain_api.GetCurrentBackBufferIndex = [](IDXGISwapChain4* self) -> UINT {
            ++static_cast<FrameSourceDouble&>(composed(self)).index_calls;
            return 1;
        };
    }

    IDXGIFactory2* factory() noexcept { return reinterpret_cast<IDXGIFactory2*>(this); }
    IUnknown* queue_argument() noexcept { return reinterpret_cast<IUnknown*>(&queue.api); }
    std::span<const std::uint8_t> wrapper_bytes() const noexcept
    {
        return {reinterpret_cast<const std::uint8_t*>(&wrapper), sizeof(wrapper)};
    }

    static std::size_t read(void* context, std::uint64_t source_address, std::span<std::uint8_t> output) noexcept
    {
        const auto& d = *static_cast<FrameSourceDouble*>(context);
        std::span<const std::uint8_t> bytes;
        if (source_address == reinterpret_cast<std::uint64_t>(&d.wrapper)) {
            bytes = d.wrapper_bytes();
        } else if (source_address == d.events.creation.frame.queue_owner.address) {
            bytes = d.events.queue_owner;
        } else if (source_address == d.events.creation.graphics_owner.address) {
            bytes = d.events.graphics_owner;
        }
        if (bytes.size() < output.size() || d.fault == Fault::short_read) {
            return 0;
        }
        std::memcpy(output.data(), bytes.data(), output.size());
        return output.size();
    }

    static HRESULT STDMETHODCALLTYPE factory_original(IDXGIFactory2* factory, IUnknown* queue,
        HWND window, const DXGI_SWAP_CHAIN_DESC1* desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen,
        IDXGIOutput* restrict_output, IDXGISwapChain1** output)
    {
        auto& d = *reinterpret_cast<FrameSourceDouble*>(factory);
        ++d.factory_calls;
        d.valid &= queue == d.queue_argument() && window == reinterpret_cast<HWND>(d.events.window)
            && desc == &d.original_desc && fullscreen == &d.original_fullscreen
            && restrict_output == reinterpret_cast<IDXGIOutput*>(&d) && output != nullptr;
        *output = &d.chain1_view.api;
        d.chain1_api.AddRef(*output);
        return S_FALSE;
    }

    static HRESULT STDMETHODCALLTYPE query_original(IUnknown* receiver, REFIID iid, void** output)
    {
        auto& d = static_cast<FrameSourceDouble&>(*mock(reinterpret_cast<IDXGISwapChain1*>(receiver)).owner);
        ++d.query_calls;
        d.valid &= IsEqualIID(iid, IID_IDXGISwapChain4) && output == &d.wrapper.chain4;
        return d.fault == Fault::failed_query ? E_NOINTERFACE : give(d.chain, output);
    }

    static bool WINAPI wrapper_original(void* wrapper)
    {
        auto& d = *static_cast<Wrapper*>(wrapper)->fixture;
        ++d.wrapper_calls;
        IDXGISwapChain1* chain1 = nullptr;
        const auto factory = [&](std::uint32_t site) {
            return d.source.create_for_hwnd(site, d.factory(), d.queue_argument(),
                reinterpret_cast<HWND>(d.events.window), &d.original_desc, &d.original_fullscreen,
                reinterpret_cast<IDXGIOutput*>(&d), &chain1, factory_original);
        };
        d.valid &= factory(d.fault == Fault::wrong_factory_site ? 0 : 0x40f62ff) == S_FALSE;
        if (d.fault == Fault::duplicate_factory) {
            d.chain1_api.Release(chain1);
            d.valid &= factory(0x40f62ff) == S_FALSE;
        }
        const auto query_result = d.source.query_chain(0x40f6378, reinterpret_cast<IUnknown*>(chain1),
            IID_IDXGISwapChain4, &d.wrapper.chain4, query_original);
        d.valid &= query_result == (d.fault == Fault::failed_query ? E_NOINTERFACE : S_OK);
        d.chain1_api.Release(chain1);
        return d.fault != Fault::failed_wrapper;
    }

    static HRESULT STDMETHODCALLTYPE present_original(IDXGISwapChain4* receiver, UINT interval, UINT flags)
    {
        auto& d = static_cast<FrameSourceDouble&>(composed(receiver));
        ++d.present_calls;
        d.valid &= interval == 2 && receiver == &d.chain.api;
        d.last_flags = flags;
        d.executions_at_present = d.frame_executes;
        return DXGI_STATUS_OCCLUDED;
    }
};

void check_native_frame_source(const AlmanacGeometryBytecode& bytecode)
{
    using Fault = FrameSourceDouble::Fault;
    for (const auto fault : {Fault::wrong_factory_site, Fault::duplicate_factory, Fault::failed_query,
                             Fault::short_read, Fault::failed_wrapper, Fault::wrong_device, Fault::unavailable_sdk,
                             Fault::none, Fault::wrapped_device}) {
        FrameSourceDouble d{fault};
        const auto admit = [](void* context, const NativeAlmanacFrameCreation&) noexcept {
            return static_cast<FrameSourceDouble*>(context)->fault != Fault::unavailable_sdk;
        };
        const auto outcome = d.source.create_owned(&d.wrapper, 1, d.wrapper_original,
                                                   GetModuleHandleW(nullptr), bytecode, admit, &d);
        require(d.valid && d.wrapper_calls == 1 && d.query_calls == 1
                && d.factory_calls == (fault == Fault::duplicate_factory ? 2u : 1u)
                && outcome.native_result == (fault != Fault::failed_wrapper)
                && outcome.bound == (fault == Fault::none || fault == Fault::wrapped_device)
                && outcome.renderer_ready == outcome.bound,
                "the scoped callbacks changed a native return or admitted an unmatched creation");
        require(d.chain1_view.references == 1 && d.chain.references == (d.wrapper.chain4 ? 2u : 1u),
                "creation did not release its temporary swap-chain reference");
        if (outcome.renderer_ready) {
            const auto present = [&](std::uint32_t site, UINT flags) {
                const auto result = d.source.present(site, &d.wrapper, 1, &d.chain.api, 2, flags, d.present_original);
                require(result == DXGI_STATUS_OCCLUDED && d.last_flags == flags,
                        "the Present callback changed the SDK flags or result");
            };
            present(0x40f6b0e, 0);
            require(d.menu.input().set_focus(d.events.window, true) && d.menu.input().set_open(d.events.window, true),
                    "native creation did not prepare the menu");
            present(0, 0);
            present(0x40f6b0e, DXGI_PRESENT_TEST);
            present(0x40f6b0e, DXGI_PRESENT_DO_NOT_WAIT);
            require(d.present_calls == 4 && d.index_calls == 0 && d.frame_executes == 0,
                    "an unowned, closed, test or nonblocking Present touched the renderer");
            present(0x40f6b0e, 0);
            require(d.index_calls == 1 && d.frame_executes == 0 && d.atlas_executes == 0
                    && d.advance_fonts(d.menu), "the first SDK Present did not defer the atlas to maintenance");
            d.font.completed = 1;
            require(d.advance_fonts(d.menu), "the atlas was not ready after fence completion");
            present(0x40f6b0e, 0);
            require(d.present_calls == 6 && d.index_calls == 2 && d.executions_at_present == 1
                    && d.vertex_view.BufferLocation == d.address + d.stride,
                    "the SDK Present did not render before forwarding on the reported back buffer");
            require(d.menu.begin_teardown(d.events.teardown) && !d.retire(d.menu),
                    "teardown did not retain the live frame and atlas");
            d.font.completed = 2;
            d.completed = 1;
            require(d.retire(d.menu), "teardown did not release the finished renderer");
        }
        if (d.wrapper.chain4) {
            d.chain.api.lpVtbl->Release(&d.chain.api);
        }
        require(d.valid && d.all_released() && d.font.all_released(), "the frame callbacks leaked COM references");
    }
}

#ifdef PYWEL_ALMANAC_HOST_REPLAY
struct OwnedHostReplay {
    FrameSourceDouble graphics{FrameSourceDouble::Fault::none};
    AlmanacNativeEntries wrappers;
    AlmanacDxgiEntries sdk;
    unsigned factory_hook = 0;
    unsigned query_hook = 0;
    unsigned present_hook = 0;
    unsigned resize_hook = 0;
    unsigned sdk_resizes = 0;
    unsigned teardowns = 0;
    std::promise<void> native_resize_entered;
    std::latch allow_native_resize{1};
    std::latch teardown_requested{1};
};

OwnedHostReplay* replay = nullptr;
thread_local std::uint32_t caller_rva = 0;

bool WINAPI replay_create(void* wrapper)
{
    auto& d = replay->graphics;
    ++d.wrapper_calls;
    d.valid &= wrapper == &d.wrapper && replay->factory_hook == 0 && replay->query_hook == 0;
    // A native branch can publish the same typed chain through a helper
    // without either of the old direct creation-site callbacks.
    return give(d.chain, &d.wrapper.chain4) == S_OK;
}

void WINAPI replay_present(void* wrapper, const void* packet)
{
    auto& d = replay->graphics;
    d.valid &= wrapper == &d.wrapper && packet == &d;
    caller_rva = 0x40f6b0e;
    d.valid &= replay->sdk.present(&d.chain.api, 2, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED;
}

bool WINAPI replay_resize(void* wrapper, std::uint8_t operation)
{
    auto& d = replay->graphics;
    d.valid &= wrapper == &d.wrapper && operation == 1
        && d.buffers[0].references == 1 && d.buffers[1].references == 1;
    replay->native_resize_entered.set_value();
    replay->allow_native_resize.wait();
    caller_rva = 0x40f5bb3;
    d.valid &= replay->sdk.resize_buffers(&d.chain.api, 2, 1920, 1080,
                                         DXGI_FORMAT_R10G10B10A2_UNORM, 8) == DXGI_ERROR_INVALID_CALL;
    return true;
}

void WINAPI replay_teardown(void* wrapper)
{
    auto& d = replay->graphics;
    ++replay->teardowns;
    d.valid &= wrapper == &d.wrapper && d.buffers[0].references == 1 && d.buffers[1].references == 1;
    d.chain.api.lpVtbl->Release(&d.chain.api);
    d.wrapper.chain4 = nullptr;
}

HRESULT STDMETHODCALLTYPE replay_resize_buffers(IDXGISwapChain4* chain, UINT count, UINT width,
                                                UINT height, DXGI_FORMAT format, UINT flags)
{
    auto& d = replay->graphics;
    ++replay->sdk_resizes;
    d.valid &= chain == &d.chain.api && count == 2 && width == 1920 && height == 1080
        && format == DXGI_FORMAT_R10G10B10A2_UNORM && flags == 8
        && d.buffers[0].references == 1 && d.buffers[1].references == 1;
    return DXGI_ERROR_INVALID_CALL;
}

void check_owned_host()
{
    OwnedHostReplay state;
    replay = &state;
    auto& d = state.graphics;
    const auto copy_owner = [&](std::size_t offset, const auto& bytes) {
        const auto address = reinterpret_cast<std::uint64_t>(bytes.data());
        std::memcpy(d.wrapper.prefix.data() + offset - sizeof(d.wrapper.fixture), &address, sizeof(address));
    };
    copy_owner(0x38, d.events.queue_owner);
    copy_owner(0x40, d.events.graphics_owner);
    set_almanac_host_replay_probes(
        [](HWND window) noexcept -> DWORD {
            return window == reinterpret_cast<HWND>(ComposedEvents::window) ? GetCurrentThreadId() : 0;
        }, []() noexcept { return caller_rva; });
    require(start_native_almanac(GetModuleHandleW(nullptr)) == AlmanacNativeHookState::installed,
            "owned host did not start with embedded shaders");
    require(state.wrappers.create(&d.wrapper) && d.valid && d.created_buffers == 2
            && d.wrapper_calls == 1 && !d.factory_calls && !d.query_calls
            && state.present_hook == 1 && state.resize_hook == 1,
            "owned host did not accept the native wrapper's published chain");
    state.wrappers.present(&d.wrapper, &d);
    require(d.valid && d.present_calls == 1 && d.index_calls == 0 && d.frame_executes == 0,
            "owned closed-menu Present changed its result or touched the buffers");

    auto entered = state.native_resize_entered.get_future();
    auto resizing = std::async(std::launch::async, [&] { return state.wrappers.resize(&d.wrapper, 1); });
    if (entered.wait_for(std::chrono::seconds(2)) != std::future_status::ready) {
        state.allow_native_resize.count_down();
        require(false, "owned resize did not reach the native wrapper");
    }
    auto retiring = std::async(std::launch::async, [&] {
        state.teardown_requested.count_down();
        state.wrappers.teardown(&d.wrapper);
    });
    state.teardown_requested.wait();
    const bool teardown_waited = retiring.wait_for(std::chrono::milliseconds(20)) == std::future_status::timeout;
    state.allow_native_resize.count_down();
    const bool wrapper_result = resizing.get();
    retiring.get();
    require(teardown_waited && wrapper_result && state.sdk_resizes == 1 && state.teardowns == 1
            && d.created_buffers == 2 && d.valid && d.all_released() && d.font.all_released()
            && d.chain1_view.references == 1 && !d.wrapper.chain4,
            "failed SDK resize did not keep its native result or serialize and retire the owner");
    replay = nullptr;
}
#endif

}  // namespace

#ifdef PYWEL_ALMANAC_HOST_REPLAY
namespace pywel::menu {

AlmanacNativeHookState install_almanac_native_hooks(
    HMODULE, AlmanacNativeEntries callbacks, AlmanacGameBuild) noexcept
{
    replay->wrappers = callbacks;
    return AlmanacNativeHookState::installed;
}

AlmanacNativeHookState almanac_native_hook_state() noexcept { return AlmanacNativeHookState::installed; }
bool install_almanac_chain_publication_hook(AlmanacChainPublication, AlmanacGameBuild) noexcept { return false; }
AlmanacChainPublication almanac_chain_publication_original() noexcept { return {}; }

AlmanacNativeEntries almanac_native_originals() noexcept
{
    return {replay_create, replay_present, replay_resize, replay_teardown};
}

bool install_almanac_dxgi_hook(AlmanacDxgiMethod method, const void* receiver, AlmanacDxgiEntries callbacks) noexcept
{
    auto& d = replay->graphics;
    replay->sdk = callbacks;
    switch (method) {
    case AlmanacDxgiMethod::create_for_hwnd:
        ++replay->factory_hook;
        return receiver == d.factory();
    case AlmanacDxgiMethod::query:
        ++replay->query_hook;
        return receiver == &d.chain1_view.api;
    case AlmanacDxgiMethod::present:
        ++replay->present_hook;
        return receiver == &d.chain.api;
    case AlmanacDxgiMethod::resize_buffers:
        ++replay->resize_hook;
        return receiver == &d.chain.api;
    case AlmanacDxgiMethod::set_color_space:
    case AlmanacDxgiMethod::associate_window:
        return false;
    }
    return false;
}

AlmanacDxgiEntries almanac_dxgi_originals() noexcept
{
    return {FrameSourceDouble::factory_original, FrameSourceDouble::query_original,
            FrameSourceDouble::present_original, replay_resize_buffers};
}

}  // namespace pywel::menu
#endif

int main()
try {
    check_bound_backend();
    check_refusals();
    check_native_device_identity();
    check_recording_and_loss();
    check_frame_completion_wait();
    check_font_upload();
    check_font_upload_failures();
    check_atlas_bridge();
    check_abandoned_atlas();
    const auto root = read_compiled_shader("almanac-root.cso");
    const auto vertex = read_compiled_shader("almanac-vs.cso");
    const auto pixel = read_compiled_shader("almanac-ps.cso");
    const AlmanacGeometryBytecode bytecode{root, vertex, pixel};
    check_geometry_recording(bytecode);
    check_geometry_prepare_failure(bytecode);
    check_composed_menu(bytecode, false);
    check_composed_menu(bytecode, true);
    check_composed_recording_failure(bytecode);
    check_composed_resize(bytecode);
    check_composed_resize_serialization(bytecode);
    check_resize_source(bytecode);
    check_native_resize_bridge(bytecode);
    check_native_frame_source(bytecode);
#ifdef PYWEL_ALMANAC_HOST_REPLAY
    check_owned_host();
    std::cout << "Verified owned host creation, SDK resize failure, and concurrent teardown with CPU doubles\n";
#endif
    std::cout << "Verified Almanac D3D12 resources, command recording, atlas updates, per-buffer geometry, composed frame submission, retirement, and native SDK forwarding with CPU doubles\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
