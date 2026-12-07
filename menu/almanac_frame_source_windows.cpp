#define CINTERFACE
#include "almanac_frame_source_windows.hpp"

#include <d3d12.h>

#include "d3d12_almanac_com.hpp"

namespace pywel::menu {
namespace {

constexpr std::uint32_t create_wrapper = 0x40f5fb0;
constexpr std::uint32_t factory_call = 0x40f62fc;
constexpr std::uint32_t factory_return = 0x40f62ff;
constexpr std::uint32_t query_return = 0x40f6378;
constexpr std::uint32_t present_call = 0x40f6b0b;
constexpr std::uint32_t present_return = 0x40f6b0e;

constexpr std::size_t window_offset = 0x8;
constexpr std::size_t queue_owner_offset = 0x38;
constexpr std::size_t graphics_owner_offset = 0x40;
constexpr std::size_t chain_offset = 0xa8;
constexpr std::size_t queue_offset = 0x3e8;
constexpr std::size_t factory_offset = 0x950;

using native_bytes::value_at;

struct FrameSnapshot {
    std::array<std::uint8_t, chain_offset + sizeof(std::uint64_t)> wrapper{};
    std::array<std::uint8_t, queue_offset + sizeof(std::uint64_t)> queue_owner{};
    NativeAlmanacFrameCopy frame{};

