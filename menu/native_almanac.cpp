#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>

#include "native_almanac.hpp"

#ifdef PYWEL_ALMANAC_DIRECT2D
#include "almanac_book_windows.hpp"
#else
#include "almanac_font_atlas.hpp"
#include "almanac_imgui_frame.hpp"
#include "d3d12_almanac_com.hpp"
#endif

#include <new>

namespace pywel::menu {
#ifdef PYWEL_ALMANAC_DIRECT2D
struct NativeAlmanac::Renderer {
    Renderer(void* module, AlmanacWindowInput& input) noexcept
        : book(module, input)
    {}
    AlmanacBook book;
};
#else
namespace {

d3d12::ComOwner<ID3D12CommandQueue> retain_queue(ID3D12CommandQueue& queue) noexcept
{
    queue.lpVtbl->AddRef(&queue);
    return d3d12::ComOwner<ID3D12CommandQueue>{&queue};
}

}  // namespace

struct NativeAlmanac::Renderer {
    Renderer(ID3D12CommandQueue& direct_queue, void* module, AlmanacWindowInput& input) noexcept
        : queue(retain_queue(direct_queue)), atlas(*queue),
          geometry(lookup, this), frame(module, observe, draw_data, this, &input)
    {
    }

    static std::optional<AlmanacFontBinding> lookup(void* context, std::uint64_t texture_id) noexcept
    {
        return static_cast<Renderer*>(context)->atlas.binding(texture_id);
    }

    static bool observe(void* context, std::span<ImTextureData* const> textures) noexcept
    {
        return static_cast<Renderer*>(context)->atlas.observe(textures);
    }

    static bool draw_data(void* context, const AlmanacD3D12Target& target, ImDrawData& data) noexcept
    {
        return static_cast<Renderer*>(context)->geometry.record(target, data);
    }

