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
    unsigned texture_creations = 0;
    bool valid = true;
    bool accept = true;

    static bool consume(void* pointer, const AlmanacD3D12Target& target, ImDrawData& draw) noexcept
    {
        auto& sink = *static_cast<CpuDrawSink*>(pointer);
        ++sink.frames;
        const auto& io = ImGui::GetIO();
        sink.valid &= ImGui::GetCurrentContext() == sink.context && draw.Valid
            && draw.DisplaySize.x == static_cast<float>(target.width)
            && draw.DisplaySize.y == static_cast<float>(target.height)
            && io.DeltaTime > 0.0f && io.DeltaTime <= 0.1f && !io.IniFilename && !io.LogFilename
            && draw.CmdListsCount > 0 && draw.TotalVtxCount > 0 && draw.TotalIdxCount > 0;

        if (draw.Textures) {
            for (auto* texture : *draw.Textures) {
                switch (texture->Status) {
                case ImTextureStatus_WantCreate:
                    sink.valid &= texture->Width > 0 && texture->Height > 0 && texture->GetPixels();
                    ++sink.texture_creations;
                    texture->SetTexID(static_cast<ImTextureID>(sink.texture_creations));
                    texture->SetStatus(ImTextureStatus_OK);
                    break;
                case ImTextureStatus_WantUpdates:
                    sink.valid &= texture->GetTexID() != ImTextureID_Invalid && !texture->Updates.empty();
                    texture->SetStatus(ImTextureStatus_OK);
                    break;
                case ImTextureStatus_WantDestroy:
                    texture->SetTexID(ImTextureID_Invalid);
                    texture->SetStatus(ImTextureStatus_Destroyed);
                    break;
                default:
                    break;
                }
            }
        }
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

    CpuDrawSink sink;
    {
        AlmanacImGuiFrame frame{GetModuleHandleW(nullptr), CpuDrawSink::consume, &sink};
        auto* commands = reinterpret_cast<ID3D12GraphicsCommandList*>(0x1000);
        AlmanacD3D12Target target{commands, 0, 1920, 1080, 28};
        require(!AlmanacImGuiFrame::draw(nullptr, target) && !AlmanacImGuiFrame::draw(&frame, target),
                "uninitialized frame reached the renderer");
        require(frame.initialize() && !frame.initialize() && frame.context() != unrelated,
                "private ImGui context was not created exactly once");
        require(ImGui::GetCurrentContext() == unrelated, "setup replaced the caller context");
        sink.context = frame.context();
        require(AlmanacImGuiFrame::draw(&frame, target) && sink.valid && sink.frames == 1 && sink.texture_creations > 0,
                "first CPU frame did not generate geometry and a font texture");
        require(ImGui::GetCurrentContext() == unrelated, "successful draw replaced the caller context");
        target.width = 960;
        target.height = 540;
        require(AlmanacImGuiFrame::draw(&frame, target) && sink.valid && sink.frames == 2,
                "viewport resize did not update the frame data");
        sink.accept = false;
        require(!AlmanacImGuiFrame::draw(&frame, target) && sink.frames == 3, "renderer refusal was lost");
        require(ImGui::GetCurrentContext() == unrelated, "failed draw replaced the caller context");
        target.width = 0;
        require(!AlmanacImGuiFrame::draw(&frame, target) && sink.frames == 3, "empty target was rendered");
    }
    require(ImGui::GetCurrentContext() == unrelated, "closing the Almanac destroyed another context");
}

}  // namespace

int main()
try {
    check_imgui_frame();
    std::cout << "Verified standalone Almanac draw lists, font texture requests, resizing and context isolation\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
