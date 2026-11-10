#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <imgui.h>

#include "almanac_imgui_frame.hpp"

#include <iostream>
#include <stdexcept>

namespace {

using namespace pywel::menu;

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct CpuDrawSink {
    ImGuiContext* context = nullptr;
    unsigned frames = 0;
    unsigned texture_requests = 0;
    bool valid = true;
    bool upload_finished = false;
    bool simulate_update = false;
    bool accept = true;

    static bool observe(void* pointer, std::span<ImTextureData* const> textures) noexcept
    {
        auto& sink = *static_cast<CpuDrawSink*>(pointer);
        sink.valid &= ImGui::GetCurrentContext() == sink.context;
        for (auto* texture : textures) {
            if (sink.simulate_update && texture->Status == ImTextureStatus_OK) {
                texture->SetStatus(ImTextureStatus_WantUpdates);
            }
            switch (texture->Status) {
            case ImTextureStatus_WantCreate:
                sink.valid &= texture->Width > 0 && texture->Height > 0 && texture->GetPixels();
                ++sink.texture_requests;
                if (sink.upload_finished) {
                    texture->SetTexID(1);
                    texture->SetStatus(ImTextureStatus_OK);
                }
                break;
            case ImTextureStatus_WantUpdates:
                sink.valid &= texture->GetTexID() != ImTextureID_Invalid;
                ++sink.texture_requests;
                if (sink.upload_finished) {
                    texture->SetStatus(ImTextureStatus_OK);
                }
                break;
            default:
                break;
            }
        }
        return sink.valid;
    }

    static bool consume(void* pointer, const AlmanacD3D12Target& target, ImDrawData& draw) noexcept
    {
        auto& sink = *static_cast<CpuDrawSink*>(pointer);
        ++sink.frames;
        const auto& io = ImGui::GetIO();
        sink.valid &= ImGui::GetCurrentContext() == sink.context && draw.Valid && !draw.Textures
            && draw.DisplaySize.x == static_cast<float>(target.width)
            && draw.DisplaySize.y == static_cast<float>(target.height)
            && io.DeltaTime > 0.0f && io.DeltaTime <= 0.1f && !io.IniFilename && !io.LogFilename
            && draw.CmdListsCount > 0 && draw.TotalVtxCount > 0 && draw.TotalIdxCount > 0;
        for (const auto* list : draw.CmdLists) {
            for (const auto& cmd : list->CmdBuffer) {
                if (cmd.ElemCount != 0) {
                    sink.valid &= cmd.GetTexID() != ImTextureID_Invalid;
                }
            }
        }
        return sink.accept && sink.valid;
    }
};

void check_imgui_frame()
{
    auto* unrelated = ImGui::CreateContext();
    struct DestroyContext {
        ImGuiContext* context;
        ~DestroyContext() { ImGui::DestroyContext(context); }
    } destroy{unrelated};

    using Result = AlmanacRecordResult;
    CpuDrawSink sink;
    {
        AlmanacImGuiFrame frame{GetModuleHandleW(nullptr), CpuDrawSink::observe, CpuDrawSink::consume, &sink};
        auto* commands = reinterpret_cast<ID3D12GraphicsCommandList*>(0x1000);
        AlmanacD3D12Target target{commands, 0, 1920, 1080, 28};
        require(AlmanacImGuiFrame::draw(nullptr, target) == Result::failed
                && AlmanacImGuiFrame::draw(&frame, target) == Result::failed,
                "uninitialized frame reached the renderer");
        require(frame.initialize() && !frame.initialize() && frame.context() != unrelated,
                "private ImGui context was not created exactly once");
        require(ImGui::GetCurrentContext() == unrelated, "setup replaced the caller context");
        sink.context = frame.context();
        ImGui::SetCurrentContext(sink.context);
        const auto& platform = ImGui::GetPlatformIO();
        const bool atlas_dimensions_match = platform.Renderer_TextureMaxWidth == AlmanacD3D12FontUpload::max_dimension
            && platform.Renderer_TextureMaxHeight == AlmanacD3D12FontUpload::max_dimension;
        ImGui::SetCurrentContext(unrelated);
        require(atlas_dimensions_match, "atlas dimensions did not match the uploader");
        require(AlmanacImGuiFrame::draw(&frame, target) == Result::deferred && sink.valid
                && sink.frames == 0 && sink.texture_requests > 0, "pending font texture reached the draw sink");
        require(ImGui::GetCurrentContext() == unrelated, "deferred draw replaced the caller context");
        sink.upload_finished = true;
        require(AlmanacImGuiFrame::draw(&frame, target) == Result::recorded && sink.valid && sink.frames == 1,
                "completed font upload did not allow drawing");
        require(ImGui::GetCurrentContext() == unrelated, "successful draw replaced the caller context");

        sink.simulate_update = true;
        sink.upload_finished = false;
        require(AlmanacImGuiFrame::draw(&frame, target) == Result::deferred && sink.frames == 1,
                "pending update reached the sink with its existing texture ID");
        sink.simulate_update = false;
        sink.upload_finished = true;
        target.width = 960;
        target.height = 540;
        require(AlmanacImGuiFrame::draw(&frame, target) == Result::recorded && sink.valid && sink.frames == 2,
                "completed update did not resume drawing at the new size");
        sink.accept = false;
        require(AlmanacImGuiFrame::draw(&frame, target) == Result::failed && sink.frames == 3,
                "renderer refusal was lost");
        require(ImGui::GetCurrentContext() == unrelated, "failed draw replaced the caller context");
        target.width = 0;
        require(AlmanacImGuiFrame::draw(&frame, target) == Result::failed && sink.frames == 3,
                "empty target was rendered");
    }
    require(ImGui::GetCurrentContext() == unrelated, "closing the Almanac destroyed another context");
}

}  // namespace

int main()
try {
    check_imgui_frame();
    std::cout << "Verified standalone Almanac texture deferral, draw lists, sizing and context isolation\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
