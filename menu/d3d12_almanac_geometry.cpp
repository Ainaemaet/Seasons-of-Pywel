#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_5.h>

#include "d3d12_almanac_geometry.hpp"
#include "d3d12_almanac_com.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <new>

namespace pywel::menu {
namespace {

using d3d12::acquire_com;
using d3d12::ComOwner;

constexpr std::uint32_t max_vertices = 32768;
constexpr std::uint32_t max_indices = 98304;
constexpr std::size_t index_offset = sizeof(ImDrawVert) * max_vertices;
constexpr std::size_t buffer_bytes = index_offset + sizeof(ImDrawIdx) * max_indices;
static_assert(sizeof(ImDrawIdx) == 2 || sizeof(ImDrawIdx) == 4);
static_assert(IM_COL32_R_SHIFT == 0 && IM_COL32_G_SHIFT == 8 && IM_COL32_B_SHIFT == 16 && IM_COL32_A_SHIFT == 24);

struct IndexedDraw {
    D3D12_RECT clip{};
    UINT count = 0;
    UINT first_index = 0;
    INT base_vertex = 0;
    AlmanacFontBinding texture{};
};

bool supported_target(DXGI_FORMAT format) noexcept
{
    return format == DXGI_FORMAT_R8G8B8A8_UNORM || format == DXGI_FORMAT_B8G8R8A8_UNORM
        || format == DXGI_FORMAT_R10G10B10A2_UNORM || format == DXGI_FORMAT_R16G16B16A16_FLOAT;
}

bool finite(ImVec2 value) noexcept
{
    return std::isfinite(value.x) && std::isfinite(value.y);
}

bool draw_space(const AlmanacD3D12Target& target, const ImDrawData& data,
                std::array<float, 4>& transform) noexcept
{
    constexpr auto max_extent = static_cast<std::uint32_t>(D3D12_VIEWPORT_BOUNDS_MAX);
    if (target.width == 0 || target.height == 0 || target.width > max_extent || target.height > max_extent
        || !finite(data.DisplayPos) || !finite(data.DisplaySize) || !finite(data.FramebufferScale)
        || data.DisplaySize.x <= 0 || data.DisplaySize.y <= 0
        || data.FramebufferScale.x <= 0 || data.FramebufferScale.y <= 0) {
        return false;
    }
    if (std::abs(data.DisplaySize.x * data.FramebufferScale.x - static_cast<float>(target.width)) > 0.5f
        || std::abs(data.DisplaySize.y * data.FramebufferScale.y - static_cast<float>(target.height)) > 0.5f) {
        return false;
    }
    const float x_scale = 2.0f / data.DisplaySize.x;
    const float y_scale = -2.0f / data.DisplaySize.y;
    transform = {x_scale, y_scale, -1.0f - data.DisplayPos.x * x_scale, 1.0f - data.DisplayPos.y * y_scale};
    return std::ranges::all_of(transform, [](float value) { return std::isfinite(value); });
}

bool clip_rect(const ImVec4& clip, const ImDrawData& data, const AlmanacD3D12Target& target,
               D3D12_RECT& result) noexcept
{
    if (!std::isfinite(clip.x) || !std::isfinite(clip.y)
        || !std::isfinite(clip.z) || !std::isfinite(clip.w)) {
        return false;
    }
    const auto coordinate = [](float value, float origin, float scale, std::uint32_t extent) {
        return std::clamp((value - origin) * scale, 0.0f, static_cast<float>(extent));
    };
    const float left = coordinate(clip.x, data.DisplayPos.x, data.FramebufferScale.x, target.width);
    const float top = coordinate(clip.y, data.DisplayPos.y, data.FramebufferScale.y, target.height);
    const float right = coordinate(clip.z, data.DisplayPos.x, data.FramebufferScale.x, target.width);
    const float bottom = coordinate(clip.w, data.DisplayPos.y, data.FramebufferScale.y, target.height);
    if (left >= right || top >= bottom) {
        result = {};
    } else {
        result = {static_cast<LONG>(std::floor(left)), static_cast<LONG>(std::floor(top)),
                  static_cast<LONG>(std::ceil(right)), static_cast<LONG>(std::ceil(bottom))};
    }
    return true;
}

D3D12_GRAPHICS_PIPELINE_STATE_DESC pipeline_desc(ID3D12RootSignature& root, DXGI_FORMAT format,
                                                const AlmanacGeometryBytecode& bytecode) noexcept
{
    static constexpr D3D12_INPUT_ELEMENT_DESC layout[]{
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(ImDrawVert, pos), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(ImDrawVert, uv), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, offsetof(ImDrawVert, col), D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = &root;
    desc.VS = {bytecode.vertex_shader.data(), bytecode.vertex_shader.size()};
    desc.PS = {bytecode.pixel_shader.data(), bytecode.pixel_shader.size()};
    desc.InputLayout = {layout, static_cast<UINT>(std::size(layout))};
    desc.BlendState.RenderTarget[0] = {
        TRUE, FALSE, D3D12_BLEND_SRC_ALPHA, D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD,
        D3D12_BLEND_ONE, D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP,
        D3D12_COLOR_WRITE_ENABLE_ALL};
    desc.SampleMask = UINT_MAX;
    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    desc.RasterizerState.DepthClipEnable = TRUE;
    desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
    desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    const D3D12_DEPTH_STENCILOP_DESC stencil{
        D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_STENCIL_OP_KEEP, D3D12_COMPARISON_FUNC_ALWAYS};
    desc.DepthStencilState.FrontFace = stencil;
    desc.DepthStencilState.BackFace = stencil;
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = format;
    desc.SampleDesc.Count = 1;
    return desc;
}

}  // namespace

struct AlmanacD3D12Geometry::Resources {
    struct GeometryBuffer {
        ComOwner<ID3D12Resource> storage;
        std::byte* cpu = nullptr;
        D3D12_GPU_VIRTUAL_ADDRESS gpu = 0;
    };

