#include "native_frame.hpp"

namespace pywel::menu {
namespace {

constexpr std::uint32_t create_for_window = 0x40f62fc;
constexpr std::uint32_t create_wrapper = 0x40f5fb0;
constexpr std::uint32_t chain4_query_return = 0x40f6378;
constexpr std::uint32_t present_call = 0x40f6b0b;
constexpr std::uint32_t teardown_entry = 0x40f6780;
constexpr std::uint32_t resize_request_call = 0x3bd52f2;
constexpr std::uint32_t resize_entry = 0x40f5ad0;
constexpr std::uint32_t resize_dxgi_call = 0x40f5bb0;
constexpr std::uint32_t resize_dxgi_return = 0x40f5bb3;
constexpr std::uint32_t resize_wrapper_return = 0x40f5d2f;
constexpr std::uint32_t direct_queue_type = 0;
constexpr std::uint32_t dxgi_present_test = 0x1;

constexpr std::size_t wrapper_window = 0x8;
constexpr std::size_t wrapper_queue_owner = 0x38;
constexpr std::size_t wrapper_graphics_owner = 0x40;
constexpr std::size_t wrapper_chain = 0xa8;
constexpr std::size_t owner_queue = 0x3e8;
constexpr std::size_t owner_factory = 0x950;
constexpr std::size_t manager_graphics_owner = 0x578;
constexpr std::size_t owner_wrappers = 0x338;

using native_bytes::present;
using native_bytes::value_at;

bool matches_queue(const NativeAlmanacFrameCopy& frame, std::uint64_t queue) noexcept
{
    return present(frame.queue_owner, owner_queue + sizeof(queue))
        && value_at<std::uint64_t>(frame.chain.wrapper.bytes, wrapper_queue_owner) == frame.queue_owner.address
        && value_at<std::uint64_t>(frame.queue_owner.bytes, owner_queue) == queue;
}

}  // namespace

NativeAlmanacFrameOwner::NativeAlmanacFrameOwner(std::uint64_t game_window) noexcept
    : game_window_(game_window)
{
}

bool NativeAlmanacFrameOwner::accept_creation(const NativeAlmanacFrameCreation& creation) noexcept
{
    const auto& frame = creation.frame;
    const auto& wrapper = frame.chain.wrapper;
    using Source = NativeAlmanacFrameCreation::Source;
    const bool direct = creation.source == Source::direct_dxgi && creation.create_call_rva == create_for_window
        && creation.query_return_rva == chain4_query_return && creation.query_result >= 0
        && creation.returned_chain1 && creation.query_receiver == creation.returned_chain1;
    const bool wrapper_result = creation.source == Source::game_wrapper && creation.create_call_rva == create_wrapper
        && !creation.query_return_rva && !creation.query_receiver && !creation.returned_chain1;
    if (active_ || frame.chain.generation <= last_generation_ || (!direct && !wrapper_result)
        || creation.create_result < 0 || game_window_ == 0 || creation.window_argument != game_window_
        || creation.factory_receiver == 0 || creation.returned_chain4 == 0
        || creation.queue_argument == 0 || creation.queue_type != direct_queue_type
        || creation.queue_device_identity == 0 || creation.queue_device_identity != creation.chain_device_identity
        || !present(wrapper, wrapper_chain + sizeof(creation.returned_chain4))
        || !present(creation.graphics_owner, owner_factory + sizeof(creation.factory_receiver))) {
        return false;
    }

    if (value_at<std::uint64_t>(wrapper.bytes, wrapper_window) != game_window_
        || value_at<std::uint64_t>(wrapper.bytes, wrapper_graphics_owner) != creation.graphics_owner.address
        || value_at<std::uint64_t>(creation.graphics_owner.bytes, owner_factory) != creation.factory_receiver
        || value_at<std::uint64_t>(wrapper.bytes, wrapper_chain) != creation.returned_chain4
        || !matches_queue(frame, creation.queue_argument)) {
        return false;
    }

    active_ = Binding{wrapper.address, creation.returned_chain4, frame.queue_owner.address,
                      creation.graphics_owner.address, creation.queue_argument};
    last_generation_ = frame.chain.generation;
    return true;
}

bool NativeAlmanacFrameOwner::matches_chain(const NativeAlmanacSwapChainCopy& copy) const noexcept
{
    return active_ && copy.generation == last_generation_
        && present(copy.wrapper, wrapper_chain + sizeof(active_->chain))
        && copy.wrapper.address == active_->wrapper
        && value_at<std::uint64_t>(copy.wrapper.bytes, wrapper_window) == game_window_
        && value_at<std::uint64_t>(copy.wrapper.bytes, wrapper_chain) == active_->chain;
}

bool NativeAlmanacFrameOwner::matches_present(const NativeAlmanacPresent& call) const noexcept
{
    return !resizing_ && call.call_rva == present_call && (call.flags & dxgi_present_test) == 0
        && matches_chain(call.frame.chain) && call.receiver == active_->chain
        && value_at<std::uint64_t>(call.frame.chain.wrapper.bytes, wrapper_graphics_owner) == active_->graphics_owner
        && call.frame.queue_owner.address == active_->queue_owner && matches_queue(call.frame, active_->queue);
}

bool NativeAlmanacFrameOwner::matches_resize_request(const NativeAlmanacResizeRequest& request) const noexcept
{
    const auto& frame = request.frame;
    if (resizing_ || request.call_rva != resize_request_call || request.operation != 1
        || !matches_chain(frame.chain) || request.receiver != active_->wrapper
        || value_at<std::uint64_t>(frame.chain.wrapper.bytes, wrapper_graphics_owner) != active_->graphics_owner
        || frame.queue_owner.address != active_->queue_owner || !matches_queue(frame, active_->queue)
        || !present(request.manager, manager_graphics_owner + sizeof(std::uint64_t))
        || !present(request.graphics_owner, owner_wrappers + sizeof(std::uint64_t))
        || !present(request.wrappers, sizeof(std::uint64_t))
        || request.graphics_owner.address != active_->graphics_owner) {
        return false;
    }
    return value_at<std::uint64_t>(request.manager.bytes, manager_graphics_owner) == active_->graphics_owner
        && value_at<std::uint64_t>(request.graphics_owner.bytes, owner_wrappers) == request.wrappers.address
        && value_at<std::uint64_t>(request.wrappers.bytes, 0) == active_->wrapper;
}

bool NativeAlmanacFrameOwner::begin_resize(const NativeAlmanacResizeBegin& resize) noexcept
{
    const auto& frame = resize.frame;
    if (resize.entry_rva != resize_entry || resize.operation != 1 || resize.sequence <= resize_sequence_
        || !matches_chain(frame.chain) || frame.queue_owner.address != active_->queue_owner
        || !matches_queue(frame, active_->queue)) {
        return false;
    }
    resize_sequence_ = resize.sequence;
    resize_call_seen_ = false;
    resize_call_safe_ = false;
    resizing_ = true;
    return true;
}

bool NativeAlmanacFrameOwner::observe_resize_call(const NativeAlmanacResizeDispatch& resize,
                                                  bool old_resources_released) noexcept
{
    if (!resizing_ || resize_call_seen_ || resize.sequence != resize_sequence_
        || resize.call_rva != resize_dxgi_call || resize.receiver != active_->chain) {
        return false;
    }
    resize_call_seen_ = true;
    resize_call_safe_ = old_resources_released;
    return resize_call_safe_;
}

bool NativeAlmanacFrameOwner::accept_resize(const NativeAlmanacResizeEnd& resize) noexcept
{
    const auto& frame = resize.frame;
    const auto& wrapper = frame.chain.wrapper;
    if (!resizing_ || !resize_call_safe_ || resize.sequence != resize_sequence_
        || resize.dxgi_return_rva != resize_dxgi_return || resize.wrapper_return_rva != resize_wrapper_return
        || resize.receiver != active_->chain) {
        return false;
    }
    // A failed native attempt cannot be promoted by a later duplicate result.
    resize_call_safe_ = false;
    if (resize.dxgi_result < 0 || frame.chain.generation <= last_generation_
        || !present(wrapper, wrapper_chain + sizeof(active_->chain)) || wrapper.address != active_->wrapper
        || value_at<std::uint64_t>(wrapper.bytes, wrapper_window) != game_window_
        || value_at<std::uint64_t>(wrapper.bytes, wrapper_graphics_owner) != active_->graphics_owner
        || value_at<std::uint64_t>(wrapper.bytes, wrapper_chain) != active_->chain
        || frame.queue_owner.address != active_->queue_owner || !matches_queue(frame, active_->queue)) {
        return false;
    }
    last_generation_ = frame.chain.generation;
    resizing_ = false;
    return true;
}

bool NativeAlmanacFrameOwner::accept_teardown(const NativeAlmanacTeardown& teardown) noexcept
{
    if (teardown.entry_rva != teardown_entry || !matches_chain(teardown.chain)) {
        return false;
    }
    active_.reset();
    resizing_ = false;
    return true;
}

}  // namespace pywel::menu
