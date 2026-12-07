#include "native_frame_resources.hpp"

#include <limits>

namespace pywel::menu {
namespace {

constexpr std::uint32_t dxgi_present_do_not_wait = 0x8;
constexpr auto max_fence = std::numeric_limits<std::uint64_t>::max() - 1;

}  // namespace

NativeAlmanacFrameResources::NativeAlmanacFrameResources(
    std::uint64_t game_window, AlmanacFrameBackend& backend) noexcept
    : owner_(game_window), backend_(backend)
{
}

bool NativeAlmanacFrameResources::accept_creation(
    const NativeAlmanacFrameCreation& creation, std::uint32_t buffer_count) noexcept
{
    if (state_ != State::empty || buffer_count == 0 || buffer_count > buffer_fences_.size()
        || !owner_.accept_creation(creation)) {
        return false;
    }
    queue_ = creation.queue_argument;
    chain_ = creation.returned_chain4;
    bind(buffer_count);
    return true;
}

void NativeAlmanacFrameResources::bind(std::uint32_t buffer_count) noexcept
{
    buffer_count_ = buffer_count;
    buffer_fences_.fill(0);
    last_fence_ = 0;
    unfenced_ = false;
    state_ = State::bound;
}

bool NativeAlmanacFrameResources::prepare() noexcept
{
    if (state_ != State::bound) {
        return false;
    }
    resources_live_ = backend_.prepare(queue_, chain_, buffer_count_);
    state_ = resources_live_ ? State::ready : State::stopped;
    return resources_live_;
}

bool NativeAlmanacFrameResources::ready() const noexcept
{
    return state_ == State::ready;
}

AlmanacFrameResult NativeAlmanacFrameResources::draw(
    const NativeAlmanacPresent& present, std::uint32_t buffer_index) noexcept
{
    if (state_ != State::ready || buffer_index >= buffer_count_
        || (present.flags & dxgi_present_do_not_wait) != 0 || !owner_.matches_present(present)) {
        return AlmanacFrameResult::skipped;
    }

    const auto completed = backend_.completion();
    if (completed.device_lost) {
        backend_.release();
        resources_live_ = false;
        state_ = State::stopped;
        return AlmanacFrameResult::skipped;
    }
    if (completed.value > last_fence_ || completed.value < buffer_fences_[buffer_index]
        || last_fence_ == max_fence) {
        return AlmanacFrameResult::skipped;
    }
    const auto recording = backend_.record(buffer_index);
    if (recording == AlmanacRecordResult::deferred) {
        return AlmanacFrameResult::skipped;
    }
    if (recording != AlmanacRecordResult::recorded) {
        state_ = State::stopped;
        return AlmanacFrameResult::skipped;
    }

    backend_.execute(buffer_index);
    if (!backend_.signal(last_fence_ + 1)) {
        unfenced_ = true;
        state_ = State::stopped;
        return AlmanacFrameResult::submitted_without_fence;
    }

    buffer_fences_[buffer_index] = ++last_fence_;
    return AlmanacFrameResult::submitted;
}

bool NativeAlmanacFrameResources::begin_resize(const NativeAlmanacResizeBegin& resize) noexcept
{
    if (state_ == State::empty || state_ == State::retiring || state_ == State::resizing
        || !owner_.begin_resize(resize)) {
        return false;
    }
    state_ = State::resizing;
    return true;
}

bool NativeAlmanacFrameResources::observe_resize_call(const NativeAlmanacResizeDispatch& resize) noexcept
{
    return owner_.observe_resize_call(resize, state_ == State::resize_retired);
}

bool NativeAlmanacFrameResources::accept_resize(const NativeAlmanacResizeEnd& resize,
                                                std::uint32_t buffer_count) noexcept
{
    if (state_ != State::resize_retired || buffer_count == 0 || buffer_count > buffer_fences_.size()
        || !owner_.accept_resize(resize)) {
        return false;
    }
    bind(buffer_count);
    return true;
}

bool NativeAlmanacFrameResources::begin_teardown(const NativeAlmanacTeardown& teardown) noexcept
{
    if (!owner_.accept_teardown(teardown)) {
        return false;
    }
    state_ = State::retiring;
    return true;
}

bool NativeAlmanacFrameResources::wait_for_resize(std::uint32_t milliseconds) noexcept
{
    if (milliseconds > AlmanacFrameBackend::max_wait_milliseconds
        || (state_ != State::resizing && state_ != State::resize_retired)) {
        return false;
    }
    if (state_ == State::resize_retired || try_release_retired()) {
        return true;
    }
    // try_release_retired also queues a recovery marker for an unfenced draw.
    if (unfenced_) {
        return false;
    }
    if (resources_live_ && milliseconds != 0) {
        backend_.wait_for_completion(last_fence_, milliseconds);
    }
    // Never trust an event wake or the backend's wait result as completion.
    return try_release_retired();
}

bool NativeAlmanacFrameResources::try_release_retired() noexcept
{
    if (state_ != State::retiring && state_ != State::resizing) {
        return false;
    }
    if (resources_live_) {
        const auto completed = backend_.completion();
        if (!completed.device_lost) {
            if (unfenced_) {
                // Fence the earlier execution on the same queue before dropping references.
                if (backend_.signal(last_fence_ + 1)) {
                    ++last_fence_;
                    unfenced_ = false;
                }
                return false;
            }
            if (completed.value != last_fence_) {
                return false;
            }
        }
        backend_.release();
        resources_live_ = false;
    }
    state_ = state_ == State::resizing ? State::resize_retired : State::empty;
    return true;
}

}  // namespace pywel::menu