    ComOwner<ID3D12RootSignature> root;
    ComOwner<ID3D12PipelineState> pipeline;
    std::array<GeometryBuffer, DXGI_MAX_SWAP_CHAIN_BUFFERS> buffers;
    std::array<IndexedDraw, 1024> draws;
    std::uint32_t buffer_count = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
};

AlmanacD3D12Geometry::AlmanacD3D12Geometry(AlmanacFontLookup lookup, void* context) noexcept
    : lookup_(lookup), context_(context)
{
}

AlmanacD3D12Geometry::~AlmanacD3D12Geometry() = default;

bool AlmanacD3D12Geometry::prepare(ID3D12Device& device, std::uint32_t format, std::uint32_t buffer_count,
                                   const AlmanacGeometryBytecode& bytecode) noexcept
{
    const auto target_format = static_cast<DXGI_FORMAT>(format);
    if (resources_ || !lookup_ || !supported_target(target_format)
        || buffer_count == 0 || buffer_count > DXGI_MAX_SWAP_CHAIN_BUFFERS
        || bytecode.root_signature.empty() || bytecode.vertex_shader.empty() || bytecode.pixel_shader.empty()) {
        return false;
    }
    std::unique_ptr<Resources> next{new (std::nothrow) Resources};
    if (!next) {
        return false;
    }

    next->root = acquire_com<ID3D12RootSignature>([&](void** output) {
        return device.lpVtbl->CreateRootSignature(&device, 0, bytecode.root_signature.data(),
                                                   bytecode.root_signature.size(), IID_ID3D12RootSignature, output);
    });
    if (!next->root) {
        return false;
    }
    const auto pipeline = pipeline_desc(*next->root, target_format, bytecode);
    next->pipeline = acquire_com<ID3D12PipelineState>([&](void** output) {
        return device.lpVtbl->CreateGraphicsPipelineState(&device, &pipeline, IID_ID3D12PipelineState, output);
    });
    if (!next->pipeline) {
        return false;
    }

    const D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_UPLOAD, D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
                                    D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
    const D3D12_RESOURCE_DESC desc{D3D12_RESOURCE_DIMENSION_BUFFER, 0, buffer_bytes, 1, 1, 1,
                                  DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
    const D3D12_RANGE no_reads{0, 0};
    for (std::uint32_t index = 0; index < buffer_count; ++index) {
        auto& buffer = next->buffers[index];
        buffer.storage = acquire_com<ID3D12Resource>([&](void** output) {
            return device.lpVtbl->CreateCommittedResource(&device, &heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                            D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_ID3D12Resource, output);
        });
        if (!buffer.storage) {
            return false;
        }
        auto* storage = buffer.storage.get();
        buffer.gpu = storage->lpVtbl->GetGPUVirtualAddress(storage);
        void* mapped = nullptr;
        if (buffer.gpu == 0 || FAILED(storage->lpVtbl->Map(storage, 0, &no_reads, &mapped)) || !mapped) {
            return false;
        }
        buffer.cpu = static_cast<std::byte*>(mapped);
    }
    next->buffer_count = buffer_count;
    next->format = target_format;
    resources_ = std::move(next);
    return true;
}

bool AlmanacD3D12Geometry::record(const AlmanacD3D12Target& target, const ImDrawData& data) noexcept
{
    std::array<float, 4> transform;
    if (!resources_ || !target.commands || target.buffer_index >= resources_->buffer_count
        || target.dxgi_format != static_cast<std::uint32_t>(resources_->format)
        || !data.Valid || data.Textures || data.CmdListsCount <= 0 || data.CmdListsCount != data.CmdLists.Size
        || data.TotalVtxCount <= 0 || data.TotalVtxCount > static_cast<int>(max_vertices)
        || data.TotalIdxCount <= 0 || data.TotalIdxCount > static_cast<int>(max_indices)
        || !draw_space(target, data, transform)) {
        return false;
    }

    auto& r = *resources_;
    std::uint32_t vertex_count = 0;
    std::uint32_t index_count = 0;
    std::size_t draw_count = 0;
    for (const auto* list : data.CmdLists) {
        if (!list || list->VtxBuffer.Size < 0 || list->IdxBuffer.Size < 0) {
            return false;
        }
        const auto vertices = static_cast<std::uint32_t>(list->VtxBuffer.Size);
        const auto indices = static_cast<std::uint32_t>(list->IdxBuffer.Size);
        if (vertices > max_vertices - vertex_count || indices > max_indices - index_count) {
            return false;
        }
        for (const auto& cmd : list->CmdBuffer) {
            if (cmd.UserCallback || cmd.IdxOffset > indices || cmd.ElemCount > indices - cmd.IdxOffset
                || cmd.VtxOffset > vertices || cmd.ElemCount % 3 != 0) {
                return false;
            }
            if (cmd.ElemCount == 0) {
                continue;
            }
            D3D12_RECT clip;
            if (!clip_rect(cmd.ClipRect, data, target, clip)) {
                return false;
            }
            if (clip.left == clip.right || clip.top == clip.bottom) {
                continue;
            }
            if (draw_count == r.draws.size()) {
                return false;
            }
            for (UINT index = cmd.IdxOffset; index < cmd.IdxOffset + cmd.ElemCount; ++index) {
                if (list->IdxBuffer[static_cast<int>(index)] >= vertices - cmd.VtxOffset) {
                    return false;
                }
            }
            const auto texture_id = cmd.TexRef.GetTexID();
            const auto font = texture_id == ImTextureID_Invalid ? std::nullopt : lookup_(context_, texture_id);
            if (!font || !font->heap || font->gpu_descriptor != texture_id) {
                return false;
            }
            r.draws[draw_count++] = {clip, cmd.ElemCount, index_count + cmd.IdxOffset,
                                     static_cast<INT>(vertex_count + cmd.VtxOffset), *font};
        }
        vertex_count += vertices;
        index_count += indices;
    }
    if (vertex_count != static_cast<std::uint32_t>(data.TotalVtxCount)
        || index_count != static_cast<std::uint32_t>(data.TotalIdxCount)) {
        return false;
    }
    if (draw_count == 0) {
        return true;
    }

    auto& buffer = r.buffers[target.buffer_index];
    auto* vertex_cursor = buffer.cpu;
    auto* index_cursor = buffer.cpu + index_offset;
    for (const auto* list : data.CmdLists) {
        const auto vertex_bytes = static_cast<std::size_t>(list->VtxBuffer.Size) * sizeof(ImDrawVert);
        const auto index_bytes = static_cast<std::size_t>(list->IdxBuffer.Size) * sizeof(ImDrawIdx);
        if (vertex_bytes) {
            std::memcpy(vertex_cursor, list->VtxBuffer.Data, vertex_bytes);
            vertex_cursor += vertex_bytes;
        }
        if (index_bytes) {
            std::memcpy(index_cursor, list->IdxBuffer.Data, index_bytes);
            index_cursor += index_bytes;
        }
    }

    auto* commands = target.commands;
    const auto* api = commands->lpVtbl;
    const D3D12_VIEWPORT viewport{0, 0, static_cast<float>(target.width), static_cast<float>(target.height), 0, 1};
    const D3D12_VERTEX_BUFFER_VIEW vertices{buffer.gpu, vertex_count * static_cast<UINT>(sizeof(ImDrawVert)),
                                           static_cast<UINT>(sizeof(ImDrawVert))};
    const D3D12_INDEX_BUFFER_VIEW indices{buffer.gpu + index_offset, index_count * static_cast<UINT>(sizeof(ImDrawIdx)),
        sizeof(ImDrawIdx) == 2 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT};
    api->SetGraphicsRootSignature(commands, r.root.get());
    api->SetPipelineState(commands, r.pipeline.get());
    api->SetGraphicsRoot32BitConstants(commands, 0, static_cast<UINT>(transform.size()), transform.data(), 0);
    api->RSSetViewports(commands, 1, &viewport);
    api->IASetPrimitiveTopology(commands, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    api->IASetVertexBuffers(commands, 0, 1, &vertices);
    api->IASetIndexBuffer(commands, &indices);

    ID3D12DescriptorHeap* bound = nullptr;
    for (std::size_t index = 0; index < draw_count; ++index) {
        const auto& draw = r.draws[index];
        if (draw.texture.heap != bound) {
            bound = draw.texture.heap;
            api->SetDescriptorHeaps(commands, 1, &bound);
        }
        api->SetGraphicsRootDescriptorTable(commands, 1, {draw.texture.gpu_descriptor});
        api->RSSetScissorRects(commands, 1, &draw.clip);
        api->DrawIndexedInstanced(commands, draw.count, 1, draw.first_index, draw.base_vertex, 0);
    }
    return true;
}

void AlmanacD3D12Geometry::release() noexcept
{
    resources_.reset();
}

}  // namespace pywel::menu
