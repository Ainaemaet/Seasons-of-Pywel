#pragma once

#include "native_frame.hpp"

#include <array>

namespace pywel::menu {

struct AlmanacFrameCompletion {
    std::uint64_t value;
    bool device_lost;
};

enum class AlmanacFrameWait { completed, pending, failed, device_lost };

enum class AlmanacRecordResult { deferred, recorded, failed };

enum class AlmanacFrameResult { skipped, submitted, submitted_without_fence };

// Each preparation starts a private fence at zero on the bound direct queue.
// A failed preparation releases its partial resources. A deferred or failed
// recording submits nothing. Device loss is reported only after confirmation.
class AlmanacFrameBackend {
public:
    static constexpr std::uint32_t max_wait_milliseconds = 1000;
    virtual ~AlmanacFrameBackend() = default;
    virtual bool prepare(std::uint64_t queue, std::uint64_t chain, std::uint32_t buffer_count) noexcept = 0;
    virtual AlmanacFrameCompletion completion() noexcept = 0;
    // Bounded maintenance only, never Present. A wake/result does not replace
    // an independent completion query before releasing resources.
    virtual AlmanacFrameWait wait_for_completion(std::uint64_t value,
                                                 std::uint32_t milliseconds) noexcept = 0;
    virtual AlmanacRecordResult record(std::uint32_t buffer_index) noexcept = 0;
    virtual void execute(std::uint32_t buffer_index) noexcept = 0;
    virtual bool signal(std::uint64_t value) noexcept = 0;
    virtual void release() noexcept = 0;
};

// Callbacks are serialized by the owner. Schedule prepare outside Present.
// Retire and release before the game replaces the back buffers.
class NativeAlmanacFrameResources {
public:
    NativeAlmanacFrameResources(std::uint64_t game_window, AlmanacFrameBackend& backend) noexcept;
    NativeAlmanacFrameResources(const NativeAlmanacFrameResources&) = delete;
    NativeAlmanacFrameResources& operator=(const NativeAlmanacFrameResources&) = delete;

    bool accept_creation(const NativeAlmanacFrameCreation& creation, std::uint32_t buffer_count) noexcept;
    bool prepare() noexcept;
    bool ready() const noexcept;
    AlmanacFrameResult draw(const NativeAlmanacPresent& present, std::uint32_t buffer_index) noexcept;
    bool begin_resize(const NativeAlmanacResizeBegin& resize) noexcept;
    // Record the actual call even if retirement was too late for this attempt.
    bool observe_resize_call(const NativeAlmanacResizeDispatch& resize) noexcept;
    // Accept a new buffer generation only after the old references were
    // released before the game call and the exact DXGI result succeeded.
    bool accept_resize(const NativeAlmanacResizeEnd& resize, std::uint32_t buffer_count) noexcept;
    bool begin_teardown(const NativeAlmanacTeardown& teardown) noexcept;
    bool try_release_retired() noexcept;
    // After begin_resize, wait once on our last successfully queued fence.
    // False retains resources; the native resize must not be forwarded yet.
    bool wait_for_resize(std::uint32_t milliseconds) noexcept;

private:
    enum class State { empty, bound, ready, stopped, retiring, resizing, resize_retired };
    static constexpr std::size_t max_buffers = 16;  // DXGI_MAX_SWAP_CHAIN_BUFFERS

    void bind(std::uint32_t buffer_count) noexcept;

    NativeAlmanacFrameOwner owner_;
    AlmanacFrameBackend& backend_;
    State state_ = State::empty;
    std::uint64_t queue_ = 0;
    std::uint64_t chain_ = 0;
    std::uint32_t buffer_count_ = 0;
    std::array<std::uint64_t, max_buffers> buffer_fences_{};
    std::uint64_t last_fence_ = 0;
    bool resources_live_ = false;
    bool unfenced_ = false;
};

}  // namespace pywel::menu
