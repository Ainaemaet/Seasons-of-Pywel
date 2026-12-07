#pragma once

#include "native_bytes.hpp"

#include <optional>

namespace pywel::menu {

struct NativeAlmanacSwapChainCopy {
    // Assigned at creation and retained until teardown by the event source.
    std::uint64_t generation;
    CopiedNativeBytes wrapper;
};

struct NativeAlmanacFrameCopy {
    NativeAlmanacSwapChainCopy chain;
    CopiedNativeBytes queue_owner;
};

struct NativeAlmanacFrameCreation {
    NativeAlmanacFrameCopy frame;
    CopiedNativeBytes graphics_owner;
    std::uint32_t create_call_rva;
    std::int32_t create_result;
    std::uint64_t factory_receiver;
    std::uint64_t window_argument;
    std::uint64_t queue_argument;
    std::uint64_t returned_chain1;
    std::uint32_t query_return_rva;
    std::int32_t query_result;
    std::uint64_t query_receiver;
    std::uint64_t returned_chain4;
    // The queue type and canonical IUnknown identities of both devices.
    std::uint32_t queue_type;
    std::uint64_t queue_device_identity;
    std::uint64_t chain_device_identity;
    enum class Source { direct_dxgi, game_wrapper };
    Source source = Source::direct_dxgi;
};

struct NativeAlmanacPresent {
    NativeAlmanacFrameCopy frame;
    std::uint32_t call_rva;
    std::uint64_t receiver;
    std::uint32_t flags;
};

struct NativeAlmanacTeardown {
    NativeAlmanacSwapChainCopy chain;
    std::uint32_t entry_rva;
};

// Copied owner path at the specific mode-one virtual dispatch. This identifies
// the pending receiver only; it does not prove worker exclusion or GPU retirement.
struct NativeAlmanacResizeRequest {
    NativeAlmanacFrameCopy frame;
    CopiedNativeBytes manager;
    CopiedNativeBytes graphics_owner;
    CopiedNativeBytes wrappers;
    std::uint32_t call_rva;
    std::uint64_t receiver;
    std::uint8_t operation;
};

struct NativeAlmanacResizeBegin {
    NativeAlmanacFrameCopy frame;
    std::uint32_t entry_rva;
    std::uint8_t operation;
    // Assigned by the serialized callback source for each resize attempt.
    std::uint64_t sequence;
};

struct NativeAlmanacResizeDispatch {
    std::uint32_t call_rva;
    std::uint64_t receiver;
    std::uint64_t sequence;
};

struct NativeAlmanacResizeEnd {
    NativeAlmanacFrameCopy frame;
    std::uint32_t dxgi_return_rva;
    std::uint32_t wrapper_return_rva;
    std::int32_t dxgi_result;
    std::uint64_t receiver;
    std::uint64_t sequence;
};

// Replay of the game's direct HWND creation and Present path. The caller
// supplies the game HWND and serialized copies from the protected native
// lifetimes. This stores identities only and never calls a native pointer.
class NativeAlmanacFrameOwner {
public:
    explicit NativeAlmanacFrameOwner(std::uint64_t game_window) noexcept;
    bool accept_creation(const NativeAlmanacFrameCreation& creation) noexcept;
    bool matches_present(const NativeAlmanacPresent& present) const noexcept;
    bool matches_resize_request(const NativeAlmanacResizeRequest& request) const noexcept;
    bool begin_resize(const NativeAlmanacResizeBegin& resize) noexcept;
    bool observe_resize_call(const NativeAlmanacResizeDispatch& resize, bool old_resources_released) noexcept;
    bool accept_resize(const NativeAlmanacResizeEnd& resize) noexcept;
    bool accept_teardown(const NativeAlmanacTeardown& teardown) noexcept;

private:
    struct Binding {
        std::uint64_t wrapper;
        std::uint64_t chain;
        std::uint64_t queue_owner;
        std::uint64_t graphics_owner;
        std::uint64_t queue;
    };

    bool matches_chain(const NativeAlmanacSwapChainCopy& copy) const noexcept;

    std::uint64_t game_window_;
    std::uint64_t last_generation_ = 0;
    std::uint64_t resize_sequence_ = 0;
    bool resizing_ = false;
    bool resize_call_seen_ = false;
    bool resize_call_safe_ = false;
    std::optional<Binding> active_;
};

}  // namespace pywel::menu