    bool copy(NativeRangeReader read, void* context, void* source, std::uint64_t generation, HWND window) noexcept
    {
        const auto address = reinterpret_cast<std::uint64_t>(source);
        if (!read || !source || !generation || !window || read(context, address, wrapper) != wrapper.size()
            || value_at<HWND>(wrapper, window_offset) != window) {
            return false;
        }
        const auto owner = value_at<std::uint64_t>(wrapper, queue_owner_offset);
        if (!owner || read(context, owner, queue_owner) != queue_owner.size()) {
            return false;
        }
        frame = {{generation, {address, wrapper}}, {owner, queue_owner}};
        return true;
    }
};

}  // namespace

struct AlmanacFrameSource::Creation {
    AlmanacFrameSource& source;
    void* wrapper;
    IDXGIFactory2* factory = nullptr;
    IUnknown* queue = nullptr;
    IDXGISwapChain1* chain1 = nullptr;
    d3d12::ComOwner<IDXGISwapChain4> chain4{};
    HRESULT create_result = E_FAIL;
    HRESULT query_result = E_FAIL;
    bool saw_factory = false;
    bool saw_query = false;
    bool invalid = false;
};

thread_local AlmanacFrameSource::Creation* AlmanacFrameSource::active_creation_ = nullptr;

AlmanacNativeCreationOutcome AlmanacFrameSource::create_owned(void* wrapper, std::uint64_t generation,
    AlmanacNativeCreate original, void* module, const AlmanacGeometryBytecode& bytecode,
    AlmanacAdmitNativeChain admit, void* context) noexcept
{
    if (!original) {
        return {};
    }
    Creation capture{*this, wrapper};
    auto* const outer = active_creation_;
    if (outer && outer->wrapper == wrapper) {
        outer->invalid = true;
    }
    active_creation_ = &capture;
    const bool native_result = original(wrapper);
    active_creation_ = outer;

    AlmanacNativeCreationOutcome outcome{native_result};
    if (!native_result || outer || capture.invalid || !capture.chain4 || !capture.queue) {
        return outcome;
    }

    FrameSnapshot snapshot;
    std::array<std::uint8_t, factory_offset + sizeof(std::uint64_t)> graphics_owner{};
    if (!snapshot.copy(read_, context_, wrapper, generation, window_)
        || value_at<IDXGISwapChain4*>(snapshot.wrapper, chain_offset) != capture.chain4.get()
        || value_at<IUnknown*>(snapshot.queue_owner, queue_offset) != capture.queue) {
        return outcome;
    }
    const auto owner = value_at<std::uint64_t>(snapshot.wrapper, graphics_owner_offset);
    if (!owner || read_(context_, owner, graphics_owner) != graphics_owner.size()
        || value_at<IDXGIFactory2*>(graphics_owner, factory_offset) != capture.factory) {
        return outcome;
    }

    const auto chain1 = reinterpret_cast<std::uint64_t>(capture.chain1);
    NativeAlmanacFrameCreation creation{snapshot.frame, {owner, graphics_owner}, factory_call,
        capture.create_result, reinterpret_cast<std::uint64_t>(capture.factory),
        reinterpret_cast<std::uint64_t>(window_), reinterpret_cast<std::uint64_t>(capture.queue), chain1,
        query_return, capture.query_result, chain1, reinterpret_cast<std::uint64_t>(capture.chain4.get()), 0, 0, 0};
    return bind(outcome, creation, module, bytecode, admit, context);
}

AlmanacNativeCreationOutcome AlmanacFrameSource::create_from_wrapper(void* wrapper, std::uint64_t generation,
    AlmanacNativeCreate original, void* module, const AlmanacGeometryBytecode& bytecode,
    AlmanacAdmitNativeChain admit, void* context) noexcept
{
    if (!original) {
        return {};
    }
    FrameSnapshot before, after;
    const bool observed_before = before.copy(read_, context_, wrapper, generation, window_);
    const auto original_owner = value_at<std::uint64_t>(before.wrapper, graphics_owner_offset);
    std::array<std::uint8_t, sizeof(std::uint64_t)> original_factory{};
    const bool observed_factory = original_owner && original_owner <= UINT64_MAX - factory_offset
        && read_(context_, original_owner + factory_offset, original_factory) == original_factory.size();
    const bool native_result = original(wrapper);
    AlmanacNativeCreationOutcome outcome{native_result};
    if (!native_result || !observed_before || !observed_factory || !after.copy(read_, context_, wrapper, generation, window_)) {
        outcome.binding_failure = "native window or owner snapshot unavailable";
        return outcome;
    }
    const auto owner = value_at<std::uint64_t>(after.wrapper, graphics_owner_offset);
    const auto queue = value_at<std::uint64_t>(after.queue_owner, queue_offset);
    const auto chain = value_at<std::uint64_t>(after.wrapper, chain_offset);
    std::array<std::uint8_t, factory_offset + sizeof(std::uint64_t)> graphics_owner{};
    if (!owner || owner != original_owner
        || after.frame.queue_owner.address != before.frame.queue_owner.address
        || !queue || queue != value_at<std::uint64_t>(before.queue_owner, queue_offset) || !chain
        || read_(context_, owner, graphics_owner) != graphics_owner.size()) {
        outcome.binding_failure = "published chain or queue ownership changed during creation";
        return outcome;
    }
    const auto factory = value_at<std::uint64_t>(graphics_owner, factory_offset);
    if (!factory || factory != value_at<std::uint64_t>(original_factory, 0)) {
        outcome.binding_failure = "graphics owner changed factory during creation";
        return outcome;
    }
    NativeAlmanacFrameCreation creation{after.frame, {owner, graphics_owner}, create_wrapper, S_OK,
        factory, reinterpret_cast<std::uint64_t>(window_), queue, 0, 0, 0, 0, chain, 0, 0, 0,
        NativeAlmanacFrameCreation::Source::game_wrapper};
    return bind(outcome, creation, module, bytecode, admit, context);
}

AlmanacNativeCreationOutcome AlmanacFrameSource::bind(AlmanacNativeCreationOutcome outcome,
    NativeAlmanacFrameCreation& creation, void* module, const AlmanacGeometryBytecode& bytecode,
    AlmanacAdmitNativeChain admit, void* context) noexcept
{
    auto* const argument = reinterpret_cast<IUnknown*>(creation.queue_argument);
    auto* const chain = reinterpret_cast<IDXGISwapChain4*>(creation.returned_chain4);
    const auto queue = d3d12::acquire_com<ID3D12CommandQueue>([&](void** output) {
        return argument->lpVtbl->QueryInterface(argument, IID_ID3D12CommandQueue, output);
    });
    DXGI_SWAP_CHAIN_DESC1 desc{};
    HWND hwnd = nullptr;
    if (!queue || static_cast<void*>(queue.get()) != static_cast<void*>(argument)) {
        outcome.binding_failure = "published queue did not retain its D3D12 interface";
        return outcome;
    }
    if (FAILED(chain->lpVtbl->GetHwnd(chain, &hwnd)) || hwnd != window_
        || FAILED(chain->lpVtbl->GetDesc1(chain, &desc))
        || desc.BufferCount == 0 || desc.BufferCount > DXGI_MAX_SWAP_CHAIN_BUFFERS) {
        outcome.binding_failure = "published chain window or buffer description did not match";
        return outcome;
    }

    D3D12_COMMAND_QUEUE_DESC queue_desc{};
    queue->lpVtbl->GetDesc(queue.get(), &queue_desc);
    if (queue_desc.Type != D3D12_COMMAND_LIST_TYPE_DIRECT) {
        outcome.binding_failure = "published queue was not a direct D3D12 queue";
        return outcome;
    }
    const auto queue_device = d3d12::device_of(queue.get());
    const auto chain_device = d3d12::device_of(chain);
    const auto common_device = d3d12::shared_device_identity(queue_device.get(), chain_device.get(), unwrap_);
    if (!common_device) {
        outcome.binding_failure = "queue and swap chain did not resolve to a common D3D12 device";
        return outcome;
    }
    creation.queue_type = static_cast<std::uint32_t>(queue_desc.Type);
    creation.queue_device_identity = reinterpret_cast<std::uint64_t>(common_device.get());
    creation.chain_device_identity = creation.queue_device_identity;
    if (admit && !admit(context, creation)) {
        outcome.binding_failure = "swap-chain Present or resize hook admission failed";
        return outcome;
    }
    outcome.bound = menu_.accept_creation(creation, desc.BufferCount);
    outcome.renderer_ready = outcome.bound && menu_.prepare(module, bytecode);
    if (!outcome.bound) {
        outcome.binding_failure = "copied frame ownership did not match the published chain";
    }
    return outcome;
}

HRESULT AlmanacFrameSource::create_for_hwnd(std::uint32_t return_rva, IDXGIFactory2* factory, IUnknown* queue,
    HWND window, const DXGI_SWAP_CHAIN_DESC1* desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen,
    IDXGIOutput* restrict_output, IDXGISwapChain1** output, AlmanacNativeCreateForHwnd original) noexcept
{
    if (!original) {
        return E_POINTER;
    }
    auto* const capture = active_creation_;
    const auto result = original(factory, queue, window, desc, fullscreen, restrict_output, output);
    if (return_rva != factory_return || !capture || &capture->source != this) {
        return result;
    }
    if (capture->saw_factory || !factory || !queue || window != window_ || !window_) {
        capture->invalid = true;
    } else if (SUCCEEDED(result) && output && *output) {
        capture->factory = factory;
        capture->queue = queue;
        capture->chain1 = *output;
        capture->create_result = result;
    }
    capture->saw_factory = true;
    return result;
}

HRESULT AlmanacFrameSource::query_chain(std::uint32_t return_rva, IUnknown* receiver, REFIID iid,
                                     void** output, AlmanacNativeChainQuery original) noexcept
{
    if (!original) {
        return E_POINTER;
    }
    auto* const capture = active_creation_;
    const auto result = original(receiver, iid, output);
    if (return_rva != query_return || !capture || &capture->source != this) {
        return result;
    }
    const auto expected_output = reinterpret_cast<std::uintptr_t>(capture->wrapper) + chain_offset;
    if (capture->saw_query || !capture->wrapper || !output || !capture->chain1 || receiver != reinterpret_cast<IUnknown*>(capture->chain1)
        || !IsEqualIID(iid, IID_IDXGISwapChain4) || reinterpret_cast<std::uintptr_t>(output) != expected_output) {
        capture->invalid = true;
    } else if (SUCCEEDED(result) && *output) {
        auto* chain = static_cast<IDXGISwapChain4*>(*output);
        chain->lpVtbl->AddRef(chain);
        capture->chain4.reset(chain);
        capture->query_result = result;
    }
    capture->saw_query = true;
    return result;
}

HRESULT AlmanacFrameSource::present(std::uint32_t return_rva, void* wrapper, std::uint64_t generation,
    IDXGISwapChain4* receiver, UINT interval, UINT flags, AlmanacNativePresentCall original,
    AlmanacFrameResult* frame) noexcept
{
    if (!original) {
        return E_POINTER;
    }
    if (return_rva == present_return && receiver && !(flags & (DXGI_PRESENT_TEST | DXGI_PRESENT_DO_NOT_WAIT))
        && menu_.input().visible()) {
        FrameSnapshot snapshot;
        if (snapshot.copy(read_, context_, wrapper, generation, window_)
            && value_at<IDXGISwapChain4*>(snapshot.wrapper, chain_offset) == receiver) {
            const auto result = menu_.draw({snapshot.frame, present_call, reinterpret_cast<std::uint64_t>(receiver), flags},
                                           receiver->lpVtbl->GetCurrentBackBufferIndex(receiver));
            if (frame) {
                *frame = result;
            }
        }
    }
    return original(receiver, interval, flags);
}

}  // namespace pywel::menu
