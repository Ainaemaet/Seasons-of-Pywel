#pragma once

#include "d3d12_almanac_backend.hpp"

#include <span>

struct ImDrawData;
struct ImTextureData;
struct ImGuiContext;

namespace pywel::menu {

class AlmanacWindowInput;

// Observe requests and publish completed textures. Never wait for or submit
// GPU work from this callback. Copy any pending data needed after the call.
using AlmanacTextureRequests = bool (*)(void*, std::span<ImTextureData* const>) noexcept;

// Record synchronously with ready texture IDs. The request list is detached.
using AlmanacDrawDataSink = bool (*)(void*, const AlmanacD3D12Target&, ImDrawData&) noexcept;

class AlmanacImGuiFrame {
public:
    AlmanacImGuiFrame(void* profile_module, AlmanacTextureRequests textures,
                       AlmanacDrawDataSink sink, void* sink_context, AlmanacWindowInput* input = nullptr) noexcept;
    ~AlmanacImGuiFrame();

    bool initialize() noexcept;
    ImGuiContext* context() const noexcept;
    static AlmanacRecordResult draw(void* instance, const AlmanacD3D12Target& target) noexcept;

private:
    struct View;

    AlmanacRecordResult render(const AlmanacD3D12Target& target) noexcept;

    void* profile_module_;
    AlmanacTextureRequests textures_;
    AlmanacDrawDataSink sink_;
    void* sink_context_;
    AlmanacWindowInput* input_;
    std::unique_ptr<View> view_;
};

}  // namespace pywel::menu
