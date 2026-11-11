#pragma once

#include "native_almanac.hpp"

#include <mutex>
#include <optional>

namespace pywel::menu {

struct AlmanacResizeArguments {
    std::uint64_t receiver;
    std::uint32_t buffer_count, width, height, format, flags;
    bool operator==(const AlmanacResizeArguments&) const = default;
};

struct AlmanacResizeCompletion {
    NativeAlmanacFrameCopy frame;
    std::uint32_t buffer_count;
};

struct AlmanacResizeOutcome {
    bool original_called = false;
    bool original_result = false;
    bool renderer_resumed = false;
    std::optional<std::int32_t> dxgi_result;
};

// These are host bridges, not arbitrary native addresses. The host qualifies
// the pinned wrapper ABI and copies under the native caller's lifetime.
using AlmanacResizeWrapper = bool (*)(void*) noexcept;
using AlmanacResizeRefresh = std::optional<AlmanacResizeCompletion> (*)(void*) noexcept;
using AlmanacResizePending = void (*)(void*, std::uint64_t) noexcept;
using AlmanacResizeBuffers = std::int32_t (*)(void*, const AlmanacResizeArguments&) noexcept;

// One source per retained menu owner. A source lock spans the original wrapper
// call, its nested ResizeBuffers and the completed-wrapper refresh. The host
// must serialize teardown through the same source lifetime before attachment.
class AlmanacResizeSource {
public:
    explicit AlmanacResizeSource(NativeAlmanac& menu) noexcept : menu_(menu) {}
    AlmanacResizeSource(const AlmanacResizeSource&) = delete;
    AlmanacResizeSource& operator=(const AlmanacResizeSource&) = delete;

    // Owned mode-one calls only. A refused admission calls no original; the
    // host must resolve/refetch that lifetime rather than manufacture success.
    // Once admitted, a pending fence holds the original wrapper call. There is
    // no timeout path that drops live references or forwards an unsafe resize.
    AlmanacResizeOutcome run_owned(const NativeAlmanacResizeBegin& begin,
        AlmanacResizeWrapper original, AlmanacResizeRefresh refresh, void* context,
        void* profile_module, const AlmanacGeometryBytecode& bytecode,
        AlmanacResizePending pending = nullptr) noexcept;

    // Called by the host's exact DXGI bridge. Always forwards the actual call
    // and returns its exact HRESULT. A missing bridge returns no result. Only the same-thread owned invocation
    // contributes a completion witness to run_owned.
    std::optional<std::int32_t> resize_buffers(const NativeAlmanacResizeDispatch& dispatch,
        const AlmanacResizeArguments& arguments, AlmanacResizeBuffers original,
        void* context) noexcept;

private:
    struct Active;
    static thread_local Active* active_;

    NativeAlmanac& menu_;
    std::mutex source_mutex_;
};

}  // namespace pywel::menu
