#include "almanac_native_bridge_windows.hpp"

namespace pywel::menu {
namespace {

struct WrapperCall {
    void* wrapper;
    std::uint8_t operation;
    AlmanacNativeResize original;
    AlmanacResizeRefresh refresh;
    AlmanacResizePending pending;
    void* context;

    static bool invoke(void* context) noexcept
    {
        auto& call = *static_cast<WrapperCall*>(context);
        return call.original(call.wrapper, call.operation);
    }
    static std::optional<AlmanacResizeCompletion> observe(void* context) noexcept
    {
        auto& call = *static_cast<WrapperCall*>(context);
        return call.refresh(call.context);
    }
    static void waiting(void* context, std::uint64_t retries) noexcept
    {
        auto& call = *static_cast<WrapperCall*>(context);
        if (call.pending) {
            call.pending(call.context, retries);
        }
    }
};

struct BufferCall {
    AlmanacNativeResizeBuffers original;

    static std::int32_t invoke(void* context, const AlmanacResizeArguments& args) noexcept
    {
        auto& call = *static_cast<BufferCall*>(context);
        return call.original(reinterpret_cast<IDXGISwapChain4*>(args.receiver),
            args.buffer_count, args.width, args.height, static_cast<DXGI_FORMAT>(args.format), args.flags);
    }
};

struct TeardownCall {
    void* wrapper;
    AlmanacNativeTeardown original;
    AlmanacResizePending pending;
    void* context;

    static void invoke(void* context) noexcept
    {
        auto& call = *static_cast<TeardownCall*>(context);
        call.original(call.wrapper);
    }
    static void waiting(void* context, std::uint64_t retries) noexcept
    {
        auto& call = *static_cast<TeardownCall*>(context);
        if (call.pending) {
            call.pending(call.context, retries);
        }
    }
};

static_assert(sizeof(void*) == sizeof(std::uint64_t));
static_assert(sizeof(HRESULT) == sizeof(std::int32_t));
static_assert(sizeof(UINT) == sizeof(std::uint32_t));

}  // namespace

AlmanacResizeOutcome AlmanacNativeBridge::resize_owned(
    const NativeAlmanacResizeBegin& begin, void* wrapper, std::uint8_t operation,
    AlmanacNativeResize original, AlmanacResizeRefresh refresh, void* context,
    void* profile_module, const AlmanacGeometryBytecode& bytecode,
    AlmanacResizePending pending) noexcept
{
    if (!original || !refresh || reinterpret_cast<std::uint64_t>(wrapper) != begin.frame.chain.wrapper.address
        || operation != begin.operation) {
        return {};
    }
    WrapperCall call{wrapper, operation, original, refresh, pending, context};
    return source_.run_owned(begin, WrapperCall::invoke, WrapperCall::observe, &call,
        profile_module, bytecode, WrapperCall::waiting);
}

std::optional<HRESULT> AlmanacNativeBridge::resize_buffers(
    const NativeAlmanacResizeDispatch& dispatch, IDXGISwapChain4* receiver,
    UINT count, UINT width, UINT height, DXGI_FORMAT format, UINT flags,
    AlmanacNativeResizeBuffers original) noexcept
{
    const AlmanacResizeArguments args{reinterpret_cast<std::uint64_t>(receiver),
        count, width, height, static_cast<std::uint32_t>(format), flags};
    BufferCall call{original};
    const auto result = source_.resize_buffers(dispatch, args,
        original ? BufferCall::invoke : nullptr, &call);
    return result ? std::optional<HRESULT>{*result} : std::nullopt;
}

bool AlmanacNativeBridge::teardown_owned(
    const NativeAlmanacTeardown& teardown, void* wrapper, AlmanacNativeTeardown original,
    void* context, AlmanacResizePending pending) noexcept
{
    if (!original || reinterpret_cast<std::uint64_t>(wrapper) != teardown.chain.wrapper.address) {
        return false;
    }
    TeardownCall call{wrapper, original, pending, context};
    return source_.run_teardown(teardown, TeardownCall::invoke, &call, TeardownCall::waiting);
}

}  // namespace pywel::menu
