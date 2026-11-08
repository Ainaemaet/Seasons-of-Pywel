#pragma once

#include "season_world.hpp"

namespace pywel {

struct CopiedNativeBytes {
    std::uint64_t address;
    std::span<const std::uint8_t> bytes;
};

struct NativeWaterSourceCopy {
    std::uint64_t image_base;
    std::uint32_t initialization_return_rva;
    // Resolved by the resource delivery observer, independently of the path.
    std::optional<WaterArchiveRoot> archive_root;
    CopiedNativeBytes scene;
    CopiedNativeBytes component_list;
    CopiedNativeBytes mesh;
    CopiedNativeBytes mesh_scene_link;
    CopiedNativeBytes path_string;
    CopiedNativeBytes path_text;
};

// Decode copied 2.04.08 bytes from a caller-owned Scene initialization.
// The result views the caller's copied path buffer. The collector must
// establish coherent capture, archive provenance and later registration.
std::optional<AuthoredWaterIdentity> decode_native_water_source(
    const NativeWaterSourceCopy& copy) noexcept;

}  // namespace pywel
