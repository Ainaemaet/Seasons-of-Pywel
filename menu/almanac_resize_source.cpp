#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "almanac_resize_source.hpp"

#include "native_bytes.hpp"

namespace pywel::menu {

struct AlmanacResizeSource::Active {
    AlmanacResizeSource* source;
    std::uint64_t receiver;
    std::uint64_t sequence;
    unsigned calls = 0;
    bool qualified = false;
    std::int32_t result = 0;
};

thread_local AlmanacResizeSource::Active* AlmanacResizeSource::active_ = nullptr;
thread_local AlmanacResizeSource* AlmanacResizeSource::entered_ = nullptr;

struct AlmanacResizeSource::Invocation {
    explicit Invocation(AlmanacResizeSource& source) noexcept { entered_ = &source; }
    ~Invocation() { active_ = nullptr; entered_ = nullptr; }
};

AlmanacResizeOutcome AlmanacResizeSource::run_owned(
    const NativeAlmanacResizeBegin& begin, AlmanacResizeWrapper original,
    AlmanacResizeRefresh refresh, void* context, void* profile_module,
    const AlmanacGeometryBytecode& bytecode, AlmanacResizePending pending) noexcept
{
    // A nested source must never overwrite the outer invocation's witness.
    if (entered_ || !original || !refresh || !profile_module) {
        return {};
    }
    const std::lock_guard lock{source_mutex_};
    const Invocation invocation{*this};
    if (!menu_.begin_resize(begin)) {
        return {};
    }
    const auto receiver = native_bytes::value_at<std::uint64_t>(begin.frame.chain.wrapper.bytes, 0xa8);
    std::uint64_t retries = 0;
    while (!menu_.wait_for_resize(10)) {
        if (pending) {
            pending(context, ++retries);
        }
        // A failed recovery signal need not have entered an event wait.
        // Avoid spinning; the native call stays held while references are live.
        Sleep(1);
    }

    Active call{this, receiver, begin.sequence};
    active_ = &call;
    const bool result = original(context);
    active_ = nullptr;
    AlmanacResizeOutcome outcome{true, result, false, std::nullopt};
    if (call.calls != 1 || !call.qualified) {
        return outcome;
    }
    outcome.dxgi_result = call.result;
    // A wrapper's bool return is not evidence that ResizeBuffers succeeded.
    // Pass the actual failing HRESULT through the owner as well, so a later
    // duplicate cannot promote this attempt into a successful replacement.
    const auto completed = refresh(context);
    if (!completed) {
        return outcome;
    }
    const NativeAlmanacResizeEnd end{completed->frame, 0x40f5bb3, 0x40f5d2f,
                                     call.result, receiver, begin.sequence};
    outcome.replacement_accepted = menu_.accept_resize(end, completed->buffer_count);
    outcome.renderer_resumed = outcome.replacement_accepted && menu_.prepare(profile_module, bytecode);
    return outcome;
}

bool AlmanacResizeSource::run_teardown(
    const NativeAlmanacTeardown& teardown, AlmanacTeardownWrapper original,
    void* context, AlmanacResizePending pending) noexcept
{
    if (entered_ || !original) {
        return false;
    }
    const std::lock_guard lock{source_mutex_};
    const Invocation invocation{*this};
    if (!menu_.begin_teardown(teardown)) {
        return false;
    }
    std::uint64_t retries = 0;
    while (!menu_.try_release_retired()) {
        if (pending) {
            pending(context, ++retries);
        }
        Sleep(1);
    }
    original(context);
    return true;
}

std::optional<std::int32_t> AlmanacResizeSource::resize_buffers(
    const NativeAlmanacResizeDispatch& dispatch, const AlmanacResizeArguments& arguments,
    AlmanacResizeBuffers original, void* context) noexcept
{
    // This method is entered only with an existing original DXGI bridge.
    if (!original) {
        if (active_ && active_->source == this) {
            active_->qualified = false;
            active_->calls = 2;
        }
        return std::nullopt;
    }
    auto* call = active_;
    const bool owned = call && call->source == this && dispatch.sequence == call->sequence
        && dispatch.call_rva == 0x40f5bb0 && dispatch.receiver == call->receiver
        && arguments.receiver == call->receiver;
    if (!owned) {
        return original(context, arguments);
    }
    call->calls = call->calls == 0 ? 1u : 2u;
    const bool qualified = call->calls == 1 && menu_.observe_resize_call(dispatch);
    const auto result = original(context, arguments);
    call->qualified = qualified;
    call->result = result;
    return result;
}

}  // namespace pywel::menu
