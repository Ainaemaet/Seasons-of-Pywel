#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "almanac_imgui_frame.hpp"
#include "almanac_window_input.hpp"

#include "field_almanac_view.hpp"

#include <chrono>
#include <new>

namespace pywel::menu {
namespace {

using FrameClock = std::chrono::steady_clock;

class ScopedImGuiContext {
public:
    explicit ScopedImGuiContext(ImGuiContext* context) noexcept : previous_(ImGui::GetCurrentContext())
    {
        ImGui::SetCurrentContext(context);
    }

    ~ScopedImGuiContext() { ImGui::SetCurrentContext(previous_); }

private:
    ImGuiContext* previous_;
};

}  // namespace

struct AlmanacImGuiFrame::View {
    ~View()
    {
        if (context) {
            ImGui::DestroyContext(context);
        }
    }

    FieldAlmanacView almanac;
    ImGuiContext* context = nullptr;
    FrameClock::time_point last_frame{};
};

AlmanacImGuiFrame::AlmanacImGuiFrame(void* profile_module, AlmanacTextureRequests textures,
                                     AlmanacDrawDataSink sink, void* sink_context, AlmanacWindowInput* input) noexcept
    : profile_module_(profile_module), textures_(textures), sink_(sink), sink_context_(sink_context), input_(input)
{
}

AlmanacImGuiFrame::~AlmanacImGuiFrame() = default;

bool AlmanacImGuiFrame::initialize() noexcept
{
    if (view_ || !profile_module_ || !textures_ || !sink_) {
        return false;
    }
    std::unique_ptr<View> view{new (std::nothrow) View};
    if (!view) {
        return false;
    }

    const ScopedImGuiContext restore{ImGui::GetCurrentContext()};
    view->context = ImGui::CreateContext();
    if (!view->context) {
        return false;
    }
    ImGui::SetCurrentContext(view->context);
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigNavCursorVisibleAlways = true;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    auto& platform = ImGui::GetPlatformIO();
    platform.Renderer_TextureMaxWidth = AlmanacD3D12FontUpload::max_dimension;
    platform.Renderer_TextureMaxHeight = AlmanacD3D12FontUpload::max_dimension;
    ImGui::StyleColorsDark();
    auto& colors = ImGui::GetStyle().Colors;
    colors[ImGuiCol_WindowBg] = ImVec4(0.125f, 0.149f, 0.141f, 1.0f);
    colors[ImGuiCol_Border] = ImVec4(0.384f, 0.400f, 0.345f, 1.0f);
    colors[ImGuiCol_Text] = ImVec4(0.949f, 0.929f, 0.878f, 1.0f);
    view_ = std::move(view);
    return true;
}

ImGuiContext* AlmanacImGuiFrame::context() const noexcept
{
    return view_ ? view_->context : nullptr;
}

AlmanacRecordResult AlmanacImGuiFrame::draw(void* instance, const AlmanacD3D12Target& target) noexcept
{
    return instance ? static_cast<AlmanacImGuiFrame*>(instance)->render(target) : AlmanacRecordResult::failed;
}

AlmanacRecordResult AlmanacImGuiFrame::render(const AlmanacD3D12Target& target) noexcept
{
    if (!view_ || !target.commands || target.width == 0 || target.height == 0) {
        return AlmanacRecordResult::failed;
    }

    const ScopedImGuiContext restore{view_->context};
    auto& io = ImGui::GetIO();
    const auto now = FrameClock::now();
    const float elapsed = std::chrono::duration<float>(now - view_->last_frame).count();
    io.DeltaTime = view_->last_frame == FrameClock::time_point{}
        ? 1.0f / 60.0f : std::clamp(elapsed, 1.0f / 1000.0f, 0.1f);
    view_->last_frame = now;
    io.DisplaySize = ImVec2(static_cast<float>(target.width), static_cast<float>(target.height));

    const bool focus_menu = input_ && input_->apply(io);
    ImGui::NewFrame();
    if (focus_menu) {
        ImGui::SetNextWindowFocus();
    }
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(io.DisplaySize.x * 0.94f, 900.0f),
                                   std::min(io.DisplaySize.y * 0.94f, 760.0f)));
    constexpr auto flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings
        | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove;
    const bool contents_visible = ImGui::Begin("Field Almanac##PywelNative", nullptr, flags);
    try {
        if (contents_visible) {
            view_->almanac.draw(static_cast<HMODULE>(profile_module_));
        }
    } catch (...) {
        ImGui::End();
        ImGui::EndFrame();
        return AlmanacRecordResult::failed;
    }
    ImGui::End();
    ImGui::Render();
    auto* data = ImGui::GetDrawData();
    if (!data || !data->Valid) {
        return AlmanacRecordResult::failed;
    }
    auto* requests = data->Textures;
    if (requests && !textures_(sink_context_, {requests->Data, static_cast<std::size_t>(requests->Size)})) {
        return AlmanacRecordResult::failed;
    }
    if (data->TotalIdxCount == 0) {
        return AlmanacRecordResult::deferred;
    }
    for (const auto* list : data->CmdLists) {
        for (const auto& cmd : list->CmdBuffer) {
            if (cmd.ElemCount == 0 || cmd.UserCallback) {
                continue;
            }
            const auto* texture = cmd.TexRef._TexData;
            if (texture && texture->Status != ImTextureStatus_OK) {
                return AlmanacRecordResult::deferred;
            }
            if (cmd.TexRef.GetTexID() == ImTextureID_Invalid) {
                return AlmanacRecordResult::failed;
            }
        }
    }

    // ImGui's DX12 sample renderer uses this pointer to issue blocking updates.
    data->Textures = nullptr;
    const bool recorded = sink_(sink_context_, target, *data);
    data->Textures = requests;
    return recorded ? AlmanacRecordResult::recorded : AlmanacRecordResult::failed;
}

}  // namespace pywel::menu
