#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>

#include "native_almanac.hpp"

#include "almanac_font_atlas.hpp"
#include "almanac_imgui_frame.hpp"
#include "d3d12_almanac_com.hpp"

#include <new>

namespace pywel::menu {
namespace {

d3d12::ComOwner<ID3D12CommandQueue> retain_queue(ID3D12CommandQueue& queue) noexcept
{
    queue.lpVtbl->AddRef(&queue);
    return d3d12::ComOwner<ID3D12CommandQueue>{&queue};
}

}  // namespace

struct NativeAlmanac::Renderer {
    Renderer(ID3D12CommandQueue& direct_queue, void* module, AlmanacInput& input) noexcept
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

NativeAlmanac::NativeAlmanac(std::uint64_t window) noexcept
    : backend_(record, this), frames_(window, backend_), input_(window)
{
}

NativeAlmanac::~NativeAlmanac() = default;

AlmanacInput& NativeAlmanac::input() noexcept
{
    return input_;
}

bool NativeAlmanac::accept_creation(const NativeAlmanacFrameCreation& creation, std::uint32_t buffer_count) noexcept
{
    return frames_.accept_creation(creation, buffer_count);
}

bool NativeAlmanac::prepare(void* profile_module, const AlmanacGeometryBytecode& bytecode) noexcept
{
    if (!profile_module || retiring_ || renderer_ || !frames_.prepare()) {
        return false;
    }
    const auto context = backend_.prepared_context();
    if (!context) {
        return false;
    }
    std::unique_ptr<Renderer> next{new (std::nothrow) Renderer(*context->queue, profile_module, input_)};
    if (!next || !next->geometry.prepare(*context->device, context->dxgi_format, context->buffer_count, bytecode)
        || !next->frame.initialize()) {
        return false;
    }
    renderer_ = std::move(next);
    drawing_ = true;
    input_.set_renderer_ready(true);
    return true;
}

bool NativeAlmanac::maintain() noexcept
{
    if (!drawing_) {
        return false;
    }
    drawing_ = renderer_->atlas.maintain();
    input_.set_renderer_ready(drawing_);
    return drawing_;
}

AlmanacFrameResult NativeAlmanac::draw(const NativeAlmanacPresent& present, std::uint32_t buffer_index) noexcept
{
    if (!drawing_ || !input_.visible()) {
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
    return AlmanacImGuiFrame::draw(&menu.renderer_->frame, target);
}

bool NativeAlmanac::begin_teardown(const NativeAlmanacTeardown& teardown) noexcept
{
    if (!frames_.begin_teardown(teardown)) {
        return false;
    }
    drawing_ = false;
    input_.set_renderer_ready(false);
    retiring_ = true;
    return true;
}

bool NativeAlmanac::try_release_retired() noexcept
{
    if (!retiring_ || (renderer_ && !renderer_->atlas.try_shutdown()) || !frames_.try_release_retired()) {
        return false;
    }
    renderer_.reset();
    retiring_ = false;
    return true;
}

}  // namespace pywel::menu
