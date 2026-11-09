#pragma once

#include "native_bytes.hpp"
#include "season_world.hpp"

namespace pywel {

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
    // One generation per Scene lifetime, separate from a shared PAMI.
    std::uint64_t scene_generation;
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
    std::uint64_t scene_address;
    std::uint64_t scene_generation;
    std::uint64_t mesh_address;
};

enum class NativeWaterAttachmentRole { cold, summer };

struct NativeWaterAttachmentCopy {
    std::uint32_t selector_return_rva;
    std::uint64_t scene_generation;
    std::uint64_t resource_generation;
    // One collector-issued generation for the concrete attachment lifetime.
    std::uint64_t attachment_generation;
    CopiedNativeBytes mesh;
    CopiedNativeBytes mesh_scene_link;
    CopiedNativeBytes attachment;
    CopiedNativeBytes attachment_mesh_link;
};

struct ObservedWaterAttachment {
    NativeWaterAttachmentRole role;
    std::uint64_t image_base;
    std::uint64_t address;
    std::uint64_t generation;
};

// Identify a selected attachment from the named PAMI Mesh. The caller owns
// all copies and generations. A selected object does not establish physics readiness.
std::optional<ObservedWaterAttachment> match_native_water_attachment(
    const ObservedWaterSource& source, const NativeWaterAttachmentCopy& copy) noexcept;

struct NativeWaterTokenWriteCopy {
    // The collector witnesses this instruction executing before copying.
    std::uint32_t executed_store_rva;
    std::uint64_t attachment_generation;
    std::uint64_t factory_result;
    CopiedNativeBytes attachment;
    // Summer only. Copy the single entry just appended, at its native address.
    CopiedNativeBytes appended_token;
};

// Match one token store from the same attachment lifetime. A matching token
// is an opaque identity for a later owner check.
std::optional<std::uint64_t> match_native_water_token_write(
    const ObservedWaterAttachment& selected, const NativeWaterTokenWriteCopy& copy) noexcept;

struct NativeWaterRemovalCopy {
    std::uint32_t outer_return_rva;
    std::uint32_t consumer_return_rva;
    std::uint32_t removal_return_rva;
    std::uint64_t scene_generation;
    std::uint64_t owner_argument;
    std::uint64_t scene_argument;
    CopiedNativeBytes core;
    CopiedNativeBytes context;
    CopiedNativeBytes scene;
    CopiedNativeBytes owner_link;
    CopiedNativeBytes owner_header;
};

// Match a copied removal dispatch from the verified streaming call chain.
// The generation belongs to the dispatch's original Scene lifetime.
bool matches_streamed_water_scene_removal(
    const ObservedWaterSource& source, const NativeWaterRemovalCopy& removal) noexcept;

struct RetainedPamiCopy {
    PamiResourceLifetime resource;
    CopiedNativeBytes parent;
    CopiedNativeBytes path_string;
    CopiedNativeBytes path_text;
};

using PamiDigest = std::array<std::uint8_t, 32>;

struct DeliveredWaterAsset {
    PamiResourceLifetime resource;
    std::string_view pami_path;
    // Canonical drive-absolute path of the opened native PAZ, captured at
    // successful delivery. A loose replacement has no package receipt.
    std::string_view opened_paz_path;
    std::span<const std::uint8_t> package_descriptor;
    std::uint32_t decoded_bytes;
    PamiDigest decoded_sha256;
};

struct AuthoredWaterAsset {
    WaterArchiveRoot root;
    std::string_view pami_path;
    // Verified against the PAMT in this exact physical archive root.
    std::string_view absolute_paz_path;
    std::uint32_t byte_offset;
    std::uint32_t packed_bytes;
    std::uint32_t decoded_bytes;
    std::uint8_t packing;
    PamiDigest decoded_sha256;
};

// Decode copied 2.04.08 bytes from a caller-owned Scene initialization.
// The result views the caller's copied path buffer, even before delivery.
std::optional<ObservedWaterSource> decode_native_water_source(
    const NativeWaterSourceCopy& copy) noexcept;

// Require a completed native package observation and a catalog row selected
// for that root and path. Copy the parent and its retained path while the
// same resource lifetime is owned. The digest covers the decoded PAMI payload.
std::optional<AuthoredWaterIdentity> qualify_native_water_origin(
    const ObservedWaterSource& source, const RetainedPamiCopy& retained,
    const DeliveredWaterAsset& delivered, const AuthoredWaterAsset& authored) noexcept;

}  // namespace pywel
