#pragma once

#include "season_world.hpp"

namespace pywel {

struct CopiedNativeBytes {
    std::uint64_t address;
    std::span<const std::uint8_t> bytes;
};

struct PamiResourceLifetime {
    std::uint64_t header;
    // Issued by the collector when the native resource lifetime starts.
    std::uint64_t generation;

    bool operator==(const PamiResourceLifetime&) const = default;
};

struct NativeWaterSourceCopy {
    std::uint64_t image_base;
    std::uint32_t initialization_return_rva;
    std::uint64_t resource_generation;
    CopiedNativeBytes scene;
    CopiedNativeBytes component_list;
    CopiedNativeBytes mesh;
    CopiedNativeBytes mesh_scene_link;
    CopiedNativeBytes path_string;
    CopiedNativeBytes path_text;
};

struct ObservedWaterSource {
    std::uint64_t image_base;
    PamiResourceLifetime resource;
    std::string_view pami_path;
    std::array<std::uint8_t, 16> scene_uuid;
};

using PamiDigest = std::array<std::uint8_t, 32>;

struct DeliveredWaterAsset {
    PamiResourceLifetime resource;
    std::optional<WaterArchiveRoot> selected_root;
    std::string_view pami_path;
    PamiDigest decoded_sha256;
};

struct AuthoredWaterAsset {
    WaterArchiveRoot root;
    std::string_view pami_path;
    PamiDigest decoded_sha256;
};

// Decode copied 2.04.08 bytes from a caller-owned Scene initialization.
// The result views the caller's copied path buffer, even before delivery.
std::optional<ObservedWaterSource> decode_native_water_source(
    const NativeWaterSourceCopy& copy) noexcept;

// Require a completed native package observation and a catalog row selected
// for that root and path. Parent bytes must be copied while that resource is
// still owned. The digest covers the decoded PAMI payload.
std::optional<AuthoredWaterIdentity> qualify_native_water_origin(
    const ObservedWaterSource& source, CopiedNativeBytes parent,
    const DeliveredWaterAsset& delivered, const AuthoredWaterAsset& authored) noexcept;

}  // namespace pywel
