#include "climate_grid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <new>
#include <tuple>
#include <type_traits>
#include <utility>

namespace pywel {
namespace {

constexpr std::size_t dds_header_bytes = 128;
constexpr std::size_t row_bytes = climate_side * 4;
constexpr std::uint64_t max_capture_events = 4096;
constexpr std::size_t max_invalidations = 256;
constexpr std::uint32_t climate_worker_entry = 0x3a4fa90;
constexpr std::uint32_t climate_upload_entry = 0x3c07520;
constexpr std::uint32_t backend_factory_return = 0x3c059f7;
constexpr std::uint32_t upload_factory_return = 0x3c07f89;
constexpr std::uint32_t worker_factory_return = 0x3a4fca1;
constexpr std::uint32_t name_store_next_rva = 0x36515e2;
constexpr std::uint32_t climate_worker_return = 0x3a4fa27;
constexpr std::uint32_t climate_initial_data_return = 0x416c631;
constexpr std::uint32_t graphics_allocate_return = 0x416c602;
constexpr std::uint32_t resource_create_extended_rva = 0x416d2a9;
constexpr std::uint32_t resource_create_standard_rva = 0x416d537;
constexpr std::uint32_t resource_create_result_rva = 0x416d53a;
constexpr std::uint32_t resource_create_other_rva = 0x416d4be;
constexpr std::uint64_t resource_interface_id_rva = 0x5f36ef8;
constexpr std::uint64_t graphics_owner_table = 0x6132cc0;
constexpr std::uint64_t graphics_resource_offset = 0x100;
constexpr std::uint32_t rgba8_unorm = 28;
constexpr std::uint64_t climate_reference_table = 0x5ff4828;
constexpr std::uint64_t staging_pool_table = 0x60be960;
constexpr std::uint64_t staging_buffer_table = 0x6131aa8;
constexpr std::uint32_t staging_reserve_rva = 0x2f02769;
constexpr std::uint32_t staging_reserve_return = 0x3ba4586;
constexpr std::uint32_t staging_advance_rva = 0x2f027ac;
constexpr std::uint32_t staging_allocation_return = 0x3c07910;
constexpr std::uint32_t staging_map_return = 0x3ba47b9;
constexpr std::uint32_t staging_validation_return = 0x3ba4856;
constexpr std::uint32_t copy_call_rva = 0x3b7f71f;
constexpr std::uint32_t region_copy_call_rva = 0x3b7e28f;
constexpr std::uint32_t resource_copy_call_rva = 0x3b7dd68;
constexpr std::uint32_t resolve_call_rva = 0x3b7f9b6;
constexpr std::uint32_t copy_return_rva = 0x3b7f722;
constexpr std::uint32_t copy_dispatch_return_rva = 0x3ba490d;
constexpr std::uint32_t owned_context_return = 0x3c076f0;
constexpr std::uint32_t staging_copy_return = 0x3c0796f;
constexpr std::uint32_t record_wrapper_return = 0x3c0798b;
constexpr std::uint32_t timeline_merge_rva = 0x3c07acc;
constexpr std::uint32_t timeline_index_rva = 0x3c07ad1;
constexpr std::uint32_t timeline_stored_rva = 0x3c07ad8;
constexpr std::uint32_t close_call_rva = 0x3b76d25;
constexpr std::uint32_t close_return_rva = 0x3b76d28;
constexpr std::uint32_t close_dispatch_return_rva = 0x3ba6435;
constexpr std::uint32_t upload_close_return_rva = 0x3c07aed;
constexpr std::uint32_t execute_call_rva = 0x3b80ef4;
constexpr std::uint32_t execute_return_rva = 0x3b80ef7;
constexpr std::uint32_t execute_dispatch_return_rva = 0x33bd953;
constexpr std::uint32_t signal_call_rva = 0x3b80844;
constexpr std::uint32_t signal_return_rva = 0x3b80847;
constexpr std::uint32_t signal_dispatch_return_rva = 0x33bd98d;
constexpr std::uint32_t fence_wrapper_rva = 0x3b74dc0;
constexpr std::uint32_t fence_call_rva = 0x3b74dd0;
constexpr std::uint32_t native_fence_return = 0x3b74dd3;
constexpr std::uint32_t timeline_getter_return = 0x33ba094;
constexpr std::uint64_t max_fence_value = std::numeric_limits<std::int64_t>::max();
constexpr std::uint64_t queue_table = 0x60be910;
constexpr std::uint32_t queue_swap_rva = 0x3b80bc0;
constexpr std::uint32_t queue_clear_rva = 0x3b80c20;
constexpr std::uint32_t queue_destroy_rva = 0x3b80910;
constexpr std::uint32_t queue_initialize_rva = 0x3b809c0;
constexpr std::uint32_t native_queue_create_rva = 0x11018f1b;
constexpr std::uint32_t native_queue_created_rva = 0x11018f1e;
constexpr std::uint32_t native_queue_bound_rva = 0x11018fa0;
constexpr std::uint32_t native_fence_create_rva = 0x11b0dbff;
constexpr std::uint32_t native_fence_created_rva = 0x11b0dc02;
constexpr std::uint64_t native_queue_iid_rva = 0x60be950;
constexpr std::uint64_t native_fence_iid_rva = 0x6122f78;
constexpr std::uint64_t graphics_backend_global_rva = 0x70ddb38;
constexpr std::uint64_t d3d12_backend_table = 0x6122fa8;
constexpr std::uint64_t queue_base_table = 0x5f83830;
constexpr std::uint32_t primary_fence_factory_return_rva = 0xf8e7ff5;
constexpr std::uint32_t primary_fence_assigned_rva = 0xf8e802c;
constexpr std::uint32_t queue_wait_call_rva = 0x3b808cb;
constexpr std::uint64_t fence_table = 0x60be980;
constexpr std::uint64_t context_table = 0x60be188;
constexpr std::uint64_t graphics_table = 0x6132b90;
constexpr std::uint32_t graphics_clear_rva = 0x416b6a0;
constexpr std::uint32_t fence_destroy_rva = 0x3b814f0;
constexpr std::uint32_t staging_buffer_destroy_rva = 0x4144e30;
constexpr std::uint32_t staging_pool_destroy_rva = 0x3b802d0;
constexpr std::uint32_t staging_pool_dispose_rva = 0x3b80750;
constexpr std::uint32_t list_reset_with_holder_rva = 0x3b76993;
constexpr std::uint32_t list_reset_without_holder_rva = 0x3b7699b;
constexpr std::uint32_t list_reset_result_rva = 0x3b7699e;
constexpr std::uint32_t execute_list_limit = 64;
constexpr char climate_texture_path[] = "texture/climate_texture_1.dds";

struct ClimateRangeCopy {
    NativeRangeReader read;
    void* context;

    bool operator()(std::uint64_t address, std::span<std::uint8_t> bytes) const noexcept
    {
        return read && address != 0 && address <= std::numeric_limits<std::uint64_t>::max() - bytes.size()
            && read(context, address, bytes) == bytes.size();
    }
};

std::uint64_t native_offset(std::uint64_t address, std::uint64_t offset) noexcept
{
    return address != 0 && offset <= std::numeric_limits<std::uint64_t>::max() - address
        ? address + offset : 0;
}

std::uint64_t copy_pointer(const ClimateRangeCopy& copy, std::uint64_t address, std::uint64_t offset) noexcept
{
    std::array<std::uint8_t, 8> bytes{};
    return copy(native_offset(address, offset), bytes) ? native_bytes::value_at<std::uint64_t>(bytes, 0) : 0;
}

bool matches_com_call(const ClimateRangeCopy& copy, std::uint64_t receiver,
                      std::uint64_t slot, std::uint64_t target) noexcept
{
    return target != 0 && copy_pointer(copy, copy_pointer(copy, receiver, 0), slot) == target;
}

bool same_queue_identity(const ClimateRangeCopy& copy, std::uint64_t image_base,
                         std::uint64_t queue, std::uint64_t native, std::uint64_t timeline, std::uint64_t fence) noexcept
{
    return native != 0 && timeline != 0 && fence != 0
        && copy_pointer(copy, queue, 0) == image_base + queue_table
        && copy_pointer(copy, queue, 0x3e8) == native
        && copy_pointer(copy, queue, 0x118) == timeline
        && copy_pointer(copy, timeline, 0) == image_base + fence_table
        && copy_pointer(copy, timeline, 8) == queue
        && copy_pointer(copy, timeline, 0x38) == fence;
}

std::uint64_t shared_queue_backend(
    const ClimateRangeCopy& copy, std::uint64_t engine, std::uint64_t native) noexcept
{
    constexpr std::uint8_t shared_copy_lane = 2;
    std::array<std::uint8_t, 1> lane{};
    const auto owner = copy_pointer(copy, engine, 0x3d0);
    return owner != 0 && copy(native_offset(engine, 0x4e), lane) && lane[0] == shared_copy_lane
        && copy_pointer(copy, engine, 0x3f0) == owner && copy_pointer(copy, owner, 0xaa0) == native ? owner : 0;
}

bool is_climate_resource_descriptor(std::span<const std::uint8_t> bytes) noexcept
{
    using native_bytes::value_at;
    constexpr std::uint32_t texture_2d = 3;
    constexpr std::uint32_t rgba8_typeless = 27;
    constexpr std::uint32_t unknown_layout = 0;
    constexpr std::uint32_t allow_simultaneous_access = 0x20;
    const auto format = value_at<std::uint32_t>(bytes, 0x20);
    const auto flags = value_at<std::uint32_t>(bytes, 0x30);
    return value_at<std::uint32_t>(bytes, 0) == texture_2d
        && value_at<std::uint64_t>(bytes, 0x10) == climate_side
        && value_at<std::uint32_t>(bytes, 0x18) == climate_side
        && value_at<std::uint16_t>(bytes, 0x1c) == 1
        && value_at<std::uint16_t>(bytes, 0x1e) == 1
        && (format == rgba8_typeless || format == rgba8_unorm)
        && value_at<std::uint32_t>(bytes, 0x24) == 1
        && value_at<std::uint32_t>(bytes, 0x28) == 0
        && value_at<std::uint32_t>(bytes, 0x2c) == unknown_layout
        && (flags & ~allow_simultaneous_access) == 0;
}

bool copy_execute_lists(const ClimateRangeCopy& copy, std::uint64_t address, std::uint32_t count,
                        std::array<std::uint64_t, execute_list_limit>& lists) noexcept
{
    if (count == 0 || count > lists.size()) {
        return false;
    }
    std::array<std::uint8_t, execute_list_limit * 8> bytes{};
    if (!copy(address, std::span(bytes).first(count * 8))) {
        return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
        lists[i] = native_bytes::value_at<std::uint64_t>(bytes, i * 8);
        if (lists[i] == 0) {
            return false;
        }
    }
    return true;
}

struct ClimateStagingBuffer {
    std::uint64_t address = 0, resource = 0;
    std::uint32_t capacity = 0;

    bool contains(std::uint32_t first_byte, std::uint32_t byte_count) const noexcept
    {
        return resource != 0 && byte_count != 0 && std::uint64_t{first_byte} + byte_count <= capacity;
    }
};

ClimateStagingBuffer copy_staging_buffer(
    const ClimateRangeCopy& copy, std::uint64_t image_base, std::uint64_t address) noexcept
{
    using native_bytes::value_at;
    std::array<std::uint8_t, 0xe0> buffer{};
    if (!copy(address, buffer) || value_at<std::uint64_t>(buffer, 0) != image_base + staging_buffer_table) {
        return {};
    }
    return {address, value_at<std::uint64_t>(buffer, 0xd8), value_at<std::uint32_t>(buffer, 0xb4)};
}

struct ClimatePathCopy {
    std::array<std::uint8_t, 8> string_data{};
    std::array<std::uint8_t, sizeof(climate_texture_path)> text{};
    std::uint64_t text_address = 0;

