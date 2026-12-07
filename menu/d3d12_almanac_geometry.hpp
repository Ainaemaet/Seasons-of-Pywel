#pragma once

#include "d3d12_almanac_backend.hpp"

struct ID3D12Device;
struct ImDrawData;

namespace pywel::menu {

struct AlmanacGeometryBytecode {
    std::span<const std::byte> root_signature;
    std::span<const std::byte> vertex_shader;
    std::span<const std::byte> pixel_shader;
};

using AlmanacFontLookup = std::optional<AlmanacFontBinding> (*)(void*, std::uint64_t) noexcept;

// Preparation uses the qualified swap-chain device outside Present. Record
// only with the target index whose allocator and geometry fence have completed.
class AlmanacD3D12Geometry {
public:
    AlmanacD3D12Geometry(AlmanacFontLookup lookup, void* context) noexcept;
    ~AlmanacD3D12Geometry();
    AlmanacD3D12Geometry(const AlmanacD3D12Geometry&) = delete;
    AlmanacD3D12Geometry& operator=(const AlmanacD3D12Geometry&) = delete;

    bool prepare(ID3D12Device& device, std::uint32_t format, std::uint32_t buffer_count,
                 const AlmanacGeometryBytecode& bytecode) noexcept;
    bool record(const AlmanacD3D12Target& target, const ImDrawData& data) noexcept;
    // The frame owner must finish retirement before releasing or destroying.
    void release() noexcept;

private:
    struct Resources;
    AlmanacFontLookup lookup_;
    void* context_;
    std::unique_ptr<Resources> resources_;
};

}  // namespace pywel::menu