    d3d12::ComOwner<ID3D12CommandQueue> queue;
    AlmanacFontAtlas atlas;
    AlmanacD3D12Geometry geometry;
    AlmanacImGuiFrame frame;
};
#endif

NativeAlmanac::NativeAlmanac(std::uint64_t window, AlmanacNativeInterface unwrap) noexcept
    : backend_(record, this, unwrap), frames_(window, backend_), input_(window)
{
}

NativeAlmanac::~NativeAlmanac() = default;

AlmanacWindowInput& NativeAlmanac::input() noexcept
{
    return input_;
}

#ifdef PYWEL_ALMANAC_DIRECT2D
void NativeAlmanac::set_color_space(std::uint32_t space) noexcept
{
    color_space_.store(space, std::memory_order_release);
}
#endif

bool NativeAlmanac::accept_creation(const NativeAlmanacFrameCreation& creation, std::uint32_t buffer_count) noexcept
{
    const std::lock_guard lock{render_mutex_};
    return frames_.accept_creation(creation, buffer_count);
}

bool NativeAlmanac::prepare(void* profile_module, const AlmanacGeometryBytecode& bytecode) noexcept
{
    const std::lock_guard lock{render_mutex_};
    if (!profile_module || retirement_ != Retirement::none || !frames_.prepare()) {
        return false;
    }
    const auto context = backend_.prepared_context();
    if (!context) {
        return false;
    }
#ifdef PYWEL_ALMANAC_DIRECT2D
    if (!renderer_) {
        renderer_.reset(new (std::nothrow) Renderer(profile_module, input_));
    }
    if (!renderer_ || !renderer_->book.prepare(*context, bytecode)) {
        return false;
    }
#else
    if (renderer_) {
        if (context->queue != renderer_->queue.get()
            || !renderer_->geometry.prepare(*context->device, context->dxgi_format, context->buffer_count, bytecode)) {
            return false;
        }
    } else {
        std::unique_ptr<Renderer> next{new (std::nothrow) Renderer(*context->queue, profile_module, input_)};
        if (!next || !next->geometry.prepare(*context->device, context->dxgi_format, context->buffer_count, bytecode)
            || !next->frame.initialize()) {
            return false;
        }
        renderer_ = std::move(next);
    }
#endif
    drawing_ = true;
    input_.set_renderer_ready(true);
    return true;
}

bool NativeAlmanac::maintain() noexcept
{
    const std::lock_guard lock{render_mutex_};
    if (!drawing_) {
        return false;
    }
#ifndef PYWEL_ALMANAC_DIRECT2D
    drawing_ = renderer_->atlas.maintain();
#endif
    input_.set_renderer_ready(drawing_);
    return drawing_;
}

AlmanacFrameResult NativeAlmanac::draw(const NativeAlmanacPresent& present, std::uint32_t buffer_index) noexcept
{
    // The overlay must not stall game Present behind maintenance or another callback.
    const std::unique_lock lock{render_mutex_, std::try_to_lock};
    if (!lock.owns_lock() || !drawing_ || !input_.visible()) {
        return AlmanacFrameResult::skipped;
    }
    const auto result = frames_.draw(present, buffer_index);
    drawing_ = frames_.ready();
    input_.set_renderer_ready(drawing_);
    return result;
}

AlmanacRecordResult NativeAlmanac::record(void* context, const AlmanacD3D12Target& target) noexcept
{
    auto& menu = *static_cast<NativeAlmanac*>(context);
#ifdef PYWEL_ALMANAC_DIRECT2D
    return menu.renderer_->book.draw(target, menu.color_space_.load(std::memory_order_acquire));
#else
    return AlmanacImGuiFrame::draw(&menu.renderer_->frame, target);
#endif
}

bool NativeAlmanac::begin_resize(const NativeAlmanacResizeBegin& resize) noexcept
{
    const std::lock_guard lock{render_mutex_};
    if (!frames_.begin_resize(resize)) {
        return false;
    }
    drawing_ = false;
    input_.set_renderer_ready(false);
    retirement_ = Retirement::resize;
    return true;
}

bool NativeAlmanac::wait_for_resize(std::uint32_t milliseconds) noexcept
{
    const std::lock_guard lock{render_mutex_};
    if (retirement_ != Retirement::resize || !frames_.wait_for_resize(milliseconds)) {
        return false;
    }
    if (renderer_) {
#ifdef PYWEL_ALMANAC_DIRECT2D
        renderer_->book.release();
#else
        renderer_->geometry.release();
#endif
    }
    retirement_ = Retirement::none;
    return true;
}

bool NativeAlmanac::observe_resize_call(const NativeAlmanacResizeDispatch& resize) noexcept
{
    const std::lock_guard lock{render_mutex_};
    return frames_.observe_resize_call(resize);
}

bool NativeAlmanac::accept_resize(const NativeAlmanacResizeEnd& resize, std::uint32_t buffer_count) noexcept
{
    const std::lock_guard lock{render_mutex_};
    return frames_.accept_resize(resize, buffer_count);
}

bool NativeAlmanac::begin_teardown(const NativeAlmanacTeardown& teardown) noexcept
{
    const std::lock_guard lock{render_mutex_};
    if (!frames_.begin_teardown(teardown)) {
        return false;
    }
    drawing_ = false;
    input_.set_renderer_ready(false);
    retirement_ = Retirement::teardown;
    return true;
}

bool NativeAlmanac::try_release_retired() noexcept
{
    const std::lock_guard lock{render_mutex_};
    if (retirement_ == Retirement::none
#ifndef PYWEL_ALMANAC_DIRECT2D
        || (retirement_ == Retirement::teardown && renderer_ && !renderer_->atlas.try_shutdown())
#endif
        || !frames_.try_release_retired()) {
        return false;
    }
    if (retirement_ == Retirement::teardown) {
        renderer_.reset();
    } else if (renderer_) {
#ifdef PYWEL_ALMANAC_DIRECT2D
        renderer_->book.release();
#else
        renderer_->geometry.release();
#endif
    }
    retirement_ = Retirement::none;
    return true;
}

}  // namespace pywel::menu