    bool capture(const ClimateRangeCopy& copy, std::uint64_t address) noexcept
    {
        if (!copy(address, string_data)) {
            return false;
        }
        text_address = native_bytes::value_at<std::uint64_t>(string_data, 0);
        return copy(text_address, text) && std::ranges::equal(text, climate_texture_path);
    }
};

bool matches_climate_path(CopiedNativeBytes string, CopiedNativeBytes text) noexcept
{
    return native_bytes::present(string, 8) && native_bytes::present(text, sizeof(climate_texture_path))
        && native_bytes::value_at<std::uint64_t>(string.bytes, 0) == text.address
        && std::ranges::equal(text.bytes.first(sizeof(climate_texture_path)), climate_texture_path);
}

bool matches_upload_objects(std::uint64_t owner, const NativeClimateD3D12UploadCall& call) noexcept
{
    using native_bytes::present;
    using native_bytes::value_at;

    return call.return_rva == climate_initial_data_return && call.generation != 0 && call.upload_id != 0
        && call.image_base != 0 && call.image_base <= std::numeric_limits<std::uint64_t>::max() - graphics_owner_table
        && present(call.owner, 0x38) && present(call.graphics_texture, 0x18) && present(call.source, 8)
        && call.owner.address == owner && call.graphics_texture.address == call.receiver
        && call.source_argument == call.source.address
        && value_at<std::uint64_t>(call.owner.bytes, 0) == call.image_base + graphics_owner_table
        && value_at<std::uint64_t>(call.owner.bytes, 0x30) == call.receiver
        && value_at<std::uint64_t>(call.graphics_texture.bytes, 0) == call.image_base + graphics_table
        && value_at<std::uint64_t>(call.graphics_texture.bytes, 0x10) == owner
        && value_at<std::uint64_t>(call.source.bytes, 0) != 0;
}

std::uint32_t little_endian_word(const std::uint8_t* bytes)
{
    return std::uint32_t{bytes[0]} | (std::uint32_t{bytes[1]} << 8)
        | (std::uint32_t{bytes[2]} << 16) | (std::uint32_t{bytes[3]} << 24);
}

bool admitted_header(std::span<const std::uint8_t> dds)
{
    constexpr std::array format{32u, 0x41u, 0u, 32u, 0xffu, 0xff00u, 0xff0000u, 0xff000000u};
    constexpr std::array dimensions{124u, 0x2100fu, 512u, 512u, 2048u, 1u, 1u};
    if (dds.size() != climate_dds_bytes || little_endian_word(dds.data()) != 0x20534444u) {
        return false;
    }
    for (std::size_t i = 0; i < dimensions.size(); ++i) {
        if (little_endian_word(dds.data() + 4 + i * 4) != dimensions[i]) {
            return false;
        }
    }
    for (std::size_t i = 0; i < format.size(); ++i) {
        if (little_endian_word(dds.data() + 76 + i * 4) != format[i]) {
            return false;
        }
    }
    for (std::size_t offset = 32; offset < 48; offset += 4) {
        if (little_endian_word(dds.data() + offset) != 0) {
            return false;
        }
    }
    return little_endian_word(dds.data() + 108) == 0x1000u
        && little_endian_word(dds.data() + 112) == 0u;
}

std::vector<std::uint32_t> decode_climate_pixels(std::span<const std::uint8_t> pixels)
{
    std::vector<std::uint32_t> grid(climate_texels);
    const auto* file_pixel = pixels.data();
    for (std::size_t row = 0; row < climate_side; ++row) {
        const std::size_t grid_row = (climate_side - 1 - row) * climate_side;
        for (std::size_t column = 0; column < climate_side; ++column, file_pixel += 4) {
            grid[grid_row + column] = (std::uint32_t{file_pixel[0]} << 24)
                | (std::uint32_t{file_pixel[1]} << 16)
                | (std::uint32_t{file_pixel[2]} << 8) | std::uint32_t{file_pixel[3]};
        }
    }
    return grid;
}

bool matches_original_upload(std::span<const std::uint8_t> baseline,
                             const ClimateUploadObservation& upload)
{
    if (upload.asset != "0002/texture/climate_texture_1.dds"
            || upload.format != ClimateUploadFormat::rgba8
            || upload.width != climate_side || upload.height != climate_side
            || upload.depth != 1 || upload.subresource != 0
            || upload.row_pitch < row_bytes || upload.offset > upload.bytes.size()) {
        return false;
    }

    const auto available = upload.bytes.size() - upload.offset;
    if (available < row_bytes || upload.row_pitch > (available - row_bytes) / (climate_side - 1)) {
        return false;
    }
    if (!admitted_header(baseline)) {
        return false;
    }

    const auto native_pixels = baseline.subspan(dds_header_bytes);
    for (std::size_t row = 0; row < climate_side; ++row) {
        const auto native_row = native_pixels.subspan(row * row_bytes, row_bytes);
        const auto observed_row = upload.bytes.subspan(upload.offset + row * upload.row_pitch, row_bytes);
        if (!std::ranges::equal(native_row, observed_row)) {
            return false;
        }
    }
    return true;
}

struct ClimateCopyFootprint {
    std::uint64_t offset, byte_count;
    std::uint32_t row_pitch;
};

std::optional<ClimateCopyFootprint> climate_copy_footprint(
    const NativeClimateD3D12CopyBytes& copy, std::uint64_t destination_resource)
{
    using native_bytes::present;
    using native_bytes::value_at;
    constexpr std::uint32_t subresource_index = 0;
    constexpr std::uint32_t placed_footprint = 1;
    constexpr std::uint64_t placement_alignment = 512;
    constexpr std::uint32_t pitch_alignment = 256;

    if (!present(copy.destination, 0x14) || !present(copy.source, 0x2c)
        || copy.destination_x != 0 || copy.destination_y != 0 || copy.destination_z != 0
        || copy.source_box != 0 || destination_resource == 0 || copy.staging_resource == 0) {
        return std::nullopt;
    }
    const auto destination = copy.destination.bytes;
    const auto source = copy.source.bytes;
    const auto offset = value_at<std::uint64_t>(source, 0x10);
    const auto pitch = value_at<std::uint32_t>(source, 0x28);
    if (value_at<std::uint64_t>(destination, 0) != destination_resource
        || value_at<std::uint32_t>(destination, 8) != subresource_index
        || value_at<std::uint32_t>(destination, 0x10) != 0
        || value_at<std::uint64_t>(source, 0) != copy.staging_resource
        || value_at<std::uint32_t>(source, 8) != placed_footprint
        || value_at<std::uint32_t>(source, 0x18) != rgba8_unorm
        || value_at<std::uint32_t>(source, 0x1c) != climate_side
        || value_at<std::uint32_t>(source, 0x20) != climate_side
        || value_at<std::uint32_t>(source, 0x24) != 1
        || pitch < row_bytes || pitch % pitch_alignment != 0 || offset % placement_alignment != 0) {
        return std::nullopt;
    }
    return ClimateCopyFootprint{offset, (climate_side - 1) * std::uint64_t{pitch} + row_bytes, pitch};
}

std::optional<ClimateUploadObservation> climate_upload_from_copy(
    const NativeClimateD3D12CopyBytes& copy, std::uint64_t destination_resource)
{
    const auto footprint = climate_copy_footprint(copy, destination_resource);
    if (!footprint || footprint->offset < copy.staging_first_byte
        || copy.staging_bytes.size() > std::numeric_limits<std::uint64_t>::max() - copy.staging_first_byte) {
        return std::nullopt;
    }
    const auto offset = footprint->offset - copy.staging_first_byte;
    if (offset > copy.staging_bytes.size() || footprint->byte_count > copy.staging_bytes.size() - offset) {
        return std::nullopt;
    }
    return ClimateUploadObservation{
        "0002/texture/climate_texture_1.dds", ClimateUploadFormat::rgba8, climate_side, climate_side, 1, 0,
        static_cast<std::size_t>(offset), footprint->row_pitch, copy.staging_bytes
    };
}

// Both locations have already been length-checked. The game copies the
// footprint fields verbatim and adds the reservation offset.
bool matches_copy_layout(std::span<const std::uint8_t> source, std::span<const std::uint8_t> layout,
                         std::uint32_t base_offset) noexcept
{
    using native_bytes::value_at;
    const auto offset = value_at<std::uint64_t>(layout, 8);
    return offset <= std::numeric_limits<std::uint64_t>::max() - base_offset
        && value_at<std::uint64_t>(source, 0x10) == offset + base_offset
        && std::ranges::equal(layout.subspan(0x10, 0x14), source.subspan(0x18, 0x14));
}

bool matches_staging_allocation(const NativeClimateD3D12Replay& replay)
{
    using native_bytes::present;
    using native_bytes::value_at;
    constexpr auto max_address = std::numeric_limits<std::uint64_t>::max();
    const auto& staging = replay.staging;
    const auto& reserve = staging.reserve;
    const auto& advance = staging.advance;
    const auto& allocated = staging.allocated;
    const auto& capture = staging.validated;
    const auto& copy = replay.copy;
    const auto& context = replay.retained.context;

    if (reserve.instruction_rva != staging_reserve_rva || reserve.caller_return_rva != staging_reserve_return
        || advance.instruction_rva != staging_advance_rva || reserve.cursor_owner == 0
        || reserve.cursor_owner != advance.cursor_owner || reserve.buffer_owner != advance.buffer_owner
        || reserve.resource != copy.staging_resource || reserve.byte_count == 0
        || std::uint64_t{reserve.first_byte} + reserve.byte_count != advance.next_byte
        || allocated.return_rva != staging_allocation_return || !allocated.succeeded || allocated.pool != capture.pool.address
        || capture.return_rva != staging_validation_return || capture.map_return_rva != staging_map_return || !capture.succeeded
        || replay.began >= staging.reserve_ordinal || staging.reserve_ordinal >= staging.advance_ordinal
        || staging.advance_ordinal >= staging.allocation_ordinal || staging.allocation_ordinal >= staging.validation_ordinal
        || staging.validation_ordinal >= copy.record_ordinal || capture.mapped_base == 0
        || !present(allocated.descriptor, 0x20) || capture.descriptor != allocated.descriptor.address
        || !present(context, 0x540) || !present(capture.pool, 0x3c)
        || !present(capture.selected_slot, 0x20) || !present(capture.buffer_owner, 0x38)
        || !present(capture.buffer, 0xe0) || !present(capture.footprint_group, 0x10)
        || !present(capture.layout, 0x28) || replay.upload.image_base > max_address - staging_buffer_table) {
        return false;
    }

    const auto descriptor = allocated.descriptor.bytes;
    const auto pool = capture.pool.bytes;
    const auto slot = capture.selected_slot.bytes;
    const auto buffer = capture.buffer.bytes;
    const auto footprint = capture.footprint_group.bytes;
    const auto layout = capture.layout.bytes;
    const auto slot_index = value_at<std::uint32_t>(descriptor, 8);
    const auto slots = value_at<std::uint64_t>(pool, 0x18);
    const auto slot_offset = std::uint64_t{slot_index} * 0x20;
    const auto footprint_index = value_at<std::uint32_t>(slot, 0x1c);
    const auto footprints = value_at<std::uint64_t>(pool, 0x30);
    const auto footprint_offset = std::uint64_t{footprint_index} * 0x10;
    if (value_at<std::uint64_t>(context.bytes, 0x538) != capture.pool.address
        || value_at<std::uint64_t>(pool, 0) != replay.upload.image_base + staging_pool_table
        || value_at<std::uint64_t>(pool, 0x10) != context.address
        || slots == 0 || slots > max_address - slot_offset - 0x1f
        || slot_index >= value_at<std::uint32_t>(pool, 0x20) || capture.selected_slot.address != slots + slot_offset
        || value_at<std::uint64_t>(slot, 0) != replay.load.lifetime.owner || slot[0x18] != 0
        || value_at<std::uint64_t>(slot, 8) != capture.buffer_owner.address
        || value_at<std::uint64_t>(descriptor, 0x18) != capture.buffer_owner.address
        || value_at<std::uint64_t>(capture.buffer_owner.bytes, 0x30) != capture.buffer.address
        || value_at<std::uint64_t>(buffer, 0) != replay.upload.image_base + staging_buffer_table
        || value_at<std::uint64_t>(buffer, 0xc8) != capture.mapped_base
        || value_at<std::uint64_t>(buffer, 0xd8) != copy.staging_resource
        || footprints == 0 || footprints > max_address - footprint_offset - 0xf
        || footprint_index >= value_at<std::uint32_t>(pool, 0x38)
        || capture.footprint_group.address != footprints + footprint_offset
        || value_at<std::uint64_t>(footprint, 0) != capture.layout.address
        || value_at<std::uint32_t>(footprint, 8) != 1 || value_at<std::uint32_t>(layout, 0) != 0) {
        return false;
    }

    const auto base_offset = value_at<std::uint32_t>(slot, 0x14);
    const auto reserved = value_at<std::uint32_t>(slot, 0x10);
    const auto capacity = value_at<std::uint32_t>(buffer, 0xb4);
    const auto reserved_end = std::uint64_t{base_offset} + reserved;
    return reserve.buffer_owner == capture.buffer_owner.address
        && reserve.first_byte == base_offset && reserve.byte_count == reserved
        && reserved_end <= capacity && copy.staging_first_byte >= base_offset
        && copy.staging_first_byte <= reserved_end && copy.staging_bytes.size() <= reserved_end - copy.staging_first_byte
        && capture.pointer != 0 && capture.pointer == native_offset(capture.mapped_base, base_offset)
        && value_at<std::uint64_t>(descriptor, 0) == capture.pointer
        && copy.staging_capture_address != 0
        && copy.staging_capture_address == native_offset(capture.mapped_base, copy.staging_first_byte)
        && matches_copy_layout(copy.source.bytes, layout, base_offset);
}

bool valid_staging_change(const ClimateCaptureInvalidation& event) noexcept
{
    return event.byte_count != 0 && event.byte_count <= std::numeric_limits<std::uint64_t>::max() - event.first_byte;
}

bool overlaps_staging(const ClimateCaptureInvalidation& event, const ClimateStagingReserve& reserve) noexcept
{
    const auto staging_end = std::uint64_t{reserve.first_byte} + reserve.byte_count;
    return event.first_byte < staging_end && reserve.first_byte < event.first_byte + event.byte_count;
}

bool replay_lifetimes_intact(const NativeClimateD3D12Replay& replay)
{
    const auto& submit = replay.submission;
    if (replay.began == 0 || replay.captured_through <= replay.began || replay.began >= submit.record.ordinal
        || submit.record.ordinal >= replay.timeline_stored || replay.timeline_stored >= submit.close.ordinal
        || replay.copy.record_ordinal != submit.record.ordinal
        || submit.signal.ordinal >= replay.load_returned || replay.load_returned >= replay.name_resolved
        || replay.name_resolved >= replay.poll.native_return_ordinal
        || replay.poll.snapshot_ordinal > replay.captured_through
        || replay.captured_through - replay.began >= max_capture_events
        || replay.invalidations.size() > max_invalidations) {
        return false;
    }

    auto previous = replay.began;
    for (const auto& event : replay.invalidations) {
        if (event.object == 0 || event.ordinal <= previous || event.ordinal > replay.captured_through) {
            return false;
        }
        previous = event.ordinal;
        if (event.change != ClimateCaptureChange::staging_range_changed && (event.first_byte || event.byte_count)) {
            return false;
        }
        const bool staging_in_use = event.ordinal >= replay.staging.reserve_ordinal
            && event.ordinal <= replay.poll.native_return_ordinal;
        switch (event.change) {
        case ClimateCaptureChange::texture_retired:
            if (event.object == replay.name.graphics_texture.address) {
                return false;
            }
            break;
        case ClimateCaptureChange::timeline_retired:
            if (event.object == replay.retained.timeline.address) {
                return false;
            }
            break;
        case ClimateCaptureChange::command_list_reset:
            if (event.object == submit.record_list.address
                && event.ordinal >= submit.record.ordinal && event.ordinal <= submit.execute.ordinal) {
                return false;
            }
            break;
        case ClimateCaptureChange::texture_write_submitted:
            if (event.object == submit.destination_resource) {
                return false;
            }
            break;
        case ClimateCaptureChange::staging_range_changed:
            if (!valid_staging_change(event)) {
                return false;
            }
            if (event.object == replay.copy.staging_resource && staging_in_use
                && overlaps_staging(event, replay.staging.reserve)) {
                return false;
            }
            break;
        case ClimateCaptureChange::staging_resource_retired:
            if (event.object == replay.copy.staging_resource && staging_in_use) {
                return false;
            }
            break;
        case ClimateCaptureChange::staging_pool_layout_disposed:
            if (event.object == replay.staging.allocated.pool
                && event.ordinal >= replay.staging.allocation_ordinal && event.ordinal <= submit.record.ordinal) {
                return false;
            }
            break;
        default:
            return false;
        }
    }
    return true;
}

std::optional<ClimateTransfer> shift_climate_pixels(
    std::span<const std::uint8_t> pixels,
    ClimateTexelRect area, float shift_c)
{
    if (area.left >= area.right || area.top >= area.bottom
        || area.right > climate_side || area.bottom > climate_side
        || !(std::abs(shift_c) <= 100.0f) || pixels.size() != climate_texels * 4) {
        return std::nullopt;
    }

    const auto delta = static_cast<int>(std::lround(static_cast<double>(shift_c) * 255.0 / 100.0));
    std::vector<std::uint8_t> rgba(pixels.begin(), pixels.end());
    for (std::size_t row = area.top; row < area.bottom; ++row) {
        for (std::size_t column = area.left; column < area.right; ++column) {
            auto& high = rgba[row * row_bytes + column * 4];
            high = static_cast<std::uint8_t>(std::clamp(high + delta, 0, 255));
        }
    }
    auto cpu_words = decode_climate_pixels(rgba);
    return ClimateTransfer{std::move(cpu_words), std::move(rgba)};
}

struct SampleAxis {
    std::size_t center;
    std::size_t neighbor;
    float toward_center;
};

std::optional<SampleAxis> sample_axis(float position) noexcept
{
    constexpr float spacing = 80.0f;
    constexpr int midpoint = static_cast<int>(climate_side / 2);
    const float quotient = position / spacing;
    if (!(quotient > -midpoint && quotient < midpoint)) {
        return std::nullopt;
    }

    const int center = midpoint + static_cast<int>(quotient < 0.0f ? quotient - 1.0f : quotient);
    if (center < 1 || center >= static_cast<int>(climate_side) - 1) {
        return std::nullopt;
    }

    const float left = std::abs(static_cast<float>(center - midpoint - 1) * spacing
                                + spacing * 0.5f - position);
    const float right = std::abs(static_cast<float>(center - midpoint + 1) * spacing
                                 + spacing * 0.5f - position);
    const int neighbor = left <= right ? center - 1 : center + 1;
    return SampleAxis{static_cast<std::size_t>(center), static_cast<std::size_t>(neighbor),
                      std::min(left, right) / spacing};
}

}  // namespace

bool valid_climate_dds(std::span<const std::uint8_t> dds)
{
    return admitted_header(dds);
}

std::optional<std::vector<std::uint32_t>> decode_climate_grid(std::span<const std::uint8_t> dds)
{
    if (!admitted_header(dds)) {
        return std::nullopt;
    }
    return decode_climate_pixels(dds.subspan(dds_header_bytes));
}

std::optional<std::size_t> climate_cell_at(float world_x, float world_z) noexcept
{
    const auto x = sample_axis(world_x);
    const auto z = sample_axis(world_z);
    if (!x || !z) return {};
    return z->center * climate_side + x->center;
}

std::optional<ClimateSampleFootprint> climate_sample_footprint(float world_x, float world_z) noexcept
{
    const auto x = sample_axis(world_x);
    const auto z = sample_axis(world_z);
    if (!x || !z) return {};
    const auto left = std::min(x->center, x->neighbor);
    return ClimateSampleFootprint{{z->neighbor * climate_side + left, z->center * climate_side + left},
                                 x->toward_center, z->toward_center, x->neighbor < x->center};
}

float ClimateSampleFootprint::interpolate(const std::array<float, 4>& values) const noexcept
{
    const auto mix = [](float a, float b, float t) { return a + (b - a) * t; };
    const auto pair = [&](std::size_t left) {
        const auto center = left + (center_on_right ? 1 : 0);
        const auto neighbor = left + (center_on_right ? 0 : 1);
        return mix(values[neighbor], values[center], toward_center_x);
    };
    return mix(pair(0), pair(2), toward_second_row);
}

float ClimateSampleFootprint::day_high(const std::array<std::uint32_t, 4>& words) const noexcept
{
    const auto channel = [&](std::size_t i) { return static_cast<float>(words[i] >> 24) / 255.0f; };
    const float value = interpolate({channel(0), channel(1), channel(2), channel(3)});
    return std::clamp((value * 2.0f - 1.0f) * 50.0f, -50.0f, 50.0f);
}

std::optional<float> sample_climate_day_high(
    std::span<const std::uint32_t> words, float world_x, float world_z) noexcept
{
    if (words.size() != climate_texels) {
        return std::nullopt;
    }

    const auto footprint = climate_sample_footprint(world_x, world_z);
    if (!footprint) return {};
    const auto [a, b] = footprint->rows;
    return footprint->day_high({words[a], words[a+1], words[b], words[b+1]});
}

std::optional<ClimateTextureLifetime> qualify_climate_texture_owner(
    const ClimateTextureLoadResult& load, const NativeClimateTextureCopy& copy) noexcept
{
    using native_bytes::present;
    using native_bytes::value_at;
    constexpr std::uint64_t file_texture_table = 0x60c5fa8;

    const ClimateTextureLifetime lifetime{
        copy.owner.address, copy.file_texture.address, copy.graphics_texture.address, copy.generation
    };
    if (load.return_rva != climate_worker_return || !load.succeeded || load.lifetime != lifetime
        || lifetime.generation == 0 || copy.image_base == 0
        || copy.image_base > std::numeric_limits<std::uint64_t>::max() - file_texture_table
        || !present(copy.named_reference, 0x38) || !matches_climate_path(copy.path_string, copy.path_text)
        || !present(copy.owner, 0x80) || !present(copy.file_texture, 0x30)
        || !present(copy.graphics_texture, 0xaf)) {
        return std::nullopt;
    }

    const auto reference = copy.named_reference.bytes;
    const auto owner = copy.owner.bytes;
    const auto file = copy.file_texture.bytes;
    if (value_at<std::uint64_t>(reference, 0) != copy.image_base + climate_reference_table
        || value_at<std::uint64_t>(reference, 0x28) != copy.path_string.address
        || value_at<std::uint64_t>(reference, 0x30) != lifetime.owner
        || value_at<std::uint64_t>(owner, 0x30) != lifetime.graphics_texture
        || value_at<std::uint64_t>(owner, 0x78) != lifetime.file_texture
        || value_at<std::uint64_t>(file, 0) != copy.image_base + file_texture_table
        || value_at<std::uint64_t>(file, 0x28) != lifetime.owner
        || copy.graphics_texture.bytes[0xae] == 0) {
        return std::nullopt;
    }
    return lifetime;
}

bool matches_d3d12_climate_upload_call(
    const ClimateTextureLifetime& named, const NativeClimateD3D12UploadCall& call) noexcept
{
    return named.file_texture != 0 && named.generation == call.generation
        && named.graphics_texture == call.receiver && matches_upload_objects(named.owner, call);
}

std::optional<ClimateD3D12TimelineLink> match_d3d12_climate_timeline_link(
    const ClimateTextureLifetime& named, const NativeClimateD3D12UploadCall& upload,
    const NativeClimateD3D12TimelineCopy& copy) noexcept
{
    using native_bytes::present;
    using native_bytes::value_at;
    constexpr auto max_address = std::numeric_limits<std::uint64_t>::max();
    constexpr std::uint64_t max_timeline_value = std::numeric_limits<std::int64_t>::max();

    if (!matches_d3d12_climate_upload_call(named, upload) || copy.upload_id != upload.upload_id
        || copy.context_return_rva != owned_context_return || copy.staging_return_rva != staging_copy_return
        || copy.record_return_rva != record_wrapper_return || !copy.record_succeeded
        || copy.executed_index_store_rva != timeline_index_rva || copy.timeline_generation == 0
        || !present(upload.source, 0x10) || value_at<std::uint64_t>(upload.source.bytes, 8) != 0
        || !present(copy.context, 0x7f8) || !present(copy.texture, 0xac)
        || !present(copy.timeline, 0x10) || !present(copy.slot_owner, 0x4e)
        || !present(copy.entry, 0x10) || copy.context.address > max_address - 0x5b0) {
        return std::nullopt;
    }

    const auto context = copy.context.bytes;
    const auto texture = copy.texture.bytes;
    const auto required = value_at<std::uint64_t>(context, 0x5b8);
    if (copy.context.address != copy.acquired_context || copy.context.address != copy.record_receiver
        || context[0x10] != 0 || value_at<std::uint64_t>(context, 0x538) == 0
        || value_at<std::uint64_t>(context, 0x7f0) != 0
        || copy.timeline_argument != copy.context.address + 0x5b0
        || copy.timeline.address != value_at<std::uint64_t>(context, 0x5b0)
        || required == 0 || required > max_timeline_value
        || copy.texture.address != named.graphics_texture || copy.timeline_receiver != named.graphics_texture
        || value_at<std::uint64_t>(texture, 0) != upload.image_base + graphics_table
        || value_at<std::uint64_t>(texture, 0x10) != named.owner
        || value_at<std::uint64_t>(copy.timeline.bytes, 8) != copy.slot_owner.address) {
        return std::nullopt;
    }

    const auto slot = value_at<std::uint16_t>(copy.slot_owner.bytes, 0x4c);
    const auto list = value_at<std::uint64_t>(texture, 0x20);
    const auto offset = static_cast<std::uint64_t>(slot) * 0x10;
    const auto retained = value_at<std::uint64_t>(copy.entry.bytes, 8);
    if (slot == 0xffff || slot >= value_at<std::uint32_t>(texture, 0x28)
        || value_at<std::uint16_t>(texture, 0xaa) != slot
        || list == 0 || list > max_address - offset - 0xf || copy.entry.address != list + offset
        || value_at<std::uint64_t>(copy.entry.bytes, 0) != copy.timeline.address
        || retained < required || retained > max_timeline_value) {
        return std::nullopt;
    }

    if (retained > required
        && (!present(copy.previous_entry, 0x10) || copy.previous_entry.address != copy.entry.address
            || value_at<std::uint64_t>(copy.previous_entry.bytes, 0) != copy.timeline.address
            || value_at<std::uint64_t>(copy.previous_entry.bytes, 8) != retained)) {
        return std::nullopt;
    }

    return ClimateD3D12TimelineLink{named, copy.upload_id, copy.timeline.address, copy.timeline_generation,
                                    retained, upload.image_base, copy.entry.address, copy.context.address, required};
}

bool matches_d3d12_climate_fence_poll(
    const ClimateD3D12TimelineLink& link, const NativeClimateD3D12FencePoll& poll) noexcept
{
    using native_bytes::present;
    using native_bytes::value_at;

    if (poll.texture != link.texture || link.upload_id == 0 || poll.upload_id != link.upload_id
        || link.timeline_generation == 0 || poll.timeline_generation != link.timeline_generation
        || poll.getter_return_rva != timeline_getter_return
        || poll.native_return_rva != native_fence_return || poll.native_return_ordinal == 0
        || poll.native_return_ordinal >= poll.snapshot_ordinal || link.required_value == 0
        || !present(poll.entry, 0x10) || poll.entry.address != link.entry_address
        || !present(poll.timeline, 0x40) || poll.timeline.address != link.timeline
        || poll.getter_receiver != link.timeline || poll.native_receiver == 0
        || link.image_base == 0 || link.image_base > std::numeric_limits<std::uint64_t>::max() - fence_table) {
        return false;
    }

    const auto entry = poll.entry.bytes;
    const auto timeline = poll.timeline.bytes;
    return value_at<std::uint64_t>(entry, 0) == link.timeline
        && value_at<std::uint64_t>(entry, 8) == link.required_value
        && value_at<std::uint64_t>(timeline, 0) == link.image_base + fence_table
        && value_at<std::uint64_t>(timeline, 0x38) == poll.native_receiver
        && value_at<std::uint64_t>(timeline, 0x30) == poll.native_completed_value
        && poll.native_completed_value >= link.required_value && poll.native_completed_value <= max_fence_value;
}

bool matches_d3d12_climate_direct_completion(
    const ClimateD3D12TimelineLink& link, const NativeClimateD3D12DirectSubmission& submit,
    const NativeClimateD3D12FencePoll& poll) noexcept
{
    using native_bytes::present;
    using native_bytes::value_at;

    if (submit.upload_id != link.upload_id || submit.record_generation == 0
        || submit.record_generation != submit.execute_generation
        || submit.record_dispatch_return_rva != copy_dispatch_return_rva
        || submit.execute_dispatch_return_rva != execute_dispatch_return_rva
        || submit.signal_dispatch_return_rva != signal_dispatch_return_rva
        || submit.record.return_rva != copy_return_rva || submit.close.return_rva != close_return_rva
        || submit.execute.return_rva != execute_return_rva || submit.signal.return_rva != signal_return_rva
        || submit.record.ordinal == 0 || submit.record.ordinal >= submit.close.ordinal
        || submit.close.ordinal >= submit.execute.ordinal || submit.execute.ordinal >= submit.signal.ordinal
        || submit.signal.ordinal >= poll.native_return_ordinal || submit.close_result < 0 || submit.signal_result < 0
        || !present(submit.graphics, 0x108) || !present(submit.context, 0x8c8) || !present(submit.queue, 0x120)
        || !present(submit.record_list, 0x10) || !present(submit.execute_list, 0x10)
        || submit.executed_lists.empty() || link.image_base > std::numeric_limits<std::uint64_t>::max() - graphics_table
        || !matches_d3d12_climate_fence_poll(link, poll)) {
        return false;
    }

    const auto graphics = submit.graphics.bytes;
    const auto context = submit.context.bytes;
    const auto queue = submit.queue.bytes;
    const auto record_list = submit.record_list.bytes;
    const auto execute_list = submit.execute_list.bytes;
    const auto graphics_list = value_at<std::uint64_t>(record_list, 8);
    const auto base_list = value_at<std::uint64_t>(record_list, 0);
    return submit.graphics.address == link.texture.graphics_texture
        && value_at<std::uint64_t>(graphics, 0) == link.image_base + graphics_table
        && value_at<std::uint64_t>(graphics, 0x10) == link.texture.owner
        && submit.destination_resource != 0 && value_at<std::uint64_t>(graphics, 0x100) == submit.destination_resource
        && submit.context.address == link.context && value_at<std::uint64_t>(context, 0) == link.image_base + context_table
        && value_at<std::uint64_t>(context, 0x20) == submit.queue.address
        && value_at<std::uint64_t>(context, 0x5b0) == link.timeline
        && value_at<std::uint64_t>(context, 0x5b8) == link.context_value
        && value_at<std::uint64_t>(context, 0x7f0) == 0
        && value_at<std::uint64_t>(queue, 0) == link.image_base + queue_table && queue[0x4e] == 2
        && value_at<std::uint64_t>(queue, 0x118) == link.timeline
        && value_at<std::uint64_t>(poll.timeline.bytes, 8) == submit.queue.address
        && submit.execute.receiver != 0 && submit.execute.receiver == submit.signal.receiver
        && submit.signal_fence == poll.native_receiver && submit.signal_value == link.context_value
        && link.context_value != 0 && link.context_value <= link.required_value
        && submit.record_list.address == submit.execute_list.address
        && value_at<std::uint64_t>(context, 0x8c0) == submit.execute_list.address
        && graphics_list != 0 && graphics_list == submit.record.receiver && graphics_list == submit.close.receiver
        && graphics_list == value_at<std::uint64_t>(execute_list, 8)
        && base_list != 0 && base_list == value_at<std::uint64_t>(execute_list, 0)
        && base_list == submit.executed_lists.back();
}

OriginalClimateMap::OriginalClimateMap(ClimateTextureLifetime texture, ClimateTransfer original)
    : texture_(texture), original_(std::move(original))
{
}

std::optional<OriginalClimateMap> OriginalClimateMap::admit(
    ClimateTextureLifetime texture, std::span<const std::uint8_t> baseline,
    const OwnedClimateUpload& original_upload)
{
    if (texture != original_upload.lifetime || texture.generation == 0
        || texture.owner == 0 || texture.file_texture == 0 || texture.graphics_texture == 0
        || !matches_original_upload(baseline, original_upload.observation)) {
        return std::nullopt;
    }
    const auto pixels = baseline.subspan(dds_header_bytes);
    return OriginalClimateMap(texture, {decode_climate_pixels(pixels), {pixels.begin(), pixels.end()}});
}

std::optional<OriginalClimateMap> OriginalClimateMap::replay_d3d12(
    std::span<const std::uint8_t> baseline, const NativeClimateD3D12Replay& replay)
{
    if (replay.name.image_base != replay.upload.image_base
        || !native_bytes::present(replay.name.graphics_texture, 0x108)
        || native_bytes::value_at<std::uint64_t>(replay.name.graphics_texture.bytes, 0x100)
            != replay.submission.destination_resource) {
        return std::nullopt;
    }
    const auto upload = climate_upload_from_copy(replay.copy, replay.submission.destination_resource);
    if (!upload || !matches_staging_allocation(replay) || !replay_lifetimes_intact(replay)) {
        return std::nullopt;
    }
    const auto named = qualify_climate_texture_owner(replay.load, replay.name);
    if (!named) {
        return std::nullopt;
    }
    const auto linked = match_d3d12_climate_timeline_link(*named, replay.upload, replay.retained);
    if (!linked || !matches_d3d12_climate_direct_completion(*linked, replay.submission, replay.poll)) {
        return std::nullopt;
    }
    return admit(*named, baseline, {*named, *upload});
}

std::optional<OriginalClimateMap> OriginalClimateMap::replay_d3d12_capture(
    std::span<const std::uint8_t> baseline, std::span<const ClimateD3D12Event> events,
    std::uint64_t captured_through, bool lossless)
{
    using Start = ClimateCaptured<NativeClimateD3D12UploadCall>;
    const auto* start = events.empty() ? nullptr : std::get_if<Start>(&events.front());
    if (!lossless || !start || start->ordinal == 0 || captured_through < start->ordinal
        || captured_through - start->ordinal >= max_capture_events
        || events.size() != captured_through - start->ordinal + 1) {
        return std::nullopt;
    }

    // One pointer per distinct candidate event type. Other observations and
    // invalidations may repeat and are handled separately.
    const auto make_slots = []<class... Event>(const std::variant<Event...>*) {
        return std::tuple<const Event*...>{};
    };
    auto slots = make_slots(static_cast<const ClimateD3D12Event*>(nullptr));
    std::vector<ClimateCaptureInvalidation> invalidations;
    for (std::size_t i = 0; i < events.size(); ++i) {
        const auto consume = [&](const auto& event) {
            if (event.ordinal != start->ordinal + i) {
                return false;
            }
            using Event = std::decay_t<decltype(event)>;
            if constexpr (std::is_same_v<Event, ClimateCaptured<std::monostate>>) {
                return true;
            } else if constexpr (std::is_same_v<Event, ClimateCaptured<ClimateCaptureInvalidation>>) {
                if (invalidations.size() == max_invalidations || event.payload.ordinal != event.ordinal) {
                    return false;
                }
                invalidations.push_back(event.payload);
                return true;
            } else {
                auto*& slot = std::get<const Event*>(slots);
                if (slot) {
                    return false;
                }
                slot = &event;
                return true;
            }
        };
        if (events[i].valueless_by_exception() || !std::visit(consume, events[i])) {
            return std::nullopt;
        }
    }

    const auto& [other, invalidation, upload, reserve, advance, allocated, validated, recorded,
                 timeline, closed, executed, signalled, loaded, named, fence, compared] = slots;
    if (!reserve || !advance || !allocated || !validated || !recorded || !timeline || !closed || !executed
        || !signalled || !loaded || !named || !fence || !compared) {
        return std::nullopt;
    }

    const auto& record = recorded->payload;
    const auto& close = closed->payload;
    const auto& execute = executed->payload;
    const auto& signal = signalled->payload;
    const auto& returned = fence->payload;
    const auto& poll = compared->payload;
    if (record.copy.record_ordinal != recorded->ordinal || poll.native_return_ordinal != fence->ordinal
        || poll.snapshot_ordinal != compared->ordinal || poll.native_return_rva != returned.return_rva
        || poll.native_receiver != returned.receiver || poll.native_completed_value != returned.value) {
        return std::nullopt;
    }

    const NativeClimateD3D12DirectSubmission submission{
        record.upload_id, record.recording_generation, execute.recording_generation,
        record.dispatch_return_rva, execute.dispatch_return_rva, signal.dispatch_return_rva,
        {record.return_rva, recorded->ordinal, record.receiver}, {close.return_rva, closed->ordinal, close.receiver},
        {execute.return_rva, executed->ordinal, execute.receiver}, {signal.return_rva, signalled->ordinal, signal.receiver},
        close.result, signal.result, record.destination_resource, signal.fence, signal.value,
        record.graphics, record.context, execute.queue, record.list, execute.list, execute.lists
    };
    return replay_d3d12(baseline, {
        upload->ordinal, timeline->ordinal, loaded->ordinal, named->ordinal, captured_through,
        loaded->payload, named->payload, upload->payload, timeline->payload, submission, poll,
        {reserve->ordinal, advance->ordinal, allocated->ordinal, validated->ordinal,
         reserve->payload, advance->payload, allocated->payload, validated->payload},
        record.copy, invalidations
    });
}

bool ClimateD3D12Capture::retain(std::span<const std::uint8_t>& bytes)
{
    if (bytes.size() > snapshot_byte_limit - snapshot_bytes_) {
        return false;
    }
    if (bytes.empty()) {
        bytes = {};
        return true;
    }
    if (!bytes_) {
        bytes_ = std::make_unique_for_overwrite<std::uint8_t[]>(snapshot_byte_limit);
    }
    auto* const destination = bytes_.get() + arena_bytes_;
    std::ranges::copy(bytes, destination);
    arena_bytes_ += bytes.size();
    snapshot_bytes_ += bytes.size();
    bytes = {destination, bytes.size()};
    return true;
}

bool ClimateD3D12Capture::retain(CopiedNativeBytes& copy)
{
    return retain(copy.bytes);
}

bool ClimateD3D12Capture::retain(std::span<const std::uint64_t>& lists)
{
    if (!executed_lists_.empty() || lists.size() > (snapshot_byte_limit - snapshot_bytes_) / sizeof(std::uint64_t)) {
        return false;
    }
    if (lists.empty()) {
        lists = {};
        return true;
    }
    executed_lists_.assign(lists.begin(), lists.end());
    snapshot_bytes_ += lists.size_bytes();
    lists = executed_lists_;
    return true;
}

bool ClimateD3D12Capture::expects_ordinal(std::uint64_t ordinal) const noexcept
{
    return !closed_ && events_.size() < max_capture_events && ordinal != 0
        && (events_.empty() || (last_ordinal_ != std::numeric_limits<std::uint64_t>::max()
                               && ordinal == last_ordinal_ + 1));
}

bool ClimateD3D12Capture::append(ClimateD3D12Event event)
{
    if (closed_) {
        return false;
    }
    if (event.valueless_by_exception()) {
        closed_ = true;
        return false;
    }

    using Start = ClimateCaptured<NativeClimateD3D12UploadCall>;
    const auto ordinal = std::visit([](const auto& value) { return value.ordinal; }, event);
    if (!expects_ordinal(ordinal) || (events_.empty() && !std::holds_alternative<Start>(event))) {
        closed_ = true;
        return false;
    }

    const auto snapshot = [this](auto& value) {
        auto& payload = value.payload;
        using Payload = std::decay_t<decltype(payload)>;
        const auto keep = [this](auto&... ranges) { return (retain(ranges) && ...); };
        if constexpr (std::is_same_v<Payload, NativeClimateD3D12UploadCall>) {
            return keep(payload.owner, payload.graphics_texture, payload.source);
        } else if constexpr (std::is_same_v<Payload, ClimateStagingAllocated>) {
            return keep(payload.descriptor);
        } else if constexpr (std::is_same_v<Payload, ClimateStagingValidated>) {
            return keep(payload.pool, payload.selected_slot, payload.buffer_owner,
                        payload.buffer, payload.footprint_group, payload.layout);
        } else if constexpr (std::is_same_v<Payload, ClimateCopyRecorded>) {
            return keep(payload.graphics, payload.context, payload.list,
                        payload.copy.destination, payload.copy.source, payload.copy.staging_bytes);
        } else if constexpr (std::is_same_v<Payload, NativeClimateD3D12TimelineCopy>) {
            return keep(payload.context, payload.texture, payload.timeline, payload.slot_owner,
                        payload.entry, payload.previous_entry);
        } else if constexpr (std::is_same_v<Payload, ClimateListsExecuted>) {
            return keep(payload.queue, payload.list, payload.lists);
        } else if constexpr (std::is_same_v<Payload, NativeClimateTextureCopy>) {
            return keep(payload.named_reference, payload.path_string, payload.path_text,
                        payload.owner, payload.file_texture, payload.graphics_texture);
        } else if constexpr (std::is_same_v<Payload, NativeClimateD3D12FencePoll>) {
            return keep(payload.entry, payload.timeline);
        } else {
            static_assert(std::is_same_v<Payload, std::monostate>
                || std::is_same_v<Payload, ClimateCaptureInvalidation>
                || std::is_same_v<Payload, ClimateStagingReserve>
                || std::is_same_v<Payload, ClimateStagingAdvance>
                || std::is_same_v<Payload, ClimateListClosed>
                || std::is_same_v<Payload, ClimateFenceSignalled>
                || std::is_same_v<Payload, ClimateTextureLoadResult>
                || std::is_same_v<Payload, ClimateFenceValueReturned>);
            return true;
        }
    };
    try {
        if (std::visit(snapshot, event)) {
            events_.push_back(std::move(event));
            last_ordinal_ = ordinal;
            return true;
        }
    } catch (const std::bad_alloc&) {
        // A partial copy can never qualify the window.
    }
    closed_ = true;
    return false;
}

std::optional<OriginalClimateMap> ClimateD3D12Capture::finish(
    std::span<const std::uint8_t> baseline, std::uint64_t captured_through, bool lossless)
{
    if (closed_) {
        return std::nullopt;
    }
    closed_ = true;
    try {
        return OriginalClimateMap::replay_d3d12_capture(baseline, events_, captured_through, lossless);
    } catch (const std::bad_alloc&) {
        return std::nullopt;
    }
}

bool ClimateD3D12RequestCapture::refuse() noexcept
{
    phase_ = Phase::closed;
    return false;
}

bool ClimateD3D12RequestCapture::begin(const ClimateCaptured<NativeClimateLoadRequest>& request,
                                      NativeRangeReader read, void* context) noexcept
{
    if (phase_ != Phase::idle) {
        return refuse();
    }
    const auto& entry = request.payload;
    if (!read || request.ordinal == 0 || entry.frame.thread == 0 || entry.frame.invocation == 0
        || entry.image_base == 0 || entry.owner_argument == 0 || entry.return_rva != climate_worker_return) {
        return false;
    }
    const ClimateRangeCopy copy{read, context};
    std::array<std::uint8_t, 0xb> descriptor{};
    ClimatePathCopy path;
    if (!copy(entry.descriptor_argument, descriptor)
        || !path.capture(copy, native_bytes::value_at<std::uint64_t>(descriptor, 0))) {
        return false;
    }
    frame_ = entry.frame;
    requested_at_ = request.ordinal;
    image_base_ = entry.image_base;
    texture_.owner = entry.owner_argument;
    phase_ = Phase::requested;
    return true;
}

bool ClimateD3D12RequestCapture::observe_upload(
    const ClimateCaptured<NativeClimateInitialData>& observation, NativeRangeReader read, void* context)
{
    const auto& entry = observation.payload;
    if (phase_ != Phase::requested || entry.frame != frame_ || entry.factory_return_rva != worker_factory_return
        || entry.return_rva != climate_initial_data_return || entry.generation == 0 || entry.upload_id == 0
        || observation.ordinal <= requested_at_ || observation.ordinal - requested_at_ >= max_capture_events
        || !capture_.expects_ordinal(observation.ordinal)) {
        return refuse();
    }

    const ClimateRangeCopy copy{read, context};
    std::array<std::uint8_t, 0x38> owner{};
    std::array<std::uint8_t, 0x18> graphics{};
    std::array<std::uint8_t, 0x10> source{};
    if (entry.receiver_argument == 0 || entry.source_argument == 0 || !copy(texture_.owner, owner)
        || native_bytes::value_at<std::uint64_t>(owner, 0x30) != entry.receiver_argument
        || !copy(entry.receiver_argument, graphics) || !copy(entry.source_argument, source)
        || native_bytes::value_at<std::uint64_t>(source, 8) != 0) {
        return refuse();
    }
    const NativeClimateD3D12UploadCall upload{
        image_base_, entry.generation, entry.upload_id, entry.return_rva, entry.receiver_argument, entry.source_argument,
        {texture_.owner, owner}, {entry.receiver_argument, graphics}, {entry.source_argument, source}
    };
    if (!matches_upload_objects(texture_.owner, upload) || !capture_.append(ClimateCaptured{observation.ordinal, upload})) {
        return refuse();
    }
    texture_.graphics_texture = entry.receiver_argument;
    texture_.generation = entry.generation;
    upload_id_ = entry.upload_id;
    phase_ = Phase::capturing;
    return true;
}

bool ClimateD3D12RequestCapture::expects_staging(
    StagingPhase phase, ClimateWorkerFrame frame, std::uint64_t ordinal) const noexcept
{
    return phase_ == Phase::capturing && staging_phase_ == phase && frame == frame_ && capture_.expects_ordinal(ordinal);
}

bool ClimateD3D12RequestCapture::observe_context_acquired(
    const ClimateCaptured<NativeClimateContextAcquired>& observation, NativeRangeReader read, void* context)
{
    const auto& acquired = observation.payload;
    if (!expects_staging(StagingPhase::pending, acquired.frame, observation.ordinal) || staging_context_ != 0
        || acquired.return_rva != owned_context_return || acquired.command_context == 0) {
        return refuse();
    }
    const ClimateRangeCopy copy{read, context};
    if (copy_pointer(copy, acquired.stack_pointer, 0x60c8) != image_base_ + climate_initial_data_return
        || copy_pointer(copy, acquired.command_context, 0) != image_base_ + context_table
        || !capture_.append(ClimateCaptured{observation.ordinal, std::monostate{}})) {
        return refuse();
    }
    upload_stack_ = acquired.stack_pointer;
    staging_context_ = acquired.command_context;
    return true;
}

bool ClimateD3D12RequestCapture::observe_staging_reserve(
    const ClimateCaptured<NativeClimateStagingReserve>& observation, NativeRangeReader read, void* context)
{
    const auto& reserve = observation.payload;
    if (!expects_staging(StagingPhase::pending, reserve.frame, observation.ordinal) || staging_context_ == 0
        || reserve.instruction_rva != staging_reserve_rva || reserve.caller_return_rva != staging_reserve_return
        || reserve.byte_count == 0 || reserve.buffer_owner == 0) {
        return refuse();
    }
    const ClimateRangeCopy copy{read, context};
    const auto cursor = copy_pointer(copy, reserve.stack_frame, 0x48);
    const auto buffer = copy_staging_buffer(copy, image_base_, cursor ? copy_pointer(copy, reserve.buffer_owner, 0x30) : 0);
    if (!buffer.contains(reserve.first_byte, reserve.byte_count)) {
        return refuse();
    }
    const ClimateStagingReserve recorded{
        reserve.instruction_rva, reserve.caller_return_rva, cursor, reserve.buffer_owner,
        buffer.resource, reserve.first_byte, reserve.byte_count
    };
    if (!capture_.append(ClimateCaptured{observation.ordinal, recorded})) {
        return refuse();
    }
    reserve_ = recorded;
    staging_buffer_ = buffer.address;
    staging_phase_ = StagingPhase::reserved;
    return true;
}

bool ClimateD3D12RequestCapture::observe_staging_advance(
    const ClimateCaptured<NativeClimateStagingAdvance>& observation, NativeRangeReader read, void* context)
{
    const auto& advance = observation.payload;
    if (!expects_staging(StagingPhase::reserved, advance.frame, observation.ordinal)
        || advance.instruction_rva != staging_advance_rva || advance.cursor_owner != reserve_.cursor_owner
        || advance.buffer_owner != reserve_.buffer_owner
        || advance.next_byte != std::uint64_t{reserve_.first_byte} + reserve_.byte_count
        || copy_pointer({read, context}, advance.cursor_owner, 0x10) != reserve_.buffer_owner) {
        return refuse();
    }
    const ClimateStagingAdvance recorded{
        advance.instruction_rva, advance.cursor_owner, advance.buffer_owner, advance.next_byte
    };
    if (!capture_.append(ClimateCaptured{observation.ordinal, recorded})) {
        return refuse();
    }
    staging_phase_ = StagingPhase::advanced;
    return true;
}

bool ClimateD3D12RequestCapture::observe_staging_allocation(
    const ClimateCaptured<NativeClimateStagingAllocationReturn>& observation, NativeRangeReader read, void* context)
{
    using native_bytes::value_at;
    const auto& result = observation.payload;
    if (!expects_staging(StagingPhase::advanced, result.frame, observation.ordinal)
        || result.return_rva != staging_allocation_return || result.result != 1
        || result.command_context != staging_context_ || result.stack_pointer != upload_stack_) {
        return refuse();
    }
    const ClimateRangeCopy copy{read, context};
    const auto pool_address = copy_pointer(copy, result.command_context, 0x538);
    // The allocator's RDX output is distinct from its fifth argument.
    const auto descriptor_address = native_offset(upload_stack_, 0x70);
    std::array<std::uint8_t, 0x3c> pool{};
    std::array<std::uint8_t, 0x20> descriptor{};
    if (!copy(pool_address, pool) || value_at<std::uint64_t>(pool, 0) != image_base_ + staging_pool_table
        || value_at<std::uint64_t>(pool, 0x10) != result.command_context || !copy(descriptor_address, descriptor)
        || value_at<std::uint64_t>(descriptor, 0x18) != reserve_.buffer_owner) {
        return refuse();
    }
    const auto pointer = value_at<std::uint64_t>(descriptor, 0);
    const auto index = value_at<std::uint32_t>(descriptor, 8);
    const auto slot = native_offset(value_at<std::uint64_t>(pool, 0x18), std::uint64_t{index} * 0x20);
    const ClimateStagingAllocated recorded{result.return_rva, true, pool_address, {descriptor_address, descriptor}};
    if (pointer == 0 || slot == 0 || index >= value_at<std::uint32_t>(pool, 0x20)
        || !capture_.append(ClimateCaptured{observation.ordinal, recorded})) {
        return refuse();
    }
    staging_pool_ = pool_address;
    staging_descriptor_ = descriptor_address;
    staging_pointer_ = pointer;
    staging_slot_ = slot;
    staging_slot_index_ = index;
    staging_phase_ = StagingPhase::allocated;
    return true;
}

bool ClimateD3D12RequestCapture::observe_staging_copy(
    const ClimateCaptured<NativeClimateStagingCopyReturn>& observation)
{
    const auto& result = observation.payload;
    if (!expects_staging(StagingPhase::allocated, result.frame, observation.ordinal)
        || result.return_rva != staging_copy_return || result.command_context != staging_context_
        || result.graphics_texture != texture_.graphics_texture || result.stack_pointer != upload_stack_
        || !capture_.append(ClimateCaptured{observation.ordinal, std::monostate{}})) {
        return refuse();
    }
    staging_phase_ = StagingPhase::copied;
    return true;
}

bool ClimateD3D12RequestCapture::observe_staging_map(const ClimateCaptured<NativeClimateStagingMapReturn>& observation)
{
    const auto& result = observation.payload;
    if (!expects_staging(StagingPhase::copied, result.frame, observation.ordinal)
        || result.return_rva != staging_map_return || result.descriptor != staging_descriptor_ || result.slot != staging_slot_
        || native_offset(result.mapped_base, reserve_.first_byte) != staging_pointer_
        || !capture_.append(ClimateCaptured{observation.ordinal, std::monostate{}})) {
        return refuse();
    }
    staging_mapped_base_ = result.mapped_base;
    staging_phase_ = StagingPhase::mapped;
    return true;
}

bool ClimateD3D12RequestCapture::observe_staging_validation(
    const ClimateCaptured<NativeClimateStagingValidationReturn>& observation, NativeRangeReader read, void* context)
{
    using native_bytes::value_at;
    const auto& result = observation.payload;
    if (!expects_staging(StagingPhase::mapped, result.frame, observation.ordinal)
        || result.return_rva != staging_validation_return || result.result != 1
        || result.command_context != staging_context_) {
        return refuse();
    }

    const ClimateRangeCopy copy{read, context};
    std::array<std::uint8_t, 0xc> descriptor{};
    std::array<std::uint8_t, 0x3c> pool{};
    std::array<std::uint8_t, 0x20> slot{};
    if (copy_pointer(copy, result.stack_pointer, 0x80) != staging_slot_
        || !copy(staging_descriptor_, descriptor) || value_at<std::uint64_t>(descriptor, 0) != 0
        || value_at<std::uint32_t>(descriptor, 8) != staging_slot_index_
        || copy_pointer(copy, staging_context_, 0x538) != staging_pool_ || !copy(staging_pool_, pool)
        || value_at<std::uint64_t>(pool, 0) != image_base_ + staging_pool_table
        || value_at<std::uint64_t>(pool, 0x10) != staging_context_
        || staging_slot_index_ >= value_at<std::uint32_t>(pool, 0x20)
        || native_offset(value_at<std::uint64_t>(pool, 0x18), std::uint64_t{staging_slot_index_} * 0x20) != staging_slot_
        || !copy(staging_slot_, slot) || value_at<std::uint64_t>(slot, 0) != texture_.owner
        || value_at<std::uint64_t>(slot, 8) != reserve_.buffer_owner || slot[0x18] != 0
        || value_at<std::uint32_t>(slot, 0x10) != reserve_.byte_count
        || value_at<std::uint32_t>(slot, 0x14) != reserve_.first_byte) {
        return refuse();
    }

    std::array<std::uint8_t, 0x38> buffer_owner{};
    std::array<std::uint8_t, 0xe0> buffer{};
    if (!copy(reserve_.buffer_owner, buffer_owner)) {
        return refuse();
    }
    const auto buffer_address = value_at<std::uint64_t>(buffer_owner, 0x30);
    if (buffer_address != staging_buffer_ || !copy(buffer_address, buffer)
        || value_at<std::uint64_t>(buffer, 0) != image_base_ + staging_buffer_table
        || value_at<std::uint64_t>(buffer, 0xd8) != reserve_.resource
        || value_at<std::uint64_t>(buffer, 0xc8) != staging_mapped_base_) {
        return refuse();
    }

    std::array<std::uint8_t, 0x10> footprint{};
    std::array<std::uint8_t, 0x28> layout{};
    const auto index = value_at<std::uint32_t>(slot, 0x1c);
    const auto footprint_address = native_offset(value_at<std::uint64_t>(pool, 0x30), std::uint64_t{index} * 0x10);
    if (index >= value_at<std::uint32_t>(pool, 0x38)
        || !copy(footprint_address, footprint) || value_at<std::uint32_t>(footprint, 8) != 1) {
        return refuse();
    }
    const auto layout_address = value_at<std::uint64_t>(footprint, 0);
    if (!copy(layout_address, layout) || value_at<std::uint32_t>(layout, 0) != 0) {
        return refuse();
    }
    const ClimateStagingValidated recorded{
        result.return_rva, staging_map_return, true, staging_descriptor_, staging_pointer_, staging_mapped_base_,
        {staging_pool_, pool}, {staging_slot_, slot}, {reserve_.buffer_owner, buffer_owner},
        {buffer_address, buffer}, {footprint_address, footprint}, {layout_address, layout}
    };
    if (!capture_.append(ClimateCaptured{observation.ordinal, recorded})) {
        return refuse();
    }
    staging_layout_ = layout;
    staging_phase_ = StagingPhase::validated;
    return true;
}

bool ClimateD3D12RequestCapture::observe_copy_call(
    const ClimateCaptured<NativeClimateCopyCall>& observation, NativeRangeReader read, void* context)
{
    using native_bytes::value_at;
    const auto& call = observation.payload;
    if (!expects_staging(StagingPhase::validated, call.frame, observation.ordinal)
        || call.instruction_rva != copy_call_rva || call.command_context != staging_context_
        || call.target == 0 || call.list_receiver == 0 || call.recording_generation == 0
        || call.destination_x != 0 || call.destination_y != 0 || call.destination == 0
        || call.destination != native_offset(call.stack_pointer, 0xa8)) {
        return refuse();
    }

    const ClimateRangeCopy copy{read, context};
    if (copy_pointer(copy, call.stack_pointer, 0x108) != image_base_ + copy_dispatch_return_rva) {
        return refuse();
    }
    std::array<std::uint8_t, 0x18> stack_arguments{};
    if (!copy(native_offset(call.stack_pointer, 0x20), stack_arguments)
        || value_at<std::uint32_t>(stack_arguments, 0) != 0
        || value_at<std::uint64_t>(stack_arguments, 0x10) != 0) {
        return refuse();
    }
    const auto source_address = value_at<std::uint64_t>(stack_arguments, 8);
    if (source_address == 0 || source_address != native_offset(call.stack_pointer, 0x78)) {
        return refuse();
    }

    std::array<std::uint8_t, 0x8c8> command_context{};
    std::array<std::uint8_t, 0x10> list{};
    if (!copy(staging_context_, command_context) || value_at<std::uint64_t>(command_context, 0) != image_base_ + context_table
        || value_at<std::uint64_t>(command_context, 0x538) != staging_pool_) {
        return refuse();
    }
    const auto list_address = value_at<std::uint64_t>(command_context, 0x8c0);
    if (!copy(list_address, list) || value_at<std::uint64_t>(list, 0) == 0
        || value_at<std::uint64_t>(list, 8) != call.list_receiver) {
        return refuse();
    }
    if (!matches_com_call(copy, call.list_receiver, 0x80, call.target)) {
        return refuse();
    }

    std::array<std::uint8_t, 0x108> graphics{};
    std::array<std::uint8_t, 0x14> destination{};
    std::array<std::uint8_t, 0x2c> source{};
    if (copy_pointer(copy, texture_.owner, 0x30) != texture_.graphics_texture
        || !copy(texture_.graphics_texture, graphics) || value_at<std::uint64_t>(graphics, 0) != image_base_ + graphics_table
        || value_at<std::uint64_t>(graphics, 0x10) != texture_.owner
        || !copy(call.destination, destination) || !copy(source_address, source)) {
        return refuse();
    }

    const auto destination_resource = value_at<std::uint64_t>(graphics, 0x100);
    NativeClimateD3D12CopyBytes copy_bytes{
        observation.ordinal, {call.destination, destination}, {source_address, source}, 0, 0, 0, 0,
        reserve_.resource, 0, 0, {}
    };
    const auto footprint = climate_copy_footprint(copy_bytes, destination_resource);
    const auto reserved_end = std::uint64_t{reserve_.first_byte} + reserve_.byte_count;
    if (!footprint || !matches_copy_layout(source, staging_layout_, reserve_.first_byte)
        || footprint->offset < reserve_.first_byte || footprint->offset > reserved_end
        || footprint->byte_count > reserved_end - footprint->offset
        || footprint->byte_count > ClimateD3D12Capture::snapshot_byte_limit) {
        return refuse();
    }

    std::array<std::uint8_t, 0xe0> buffer{};
    if (copy_pointer(copy, reserve_.buffer_owner, 0x30) != staging_buffer_ || !copy(staging_buffer_, buffer)
        || value_at<std::uint64_t>(buffer, 0) != image_base_ + staging_buffer_table
        || value_at<std::uint64_t>(buffer, 0xc8) != staging_mapped_base_
        || value_at<std::uint64_t>(buffer, 0xd8) != reserve_.resource
        || value_at<std::uint32_t>(buffer, 0xb4) < reserved_end) {
        return refuse();
    }
    copy_bytes.staging_first_byte = footprint->offset;
    copy_bytes.staging_capture_address = native_offset(staging_mapped_base_, footprint->offset);
    const auto size = static_cast<std::size_t>(footprint->byte_count);
    const auto pixels = std::unique_ptr<std::uint8_t[]>(new (std::nothrow) std::uint8_t[size]);
    if (!pixels || !copy(copy_bytes.staging_capture_address, {pixels.get(), size})) {
        return refuse();
    }
    copy_bytes.staging_bytes = {pixels.get(), size};

    const ClimateCopyRecorded recorded{
        copy_return_rva, copy_dispatch_return_rva, call.list_receiver, upload_id_, call.recording_generation,
        destination_resource, {texture_.graphics_texture, graphics}, {staging_context_, command_context},
        {list_address, list}, copy_bytes
    };
    if (!capture_.append(ClimateCaptured{observation.ordinal, recorded})) {
        return refuse();
    }
    copy_stack_pointer_ = call.stack_pointer;
    destination_resource_ = destination_resource;
    list_holder_ = list_address;
    base_list_ = value_at<std::uint64_t>(list, 0);
    graphics_list_ = call.list_receiver;
    recording_generation_ = call.recording_generation;
    queue_ = value_at<std::uint64_t>(command_context, 0x20);
    timeline_ = value_at<std::uint64_t>(command_context, 0x5b0);
    timeline_value_ = value_at<std::uint64_t>(command_context, 0x5b8);
    staging_phase_ = StagingPhase::calling;
    return true;
}

bool ClimateD3D12RequestCapture::observe_copy_return(const ClimateCaptured<NativeClimateCopyReturn>& observation)
{
    const auto& result = observation.payload;
    if (!expects_staging(StagingPhase::calling, result.frame, observation.ordinal)
        || result.return_rva != copy_return_rva || result.command_context != staging_context_
        || result.stack_pointer != copy_stack_pointer_
        || !capture_.append(ClimateCaptured{observation.ordinal, std::monostate{}})) {
        return refuse();
    }
    staging_phase_ = StagingPhase::recorded;
    return true;
}

bool ClimateD3D12RequestCapture::expects_timeline(
    TimelinePhase phase, ClimateWorkerFrame frame, std::uint64_t ordinal) const noexcept
{
    return timeline_phase_ == phase && expects_staging(StagingPhase::recorded, frame, ordinal);
}

bool ClimateD3D12RequestCapture::observe_record_return(
    const ClimateCaptured<NativeClimateRecordReturn>& observation)
{
    const auto& result = observation.payload;
    if (!expects_timeline(TimelinePhase::waiting, result.frame, observation.ordinal)
        || result.return_rva != record_wrapper_return || result.result != 1
        || result.command_context != staging_context_ || result.stack_pointer != upload_stack_
        || !capture_.append(ClimateCaptured{observation.ordinal, std::monostate{}})) {
        return refuse();
    }
    timeline_phase_ = TimelinePhase::recording_returned;
    return true;
}

bool ClimateD3D12RequestCapture::copy_timeline_entry(
    NativeRangeReader read, void* context, TimelineSnapshot& snapshot) const noexcept
{
    using native_bytes::value_at;
    const ClimateRangeCopy copy{read, context};
    if (timeline_ == 0 || queue_ == 0 || timeline_value_ == 0
        || timeline_value_ > std::uint64_t{std::numeric_limits<std::int64_t>::max()}
        || !copy(staging_context_, snapshot.context)
        || value_at<std::uint64_t>(snapshot.context, 0) != image_base_ + context_table || snapshot.context[0x10] != 0
        || value_at<std::uint64_t>(snapshot.context, 0x20) != queue_
        || value_at<std::uint64_t>(snapshot.context, 0x538) != staging_pool_
        || value_at<std::uint64_t>(snapshot.context, 0x5b0) != timeline_
        || value_at<std::uint64_t>(snapshot.context, 0x5b8) != timeline_value_
        || value_at<std::uint64_t>(snapshot.context, 0x7f0) != 0
        || copy_pointer(copy, texture_.owner, 0x30) != texture_.graphics_texture
        || !copy(texture_.graphics_texture, snapshot.texture)
        || value_at<std::uint64_t>(snapshot.texture, 0) != image_base_ + graphics_table
        || value_at<std::uint64_t>(snapshot.texture, 0x10) != texture_.owner
        || !copy(timeline_, snapshot.timeline)
        || value_at<std::uint64_t>(snapshot.timeline, 0) != image_base_ + fence_table
        || value_at<std::uint64_t>(snapshot.timeline, 8) != queue_
        || !copy(queue_, snapshot.owner)
        || value_at<std::uint64_t>(snapshot.owner, 0) != image_base_ + queue_table) {
        return false;
    }
    snapshot.slot = value_at<std::uint16_t>(snapshot.owner, 0x4c);
    if (snapshot.slot == 0xffff || snapshot.slot >= value_at<std::uint32_t>(snapshot.texture, 0x28)) {
        return false;
    }
    snapshot.entry_address = native_offset(value_at<std::uint64_t>(snapshot.texture, 0x20),
                                           std::uint64_t{snapshot.slot} * 0x10);
    return (timeline_entry_ == 0 || (snapshot.entry_address == timeline_entry_ && snapshot.slot == timeline_slot_))
        && copy(snapshot.entry_address, snapshot.entry);
}

bool ClimateD3D12RequestCapture::observe_timeline_merge(
    const ClimateCaptured<NativeClimateTimelineMergeCall>& observation, NativeRangeReader read, void* context)
{
    const auto& call = observation.payload;
    if (!expects_timeline(TimelinePhase::recording_returned, call.frame, observation.ordinal)
        || call.instruction_rva != timeline_merge_rva || call.command_context != staging_context_
        || call.stack_pointer != upload_stack_ || call.graphics_texture != texture_.graphics_texture
        || call.timeline_argument == 0 || call.timeline_argument != native_offset(staging_context_, 0x5b0)
        || call.timeline_generation == 0) {
        return refuse();
    }
    TimelineSnapshot before;
    if (!copy_timeline_entry(read, context, before)
        || !capture_.append(ClimateCaptured{observation.ordinal, std::monostate{}})) {
        return refuse();
    }
    timeline_entry_ = before.entry_address;
    timeline_slot_ = before.slot;
    timeline_generation_ = call.timeline_generation;
    previous_timeline_entry_ = before.entry;
    timeline_phase_ = TimelinePhase::merging;
    return true;
}

bool ClimateD3D12RequestCapture::observe_timeline_index(const ClimateCaptured<NativeClimateTimelineIndex>& observation)
{
    const auto& index = observation.payload;
    if (!expects_timeline(TimelinePhase::merging, index.frame, observation.ordinal)
        || index.instruction_rva != timeline_index_rva || index.command_context != staging_context_
        || index.stack_pointer != upload_stack_ || index.graphics_texture != texture_.graphics_texture
        || index.index != timeline_slot_
        || !capture_.append(ClimateCaptured{observation.ordinal, std::monostate{}})) {
        return refuse();
    }
    timeline_phase_ = TimelinePhase::index_returned;
    return true;
}

bool ClimateD3D12RequestCapture::observe_timeline_store(
    const ClimateCaptured<NativeClimateTimelineIndex>& observation, NativeRangeReader read, void* context)
{
    using native_bytes::value_at;
    const auto& index = observation.payload;
    if (!expects_timeline(TimelinePhase::index_returned, index.frame, observation.ordinal)
        || index.instruction_rva != timeline_stored_rva || index.command_context != staging_context_
        || index.stack_pointer != upload_stack_ || index.graphics_texture != texture_.graphics_texture
        || index.index != timeline_slot_) {
        return refuse();
    }
    TimelineSnapshot after;
    if (!copy_timeline_entry(read, context, after) || value_at<std::uint16_t>(after.texture, 0xaa) != timeline_slot_
        || value_at<std::uint64_t>(after.entry, 0) != timeline_) {
        return refuse();
    }
    const auto previous_timeline = value_at<std::uint64_t>(previous_timeline_entry_, 0);
    const auto previous_value = value_at<std::uint64_t>(previous_timeline_entry_, 8);
    constexpr auto max_value = std::uint64_t{std::numeric_limits<std::int64_t>::max()};
    const auto retained = value_at<std::uint64_t>(after.entry, 8);
    const auto expected = previous_timeline != 0 && previous_value <= max_value
        ? std::max(timeline_value_, previous_value) : timeline_value_;
    if (retained != expected || (retained > timeline_value_ && previous_timeline != timeline_)) {
        return refuse();
    }
    const NativeClimateD3D12TimelineCopy recorded{
        upload_id_, owned_context_return, staging_copy_return, record_wrapper_return, timeline_index_rva, true,
        staging_context_, staging_context_, texture_.graphics_texture, staging_context_ + 0x5b0,
        timeline_generation_, {staging_context_, after.context}, {texture_.graphics_texture, after.texture},
        {timeline_, after.timeline}, {queue_, after.owner}, {timeline_entry_, after.entry},
        {timeline_entry_, previous_timeline_entry_}
    };
    if (!capture_.append(ClimateCaptured{observation.ordinal, recorded})) {
        return refuse();
    }
    retained_value_ = retained;
    timeline_phase_ = TimelinePhase::stored;
    return true;
}

bool ClimateD3D12RequestCapture::expects_submission(
    SubmissionPhase phase, ClimateWorkerFrame frame, std::uint64_t ordinal) const noexcept
{
    return submission_phase_ == phase && expects_staging(StagingPhase::recorded, frame, ordinal);
}

bool ClimateD3D12RequestCapture::observe_close_call(
    const ClimateCaptured<NativeClimateCloseCall>& observation, NativeRangeReader read, void* context)
{
    using native_bytes::value_at;
    const auto& call = observation.payload;
    if (!expects_submission(SubmissionPhase::awaiting_close, call.frame, observation.ordinal)
        || timeline_phase_ != TimelinePhase::stored || call.instruction_rva != close_call_rva || call.command_context != staging_context_
        || call.receiver != graphics_list_ || call.table == 0) {
        return refuse();
    }
    const ClimateRangeCopy copy{read, context};
    std::array<std::uint8_t, 0x10> list{};
    if (copy_pointer(copy, call.stack_pointer, 0x38) != image_base_ + close_dispatch_return_rva
        || copy_pointer(copy, call.stack_pointer, 0x98) != image_base_ + upload_close_return_rva
        || copy_pointer(copy, staging_context_, 0) != image_base_ + context_table
        || copy_pointer(copy, staging_context_, 0x8c0) != list_holder_
        || !copy(list_holder_, list) || value_at<std::uint64_t>(list, 0) != base_list_
        || value_at<std::uint64_t>(list, 8) != graphics_list_
        || copy_pointer(copy, call.receiver, 0) != call.table || copy_pointer(copy, call.table, 0x48) == 0
        || !capture_.append(ClimateCaptured{observation.ordinal, std::monostate{}})) {
        return refuse();
    }
    submission_stack_ = call.stack_pointer;
    submission_phase_ = SubmissionPhase::closing;
    return true;
}

bool ClimateD3D12RequestCapture::observe_execute_call(
    const ClimateCaptured<NativeClimateExecuteCall>& observation, NativeRangeReader read, void* context)
{
    using native_bytes::value_at;
    constexpr std::uint32_t inline_lists = 8;
    const auto& call = observation.payload;
    if (!expects_submission(SubmissionPhase::closed, call.frame, observation.ordinal)
        || call.instruction_rva != execute_call_rva || call.command_context != staging_context_
        || call.queue == 0 || call.queue != queue_ || call.receiver == 0 || call.target == 0
        || call.recording_generation != recording_generation_
        || call.lists == 0 || call.count == 0 || call.count > execute_list_limit || timeline_ == 0
        || timeline_value_ == 0 || timeline_value_ > std::uint64_t{std::numeric_limits<std::int64_t>::max()}) {
        return refuse();
    }
    const ClimateRangeCopy copy{read, context};
    if (copy_pointer(copy, call.stack_pointer, 0xb8) != image_base_ + execute_dispatch_return_rva) {
        return refuse();
    }

    std::array<std::uint8_t, 0x10> list_header{};
    std::array<std::uint8_t, 0x8d4> command_context{};
    if (!copy(native_offset(call.stack_pointer, 0x20), list_header)
        || value_at<std::uint64_t>(list_header, 0) != call.lists
        || value_at<std::uint32_t>(list_header, 8) != call.count
        || value_at<std::uint32_t>(list_header, 0xc) < call.count
        || (call.count <= inline_lists) != (call.lists == native_offset(call.stack_pointer, 0x30))
        || !copy(staging_context_, command_context) || value_at<std::uint64_t>(command_context, 0) != image_base_ + context_table
        || value_at<std::uint64_t>(command_context, 0x20) != queue_
        || value_at<std::uint64_t>(command_context, 0x5b0) != timeline_
        || value_at<std::uint64_t>(command_context, 0x5b8) != timeline_value_
        || value_at<std::uint64_t>(command_context, 0x7f0) != 0
        || value_at<std::uint64_t>(command_context, 0x8c0) != list_holder_
        || value_at<std::uint32_t>(command_context, 0x8d0) != call.count - 1) {
        return refuse();
    }

    std::array<std::uint8_t, 0x3f0> queue{};
    std::array<std::uint8_t, 0x10> list{};
    if (!copy(queue_, queue) || value_at<std::uint64_t>(queue, 0) != image_base_ + queue_table
        || queue[0x4e] != 2 || value_at<std::uint64_t>(queue, 0x118) != timeline_
        || value_at<std::uint64_t>(queue, 0x3e8) != call.receiver
        || !matches_com_call(copy, call.receiver, 0x50, call.target)
        || !copy(list_holder_, list) || value_at<std::uint64_t>(list, 0) != base_list_
        || value_at<std::uint64_t>(list, 8) != graphics_list_) {
        return refuse();
    }
    std::array<std::uint64_t, execute_list_limit> lists{};
    if (!copy_execute_lists(copy, call.lists, call.count, lists)) {
        return refuse();
    }
    for (std::size_t i = 0; i < call.count; ++i) {
        if ((lists[i] == base_list_) != (i + 1 == call.count)) {
            return refuse();
        }
    }
    const ClimateListsExecuted executed{
        execute_return_rva, execute_dispatch_return_rva, call.receiver, call.recording_generation,
        {queue_, queue}, {list_holder_, list}, std::span(lists).first(call.count)
    };
    if (!capture_.append(ClimateCaptured{observation.ordinal, executed})) {
        return refuse();
    }
    native_queue_ = call.receiver;
    submission_stack_ = call.stack_pointer;
    submission_phase_ = SubmissionPhase::executing;
    return true;
}

bool ClimateD3D12RequestCapture::observe_signal_call(
    const ClimateCaptured<NativeClimateSignalCall>& observation, NativeRangeReader read, void* context)
{
    using native_bytes::value_at;
    const auto& call = observation.payload;
    if (!expects_submission(SubmissionPhase::executed, call.frame, observation.ordinal)
        || call.instruction_rva != signal_call_rva || call.queue != queue_ || call.timeline != timeline_
        || call.receiver != native_queue_ || call.fence == 0 || call.value != timeline_value_) {
        return refuse();
    }
    const ClimateRangeCopy copy{read, context};
    std::array<std::uint8_t, 0x40> timeline{};
    if (copy_pointer(copy, call.stack_pointer, 0x28) != image_base_ + signal_dispatch_return_rva
        || copy_pointer(copy, queue_, 0x118) != timeline_
        || copy_pointer(copy, queue_, 0x3e8) != native_queue_
        || !matches_com_call(copy, call.receiver, 0x70, call.target)
        || !copy(timeline_, timeline) || value_at<std::uint64_t>(timeline, 0) != image_base_ + fence_table
        || value_at<std::uint64_t>(timeline, 8) != queue_ || value_at<std::uint64_t>(timeline, 0x38) != call.fence
        || !capture_.append(ClimateCaptured{observation.ordinal, std::monostate{}})) {
        return refuse();
    }
    native_fence_ = call.fence;
    submission_stack_ = call.stack_pointer;
    submission_phase_ = SubmissionPhase::signalling;
    return true;
}

bool ClimateD3D12RequestCapture::observe_submission_return(
    const ClimateCaptured<NativeClimateSubmissionReturn>& observation)
{
    const auto& result = observation.payload;
    if (!expects_staging(StagingPhase::recorded, result.frame, observation.ordinal)
        || result.stack_pointer != submission_stack_) {
        return refuse();
    }
    if (submission_phase_ == SubmissionPhase::closing && result.return_rva == close_return_rva
        && result.owner == staging_context_ && result.result >= 0
        && capture_.append(ClimateCaptured{observation.ordinal,
            ClimateListClosed{result.return_rva, graphics_list_, result.result}})) {
        submission_phase_ = SubmissionPhase::closed;
        return true;
    }
    if (submission_phase_ == SubmissionPhase::executing && result.return_rva == execute_return_rva
        && result.owner == staging_context_ && capture_.append(ClimateCaptured{observation.ordinal, std::monostate{}})) {
        submission_phase_ = SubmissionPhase::executed;
        return true;
    }
    if (submission_phase_ == SubmissionPhase::signalling && result.return_rva == signal_return_rva
        && result.owner == queue_ && result.result >= 0
        && capture_.append(ClimateCaptured{observation.ordinal, ClimateFenceSignalled{
            result.return_rva, signal_dispatch_return_rva, native_queue_, native_fence_, timeline_value_, result.result
        }})) {
        submission_phase_ = SubmissionPhase::signalled;
        return true;
    }
    return refuse();
}

bool ClimateD3D12RequestCapture::observe_worker_return(
    const ClimateCaptured<NativeClimateWorkerReturn>& observation, NativeRangeReader read, void* context)
{
    const auto& returned = observation.payload;
    if (phase_ != Phase::capturing || submission_phase_ != SubmissionPhase::signalled
        || returned.frame != frame_ || returned.return_rva != climate_worker_return
        || returned.result != 1 || !capture_.expects_ordinal(observation.ordinal)) {
        return refuse();
    }

    const ClimateRangeCopy copy{read, context};
    std::array<std::uint8_t, 0x80> owner{};
    if (!copy(texture_.owner, owner) || native_bytes::value_at<std::uint64_t>(owner, 0x30) != texture_.graphics_texture) {
        return refuse();
    }
    auto lifetime = texture_;
    lifetime.file_texture = native_bytes::value_at<std::uint64_t>(owner, 0x78);
    const ClimateTextureLoadResult load{returned.return_rva, true, lifetime};
    if (lifetime.file_texture == 0 || !capture_.append(ClimateCaptured{observation.ordinal, load})) {
        return refuse();
    }
    texture_ = lifetime;
    phase_ = Phase::returned;
    return true;
}

bool ClimateD3D12RequestCapture::observe_name(
    const ClimateCaptured<NativeClimateNameStore>& observation, NativeRangeReader read, void* context)
{
    using native_bytes::value_at;
    const auto& store = observation.payload;
    if (phase_ != Phase::returned || store.next_rva != name_store_next_rva || store.owner_argument != texture_.owner
        || store.reference == 0 || store.reference > std::numeric_limits<std::uint64_t>::max() - 0x30
        || store.owner_slot != store.reference + 0x30 || !capture_.expects_ordinal(observation.ordinal)) {
        return refuse();
    }

    const ClimateRangeCopy copy{read, context};
    std::array<std::uint8_t, 0x38> reference{};
    std::array<std::uint8_t, 0x80> owner{};
    std::array<std::uint8_t, 0x30> file{};
    std::array<std::uint8_t, 0x108> graphics{};
    ClimatePathCopy path;
    if (!copy(store.reference, reference) || value_at<std::uint64_t>(reference, 0) != image_base_ + climate_reference_table
        || value_at<std::uint64_t>(reference, 0x30) != texture_.owner) {
        return refuse();
    }
    const auto path_address = value_at<std::uint64_t>(reference, 0x28);
    if (!path.capture(copy, path_address) || !copy(texture_.owner, owner)
        || value_at<std::uint64_t>(owner, 0x30) != texture_.graphics_texture
        || value_at<std::uint64_t>(owner, 0x78) != texture_.file_texture
        || !copy(texture_.file_texture, file) || !copy(texture_.graphics_texture, graphics)) {
        return refuse();
    }
    const NativeClimateTextureCopy named{
        image_base_, texture_.generation, {store.reference, reference}, {path_address, path.string_data},
        {path.text_address, path.text}, {texture_.owner, owner}, {texture_.file_texture, file},
        {texture_.graphics_texture, graphics}
    };
    if (qualify_climate_texture_owner({climate_worker_return, true, texture_}, named) != texture_
        || !capture_.append(ClimateCaptured{observation.ordinal, named})) {
        return refuse();
    }
    phase_ = Phase::named;
    return true;
}

bool ClimateD3D12RequestCapture::observe_fence_call(
    const ClimateCaptured<NativeClimateFenceCall>& observation, NativeRangeReader read, void* context)
{
    using native_bytes::value_at;
    const auto& call = observation.payload;
    if (phase_ != Phase::named || fence_phase_ != FencePhase::waiting
        || !capture_.expects_ordinal(observation.ordinal) || call.frame.thread == 0 || call.frame.invocation == 0
        || call.instruction_rva != fence_call_rva || call.timeline != timeline_ || call.receiver != native_fence_
        || call.timeline_generation != timeline_generation_ || call.table == 0) {
        return refuse();
    }
    const ClimateRangeCopy copy{read, context};
    std::array<std::uint8_t, 0x40> timeline{};
    if (copy_pointer(copy, call.stack_pointer, 0x28) != image_base_ + timeline_getter_return
        || !copy(timeline_, timeline) || value_at<std::uint64_t>(timeline, 0) != image_base_ + fence_table
        || value_at<std::uint64_t>(timeline, 8) != queue_ || value_at<std::uint64_t>(timeline, 0x38) != native_fence_
        || copy_pointer(copy, image_base_ + fence_table, 8) != image_base_ + fence_wrapper_rva
        || copy_pointer(copy, call.receiver, 0) != call.table || copy_pointer(copy, call.table, 0x40) == 0
        || !capture_.append(ClimateCaptured{observation.ordinal, std::monostate{}})) {
        return refuse();
    }
    fence_frame_ = call.frame;
    fence_stack_ = call.stack_pointer;
    fence_phase_ = FencePhase::calling;
    return true;
}

bool ClimateD3D12RequestCapture::observe_fence_result(const ClimateCaptured<NativeClimateFenceResult>& observation)
{
    const auto& result = observation.payload;
    if (phase_ != Phase::named || fence_phase_ != FencePhase::calling || result.frame != fence_frame_
        || !capture_.expects_ordinal(observation.ordinal) || result.return_rva != native_fence_return
        || result.stack_pointer != fence_stack_ || result.timeline != timeline_ || result.value > max_fence_value) {
        return refuse();
    }
    const bool reached = result.value >= retained_value_;
    const ClimateD3D12Event event = reached
        ? ClimateD3D12Event{ClimateCaptured{observation.ordinal,
            ClimateFenceValueReturned{result.return_rva, native_fence_, result.value}}}
        : ClimateD3D12Event{ClimateCaptured{observation.ordinal, std::monostate{}}};
    if (!capture_.append(event)) {
        return refuse();
    }
    fence_value_ = result.value;
    completed_at_ = reached ? observation.ordinal : 0;
    fence_phase_ = FencePhase::returned;
    return true;
}

bool ClimateD3D12RequestCapture::observe_fence_snapshot(
    const ClimateCaptured<NativeClimateFenceResult>& observation, NativeRangeReader read, void* context)
{
    using native_bytes::value_at;
    const auto& result = observation.payload;
    if (phase_ != Phase::named || fence_phase_ != FencePhase::returned || result.frame != fence_frame_
        || !capture_.expects_ordinal(observation.ordinal) || result.return_rva != timeline_getter_return
        || result.stack_pointer == 0 || result.stack_pointer != native_offset(fence_stack_, 0x30)
        || result.timeline != timeline_ || result.value != fence_value_) {
        return refuse();
    }
    if (completed_at_ == 0) {
        if (!capture_.append(ClimateCaptured{observation.ordinal, std::monostate{}})) {
            return refuse();
        }
        fence_phase_ = FencePhase::waiting;
        return true;
    }

    const ClimateRangeCopy copy{read, context};
    std::array<std::uint8_t, 0x40> timeline{};
    std::array<std::uint8_t, 0x80> owner{};
    std::array<std::uint8_t, 0x108> graphics{};
    std::array<std::uint8_t, 0x10> entry{};
    if (!copy(timeline_, timeline) || value_at<std::uint64_t>(timeline, 0) != image_base_ + fence_table
        || value_at<std::uint64_t>(timeline, 8) != queue_ || value_at<std::uint64_t>(timeline, 0x38) != native_fence_
        || value_at<std::uint64_t>(timeline, 0x30) != result.value
        || !copy(texture_.owner, owner) || value_at<std::uint64_t>(owner, 0x30) != texture_.graphics_texture
        || value_at<std::uint64_t>(owner, 0x78) != texture_.file_texture
        || !copy(texture_.graphics_texture, graphics) || value_at<std::uint64_t>(graphics, 0) != image_base_ + graphics_table
        || value_at<std::uint64_t>(graphics, 0x10) != texture_.owner || graphics[0xae] == 0
        || value_at<std::uint64_t>(graphics, 0x100) != destination_resource_
        || value_at<std::uint16_t>(graphics, 0xaa) != timeline_slot_
        || value_at<std::uint32_t>(graphics, 0x28) <= timeline_slot_
        || native_offset(value_at<std::uint64_t>(graphics, 0x20), std::uint64_t{timeline_slot_} * 0x10) != timeline_entry_
        || !copy(timeline_entry_, entry) || value_at<std::uint64_t>(entry, 0) != timeline_
        || value_at<std::uint64_t>(entry, 8) != retained_value_) {
        return refuse();
    }
    const NativeClimateD3D12FencePoll recorded{
        texture_, upload_id_, timeline_generation_, result.return_rva, native_fence_return, timeline_,
        native_fence_, result.value, {timeline_entry_, entry}, {timeline_, timeline}, completed_at_, observation.ordinal
    };
    if (!capture_.append(ClimateCaptured{observation.ordinal, recorded})) {
        return refuse();
    }
    fence_phase_ = FencePhase::complete;
    return true;
}

bool ClimateD3D12RequestCapture::append(ClimateD3D12Event event)
{
    using Upload = ClimateCaptured<NativeClimateD3D12UploadCall>;
    using Result = ClimateCaptured<ClimateTextureLoadResult>;
    using Name = ClimateCaptured<NativeClimateTextureCopy>;
    if ((phase_ != Phase::capturing && phase_ != Phase::returned && phase_ != Phase::named)
        || std::holds_alternative<Upload>(event) || std::holds_alternative<Result>(event)
        || std::holds_alternative<Name>(event) || std::holds_alternative<ClimateCaptured<ClimateStagingReserve>>(event)
        || std::holds_alternative<ClimateCaptured<ClimateStagingAdvance>>(event)
        || std::holds_alternative<ClimateCaptured<ClimateStagingAllocated>>(event)
        || std::holds_alternative<ClimateCaptured<ClimateStagingValidated>>(event)
        || std::holds_alternative<ClimateCaptured<ClimateCopyRecorded>>(event)
        || std::holds_alternative<ClimateCaptured<NativeClimateD3D12TimelineCopy>>(event)
        || std::holds_alternative<ClimateCaptured<ClimateListClosed>>(event)
        || std::holds_alternative<ClimateCaptured<ClimateListsExecuted>>(event)
        || std::holds_alternative<ClimateCaptured<ClimateFenceSignalled>>(event)
        || std::holds_alternative<ClimateCaptured<ClimateFenceValueReturned>>(event)
        || std::holds_alternative<ClimateCaptured<NativeClimateD3D12FencePoll>>(event)) {
        return refuse();
    }
    const auto* invalidation = std::get_if<ClimateCaptured<ClimateCaptureInvalidation>>(&event);
    const bool awaiting_return = staging_phase_ == StagingPhase::calling
        || submission_phase_ == SubmissionPhase::closing || submission_phase_ == SubmissionPhase::executing
        || submission_phase_ == SubmissionPhase::signalling;
    if (awaiting_return && !invalidation && !std::holds_alternative<ClimateCaptured<std::monostate>>(event)) {
        return refuse();
    }
    if (invalidation && timeline_ != 0 && invalidation->payload.change == ClimateCaptureChange::timeline_retired
        && invalidation->payload.object == timeline_) {
        return refuse();
    }
    if (invalidation && list_holder_ != 0
        && submission_phase_ != SubmissionPhase::executed && submission_phase_ != SubmissionPhase::signalling
        && submission_phase_ != SubmissionPhase::signalled
        && invalidation->payload.change == ClimateCaptureChange::command_list_reset
        && invalidation->payload.object == list_holder_) {
        return refuse();
    }
    if (invalidation && ((invalidation->payload.change == ClimateCaptureChange::texture_retired
                          && invalidation->payload.object == texture_.graphics_texture)
        || (destination_resource_ != 0 && invalidation->payload.change == ClimateCaptureChange::texture_write_submitted
            && invalidation->payload.object == destination_resource_))) {
        return refuse();
    }
    if (invalidation && staging_phase_ != StagingPhase::pending && completed_at_ == 0) {
        const auto& change = invalidation->payload;
        if (change.change == ClimateCaptureChange::staging_pool_layout_disposed
            && staging_phase_ != StagingPhase::calling && staging_phase_ != StagingPhase::recorded
            && staging_pool_ != 0 && change.object == staging_pool_) {
            return refuse();
        }
        if (change.object == reserve_.resource
            && (change.change == ClimateCaptureChange::staging_resource_retired
                || (change.change == ClimateCaptureChange::staging_range_changed
                    && (!valid_staging_change(change) || overlaps_staging(change, reserve_))))) {
            return refuse();
        }
    }
    if (!capture_.append(std::move(event))) {
        return refuse();
    }
    return true;
}

bool ClimateD3D12RequestCapture::has_observed_completion() const noexcept
{
    return phase_ == Phase::named && fence_phase_ == FencePhase::complete;
}

std::optional<OriginalClimateMap> ClimateD3D12RequestCapture::finish(
    std::span<const std::uint8_t> baseline, std::uint64_t captured_through, bool lossless)
{
    const bool can_replay = has_observed_completion();
    phase_ = Phase::closed;
    if (!can_replay || !lossless) {
        return std::nullopt;
    }
    return capture_.finish(baseline, captured_through, true);
}

bool ClimateQueueBirthCapture::accept_ordinal(std::uint64_t ordinal) noexcept
{
    if (failed_ || closed_ || image_base_ != 0x140000000 || ordinal == 0
        || (last_ordinal_ != 0 && (last_ordinal_ == std::numeric_limits<std::uint64_t>::max()
            || ordinal != last_ordinal_ + 1))) {
        failed_ = true;
        return false;
    }
    if (first_ordinal_ == 0) {
        first_ordinal_ = ordinal;
    }
    last_ordinal_ = ordinal;
    return true;
}

bool ClimateQueueBirthCapture::observe(
    const ClimateCaptured<NativeClimateRegisters>& observation, NativeRangeReader read, void* context)
{
    if (!accept_ordinal(observation.ordinal) || !route(observation.payload, read, context)) {
        failed_ = true;
        return false;
    }
    return true;
}

bool ClimateQueueBirthCapture::unrelated(std::uint64_t ordinal) noexcept
{
    return accept_ordinal(ordinal);
}

bool ClimateQueueBirthCapture::route(const NativeClimateRegisters& r, NativeRangeReader read, void* context)
{
    if (r.thread == 0 || r.rsp == 0) {
        return false;
    }
    using native_bytes::value_at;
    const ClimateRangeCopy copy{read, context};
    const auto empty_output = [&](std::uint64_t output) {
        std::array<std::uint8_t, 8> bytes{};
        return copy(output, bytes) && value_at<std::uint64_t>(bytes, 0) == 0;
    };
    const bool success = static_cast<std::int32_t>(static_cast<std::uint32_t>(r.rax)) >= 0;

    switch (r.rva) {
    case native_queue_create_rva:
    case native_queue_created_rva:
    case native_queue_bound_rva: {
        const auto backend = copy_pointer(copy, r.rbx, 0x3d0);
        const auto output = native_offset(r.rbx, 0x3e8);
        const auto primary = std::ranges::find(fences_, r.rbx, &Fence::engine);
        if (backend == 0 || copy_pointer(copy, r.rbx, 0) != image_base_ + queue_table
            || copy_pointer(copy, r.rbx, 0x3f0) != backend || r.rdi != output
            || primary == fences_.end() || !primary->assigned || primary->backend != backend
            || copy_pointer(copy, r.rbx, 0x118) != primary->timeline) {
            return false;
        }
        const auto prior = std::ranges::find(queues_, r.rbx, &Queue::engine);
        if (r.rva == native_queue_create_rva) {
            constexpr std::array<std::uint32_t, 5> queue_types{0, 2, 3, 0, 5};
            std::array<std::uint8_t, 1> lane{};
            std::array<std::uint8_t, 0x10> descriptor{};
            const auto slot = std::ranges::find(queues_, 0, &Queue::engine);
            if (prior != queues_.end() || slot == queues_.end() || r.r9 != output
                || r.rdx != native_offset(r.rsp, 0x20) || r.r8 != image_base_ + native_queue_iid_rva
                || r.rcx == 0 || r.rcx != copy_pointer(copy, backend, 0x918)
                || r.rax == 0 || copy_pointer(copy, r.rcx, 0) != r.rax || copy_pointer(copy, r.rax, 0x40) == 0
                || !copy(native_offset(r.rbx, 0x4e), lane) || lane[0] >= queue_types.size()
                || !copy(r.rdx, descriptor) || value_at<std::uint32_t>(descriptor, 0) != queue_types[lane[0]]
                || value_at<std::uint32_t>(descriptor, 4) != 0 || value_at<std::uint64_t>(descriptor, 8) != 0
                || !empty_output(output)) {
                return false;
            }
            *slot = {r.rbx, backend, 0, r.thread, r.rsp};
            return true;
        }

        const auto native = copy_pointer(copy, output, 0);
        if (native == 0) {
            return false;
        }
        if (r.rva == native_queue_created_rva) {
            if (!success || prior == queues_.end() || prior->backend != backend || prior->thread != r.thread
                || prior->stack != r.rsp || prior->native != 0
                || std::ranges::find(queues_, native, &Queue::native) != queues_.end()) {
                return false;
            }
            prior->native = native;
            return true;
        }
        if (r.rax != native) {
            return false;
        }
        if (prior != queues_.end()) {
            if (prior->bound || prior->backend != backend || prior->native != native
                || prior->thread != r.thread || prior->stack != r.rsp) {
                return false;
            }
            prior->bound = true;
            return true;
        }
        const auto source = std::ranges::find(queues_, native, &Queue::native);
        const auto slot = std::ranges::find(queues_, 0, &Queue::engine);
        if (source == queues_.end() || slot == queues_.end() || source->backend != backend
            || shared_queue_backend(copy, r.rbx, native) != backend
            || shared_queue_backend(copy, source->engine, native) != backend) {
            return false;
        }
        *slot = {r.rbx, backend, native, r.thread, r.rsp, true};
        return true;
    }
    case native_fence_create_rva:
    case native_fence_created_rva: {
        const auto engine = copy_pointer(copy, r.r14, 8);
        const auto backend = copy_pointer(copy, image_base_ + graphics_backend_global_rva, 0);
        const auto output = native_offset(r.r14, 0x38);
        if (backend == 0 || copy_pointer(copy, r.r14, 0) != image_base_ + fence_table
            || copy_pointer(copy, backend, 0) != image_base_ + d3d12_backend_table
            || copy_pointer(copy, engine, 0) != image_base_ + queue_base_table
            || copy_pointer(copy, engine, 0x3d0) != backend || r.rdi != output
            || copy_pointer(copy, r.rsp, 0x198) != image_base_ + primary_fence_factory_return_rva) {
            return false;
        }
        const auto prior = std::ranges::find(fences_, r.r14, &Fence::timeline);
        if (r.rva == native_fence_create_rva) {
            const auto slot = std::ranges::find(fences_, 0, &Fence::timeline);
            if (prior != fences_.end() || slot == fences_.end()
                || std::ranges::find(fences_, engine, &Fence::engine) != fences_.end()
                || r.rcx == 0 || r.rcx != r.r15
                || r.rcx != copy_pointer(copy, backend, 0x918) || !matches_com_call(copy, r.rcx, 0x120, r.r12)
                || r.rdx != 0 || static_cast<std::uint32_t>(r.r8) != 0 || r.r9 != image_base_ + native_fence_iid_rva
                || copy_pointer(copy, r.rsp, 0x20) != output || !empty_output(output)) {
                return false;
            }
            *slot = {r.r14, engine, backend, 0, r.thread, r.rsp};
            return true;
        }
        const auto native = copy_pointer(copy, output, 0);
        if (!success || prior == fences_.end() || prior->engine != engine || prior->backend != backend
            || prior->thread != r.thread || prior->stack != r.rsp || prior->native != 0 || native == 0
            || std::ranges::find(fences_, native, &Fence::native) != fences_.end()) {
            return false;
        }
        prior->native = native;
        return true;
    }
    case primary_fence_assigned_rva: {
        // The backend thunk jumps to the fence factory. Its frame is
        // 0x198 bytes below the return address pushed by the base constructor.
        const auto primary = std::ranges::find(fences_, r.rbx, &Fence::timeline);
        if (primary == fences_.end() || primary->native == 0 || primary->assigned
            || primary->thread != r.thread || native_offset(primary->stack, 0x1a0) != r.rsp
            || primary->engine != r.rdi || primary->backend != r.rbp || r.rcx != r.rbx
            || copy_pointer(copy, r.rdi, 0) != image_base_ + queue_base_table
            || copy_pointer(copy, r.rdi, 0x3d0) != primary->backend
            || copy_pointer(copy, r.rdi, 0x118) != primary->timeline
            || copy_pointer(copy, r.rdi, 8) != primary->timeline
            || copy_pointer(copy, primary->timeline, 0) != image_base_ + fence_table
            || copy_pointer(copy, primary->timeline, 8) != primary->engine
            || copy_pointer(copy, primary->timeline, 0x38) != primary->native) {
            return false;
        }
        primary->assigned = true;
        return true;
    }
    default:
        return false;
    }
}

std::span<const std::uint64_t> ClimateQueueBirthCapture::seal(NativeRangeReader read, void* context)
{
    if (failed_ || closed_) {
        return {};
    }
    closed_ = true;
    const ClimateRangeCopy copy{read, context};
    std::size_t count = 0;
    for (const auto& queue : queues_) {
        if (queue.engine == 0) {
            continue;
        }
        const auto timeline = copy_pointer(copy, queue.engine, 0x118);
        const auto fence = std::ranges::find(fences_, timeline, &Fence::timeline);
        if (!queue.bound || fence == fences_.end() || !fence->assigned || fence->engine != queue.engine
            || !same_queue_identity(copy, image_base_, queue.engine, queue.native, timeline, fence->native)
            || copy_pointer(copy, queue.engine, 0x3d0) != queue.backend
            || copy_pointer(copy, queue.engine, 0x3f0) != queue.backend) {
            return {};
        }
        const auto origin = std::ranges::find(queues_, queue.native, &Queue::native);
        if (origin->engine != queue.engine
            && (shared_queue_backend(copy, queue.engine, queue.native) != queue.backend
                || shared_queue_backend(copy, origin->engine, queue.native) != queue.backend)) {
            return {};
        }
        inventory_[count++] = queue.engine;
    }
    const auto inventory = std::span(inventory_).first(count);
    for (const auto& fence : fences_) {
        if (fence.timeline != 0 && (!fence.assigned || std::ranges::find(inventory, fence.engine) == inventory.end())) {
            return {};
        }
    }
    return inventory;
}

bool ClimateObservationProducer::begin_with_queue_births(
    ClimateQueueBirthCapture& startup, std::uint64_t startup_through, NativeRangeReader read, void* context)
{
    if (failed_ || closed_ || last_ordinal_ != 0 || queue_count_ != 0 || startup.image_base_ != image_base_
        || startup.first_ordinal_ == 0 || startup.last_ordinal_ != startup_through
        || startup_through == std::numeric_limits<std::uint64_t>::max()
        || !set_queue_inventory(startup.seal(read, context), read, context)) {
        failed_ = true;
        return false;
    }

    for (const auto& queue : std::span(queues_).first(queue_count_)) {
        const auto birth = std::ranges::find(startup.queues_, queue.engine, &ClimateQueueBirthCapture::Queue::engine);
        const auto fence = std::ranges::find(startup.fences_, queue.engine, &ClimateQueueBirthCapture::Fence::engine);
        if (birth == startup.queues_.end() || fence == startup.fences_.end()
            || queue.native != birth->native || queue.timeline != fence->timeline || queue.fence != fence->native
            || (queue.shared_owner != 0 && queue.shared_owner != birth->backend)) {
            failed_ = true;
            return false;
        }
    }
    first_ordinal_ = startup.first_ordinal_;
    last_ordinal_ = startup_through;
    return true;
}

bool ClimateObservationProducer::set_queue_inventory(
    std::span<const std::uint64_t> engine_queues, NativeRangeReader read, void* context)
{
    if (failed_ || closed_ || last_ordinal_ != 0 || queue_count_ != 0 || image_base_ != 0x140000000
        || engine_queues.empty() || engine_queues.size() > queues_.size()) {
        failed_ = true;
        return false;
    }
    const ClimateRangeCopy copy{read, context};
    for (const auto engine : engine_queues) {
        const auto native = copy_pointer(copy, engine, 0x3e8);
        const auto timeline = copy_pointer(copy, engine, 0x118);
        const auto fence = copy_pointer(copy, timeline, 0x38);
        const auto queues = std::span(queues_).first(queue_count_);
        if (!same_queue_identity(copy, image_base_, engine, native, timeline, fence)
            || std::ranges::any_of(queues, [=](const ObservedQueue& queue) {
                return engine == queue.engine || timeline == queue.timeline || fence == queue.fence;
            })) {
            failed_ = true;
            return false;
        }
        std::uint64_t shared_owner = 0;
        for (auto& queue : queues) {
            if (queue.native != native) {
                continue;
            }
            if (shared_owner == 0) {
                shared_owner = shared_queue_backend(copy, engine, native);
            }
            if (shared_owner == 0 || shared_queue_backend(copy, queue.engine, native) != shared_owner) {
                failed_ = true;
                return false;
            }
            queue.shared_owner = shared_owner;
        }
        queues_[queue_count_++] = {engine, native, timeline, fence, shared_owner};
    }
    return true;
}

bool ClimateObservationProducer::queues_drained(NativeRangeReader read, void* context) const
{
    const ClimateRangeCopy copy{read, context};
    const auto queues = std::span(queues_).first(queue_count_);
    if (queues.empty()) {
        return false;
    }
    for (const auto& queue : queues) {
        if (queue.operation != QueueOperation::idle
            || !same_queue_identity(copy, image_base_, queue.engine, queue.native, queue.timeline, queue.fence)
            || (queue.shared_owner != 0
                && shared_queue_backend(copy, queue.engine, queue.native) != queue.shared_owner)) {
            return false;
        }
        // All wrappers submitting to this native queue share its execution order.
        std::uint64_t last_execute = 0;
        for (const auto& alias : queues) {
            if (alias.native == queue.native) {
                last_execute = std::max(last_execute, alias.last_execute);
            }
        }
        if (std::ranges::none_of(queues, [&](const ObservedQueue& alias) {
                return alias.native == queue.native && alias.sampled && alias.last_signal > last_execute
                    && alias.signalled_value != 0 && alias.completed_value == alias.signalled_value;
            })) {
            return false;
        }
    }
    return true;
}

bool ClimateObservationProducer::valid_queue_signal(
    const ObservedQueue& queue, const NativeClimateRegisters& r, NativeRangeReader read, void* context) const
{
    const ClimateRangeCopy copy{read, context};
    if (queue.native != r.rcx
        || !same_queue_identity(copy, image_base_, queue.engine, queue.native, queue.timeline, queue.fence)
        || !matches_com_call(copy, r.rcx, 0x70, r.r9)
        || r.rdx == 0 || copy_pointer(copy, r.rsi, 0) != image_base_ + fence_table
        || copy_pointer(copy, r.rsi, 0x38) != r.rdx) {
        return false;
    }
    return std::ranges::none_of(std::span(queues_).first(queue_count_), [&](const ObservedQueue& owner) {
        return (owner.timeline == r.rsi || owner.fence == r.rdx)
            && (owner.engine != queue.engine || owner.timeline != r.rsi || owner.fence != r.rdx);
    });
}

bool ClimateObservationProducer::observe_prior_queue_work(
    const NativeClimateRegisters& r, NativeRangeReader read, void* context)
{
    const ClimateRangeCopy copy{read, context};
    const auto queues = std::span(queues_).first(queue_count_);
    const bool polling = r.rva == fence_call_rva || r.rva == native_fence_return;
    const bool executing = r.rva == execute_call_rva || r.rva == execute_return_rva;
    const auto queue = polling ? std::ranges::find(queues, r.rbx, &ObservedQueue::timeline)
        : std::ranges::find(queues, executing ? r.r13 : r.rdi, &ObservedQueue::engine);
    if (queue == queues.end()) {
        // A poll on an unrelated fence cannot count toward this inventory.
        return polling && (r.rva != fence_call_rva
            || std::ranges::find(queues, r.rcx, &ObservedQueue::fence) == queues.end());
    }
    if (r.rsp == 0 || !same_queue_identity(copy, image_base_, queue->engine, queue->native, queue->timeline, queue->fence)) {
        return false;
    }

    if (r.rva == signal_call_rva && !valid_queue_signal(*queue, r, read, context)) {
        return false;
    }
    if (!polling && !executing && r.rsi != queue->timeline) {
        return true;
    }

    const auto operation = polling ? QueueOperation::poll : executing ? QueueOperation::execute : QueueOperation::signal;
    const bool entering = r.rva == fence_call_rva || r.rva == execute_call_rva || r.rva == signal_call_rva;
    if (entering) {
        if (std::ranges::any_of(queues, [&](const ObservedQueue& alias) {
                return alias.native == queue->native && alias.operation != QueueOperation::idle;
            })) {
            return false;
        }
        if (operation == QueueOperation::poll) {
            if (r.rcx != queue->fence || copy_pointer(copy, r.rcx, 0) != r.rax
                || copy_pointer(copy, r.rax, 0x40) == 0
                || copy_pointer(copy, image_base_ + fence_table, 8) != image_base_ + fence_wrapper_rva) {
                return false;
            }
        } else if (operation == QueueOperation::execute) {
            if (!check_submitted_writes(r, false, read, context)) {
                return false;
            }
        } else if (!queue->sampled || r.r8 > max_fence_value
                   || r.r8 <= queue->completed_value || r.r8 <= queue->signalled_value) {
            return false;
        }
        queue->operation = operation;
        queue->thread = r.thread;
        queue->stack = r.rsp;
        queue->argument = executing ? r.rdi : r.r8;
        return true;
    }

    if (queue->operation != operation || queue->thread != r.thread || queue->stack != r.rsp) {
        return false;
    }
    if (operation == QueueOperation::execute) {
        if (r.rdi != queue->argument) {
            return false;
        }
        queue->last_execute = last_ordinal_;
    } else if (operation == QueueOperation::signal) {
        if (r.rbx != queue->argument || static_cast<std::int32_t>(static_cast<std::uint32_t>(r.rax)) < 0) {
            return false;
        }
        queue->signalled_value = queue->argument;
        queue->last_signal = last_ordinal_;
    } else {
        if (r.rax > max_fence_value || r.rax < queue->completed_value
            || (queue->last_signal != 0 && r.rax > queue->signalled_value)) {
            return false;
        }
        queue->completed_value = r.rax;
        queue->sampled = true;
    }
    queue->operation = QueueOperation::idle;
    return true;
}

bool ClimateObservationProducer::accept_ordinal(std::uint64_t ordinal) noexcept
{
    if (failed_ || closed_ || ordinal == 0 || (last_ordinal_ != 0
        && (last_ordinal_ == std::numeric_limits<std::uint64_t>::max() || ordinal != last_ordinal_ + 1))) {
        failed_ = true;
        return false;
    }
    if (first_ordinal_ == 0) {
        first_ordinal_ = ordinal;
    }
    last_ordinal_ = ordinal;
    return true;
}

bool ClimateObservationProducer::append_unrelated()
{
    return !capturing_ || capture_.append(ClimateCaptured{last_ordinal_, std::monostate{}});
}

bool ClimateObservationProducer::unrelated(std::uint64_t ordinal)
{
    if (!accept_ordinal(ordinal) || !append_unrelated()) {
        failed_ = true;
        return false;
    }
    return true;
}

bool ClimateObservationProducer::invalidate(const ClimateCaptureInvalidation& event)
{
    if (!accept_ordinal(event.ordinal) || (capturing_ && !capture_.append(ClimateCaptured{event.ordinal, event}))) {
        failed_ = true;
        return false;
    }
    return true;
}

bool ClimateObservationProducer::observe(
    const ClimateCaptured<NativeClimateRegisters>& observation, NativeRangeReader read, void* context)
{
    if (!accept_ordinal(observation.ordinal) || !route(observation.payload, read, context)) {
        failed_ = true;
        return false;
    }
    return true;
}

bool ClimateObservationProducer::observe_resource_allocation(
    const NativeClimateRegisters& r, NativeRangeReader read, void* context)
{
    using native_bytes::value_at;
    const ClimateRangeCopy copy{read, context};
    if (copy_pointer(copy, owner_, 0) != image_base_ + graphics_owner_table
        || copy_pointer(copy, owner_, 0x30) != r.rsi
        || copy_pointer(copy, r.rsi, 0) != image_base_ + graphics_table
        || copy_pointer(copy, r.rsi, 0x10) != owner_) {
        return false;
    }
    const auto output = native_offset(r.rsi, graphics_resource_offset);
    if (r.rbx != output) {
        return false;
    }
    if (r.rva == resource_create_result_rva) {
        if (resource_allocation_.stack != r.rsp || resource_allocation_.graphics != r.rsi
            || resource_allocation_.resource != 0 || static_cast<std::int32_t>(static_cast<std::uint32_t>(r.rax)) < 0) {
            return false;
        }
        resource_allocation_.resource = copy_pointer(copy, output, 0);
        return resource_allocation_.resource != 0;
    }

    if (resource_allocation_.stack != 0 || native_offset(r.rsp, 0x3f8) != worker_stack_
        || r.rbp != native_offset(r.rsp, 0x100)
        || copy_pointer(copy, r.rsp, 0x158) != image_base_ + graphics_allocate_return
        || copy_pointer(copy, r.rsp, 0x258) != image_base_ + backend_factory_return
        || copy_pointer(copy, r.rsp, 0x2a8) != image_base_ + upload_factory_return
        || copy_pointer(copy, r.rsp, 0x348) != image_base_ + worker_factory_return
        || r.r9 != native_offset(r.rsp, 0x1c0) || copy_pointer(copy, r.rsp, 0x168) != r.r9
        || r.rdx != native_offset(r.rsp, 0x70)) {
        return false;
    }

    const bool extended = r.rva == resource_create_extended_rva;
    const auto device = copy_pointer(copy, r.rsi, 8);
    const auto target = copy_pointer(copy, r.rsp, extended ? 0x88 : 0x160);
    if (r.rcx == 0 || r.rcx != r.r13 || copy_pointer(copy, device, extended ? 0x928 : 0x918) != r.rcx
        || !matches_com_call(copy, r.rcx, extended ? 0x260 : 0xd8, target)
        || copy_pointer(copy, r.rsp, extended ? 0x48 : 0x30) != image_base_ + resource_interface_id_rva
        || copy_pointer(copy, r.rsp, extended ? 0x50 : 0x38) != output) {
        return false;
    }
    std::array<std::uint8_t, 8> before{};
    std::array<std::uint8_t, 0x34> descriptor{};
    std::array<std::uint8_t, 0x14> heap{};
    if (!copy(output, before) || value_at<std::uint64_t>(before, 0) != 0
        || !copy(r.r9, descriptor) || !is_climate_resource_descriptor(descriptor)
        || !copy(r.rdx, heap) || value_at<std::uint32_t>(heap, 0) != 1) {
        return false;
    }

    resource_allocation_ = {r.rsp, r.rsi, 0};
    return true;
}

bool ClimateObservationProducer::knows_recording(
    std::uint64_t holder, std::uint64_t base, std::uint64_t receiver) const noexcept
{
    const auto list = std::ranges::find(recordings_, base, &RecordingList::base);
    return list != recordings_.end() && list->established && list->reset_thread == 0
        && list->holder == holder && list->receiver == receiver;
}

bool ClimateObservationProducer::observe_competing_copy(
    const NativeClimateRegisters& r, NativeRangeReader read, void* context)
{
    using native_bytes::value_at;
    const ClimateRangeCopy copy{read, context};
    if (copy_pointer(copy, r.rbx, 0) != image_base_ + context_table) {
        return false;
    }
    const auto holder = copy_pointer(copy, r.rbx, 0x8c0);
    std::array<std::uint8_t, 0x10> list{};
    if (!copy(holder, list) || r.rcx == 0 || value_at<std::uint64_t>(list, 8) != r.rcx) {
        return false;
    }
    const auto base = value_at<std::uint64_t>(list, 0);
    if (!knows_recording(holder, base, r.rcx)) {
        return false;
    }

    std::uint64_t resource = 0;
    if (r.rva == resource_copy_call_rva || r.rva == resolve_call_rva) {
        const auto slot = r.rva == resolve_call_rva ? 0x98u : 0x88u;
        if (r.rax == 0 || copy_pointer(copy, r.rcx, 0) != r.rax || copy_pointer(copy, r.rax, slot) == 0) {
            return false;
        }
        resource = r.rdx;
    } else {
        const auto offset = r.rva == copy_call_rva ? 0xa8u : 0x88u;
        std::array<std::uint8_t, 0xc> destination{};
        if (r.rdx != native_offset(r.rsp, offset) || !copy(r.rdx, destination)
            || value_at<std::uint32_t>(destination, 8) > 1 || !matches_com_call(copy, r.rcx, 0x80, r.r10)) {
            return false;
        }
        resource = value_at<std::uint64_t>(destination, 0);
    }
    if (resource == 0) {
        return false;
    }
    if (std::ranges::none_of(writes_, [=](const RecordedWrite& write) {
            return write.base_list == base && write.resource == resource;
        })) {
        const auto slot = std::ranges::find(writes_, 0, &RecordedWrite::base_list);
        if (slot == writes_.end()) {
            return false;
        }
        *slot = {base, resource};
    }
    return append_unrelated();
}

bool ClimateObservationProducer::check_submitted_writes(
    const NativeClimateRegisters& r, bool belongs, NativeRangeReader read, void* context)
{
    const ClimateRangeCopy copy{read, context};
    const auto queues = std::span(queues_).first(queue_count_);
    const auto queue = std::ranges::find(queues, r.r13, &ObservedQueue::engine);
    if (queue == queues.end() || queue->native != r.rcx
        || !same_queue_identity(copy, image_base_, queue->engine, queue->native, queue->timeline, queue->fence)
        || !matches_com_call(copy, r.rcx, 0x50, r.r9)) {
        return false;
    }
    if (copy_pointer(copy, r.rdi, 0) != image_base_ + context_table) {
        return false;
    }
    const auto main_holder = copy_pointer(copy, r.rdi, 0x8c0);
    const auto main_base_list = copy_pointer(copy, main_holder, 0);
    const auto count = static_cast<std::uint32_t>(r.rdx);
    std::array<std::uint64_t, execute_list_limit> lists{};
    if (!copy_execute_lists(copy, r.r8, count, lists) || main_base_list == 0 || lists[count - 1] != main_base_list) {
        return false;
    }
    const auto executed = std::span(lists).first(count);
    const auto contains = [&](std::uint64_t base) {
        return base != 0 && std::ranges::find(executed, base) != executed.end();
    };
    if (!belongs && contains(capture_.base_list_)) {
        return false;
    }
    for (const auto base : executed) {
        const auto list = std::ranges::find(recordings_, base, &RecordingList::base);
        if (list == recordings_.end() || !list->established || list->reset_thread != 0
            || (base == main_base_list && list->holder != main_holder)
            || copy_pointer(copy, list->holder, 0) != base
            || copy_pointer(copy, list->holder, 8) != list->receiver) {
            return false;
        }
    }
    for (const auto& write : writes_) {
        if (!contains(write.base_list)) {
            continue;
        }
        if (capture_.destination_resource_ != 0) {
            if (write.resource == capture_.destination_resource_) {
                return false;
            }
        } else if (std::ranges::find(early_submitted_resources_, write.resource) == early_submitted_resources_.end()) {
            const auto slot = std::ranges::find(early_submitted_resources_, 0);
            if (slot == early_submitted_resources_.end()) {
                return false;
            }
            *slot = write.resource;
        }
    }
    return true;
}

bool ClimateObservationProducer::finish_list_reset(
    const NativeClimateRegisters& r, NativeRangeReader read, void* context)
{
    const auto list = std::ranges::find_if(recordings_, [&](const RecordingList& recording) {
        return recording.reset_thread == r.thread && recording.reset_stack == r.rsp;
    });
    if (list == recordings_.end()) {
        return false;
    }
    const ClimateRangeCopy copy{read, context};
    if (list->reset_context != r.rdi || copy_pointer(copy, r.rdi, 0x8c0) != list->holder
        || copy_pointer(copy, list->holder, 0) != list->base
        || copy_pointer(copy, list->holder, 8) != list->receiver) {
        return false;
    }
    if (static_cast<std::int32_t>(static_cast<std::uint32_t>(r.rax)) >= 0) {
        for (auto& write : writes_) {
            if (write.base_list == list->base) {
                write = {};
            }
        }
        list->established = true;
    }
    if (list->established) {
        list->reset_thread = list->reset_stack = list->reset_context = 0;
    } else {
        *list = {};
    }
    return append_unrelated();
}

bool ClimateObservationProducer::route(const NativeClimateRegisters& r, NativeRangeReader read, void* context)
{
    if (r.thread == 0 || image_base_ != 0x140000000) {
        return false;
    }

    const ClimateRangeCopy copy{read, context};
    const auto stack_return = [&](std::uint64_t stack, std::uint64_t offset, std::uint32_t expected) {
        return copy_pointer(copy, stack, offset) == image_base_ + expected;
    };
    const auto ordinal = last_ordinal_;
    if (r.rva == queue_initialize_rva || r.rva == queue_swap_rva
        || r.rva == queue_clear_rva || r.rva == queue_destroy_rva) {
        return false;
    }
    const auto queues = std::span(queues_).first(queue_count_);
    if (r.rva == fence_destroy_rva
        && std::ranges::find(queues, r.rcx, &ObservedQueue::timeline) != queues.end()) {
        return false;
    }
    if (r.rva == queue_wait_call_rva) {
        const auto queue = std::ranges::find(queues, r.rdi, &ObservedQueue::engine);
        return queue != queues.end() && queue->native == r.rcx
            && same_queue_identity(copy, image_base_, queue->engine, queue->native, queue->timeline, queue->fence)
            && matches_com_call(copy, r.rcx, 0x78, r.r9) && append_unrelated();
    }
    if (worker_.invocation == 0 && (r.rva == execute_call_rva || r.rva == execute_return_rva
        || r.rva == signal_call_rva || r.rva == signal_return_rva || r.rva == fence_call_rva || r.rva == native_fence_return)) {
        return observe_prior_queue_work(r, read, context);
    }
    if (r.rva == climate_worker_entry) {
        if (r.rsp == 0 || r.worker_stack != r.rsp) {
            return false;
        }
        const auto return_address = copy_pointer(copy, r.rsp, 0);
        if (return_address == 0) {
            return false;
        }
        if (return_address != image_base_ + climate_worker_return) {
            return append_unrelated();
        }
        if (worker_.invocation != 0) {
            if (r.r9 == owner_ || (!returned_ && r.thread == worker_.thread)) {
                return false;
            }
            return append_unrelated();
        }
        const ClimateWorkerFrame frame{r.thread, ordinal};
        if (capture_.begin(ClimateCaptured{ordinal, NativeClimateLoadRequest{
                image_base_, frame, climate_worker_return, r.rdx, r.r9
            }}, read, context)) {
            if (!queues_drained(read, context)) {
                return false;
            }
            worker_ = frame;
            worker_stack_ = r.rsp;
            owner_ = r.r9;
        }
        return true;
    }

    if (r.rva == name_store_next_rva) {
        if (owner_ == 0 || r.rcx != owner_) {
            return append_unrelated();
        }
        named_ = capture_.observe_name(ClimateCaptured{ordinal, NativeClimateNameStore{r.rva, r.rdi, r.rsi, r.rcx}},
                                       read, context);
        return named_;
    }
    if (r.rva == fence_call_rva) {
        if (!named_ || capture_.has_observed_completion() || r.rbx != timeline_ || r.rcx != fence_) {
            return append_unrelated();
        }
        if (poll_.invocation != 0) {
            return false;
        }
        poll_ = {r.thread, ordinal};
        return capture_.observe_fence_call(ClimateCaptured{ordinal, NativeClimateFenceCall{
            poll_, r.rva, r.rsp, r.rbx, r.rcx, r.rax, timeline_generation_
        }}, read, context);
    }
    if (r.rva == native_fence_return || r.rva == timeline_getter_return) {
        const auto timeline = r.rva == native_fence_return ? r.rbx : r.rdi;
        if (poll_.invocation == 0 || r.thread != poll_.thread || timeline != timeline_) {
            return append_unrelated();
        }
        const ClimateCaptured result{ordinal, NativeClimateFenceResult{poll_, r.rva, r.rsp, r.rax, timeline}};
        if (r.rva == native_fence_return) {
            const auto queue = std::ranges::find(queues, timeline, &ObservedQueue::timeline);
            return queue != queues.end() && queue->fence == fence_ && r.rax <= queue->signalled_value
                && capture_.observe_fence_result(result);
        }
        poll_ = {};
        return capture_.observe_fence_snapshot(result, read, context);
    }

    const bool belongs = worker_.invocation != 0 && !returned_
        && r.thread == worker_.thread && r.worker_stack == worker_stack_;
    const auto record_change = [&](ClimateCaptureChange change, std::uint64_t object,
                                   std::uint32_t first_byte = 0, std::uint32_t byte_count = 0) {
        return object != 0 && capture_.append(ClimateCaptured{
            ordinal, ClimateCaptureInvalidation{ordinal, change, object, first_byte, byte_count}
        });
    };
    const auto forward = [&]<typename Payload, typename Method>(Payload payload, Method method) {
        if (!belongs) {
            return append_unrelated();
        }
        const ClimateCaptured event{ordinal, payload};
        if constexpr (std::is_invocable_r_v<bool, Method, ClimateD3D12RequestCapture&,
                                            const decltype(event)&, NativeRangeReader, void*>) {
            return (capture_.*method)(event, read, context);
        } else {
            return (capture_.*method)(event);
        }
    };
    const auto al = static_cast<std::uint8_t>(r.rax);
    const auto eax = static_cast<std::uint32_t>(r.rax);
    switch (r.rva) {
    case resource_create_other_rva:
        return !belongs && (resource_allocation_.graphics == 0 || r.rsi != resource_allocation_.graphics)
            && append_unrelated();
    case resource_create_standard_rva:
    case resource_create_extended_rva:
    case resource_create_result_rva:
        if (!belongs) {
            return (resource_allocation_.graphics == 0 || r.rsi != resource_allocation_.graphics)
                && append_unrelated();
        }
        return observe_resource_allocation(r, read, context);
    case climate_upload_entry:
        if (!belongs) {
            return append_unrelated();
        }
        if (native_offset(r.rsp, 0x2a0) != worker_stack_ || !stack_return(r.rsp, 0, climate_initial_data_return)
            || !stack_return(r.rsp, 0x100, backend_factory_return) || !stack_return(r.rsp, 0x150, upload_factory_return)
            || !stack_return(r.rsp, 0x1f0, worker_factory_return)) {
            return false;
        }
        if (resource_allocation_.resource == 0 || r.rcx != resource_allocation_.graphics
            || native_offset(resource_allocation_.stack, 0x158) != r.rsp
            || copy_pointer(copy, r.rcx, graphics_resource_offset) != resource_allocation_.resource) {
            return false;
        }
        capturing_ = capture_.observe_upload(ClimateCaptured{ordinal, NativeClimateInitialData{
            worker_, climate_initial_data_return, worker_factory_return, r.rcx, r.r8, worker_.invocation, ordinal
        }}, read, context);
        return capturing_;
    case owned_context_return:
        return forward(NativeClimateContextAcquired{worker_, r.rva, r.rax, r.rsp},
                       &ClimateD3D12RequestCapture::observe_context_acquired);
    case staging_reserve_rva: {
        const auto first_byte = static_cast<std::uint32_t>(r.rdi);
        const auto byte_count = static_cast<std::uint32_t>(r.r12);
        if (!belongs) {
            if (!capturing_) {
                return append_unrelated();
            }
            // The shared suballocator has already selected RBX and computed EDI and R12D.
            const auto buffer = copy_staging_buffer(copy, image_base_, copy_pointer(copy, r.rbx, 0x30));
            return buffer.contains(first_byte, byte_count)
                && record_change(ClimateCaptureChange::staging_range_changed, buffer.resource, first_byte, byte_count);
        }
        if (!stack_return(r.rbp, 0x38, staging_reserve_return)) {
            return false;
        }
        return forward(NativeClimateStagingReserve{worker_, r.rva, staging_reserve_return, r.rbp, r.rbx,
                           first_byte, byte_count}, &ClimateD3D12RequestCapture::observe_staging_reserve);
    }
    case staging_advance_rva:
        return forward(NativeClimateStagingAdvance{worker_, r.rva, r.rcx, r.rbx, eax},
                       &ClimateD3D12RequestCapture::observe_staging_advance);
    case staging_allocation_return:
        return forward(NativeClimateStagingAllocationReturn{worker_, r.rva, al, r.r15, r.rsp},
                       &ClimateD3D12RequestCapture::observe_staging_allocation);
    case staging_copy_return:
        return forward(NativeClimateStagingCopyReturn{worker_, r.rva, r.r15, r.r14, r.rsp},
                       &ClimateD3D12RequestCapture::observe_staging_copy);
    case staging_map_return:
        return forward(NativeClimateStagingMapReturn{worker_, r.rva, r.rax, r.rbx, r.rsi},
                       &ClimateD3D12RequestCapture::observe_staging_map);
    case staging_validation_return:
        return forward(NativeClimateStagingValidationReturn{worker_, r.rva, al, r.rdi, r.rsp},
                       &ClimateD3D12RequestCapture::observe_staging_validation);
    case region_copy_call_rva:
    case resource_copy_call_rva:
    case resolve_call_rva:
        return observe_competing_copy(r, read, context);
    case copy_call_rva:
        if (!belongs) {
            return observe_competing_copy(r, read, context);
        }
        if (copy_pointer(copy, resource_allocation_.graphics, graphics_resource_offset) != resource_allocation_.resource) {
            return false;
        }
        recording_generation_ = ordinal;
        return forward(NativeClimateCopyCall{worker_, r.rva, r.rbx, r.rsp, r.r10, r.rcx, r.rdx,
                           static_cast<std::uint32_t>(r.r8), static_cast<std::uint32_t>(r.r9), recording_generation_},
                       &ClimateD3D12RequestCapture::observe_copy_call)
            && knows_recording(capture_.list_holder_, capture_.base_list_, capture_.graphics_list_)
            && std::ranges::find(early_submitted_resources_, capture_.destination_resource_) == early_submitted_resources_.end();
    case copy_return_rva:
        return forward(NativeClimateCopyReturn{worker_, r.rva, r.rbx, r.rsp},
                       &ClimateD3D12RequestCapture::observe_copy_return);
    case record_wrapper_return:
        return forward(NativeClimateRecordReturn{worker_, r.rva, al, r.r15, r.rsp},
                       &ClimateD3D12RequestCapture::observe_record_return);
    case timeline_merge_rva:
        if (belongs) {
            timeline_generation_ = ordinal;
        }
        return forward(NativeClimateTimelineMergeCall{worker_, r.rva, r.r15, r.rsp, r.rcx, r.rdx, timeline_generation_},
                       &ClimateD3D12RequestCapture::observe_timeline_merge);
    case timeline_index_rva:
    case timeline_stored_rva: {
        const NativeClimateTimelineIndex index{worker_, r.rva, r.r15, r.rsp, r.rbx, static_cast<std::uint16_t>(r.rax)};
        return r.rva == timeline_index_rva
            ? forward(index, &ClimateD3D12RequestCapture::observe_timeline_index)
            : forward(index, &ClimateD3D12RequestCapture::observe_timeline_store);
    }
    case graphics_clear_rva:
        if (!capturing_ && resource_allocation_.graphics != 0 && r.rcx == resource_allocation_.graphics) {
            return false;
        }
        return !capturing_ || (copy_pointer(copy, r.rcx, 0) == image_base_ + graphics_table
            && record_change(ClimateCaptureChange::texture_retired, r.rcx));
    case fence_destroy_rva:
        return !capturing_ || (copy_pointer(copy, r.rcx, 0) == image_base_ + fence_table
            && record_change(ClimateCaptureChange::timeline_retired, r.rcx));
    case staging_buffer_destroy_rva:
        return !capturing_ || record_change(ClimateCaptureChange::staging_resource_retired,
                                             copy_staging_buffer(copy, image_base_, r.rcx).resource);
    case staging_pool_destroy_rva:
    case staging_pool_dispose_rva:
        return !capturing_ || (copy_pointer(copy, r.rcx, 0) == image_base_ + staging_pool_table
            && record_change(ClimateCaptureChange::staging_pool_layout_disposed, r.rcx));
    case list_reset_with_holder_rva:
    case list_reset_without_holder_rva: {
        if (r.rsp == 0 || r.rcx == 0 || copy_pointer(copy, r.rdi, 0) != image_base_ + context_table) {
            return false;
        }
        // RDI preserves the command context even on the branch that clears R8.
        const auto holder = copy_pointer(copy, r.rdi, 0x8c0);
        std::array<std::uint8_t, 0x14> list{};
        if (!copy(holder, list) || native_bytes::value_at<std::uint64_t>(list, 8) != r.rcx
            || !matches_com_call(copy, r.rcx, 0x50, r.r9)) {
            return false;
        }
        const bool uses_holder = native_bytes::value_at<std::uint32_t>(list, 0x10) == 5;
        const auto base = native_bytes::value_at<std::uint64_t>(list, 0);
        if (base == 0 || uses_holder != (r.rva == list_reset_with_holder_rva) || r.r8 != (uses_holder ? holder : 0)) {
            return false;
        }
        if (std::ranges::any_of(recordings_, [&](const RecordingList& recording) {
                return recording.reset_thread == r.thread && recording.reset_stack == r.rsp;
            })) {
            return false;
        }
        auto recording = std::ranges::find_if(recordings_, [&](const RecordingList& list) {
            return list.holder == holder || list.base == base || list.receiver == r.rcx;
        });
        if (recording == recordings_.end()) {
            recording = std::ranges::find(recordings_, 0, &RecordingList::holder);
            if (recording == recordings_.end()) {
                return false;
            }
            *recording = {holder, base, r.rcx};
        } else if (recording->holder != holder || recording->base != base || recording->receiver != r.rcx
                   || recording->reset_thread != 0) {
            return false;
        }
        recording->reset_thread = r.thread;
        recording->reset_stack = r.rsp;
        recording->reset_context = r.rdi;
        return !capturing_ || record_change(ClimateCaptureChange::command_list_reset, holder);
    }
    case list_reset_result_rva:
        return finish_list_reset(r, read, context);
    case close_call_rva:
        return forward(NativeClimateCloseCall{worker_, r.rva, r.rbx, r.rsp, r.rcx, r.rdx},
                       &ClimateD3D12RequestCapture::observe_close_call);
    case execute_call_rva:
        if (!check_submitted_writes(r, belongs, read, context)) {
            return false;
        }
        return forward(NativeClimateExecuteCall{worker_, r.rva, r.rdi, r.rsp, r.r13, r.rcx, r.r9, r.r8,
                           static_cast<std::uint32_t>(r.rdx), recording_generation_},
                       &ClimateD3D12RequestCapture::observe_execute_call);
    case signal_call_rva: {
        const auto queue = std::ranges::find(queues, r.rdi, &ObservedQueue::engine);
        if (queue == queues.end() || !valid_queue_signal(*queue, r, read, context)) {
            return false;
        }
        const bool primary = r.rsi == queue->timeline;
        if (belongs) {
            // A later poll must distinguish this submission from all earlier work on this fence.
            if (!primary || !queue->sampled || r.r8 > max_fence_value
                || r.r8 <= std::max(queue->completed_value, queue->signalled_value)) {
                return false;
            }
            timeline_ = r.rsi;
            fence_ = r.rdx;
        }
        if (primary) {
            if (queue->operation != QueueOperation::idle || r.rsp == 0 || r.r8 > max_fence_value) {
                return false;
            }
            queue->operation = QueueOperation::signal;
            queue->thread = r.thread;
            queue->stack = r.rsp;
            queue->argument = r.r8;
        }
        return forward(NativeClimateSignalCall{worker_, r.rva, r.rsp, r.rdi, r.rsi, r.rcx, r.rdx, r.r9, r.r8},
                       &ClimateD3D12RequestCapture::observe_signal_call);
    }
    case signal_return_rva: {
        const auto queue = std::ranges::find(queues, r.rdi, &ObservedQueue::engine);
        if (queue == queues.end()) {
            return false;
        }
        if (r.rsi != queue->timeline) {
            return !belongs && append_unrelated();
        }
        if (queue->operation != QueueOperation::signal || queue->thread != r.thread || queue->stack != r.rsp
            || queue->argument != r.rbx
            || !same_queue_identity(copy, image_base_, queue->engine, queue->native, queue->timeline, queue->fence)) {
            return false;
        }
        queue->operation = QueueOperation::idle;
        const auto result = static_cast<std::int32_t>(eax);
        if (result >= 0) {
            queue->signalled_value = std::max(queue->signalled_value, queue->argument);
        }
        return forward(NativeClimateSubmissionReturn{worker_, r.rva, r.rsp, r.rdi, result},
                       &ClimateD3D12RequestCapture::observe_submission_return);
    }
    case close_return_rva:
    case execute_return_rva:
        return forward(NativeClimateSubmissionReturn{worker_, r.rva, r.rsp,
                           r.rva == close_return_rva ? r.rbx : r.rdi, static_cast<std::int32_t>(eax)},
                       &ClimateD3D12RequestCapture::observe_submission_return);
    case climate_worker_return:
        if (!belongs) {
            return append_unrelated();
        }
        if (r.rsp != native_offset(worker_stack_, 8)) {
            return false;
        }
        returned_ = capture_.observe_worker_return(ClimateCaptured{ordinal, NativeClimateWorkerReturn{worker_, r.rva, al}},
                                                   read, context);
        return returned_;
    default:
        return false;
    }
}

std::optional<OriginalClimateMap> ClimateObservationProducer::finish(
    std::span<const std::uint8_t> baseline, const ClimateObservationCoverage& coverage)
{
    if (closed_) {
        return std::nullopt;
    }
    closed_ = true;
    const bool pending_reset = std::ranges::any_of(recordings_, [](const RecordingList& list) {
        return list.reset_thread != 0;
    });
    return capture_.finish(baseline, last_ordinal_, !failed_ && !pending_reset
        && coverage.first_ordinal == first_ordinal_ && coverage.through_ordinal == last_ordinal_
        && coverage.callbacks_complete && coverage.queue_inventory_complete && coverage.primary_fence_writers_exclusive);
}

std::optional<ClimateTransfer> OriginalClimateMap::prepare_shift(ClimateTexelRect area, float shift_c) const
{
    return shift_climate_pixels(original_.rgba_rows, area, shift_c);
}

std::optional<ClimateTransfer> prepare_climate_shift(
    std::span<const std::uint8_t> baseline, const ClimateUploadObservation& original_upload,
    ClimateTexelRect area, float shift_c)
{
    if (!matches_original_upload(baseline, original_upload)) {
        return std::nullopt;
    }
    return shift_climate_pixels(baseline.subspan(dds_header_bytes), area, shift_c);
}

std::optional<ClimateTransfer> prepare_climate_transfer(
    std::span<const std::uint8_t> baseline,
    std::span<const std::uint8_t> winter,
    const ClimateUploadObservation& upload)
{
    if (!matches_original_upload(baseline, upload) || winter.size() != baseline.size()
        || !std::ranges::equal(baseline.first(dds_header_bytes), winter.first(dds_header_bytes))) {
        return std::nullopt;
    }

    const auto native_pixels = baseline.subspan(dds_header_bytes);
    const auto winter_pixels = winter.subspan(dds_header_bytes);
    for (std::size_t pixel = 0; pixel < native_pixels.size(); pixel += 4) {
        if (winter_pixels[pixel] > native_pixels[pixel]
                || !std::ranges::equal(native_pixels.subspan(pixel + 1, 3),
                                       winter_pixels.subspan(pixel + 1, 3))) {
            return std::nullopt;
        }
    }

    return ClimateTransfer{decode_climate_pixels(winter_pixels), {winter_pixels.begin(), winter_pixels.end()}};
}

}  // namespace pywel
