#define CINTERFACE
#include "almanac_host_windows.hpp"

#include "almanac_window_sink.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <intrin.h>
#include <memory>
#include <new>

namespace pywel::menu {
namespace {

constexpr std::uint32_t factory_return = 0x40f62ff;
constexpr std::uint32_t query_return = 0x40f6378;
constexpr std::uint32_t resize_return = 0x40f5bb3;
constexpr std::uint32_t resize_call = 0x40f5bb0;
constexpr std::uint32_t resize_entry = 0x40f5ad0;
constexpr std::uint32_t teardown_entry = 0x40f6780;
constexpr std::size_t wrapper_extent = 0xb0;
constexpr std::size_t queue_owner_extent = 0x3f0;
using native_bytes::value_at;

struct Owner;
struct Host {
    HMODULE module;
    std::uintptr_t image;
    AlmanacGeometryBytecode shaders;
    std::atomic<std::shared_ptr<Owner>> active{};
    std::atomic_flag creating{};
};
// A published hook can outlive a DLL detach callback. Native teardown
// retires an active renderer; process exit reclaims the host allocation.
Host* host = nullptr;

std::uint32_t call_return(const void* address) noexcept
{
    const auto value = reinterpret_cast<std::uintptr_t>(address);
    if (!host || value < host->image || value - host->image > UINT32_MAX) {
        return 0;
    }
    return static_cast<std::uint32_t>(value - host->image);
}

std::size_t read_current(void*, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    SIZE_T copied = 0;
    return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                                        bytes.data(), bytes.size(), &copied) ? copied : 0;
}

template<class T>
T read_member(std::uint64_t object, std::size_t offset) noexcept
{
    std::array<std::uint8_t, sizeof(T)> bytes{};
    if (!object || object > UINT64_MAX - offset || read_current(nullptr, object + offset, bytes) != bytes.size()) {
        return {};
    }
    return value_at<T>(bytes, 0);
}

bool qualified_window(HWND window) noexcept
{
    DWORD process = 0;
    return window && GetWindowThreadProcessId(window, &process)
        && process == GetCurrentProcessId() && GetAncestor(window, GA_ROOT) == window;
}

struct FrameCopy {
    std::array<std::uint8_t, wrapper_extent> wrapper{};
    std::array<std::uint8_t, queue_owner_extent> queue{};
    std::uint64_t queue_owner = 0;

    bool refresh(std::uint64_t address) noexcept
    {
        if (read_current(nullptr, address, wrapper) != wrapper.size()) {
            return false;
        }
        queue_owner = value_at<std::uint64_t>(wrapper, 0x38);
        return read_current(nullptr, queue_owner, queue) == queue.size();
    }

    NativeAlmanacFrameCopy view(std::uint64_t address, std::uint64_t generation) const noexcept
    {
        return {{generation, {address, wrapper}}, {queue_owner, queue}};
    }
};

struct Owner {
    Owner(std::uint64_t address, HWND hwnd, IDXGIFactory2* factory_receiver)
        : wrapper(address), window(hwnd), factory(factory_receiver),
          menu(std::make_shared<NativeAlmanac>(reinterpret_cast<std::uint64_t>(hwnd))),
          frames(*menu, window, read_current, nullptr), resize_source(*menu), resize_bridge(resize_source)
    {}

