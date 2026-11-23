#pragma once

#include "native_snow_weather.hpp"
#include <d3d12.h>

namespace pywel {

// The original game copy establishes writable subresource zero on this list.
ID3D12Resource* nas_snow_write_target(const D3D12_TEXTURE_COPY_LOCATION* destination,
    const D3D12_TEXTURE_COPY_LOCATION* source, std::uintptr_t named) noexcept;
// A game-issued transition can also end an exclusive copy window on the same list.
ID3D12Resource* nas_snow_shader_target(UINT count, const D3D12_RESOURCE_BARRIER* barriers,
    std::uintptr_t named) noexcept;
void limit_nas_snow_to_upload(NasSnowTextureRows& rows, UINT x, UINT y, UINT z,
    const D3D12_SUBRESOURCE_FOOTPRINT& footprint, const D3D12_BOX* box) noexcept;
bool record_nas_snow_copy(ID3D12GraphicsCommandList* list, ID3D12Resource* target,
    const NasSnowTextureRows& rows, std::span<const std::uint32_t> stock) noexcept;

void observe_nas_snow_copies(ID3D12GraphicsCommandList* direct_list) noexcept;
bool nas_snow_copy_recorded() noexcept;
bool nas_snow_shader_refresh_recorded() noexcept;

} // namespace pywel
