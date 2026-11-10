#pragma once

#include "d3d12_almanac_backend.hpp"

struct ImDrawData;
struct ImGuiContext;

namespace pywel::menu {

// The renderer handles texture requests and consumes draw data during this call.
using AlmanacDrawDataSink = bool (*)(void*, const AlmanacD3D12Target&, ImDrawData&) noexcept;

class AlmanacImGuiFrame {
public:
    AlmanacImGuiFrame(void* profile_module, AlmanacDrawDataSink sink, void* sink_context) noexcept;
    ~AlmanacImGuiFrame();

    bool initialize() noexcept;
    ImGuiContext* context() const noexcept;
    static bool draw(void* instance, const AlmanacD3D12Target& target) noexcept;

private:
    struct View;

    bool render(const AlmanacD3D12Target& target) noexcept;

    void* profile_module_;
    AlmanacDrawDataSink sink_;
    void* sink_context_;
    std::unique_ptr<View> view_;
};

}  // namespace pywel::menu