    const std::uint64_t wrapper;
    const HWND window;
    IDXGIFactory2* const factory;
    std::shared_ptr<NativeAlmanac> menu;
    AlmanacFrameSource frames;
    AlmanacResizeSource resize_source;
    AlmanacNativeBridge resize_bridge;
    // Reentrant game calls can retire an owner after its buffers have drained.
    std::recursive_mutex lifetime;
    FrameCopy binding;
    IDXGISwapChain4* chain = nullptr;
    std::atomic<std::uint64_t> generation{1};
    std::uint64_t sequence = 0;
    bool retired = false;
    std::unique_ptr<AlmanacWindowSource> input;
};

enum class WrapperCall { create, present, resize };
struct ScopedCall {
    static thread_local ScopedCall* current;
    ScopedCall(Owner& instance, WrapperCall route) noexcept
        : owner(instance), kind(route), previous(current) { current = this; }
    ~ScopedCall() { current = previous; }
    Owner& owner;
    WrapperCall kind;
    ScopedCall* previous;
    IUnknown* queried_chain = nullptr;
};
thread_local ScopedCall* ScopedCall::current = nullptr;

std::shared_ptr<Owner> current_owner(void* wrapper) noexcept
{
    if (almanac_native_hook_state() != AlmanacNativeHookState::installed) {
        return {};
    }
    auto owner = host->active.load();
    return owner && owner->wrapper == reinterpret_cast<std::uint64_t>(wrapper) ? owner : nullptr;
}

bool retire(Owner& owner) noexcept
{
    if (owner.retired) {
        return true;
    }
    const auto frame = owner.binding.view(owner.wrapper, owner.generation.load());
    if (!owner.menu->begin_teardown({frame.chain, teardown_entry})) {
        return false;
    }
    while (!owner.menu->try_release_retired()) {
        Sleep(1);
    }
    owner.retired = true;
    owner.input.reset();
    auto published = host->active.load();
    if (published.get() == &owner) {
        host->active.compare_exchange_strong(published, {});
    }
    return true;
}

void attach_input(Owner& owner) noexcept
{
    DWORD process = 0;
    if (owner.input || owner.retired
        || GetWindowThreadProcessId(owner.window, &process) != GetCurrentThreadId()
        || process != GetCurrentProcessId()) {
        return;
    }
    try {
        auto sink = std::make_shared<AlmanacWindowInputSink>(
            owner.window, std::shared_ptr<AlmanacWindowInput>(owner.menu, &owner.menu->input()),
            native_almanac_window_focus_api());
        owner.input = AlmanacWindowSource::attach(owner.window, std::move(sink), native_almanac_window_api());
    } catch (...) {
        // A later callback on the HWND thread can retry.
    }
}

HRESULT STDMETHODCALLTYPE sdk_factory(IDXGIFactory2* factory, IUnknown* queue, HWND window,
    const DXGI_SWAP_CHAIN_DESC1* desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen,
    IDXGIOutput* restrict_output, IDXGISwapChain1** output);
HRESULT STDMETHODCALLTYPE sdk_query(IUnknown* receiver, REFIID iid, void** output);
HRESULT STDMETHODCALLTYPE sdk_present(IDXGISwapChain4* receiver, UINT interval, UINT flags);
HRESULT STDMETHODCALLTYPE sdk_resize(IDXGISwapChain4* receiver, UINT count, UINT width, UINT height,
                                      DXGI_FORMAT format, UINT flags);

constexpr AlmanacDxgiEntries sdk_callbacks{sdk_factory, sdk_query, sdk_present, sdk_resize};

bool admit_chain(void* context, const NativeAlmanacFrameCreation& creation) noexcept
{
    auto& owner = *static_cast<Owner*>(context);
    auto* chain = reinterpret_cast<IDXGISwapChain4*>(creation.returned_chain4);
    if (!install_almanac_dxgi_hook(AlmanacDxgiMethod::present, chain, sdk_callbacks)
        || !install_almanac_dxgi_hook(AlmanacDxgiMethod::resize_buffers, chain, sdk_callbacks)) {
        return false;
    }
    std::ranges::copy(creation.frame.chain.wrapper.bytes, owner.binding.wrapper.begin());
    std::ranges::copy(creation.frame.queue_owner.bytes, owner.binding.queue.begin());
    owner.binding.queue_owner = creation.frame.queue_owner.address;
    owner.chain = chain;
    return true;
}

bool WINAPI native_create(void* wrapper)
{
    const auto original = almanac_native_originals().create;
    if (almanac_native_hook_state() != AlmanacNativeHookState::installed) {
        return original(wrapper);
    }
    if (auto owner = current_owner(wrapper)) {
        const std::lock_guard lock{owner->lifetime};
        if (!retire(*owner)) {
            return false;
        }
    }
    if (host->creating.test_and_set()) {
        return original(wrapper);
    }
    struct ClearCreation {
        ~ClearCreation() { host->creating.clear(); }
    } clear;
    if (host->active.load()) {
        return original(wrapper);
    }
    const auto address = reinterpret_cast<std::uint64_t>(wrapper);
    const auto window = read_member<HWND>(address, 0x08);
    const auto graphics = read_member<std::uint64_t>(address, 0x40);
    const auto factory = read_member<IDXGIFactory2*>(graphics, 0x950);
    if (!qualified_window(window) || !install_almanac_dxgi_hook(AlmanacDxgiMethod::create_for_hwnd, factory, sdk_callbacks)) {
        return original(wrapper);
    }
    std::shared_ptr<Owner> owner;
    try {
        owner = std::make_shared<Owner>(address, window, factory);
    } catch (...) {
        return original(wrapper);
    }
    const ScopedCall scope{*owner, WrapperCall::create};
    const auto result = owner->frames.create_owned(wrapper, owner->generation.load(), original, host->module,
                                                   host->shaders, admit_chain, owner.get());
    if (result.bound) {
        if (result.renderer_ready) {
            attach_input(*owner);
        }
        host->active.store(owner);
    }
    return result.native_result;
}

void WINAPI native_present(void* wrapper, const void* fence)
{
    const auto original = almanac_native_originals().present;
    auto owner = current_owner(wrapper);
    if (!owner) {
        return original(wrapper, fence);
    }
    {
        const ScopedCall scope{*owner, WrapperCall::present};
        original(wrapper, fence);
    }
    const std::unique_lock lock{owner->lifetime, std::try_to_lock};
    if (lock.owns_lock() && !owner->retired && owner->menu->input().renderer_ready()) {
        attach_input(*owner);
        owner->menu->maintain();
    }
}

struct ResizeAttempt {
    Owner& owner;
    FrameCopy copy;
    std::uint64_t next;
};

std::optional<AlmanacResizeCompletion> refresh_resize(void* context) noexcept
{
    auto& attempt = *static_cast<ResizeAttempt*>(context);
    auto& owner = attempt.owner;
    DXGI_SWAP_CHAIN_DESC1 description{};
    if (owner.retired || !attempt.copy.refresh(owner.wrapper)
        || value_at<IDXGISwapChain4*>(attempt.copy.wrapper, 0xa8) != owner.chain
        || FAILED(owner.chain->lpVtbl->GetDesc1(owner.chain, &description))) {
        return std::nullopt;
    }
    return AlmanacResizeCompletion{attempt.copy.view(owner.wrapper, attempt.next), description.BufferCount};
}

bool WINAPI native_resize(void* wrapper, std::uint8_t operation)
{
    const auto original = almanac_native_originals().resize;
    auto owner = current_owner(wrapper);
    // Other modes skip ResizeBuffers and only reacquire the existing buffers.
    if (!owner || operation != 1) {
        return original(wrapper, operation);
    }
    const std::unique_lock lock{owner->lifetime};
    if (owner->retired) {
        return original(wrapper, operation);
    }
    const auto generation = owner->generation.load();
    if (generation == UINT64_MAX || (ScopedCall::current && ScopedCall::current->kind == WrapperCall::resize)) {
        return retire(*owner) && original(wrapper, operation);
    }
    ResizeAttempt attempt{*owner, {}, generation + 1};
    const auto current = owner->binding.view(owner->wrapper, generation);
    const NativeAlmanacResizeBegin begin{current, resize_entry, operation, ++owner->sequence};
    const ScopedCall scope{*owner, WrapperCall::resize};
    const auto result = owner->resize_bridge.resize_owned(begin, wrapper, operation, original, refresh_resize,
                                                           &attempt, host->module, host->shaders);
    if (result.replacement_accepted) {
        owner->binding = attempt.copy;
        owner->generation.store(attempt.next);
    }
    if (!result.renderer_resumed && !retire(*owner)) {
        return result.original_called && result.original_result;
    }
    return result.original_called ? result.original_result : original(wrapper, operation);
}

void WINAPI native_teardown(void* wrapper)
{
    const auto original = almanac_native_originals().teardown;
    if (auto owner = current_owner(wrapper)) {
        const std::lock_guard lock{owner->lifetime};
        if (!retire(*owner)) {
            return;
        }
    }
    original(wrapper);
}

HRESULT STDMETHODCALLTYPE sdk_factory(IDXGIFactory2* factory, IUnknown* queue, HWND window,
    const DXGI_SWAP_CHAIN_DESC1* desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen,
    IDXGIOutput* restrict_output, IDXGISwapChain1** output)
{
    const auto rva = call_return(_ReturnAddress());
    const auto original = almanac_dxgi_originals().create_for_hwnd;
    auto* scope = ScopedCall::current;
    if (!scope || scope->kind != WrapperCall::create || rva != factory_return
        || factory != scope->owner.factory || window != scope->owner.window) {
        return original(factory, queue, window, desc, fullscreen, restrict_output, output);
    }
    const auto result = scope->owner.frames.create_for_hwnd(rva, factory, queue, window, desc,
                                                            fullscreen, restrict_output, output, original);
    if (SUCCEEDED(result) && output && *output
        && install_almanac_dxgi_hook(AlmanacDxgiMethod::query, *output, sdk_callbacks)) {
        scope->queried_chain = reinterpret_cast<IUnknown*>(*output);
    }
    return result;
}

HRESULT STDMETHODCALLTYPE sdk_query(IUnknown* receiver, REFIID iid, void** output)
{
    const auto rva = call_return(_ReturnAddress());
    const auto original = almanac_dxgi_originals().query;
    const auto* scope = ScopedCall::current;
    if (scope && scope->kind == WrapperCall::create && rva == query_return && receiver == scope->queried_chain) {
        return scope->owner.frames.query_chain(rva, receiver, iid, output, original);
    }
    return original(receiver, iid, output);
}

HRESULT STDMETHODCALLTYPE sdk_present(IDXGISwapChain4* receiver, UINT interval, UINT flags)
{
    const auto rva = call_return(_ReturnAddress());
    const auto original = almanac_dxgi_originals().present;
    const auto* scope = ScopedCall::current;
    if (scope && scope->kind == WrapperCall::present && receiver == scope->owner.chain) {
        return scope->owner.frames.present(rva, reinterpret_cast<void*>(scope->owner.wrapper),
                                           scope->owner.generation.load(), receiver, interval, flags, original);
    }
    return original(receiver, interval, flags);
}

HRESULT STDMETHODCALLTYPE sdk_resize(IDXGISwapChain4* receiver, UINT count, UINT width, UINT height,
                                      DXGI_FORMAT format, UINT flags)
{
    const auto rva = call_return(_ReturnAddress());
    const auto original = almanac_dxgi_originals().resize_buffers;
    const auto* scope = ScopedCall::current;
    if (scope && scope->kind == WrapperCall::resize && rva == resize_return && receiver == scope->owner.chain) {
        const auto result = scope->owner.resize_bridge.resize_buffers(
            {resize_call, reinterpret_cast<std::uint64_t>(receiver), scope->owner.sequence},
            receiver, count, width, height, format, flags, original);
        return result.value_or(E_FAIL);
    }
    if (auto owner = host->active.load(); owner && owner->chain == receiver) {
        const std::lock_guard lock{owner->lifetime};
        if (!retire(*owner)) {
            return E_FAIL;
        }
    }
    return original(receiver, count, width, height, format, flags);
}

std::span<const std::byte> shader(HMODULE plugin, WORD id) noexcept
{
    const auto resource = FindResourceW(plugin, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    const auto length = resource ? SizeofResource(plugin, resource) : 0;
    const auto handle = length >= 32 && length <= 64 * 1024 ? LoadResource(plugin, resource) : nullptr;
    const auto* data = handle ? static_cast<const std::byte*>(LockResource(handle)) : nullptr;
    return data ? std::span{data, static_cast<std::size_t>(length)} : std::span<const std::byte>{};
}

}  // namespace

AlmanacNativeHookState start_native_almanac(HMODULE plugin) noexcept
{
    if (!plugin || host) {
        return almanac_native_hook_state();
    }
    const AlmanacGeometryBytecode code{shader(plugin, 301), shader(plugin, 302), shader(plugin, 303)};
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (!base || code.root_signature.empty() || code.vertex_shader.empty() || code.pixel_shader.empty()) {
        return AlmanacNativeHookState::refused;
    }
    host = new (std::nothrow) Host{plugin, base, code};
    if (!host) {
        return AlmanacNativeHookState::refused;
    }
    const auto state = install_almanac_native_hooks(plugin, {native_create, native_present, native_resize, native_teardown});
    if (state == AlmanacNativeHookState::refused) {
        delete host;
        host = nullptr;
    }
    return state;
}

}  // namespace pywel::menu
