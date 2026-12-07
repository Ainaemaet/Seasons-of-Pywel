#include "climate_grid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <type_traits>
#include <fstream>
#include <limits>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

constexpr std::uint32_t standard_create = 0x416d537, extended_create = 0x416d2a9;

using Bytes = std::vector<std::uint8_t>;

Bytes read_fixture(const char* path)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input || input.tellg() != static_cast<std::streamoff>(pywel::climate_dds_bytes)) {
        throw std::runtime_error("missing or wrong-sized DDS fixture");
    }
    Bytes bytes(pywel::climate_dds_bytes);
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("incomplete DDS fixture");
    }
    return bytes;
}

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void check_fixture(const Bytes& dds)
{
    auto grid = pywel::decode_climate_grid(dds);
    require(grid && grid->size() == pywel::climate_texels, "valid fixture refused");
    for (std::size_t index = 0; index < grid->size(); ++index) {
        const std::size_t row = index / pywel::climate_side;
        const std::size_t column = index % pywel::climate_side;
        const std::size_t offset = 128 + ((511 - row) * 512 + column) * 4;
        auto word = (*grid)[index];
        for (std::size_t channel = 4; channel != 0; --channel, word >>= 8) {
            require((word & 255) == dds[offset + channel - 1], "wrong row or channel order");
        }
    }

    require(!pywel::decode_climate_grid({}), "empty data accepted");
    require(!pywel::decode_climate_grid(std::span(dds).first(dds.size() - 1)), "truncation accepted");
    constexpr std::size_t invalid_offsets[]{12, 28, 32, 84, 92, 112};
    for (const auto offset : invalid_offsets) {
        auto altered = dds;
        altered[offset] ^= 1;
        require(!pywel::decode_climate_grid(altered), "malformed header accepted");
    }
}

void check_day_high()
{
    std::vector<std::uint32_t> grid(pywel::climate_texels);
    const auto set = [&](std::size_t x, std::size_t z, std::uint32_t value) {
        grid[z * pywel::climate_side + x] = (value << 24) | 0xffffffu;
    };
    set(255, 255, 32);
    set(256, 255, 48);
    set(257, 255, 80);
    set(255, 256, 16);
    set(256, 256, 96);
    set(257, 256, 144);
    set(255, 257, 112);
    set(256, 257, 128);
    set(257, 257, 160);
    set(254, 256, 40);

    struct Case { float x, z, expected_byte; };
    constexpr Case cases[]{
        {20.0f, 20.0f, 68.0f},
        {60.0f, 20.0f, 95.0f},
        {20.0f, 60.0f, 88.0f},
        {60.0f, 60.0f, 115.0f},
        {40.0f, 40.0f, 96.0f},
        {-80.0f, 40.0f, 28.0f},
    };
    for (const auto& test : cases) {
        const auto high = pywel::sample_climate_day_high(grid, test.x, test.z);
        const float expected = test.expected_byte * (100.0f / 255.0f) - 50.0f;
        require(high && std::abs(*high - expected) < 0.0001f, "wrong interpolated daily high");
    }
    require(!pywel::sample_climate_day_high({}, 0, 0), "absent grid accepted");
    require(!pywel::sample_climate_day_high(std::span(grid).first(grid.size() - 1), 0, 0),
            "partial grid accepted");
    require(!pywel::sample_climate_day_high(grid, 20400, 0), "positive edge accepted");
    require(!pywel::sample_climate_day_high(grid, 0, -20400), "negative edge accepted");
    require(!pywel::sample_climate_day_high(grid, -20400, 0), "out of bounds X accepted");
    require(!pywel::sample_climate_day_high(grid, 0, 20400), "out of bounds Z accepted");
    require(!pywel::sample_climate_day_high(grid, std::numeric_limits<float>::infinity(), 0),
            "infinite X accepted");
    require(!pywel::sample_climate_day_high(grid, 0, std::numeric_limits<float>::quiet_NaN()),
            "NaN Z accepted");
}

void check_request_bridge(std::span<const std::uint8_t> baseline,
                          std::span<const pywel::ClimateD3D12Event> events,
                          const pywel::NativeClimateTextureCopy& name,
                          const pywel::NativeClimateD3D12StagingAllocation& staging,
                          const pywel::ClimateCopyRecorded& recorded,
                          const pywel::NativeClimateD3D12DirectSubmission& submit,
                          const pywel::NativeClimateD3D12FencePoll& poll,
                          const pywel::NativeClimateD3D12TimelineCopy& linked)
{
    using namespace pywel;
    using Request = ClimateCaptured<NativeClimateLoadRequest>;
    using Upload = ClimateCaptured<NativeClimateD3D12UploadCall>;
    using Return = ClimateCaptured<ClimateTextureLoadResult>;
    using Name = ClimateCaptured<NativeClimateTextureCopy>;
    using Recorded = ClimateCaptured<ClimateCopyRecorded>;
    const auto command_context = recorded.context;
    const auto native_timeline = poll.timeline;
    constexpr ClimateWorkerFrame poll_frame{22, 31};
    constexpr std::uint64_t fence_stack = 0x7b0000;
    constexpr std::uint64_t native_fence_table = 0x7c0000;
    constexpr std::uint64_t completed_value_target = 0x7d0000;
    constexpr std::uint64_t close_stack = 0x710000;
    constexpr std::uint64_t execute_stack = 0x720000;
    constexpr std::uint64_t signal_stack = 0x730000;
    constexpr std::uint64_t queue_methods = 0x740000;
    constexpr std::uint64_t close_target = 0x750000;
    constexpr std::uint64_t execute_target = 0x760000;
    constexpr std::uint64_t signal_target = 0x770000;
    constexpr std::uint64_t array_address = execute_stack + 0x30;
    constexpr ClimateWorkerFrame frame{12, 19};
    constexpr std::uint64_t descriptor_address = 0x270000;
    constexpr std::uint32_t factory_return = 0x3a4fca1;
    std::array<std::uint8_t, 0x10> descriptor{};
    std::memcpy(descriptor.data(), &name.path_string.address, sizeof(name.path_string.address));
    const Request request{1, {name.image_base, frame, 0x3a4fa27, descriptor_address, name.owner.address}};
    enum Range {
        request_range, string_range, text_range, owner_range, file_range, graphics_range, reference_bytes, source_range,
        reserve_frame_range, cursor_range, context_range, descriptor_range, pool_range, slot_range, buffer_owner_range,
        buffer_range, footprint_range, layout_range, validation_stack_range, copy_stack_range,
        list_range, receiver_range, list_table_range, pixels_range, close_stack_range, execute_stack_range,
        signal_stack_range, queue_range, native_queue_range, native_queue_table_range, timeline_range,
        upload_return_range, upload_scratch_range, timeline_entry_range, fence_stack_range, fence_table_slot_range,
        fence_receiver_range, fence_methods_range, worker_stack_range, foreign_context_range, foreign_holder_range,
        foreign_receiver_range, foreign_copy_stack_range, foreign_array_range,
        auxiliary_context_range, auxiliary_holder_range, auxiliary_receiver_range,
        resource_stack_range, resource_backend_range, resource_device_range, resource_methods_range,
        second_queue_range, second_native_queue_range, second_timeline_range, second_fence_range,
        shared_queue_owner_range, birth_stack_range, birth_backend_global_range, range_count
    };
    struct RequestMemory {
        std::array<CopiedNativeBytes, range_count> ranges;
        std::size_t reads = 0;
        std::size_t pixel_reads = 0;
        std::uint64_t pixel_address = 0;
        std::size_t pixel_bytes = 0;
        std::size_t list_reads = 0;
        bool short_list = false;
        std::size_t timeline_entry_reads = 0;
        std::size_t upload_scratch_reads = 0;
    };
    constexpr std::uint64_t reserve_frame = 0x280000;
    constexpr std::uint64_t validation_stack = 0x290000;
    const auto upload_stack = staging.allocated.descriptor.address - 0x70;
    const auto initial_stack = upload_stack + 0x60c8;
    const auto worker_stack = initial_stack + 0x2a0;
    std::array<std::uint8_t, 0x1f8> upload_return_bytes{};
    std::array<std::uint8_t, 8> worker_stack_bytes{};
    const std::array<std::uint8_t, 0x20> upload_scratch_bytes{};
    Bytes before_entry(linked.previous_entry.bytes.begin(), linked.previous_entry.bytes.end());
    Bytes after_entry(linked.entry.bytes.begin(), linked.entry.bytes.end());
    std::array<std::uint8_t, 0x50> reserve_frame_bytes{};
    std::array<std::uint8_t, 0x18> cursor_bytes{};
    std::array<std::uint8_t, 0x88> validation_stack_bytes{};
    std::memcpy(reserve_frame_bytes.data() + 0x48, &staging.reserve.cursor_owner, sizeof(std::uint64_t));
    std::memcpy(cursor_bytes.data() + 0x10, &staging.reserve.buffer_owner, sizeof(std::uint64_t));
    std::memcpy(validation_stack_bytes.data() + 0x80, &staging.validated.selected_slot.address, sizeof(std::uint64_t));
    Bytes cleared(staging.allocated.descriptor.bytes.begin(), staging.allocated.descriptor.bytes.end());
    std::ranges::fill(std::span(cleared).first(8), std::uint8_t{0});
    std::ranges::fill(std::span(cleared).subspan(0x18, 8), std::uint8_t{0});

    constexpr std::uint64_t copy_stack = 0x2a0000;
    constexpr std::uint64_t list_table = 0x2b0000;
    constexpr std::uint64_t copy_target = 0x2c0000;
    constexpr auto destination_address = copy_stack + 0xa8;
    constexpr auto source_address = copy_stack + 0x78;
    std::array<std::uint8_t, 0x110> copy_stack_bytes{};
    std::array<std::uint8_t, 8> receiver_bytes{};
    std::array<std::uint8_t, 0xa0> list_table_bytes{};
    const auto write_u64 = [](std::span<std::uint8_t> bytes, std::size_t offset, std::uint64_t value) {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    };
    write_u64(copy_stack_bytes, 0x108, name.image_base + recorded.dispatch_return_rva);
    write_u64(copy_stack_bytes, 0x28, source_address);
    std::ranges::copy(recorded.copy.destination.bytes, copy_stack_bytes.begin() + 0xa8);
    std::ranges::copy(recorded.copy.source.bytes, copy_stack_bytes.begin() + 0x78);
    write_u64(receiver_bytes, 0, list_table);
    write_u64(list_table_bytes, 0x80, copy_target);
    Bytes transient_pixels(recorded.copy.staging_bytes.begin(), recorded.copy.staging_bytes.end());

    std::array<std::uint8_t, 0xa0> close_stack_bytes{};
    std::array<std::uint8_t, 0xc0> execute_stack_bytes{};
    std::array<std::uint8_t, 0x30> signal_stack_bytes{};
    std::array<std::uint8_t, 0x8d4> context_bytes{};
    std::array<std::uint8_t, 0x3f8> queue_bytes{};
    std::array<std::uint8_t, 8> native_queue_bytes{};
    std::array<std::uint8_t, 0x78> queue_table_bytes{};
    const auto count = static_cast<std::uint32_t>(submit.executed_lists.size());
    require(count == 2, "submission fixture needs a candidate and an auxiliary list");
    std::ranges::copy(command_context.bytes, context_bytes.begin());
    std::ranges::copy(submit.queue.bytes, queue_bytes.begin());
    std::ranges::copy(linked.slot_owner.bytes.subspan(0x4c, 2), queue_bytes.begin() + 0x4c);
    write_u64(context_bytes, 0x8c8, 0x780000);
    const std::uint32_t auxiliary_count = count - 1;
    std::memcpy(context_bytes.data() + 0x8d0, &auxiliary_count, sizeof(auxiliary_count));
    write_u64(queue_bytes, 0x3e8, submit.execute.receiver);
    write_u64(upload_return_bytes, 0, name.image_base + 0x416c631);
    write_u64(upload_return_bytes, 0x100, name.image_base + 0x3c059f7);
    write_u64(upload_return_bytes, 0x150, name.image_base + 0x3c07f89);
    write_u64(upload_return_bytes, 0x1f0, name.image_base + factory_return);
    write_u64(worker_stack_bytes, 0, name.image_base + request.payload.return_rva);
    write_u64(reserve_frame_bytes, 0x38, name.image_base + staging.reserve.caller_return_rva);
    write_u64(close_stack_bytes, 0x38, name.image_base + 0x3ba6435);
    write_u64(close_stack_bytes, 0x98, name.image_base + 0x3c07aed);
    write_u64(execute_stack_bytes, 0xb8, name.image_base + submit.execute_dispatch_return_rva);
    write_u64(execute_stack_bytes, 0x20, array_address);
    write_u64(execute_stack_bytes, 0x28, (std::uint64_t{8} << 32) | count);
    for (std::size_t i = 0; i < count; ++i) {
        write_u64(execute_stack_bytes, 0x30 + i * 8, submit.executed_lists[i]);
    }
    write_u64(signal_stack_bytes, 0x28, name.image_base + submit.signal_dispatch_return_rva);
    write_u64(native_queue_bytes, 0, queue_methods);
    write_u64(list_table_bytes, 0x48, close_target);
    write_u64(queue_table_bytes, 0x50, execute_target);
    write_u64(queue_table_bytes, 0x70, signal_target);

    std::array<std::uint8_t, 0x30> fence_stack_bytes{};
    std::array<std::uint8_t, 8> getter_slot_bytes{}, fence_receiver_bytes{};
    std::array<std::uint8_t, 0x48> fence_method_bytes{};
    write_u64(fence_stack_bytes, 0x28, name.image_base + 0x33ba094);
    write_u64(getter_slot_bytes, 0, name.image_base + 0x3b74dc0);
    write_u64(fence_receiver_bytes, 0, native_fence_table);
    write_u64(fence_method_bytes, 0x40, completed_value_target);

    RequestMemory memory{{
        CopiedNativeBytes{descriptor_address, descriptor}, name.path_string, name.path_text,
        name.owner, name.file_texture, name.graphics_texture, name.named_reference, {},
        {reserve_frame, reserve_frame_bytes}, {staging.reserve.cursor_owner, cursor_bytes},
        {command_context.address, context_bytes},
        staging.allocated.descriptor, staging.validated.pool, staging.validated.selected_slot,
        staging.validated.buffer_owner, staging.validated.buffer, staging.validated.footprint_group,
        staging.validated.layout, {validation_stack, validation_stack_bytes}, {copy_stack, copy_stack_bytes},
        recorded.list, {recorded.receiver, receiver_bytes}, {list_table, list_table_bytes},
        {recorded.copy.staging_capture_address, transient_pixels}, {close_stack, close_stack_bytes},
        {execute_stack, execute_stack_bytes}, {signal_stack, signal_stack_bytes}, {submit.queue.address, queue_bytes},
        {submit.execute.receiver, native_queue_bytes}, {queue_methods, queue_table_bytes}, native_timeline,
        {upload_stack + 0x60c8, upload_return_bytes}, {upload_stack + 0x90, upload_scratch_bytes},
        {linked.entry.address, before_entry}, {fence_stack, fence_stack_bytes},
        {name.image_base + 0x60be988, getter_slot_bytes}, {submit.signal_fence, fence_receiver_bytes},
        {native_fence_table, fence_method_bytes}, {worker_stack, worker_stack_bytes}
    }};
    const auto read = [](void* context, std::uint64_t address, std::span<std::uint8_t> destination) noexcept {
        auto& fixture = *static_cast<RequestMemory*>(context);
        ++fixture.reads;
        const auto range = std::ranges::find_if(fixture.ranges, [=](const auto& candidate) {
            return candidate.address != 0 && address >= candidate.address
                && address - candidate.address < candidate.bytes.size();
        });
        if (range == fixture.ranges.end()) {
            return std::size_t{0};
        }
        if (range == fixture.ranges.begin() + pixels_range) {
            ++fixture.pixel_reads;
            fixture.pixel_address = address;
            fixture.pixel_bytes = destination.size();
        }
        if (range == fixture.ranges.begin() + timeline_entry_range) {
            ++fixture.timeline_entry_reads;
        }
        if (range == fixture.ranges.begin() + upload_scratch_range) {
            ++fixture.upload_scratch_reads;
        }
        const auto available = range->bytes.subspan(static_cast<std::size_t>(address - range->address));
        auto length = std::min(available.size(), destination.size());
        if (address == array_address) {
            ++fixture.list_reads;
            if (fixture.short_list) {
                --length;
            }
        }
        std::copy_n(available.begin(), length, destination.begin());
        return length;
    };
    const auto open = [&](ClimateD3D12RequestCapture& bridge, const Request& entry) {
        return bridge.begin(entry, read, &memory);
    };

    // Add the request, context-acquisition return and staging-copy return.
    const auto shifted_ordinal = [&](std::uint64_t ordinal) {
        return ordinal + 1 + (ordinal > 1 ? 1 : 0) + (ordinal > staging.allocation_ordinal ? 1 : 0);
    };
    const auto through = shifted_ordinal(std::visit([](const auto& event) { return event.ordinal; }, events.back()));
    std::vector<ClimateD3D12Event> shifted;
    shifted.reserve(through - 1);
    for (auto event : events) {
        const auto original = std::visit([](const auto& captured) { return captured.ordinal; }, event);
        const auto ordinal = shifted_ordinal(original);
        while (shifted.size() + 2 < ordinal) {
            shifted.emplace_back(ClimateCaptured{static_cast<std::uint64_t>(shifted.size() + 2), std::monostate{}});
        }
        std::visit([&](auto& captured) {
            captured.ordinal = ordinal;
            using Payload = std::decay_t<decltype(captured.payload)>;
            if constexpr (std::is_same_v<Payload, ClimateCopyRecorded>) {
                captured.payload.copy.record_ordinal = ordinal;
            } else if constexpr (std::is_same_v<Payload, NativeClimateD3D12FencePoll>) {
                captured.payload.native_return_ordinal = shifted_ordinal(captured.payload.native_return_ordinal);
                captured.payload.snapshot_ordinal = shifted_ordinal(captured.payload.snapshot_ordinal);
            } else if constexpr (std::is_same_v<Payload, ClimateCaptureInvalidation>) {
                captured.payload.ordinal = ordinal;
            }
        }, event);
        shifted.push_back(event);
    }
    const auto initial = std::get<Upload>(shifted.front());
    memory.ranges[source_range] = initial.payload.source;
    const ClimateCaptured upload_regs{initial.ordinal, NativeClimateInitialData{
        frame, initial.payload.return_rva, factory_return, initial.payload.receiver, initial.payload.source_argument,
        initial.payload.generation, initial.payload.upload_id
    }};
    const auto worker_return = std::ranges::find_if(shifted, [](const auto& event) {
        return std::holds_alternative<Return>(event);
    });
    require(worker_return != shifted.end(), "missing worker-return fixture");
    const auto result = std::get<Return>(*worker_return);
    const ClimateCaptured return_regs{result.ordinal, NativeClimateWorkerReturn{frame, result.payload.return_rva, 1}};
    const auto after_result = std::ranges::subrange(worker_return + 1, shifted.end());
    const auto named_event = std::ranges::find_if(after_result, [](const auto& event) {
        return std::holds_alternative<Name>(event);
    });
    require(named_event != shifted.end(), "missing name-store fixture");
    const ClimateCaptured name_regs{std::get<Name>(*named_event).ordinal, NativeClimateNameStore{
        0x36515e2, name.named_reference.address, name.named_reference.address + 0x30, name.owner.address
    }};
    const auto before_result = std::span(shifted.begin() + 1, worker_return);
    const auto before_name = std::span(worker_return + 1, named_event);
    const auto after_name = std::span(named_event + 1, shifted.end());
    const ClimateCaptured acquire_regs{initial.ordinal + 1, NativeClimateContextAcquired{
        frame, linked.context_return_rva, command_context.address, upload_stack
    }};
    const ClimateCaptured reserve_regs{shifted_ordinal(staging.reserve_ordinal), NativeClimateStagingReserve{
        frame, staging.reserve.instruction_rva, staging.reserve.caller_return_rva, reserve_frame,
        staging.reserve.buffer_owner, staging.reserve.first_byte, staging.reserve.byte_count
    }};
    const ClimateCaptured advance_regs{shifted_ordinal(staging.advance_ordinal), NativeClimateStagingAdvance{
        frame, staging.advance.instruction_rva, staging.advance.cursor_owner,
        staging.advance.buffer_owner, staging.advance.next_byte
    }};
    const ClimateCaptured allocation_regs{shifted_ordinal(staging.allocation_ordinal), NativeClimateStagingAllocationReturn{
        frame, staging.allocated.return_rva, 1, command_context.address, upload_stack
    }};
    const ClimateCaptured staging_copy_regs{allocation_regs.ordinal + 1, NativeClimateStagingCopyReturn{
        frame, linked.staging_return_rva, command_context.address, name.graphics_texture.address, upload_stack
    }};
    const ClimateCaptured map_regs{shifted_ordinal(staging.validation_ordinal) - 1, NativeClimateStagingMapReturn{
        frame, staging.validated.map_return_rva, staging.validated.mapped_base,
        staging.validated.descriptor, staging.validated.selected_slot.address
    }};
    const ClimateCaptured validation_regs{shifted_ordinal(staging.validation_ordinal), NativeClimateStagingValidationReturn{
        frame, staging.validated.return_rva, 1, command_context.address, validation_stack
    }};
    const ClimateCaptured copy_call{shifted_ordinal(recorded.copy.record_ordinal) - 1, NativeClimateCopyCall{
        frame, 0x3b7f71f, command_context.address, copy_stack, copy_target, recorded.receiver, destination_address,
        recorded.copy.destination_x, recorded.copy.destination_y, recorded.recording_generation
    }};
    const ClimateCaptured copy_return{copy_call.ordinal + 1, NativeClimateCopyReturn{
        frame, recorded.return_rva, command_context.address, copy_stack
    }};
    const auto timeline_event = std::ranges::find_if(shifted, [](const auto& event) {
        return std::holds_alternative<ClimateCaptured<NativeClimateD3D12TimelineCopy>>(event);
    });
    require(timeline_event != shifted.end(), "missing normalized timeline fixture");
    const auto timeline_ordinal = std::get<ClimateCaptured<NativeClimateD3D12TimelineCopy>>(*timeline_event).ordinal;
    const auto slot = native_bytes::value_at<std::uint16_t>(linked.slot_owner.bytes, 0x4c);
    const ClimateCaptured record_return_regs{copy_return.ordinal + 1, NativeClimateRecordReturn{
        frame, linked.record_return_rva, 1, command_context.address, upload_stack
    }};
    const ClimateCaptured merge_regs{timeline_ordinal - 2, NativeClimateTimelineMergeCall{
        frame, 0x3c07acc, command_context.address, upload_stack, name.graphics_texture.address,
        linked.timeline_argument, linked.timeline_generation
    }};
    const ClimateCaptured index_regs{timeline_ordinal - 1, NativeClimateTimelineIndex{
        frame, linked.executed_index_store_rva, command_context.address, upload_stack, name.graphics_texture.address, slot
    }};
    const ClimateCaptured store_regs{timeline_ordinal, NativeClimateTimelineIndex{
        frame, 0x3c07ad8, command_context.address, upload_stack, name.graphics_texture.address, slot
    }};
    const ClimateCaptured close_call{shifted_ordinal(submit.close.ordinal) - 1, NativeClimateCloseCall{
        frame, 0x3b76d25, command_context.address, close_stack, recorded.receiver, list_table
    }};
    const ClimateCaptured close_return{close_call.ordinal + 1, NativeClimateSubmissionReturn{
        frame, submit.close.return_rva, close_stack, command_context.address, submit.close_result
    }};
    const ClimateCaptured execute_call{shifted_ordinal(submit.execute.ordinal) - 1, NativeClimateExecuteCall{
        frame, 0x3b80ef4, command_context.address, execute_stack, submit.queue.address, submit.execute.receiver,
        execute_target, array_address, count, submit.execute_generation
    }};
    const ClimateCaptured execute_return{execute_call.ordinal + 1, NativeClimateSubmissionReturn{
        frame, submit.execute.return_rva, execute_stack, command_context.address, 0
    }};
    const ClimateCaptured signal_call{shifted_ordinal(submit.signal.ordinal) - 1, NativeClimateSignalCall{
        frame, 0x3b80844, signal_stack, submit.queue.address, native_timeline.address, submit.signal.receiver,
        submit.signal_fence, signal_target, submit.signal_value
    }};
    const ClimateCaptured signal_return{signal_call.ordinal + 1, NativeClimateSubmissionReturn{
        frame, submit.signal.return_rva, signal_stack, submit.queue.address, submit.signal_result
    }};
    const ClimateCaptured fence_call{shifted_ordinal(poll.native_return_ordinal) - 1, NativeClimateFenceCall{
        poll_frame, 0x3b74dd0, fence_stack, native_timeline.address, poll.native_receiver, native_fence_table,
        poll.timeline_generation
    }};
    const ClimateCaptured fence_return{fence_call.ordinal + 1, NativeClimateFenceResult{
        poll_frame, poll.native_return_rva, fence_stack, poll.native_completed_value, native_timeline.address
    }};
    const ClimateCaptured fence_snapshot{shifted_ordinal(poll.snapshot_ordinal), NativeClimateFenceResult{
        poll_frame, poll.getter_return_rva, fence_stack + 0x30, poll.native_completed_value, native_timeline.address
    }};
    const auto ordinal_of = [](const ClimateD3D12Event& event) {
        return std::visit([](const auto& captured) { return captured.ordinal; }, event);
    };
    const auto feed_one = [&](ClimateD3D12RequestCapture& bridge, const ClimateD3D12Event& event) {
        const auto ordinal = ordinal_of(event);
        if (ordinal == acquire_regs.ordinal) {
            return bridge.observe_context_acquired(acquire_regs, read, &memory);
        }
        if (ordinal == reserve_regs.ordinal) {
            return bridge.observe_staging_reserve(reserve_regs, read, &memory);
        }
        if (ordinal == advance_regs.ordinal) {
            return bridge.observe_staging_advance(advance_regs, read, &memory);
        }
        if (ordinal == allocation_regs.ordinal) {
            return bridge.observe_staging_allocation(allocation_regs, read, &memory);
        }
        if (ordinal == staging_copy_regs.ordinal) {
            return bridge.observe_staging_copy(staging_copy_regs);
        }
        if (ordinal == map_regs.ordinal) {
            return bridge.observe_staging_map(map_regs);
        }
        if (ordinal == validation_regs.ordinal) {
            memory.ranges[descriptor_range].bytes = cleared;
            const bool accepted = bridge.observe_staging_validation(validation_regs, read, &memory);
            memory.ranges[descriptor_range] = staging.allocated.descriptor;
            return accepted;
        }
        if (ordinal == copy_call.ordinal) {
            require(std::holds_alternative<ClimateCaptured<std::monostate>>(event), "copy call lacks a fixture ordinal");
            return bridge.observe_copy_call(copy_call, read, &memory);
        }
        if (ordinal == copy_return.ordinal) {
            require(std::holds_alternative<Recorded>(event), "copy return fixture is missing");
            return bridge.observe_copy_return(copy_return);
        }
        if (ordinal == record_return_regs.ordinal) {
            return bridge.observe_record_return(record_return_regs);
        }
        if (ordinal == merge_regs.ordinal) {
            memory.ranges[timeline_entry_range].bytes = before_entry;
            return bridge.observe_timeline_merge(merge_regs, read, &memory);
        }
        if (ordinal == index_regs.ordinal) {
            return bridge.observe_timeline_index(index_regs);
        }
        if (ordinal == store_regs.ordinal) {
            memory.ranges[timeline_entry_range].bytes = after_entry;
            const bool accepted = bridge.observe_timeline_store(store_regs, read, &memory);
            memory.ranges[timeline_entry_range].bytes = before_entry;
            return accepted;
        }
        if (ordinal == close_call.ordinal) {
            return bridge.observe_close_call(close_call, read, &memory);
        }
        if (ordinal == execute_call.ordinal) {
            return bridge.observe_execute_call(execute_call, read, &memory);
        }
        if (ordinal == signal_call.ordinal) {
            return bridge.observe_signal_call(signal_call, read, &memory);
        }
        for (const auto& returned : {close_return, execute_return, signal_return}) {
            if (ordinal == returned.ordinal) {
                return bridge.observe_submission_return(returned);
            }
        }
        if (ordinal == fence_call.ordinal) {
            return bridge.observe_fence_call(fence_call, read, &memory);
        }
        if (ordinal == fence_return.ordinal) {
            return bridge.observe_fence_result(fence_return);
        }
        if (ordinal == fence_snapshot.ordinal) {
            memory.ranges[timeline_entry_range].bytes = after_entry;
            const bool accepted = bridge.observe_fence_snapshot(fence_snapshot, read, &memory);
            memory.ranges[timeline_entry_range].bytes = before_entry;
            return accepted;
        }
        return bridge.append(event);
    };
    const auto feed = [&](ClimateD3D12RequestCapture& bridge, std::span<const ClimateD3D12Event> tail) {
        for (const auto& event : tail) {
            if (!feed_one(bridge, event)) {
                throw std::runtime_error("candidate observation refused at ordinal " + std::to_string(ordinal_of(event)));
            }
        }
    };

    ClimateD3D12RequestCapture bridge;
    {
        Bytes transient(name.path_text.bytes.begin(), name.path_text.bytes.end());
        transient.front() = 'X';
        memory.ranges[text_range].bytes = transient;
        require(!open(bridge, request), "unrelated texture armed capture");
        transient.front() = name.path_text.bytes.front();
        ++memory.ranges[string_range].address;
        require(!open(bridge, request), "broken request descriptor link armed capture");
        memory.ranges[string_range] = name.path_string;
        memory.ranges[request_range].bytes = std::span(descriptor).first(10);
        require(!open(bridge, request), "short request descriptor armed capture");
        memory.ranges[request_range].bytes = descriptor;
        auto wrong = request;
        ++wrong.payload.return_rva;
        memory.reads = 0;
        require(!open(bridge, wrong) && memory.reads == 0, "another worker route read or armed capture");
        require(open(bridge, request) && memory.reads == 3, "named worker did not read the exact path chain");
        std::ranges::fill(transient, std::uint8_t{0});
        memory.ranges[text_range] = name.path_text;
    }
    require(bridge.observe_upload(upload_regs, read, &memory), "selected worker upload refused");
    feed(bridge, before_result);
    const auto used_offset = native_bytes::value_at<std::uint64_t>(recorded.copy.source.bytes, 0x10)
        - recorded.copy.staging_first_byte;
    require(used_offset != 0 && memory.pixel_reads == 1
            && memory.pixel_address == recorded.copy.staging_capture_address + used_offset
            && memory.pixel_bytes == transient_pixels.size() - used_offset, "copy read the wrong mapped row span");
    std::ranges::fill(transient_pixels, std::uint8_t{0});
    require(memory.list_reads == 1, "Execute did not copy the exact array once");
    require(memory.timeline_entry_reads == 2 && memory.upload_scratch_reads == 0,
            "timeline pair or native staging descriptor was read from the wrong address");
    write_u64(execute_stack_bytes, 0x38, 0);
    require(bridge.observe_worker_return(return_regs, read, &memory), "successful worker return refused");
    feed(bridge, before_name);
    require(bridge.observe_name(name_regs, read, &memory), "same named texture refused");
    feed(bridge, after_name);
    const auto map = bridge.finish(baseline, through, true);
    const auto decoded = decode_climate_grid(baseline);
    require(map && map->texture() == result.payload.lifetime && decoded
            && std::ranges::equal(map->cpu_words(), *decoded), "named request failed to replay the admitted upload");
    std::ranges::copy(recorded.copy.staging_bytes, transient_pixels.begin());
    write_u64(execute_stack_bytes, 0x38, submit.executed_lists.back());

    const auto refuses_upload = [&](const ClimateCaptured<NativeClimateInitialData>& observation,
                                    std::size_t expected_reads) {
        ClimateD3D12RequestCapture candidate;
        require(open(candidate, request), "upload refusal fixture did not start");
        memory.reads = 0;
        return !candidate.observe_upload(observation, read, &memory) && memory.reads == expected_reads
            && !candidate.observe_upload(upload_regs, read, &memory) && !candidate.finish(baseline, through, true);
    };
    auto wrong_upload = upload_regs;
    ++wrong_upload.payload.frame.invocation;
    require(refuses_upload(wrong_upload, 0), "upload from another worker invocation admitted or read");
    wrong_upload = upload_regs;
    ++wrong_upload.payload.factory_return_rva;
    require(refuses_upload(wrong_upload, 0), "upload from another factory admitted or read");
    wrong_upload = upload_regs;
    ++wrong_upload.payload.return_rva;
    require(refuses_upload(wrong_upload, 0), "unrelated initial-data site admitted or read");
    wrong_upload = upload_regs;
    ++wrong_upload.payload.receiver_argument;
    require(refuses_upload(wrong_upload, 1), "foreign graphics receiver admitted or read");
    wrong_upload = upload_regs;
    wrong_upload.ordinal = request.ordinal;
    require(refuses_upload(wrong_upload, 0), "upload outside request order admitted or read");
    memory.ranges[source_range].bytes = initial.payload.source.bytes.first(8);
    require(refuses_upload(upload_regs, 3), "short R8 source descriptor admitted");
    memory.ranges[source_range] = initial.payload.source;

    ClimateD3D12RequestCapture nested;
    auto nested_request = request;
    ++nested_request.ordinal;
    ++nested_request.payload.frame.invocation;
    require(open(nested, request) && !open(nested, nested_request)
            && !nested.observe_upload(upload_regs, read, &memory), "overlapping worker scope admitted");

    ClimateD3D12RequestCapture no_upload;
    require(open(no_upload, request) && !no_upload.observe_worker_return(return_regs, read, &memory)
            && !no_upload.finish(baseline, through, true), "worker success without initial data admitted");

    const auto reach_staging = [&](ClimateD3D12RequestCapture& candidate, std::uint64_t stop) {
        require(open(candidate, request) && candidate.observe_upload(upload_regs, read, &memory),
                "staging fixture did not start");
        for (const auto& event : before_result) {
            if (ordinal_of(event) >= stop) {
                break;
            }
            require(feed_one(candidate, event), "staging fixture refused an earlier observation");
        }
        memory.reads = 0;
        memory.pixel_reads = 0;
        memory.list_reads = 0;
        memory.timeline_entry_reads = 0;
        memory.upload_scratch_reads = 0;
    };

    const auto refuses_acquire = [&](const ClimateCaptured<NativeClimateContextAcquired>& observation,
                                     std::size_t reads) {
        ClimateD3D12RequestCapture candidate;
        reach_staging(candidate, acquire_regs.ordinal);
        return !candidate.observe_context_acquired(observation, read, &memory) && memory.reads == reads;
    };
    auto wrong_acquire = acquire_regs;
    ++wrong_acquire.payload.return_rva;
    require(refuses_acquire(wrong_acquire, 0), "unrelated acquisition reached native stack");
    upload_return_bytes[0] ^= 1;
    require(refuses_acquire(acquire_regs, 1), "unrelated upload stack reached command context");
    upload_return_bytes[0] ^= 1;

    ClimateD3D12RequestCapture wrong_allocator_stack;
    reach_staging(wrong_allocator_stack, allocation_regs.ordinal);
    auto wrong_allocation = allocation_regs;
    wrong_allocation.payload.stack_pointer += 0x20;
    require(!wrong_allocator_stack.observe_staging_allocation(wrong_allocation, read, &memory)
            && memory.reads == 0, "wrong allocator stack reached a staging descriptor");

    ClimateD3D12RequestCapture foreign_staging_copy;
    reach_staging(foreign_staging_copy, staging_copy_regs.ordinal);
    auto wrong_staging_copy = staging_copy_regs;
    ++wrong_staging_copy.payload.graphics_texture;
    require(!foreign_staging_copy.observe_staging_copy(wrong_staging_copy), "another texture staged the candidate");

    ClimateD3D12RequestCapture missing_staging_copy;
    reach_staging(missing_staging_copy, staging_copy_regs.ordinal);
    auto early_map = map_regs;
    early_map.ordinal = staging_copy_regs.ordinal;
    require(!missing_staging_copy.observe_staging_map(early_map), "Map advanced without the staging copy");

    ClimateD3D12RequestCapture foreign_reserve;
    reach_staging(foreign_reserve, reserve_regs.ordinal);
    auto wrong_reserve = reserve_regs;
    wrong_reserve.payload.caller_return_rva = 0x3ba4527;
    require(!foreign_reserve.observe_staging_reserve(wrong_reserve, read, &memory) && memory.reads == 0,
            "alternate reserve route read or admitted a buffer");

    ClimateD3D12RequestCapture short_buffer;
    reach_staging(short_buffer, reserve_regs.ordinal);
    memory.ranges[buffer_range].bytes = staging.validated.buffer.bytes.first(0xd8);
    require(!short_buffer.observe_staging_reserve(reserve_regs, read, &memory), "short staging buffer admitted");
    memory.ranges[buffer_range] = staging.validated.buffer;

    ClimateD3D12RequestCapture bad_cursor;
    reach_staging(bad_cursor, advance_regs.ordinal);
    auto wrong_advance = advance_regs;
    ++wrong_advance.payload.next_byte;
    require(!bad_cursor.observe_staging_advance(wrong_advance, read, &memory) && memory.reads == 0,
            "incorrect cursor advance read or admitted");

    ClimateD3D12RequestCapture failed_allocator;
    reach_staging(failed_allocator, allocation_regs.ordinal);
    auto bad_result = allocation_regs;
    bad_result.payload.result = 0;
    require(!failed_allocator.observe_staging_allocation(bad_result, read, &memory) && memory.reads == 0,
            "failed allocator read or admitted a descriptor");

    ClimateD3D12RequestCapture unrelated_pool;
    reach_staging(unrelated_pool, allocation_regs.ordinal);
    Bytes alternate_pool(staging.validated.pool.bytes.begin(), staging.validated.pool.bytes.end());
    alternate_pool[0] ^= std::uint8_t{1};
    memory.ranges[pool_range].bytes = alternate_pool;
    require(!unrelated_pool.observe_staging_allocation(allocation_regs, read, &memory) && memory.reads == 2,
            "foreign pool reached descriptor reading");
    memory.ranges[pool_range] = staging.validated.pool;

    ClimateD3D12RequestCapture wrong_map;
    reach_staging(wrong_map, map_regs.ordinal);
    auto foreign_map = map_regs;
    ++foreign_map.payload.slot;
    require(!wrong_map.observe_staging_map(foreign_map), "unrelated Map slot admitted");

    ClimateD3D12RequestCapture unconsumed_descriptor;
    reach_staging(unconsumed_descriptor, validation_regs.ordinal);
    require(!unconsumed_descriptor.observe_staging_validation(validation_regs, read, &memory) && memory.reads == 2,
            "unconsumed descriptor was followed to the pool");

    ClimateD3D12RequestCapture wrong_slot_output;
    reach_staging(wrong_slot_output, validation_regs.ordinal);
    validation_stack_bytes[0x80] ^= std::uint8_t{1};
    require(!wrong_slot_output.observe_staging_validation(validation_regs, read, &memory) && memory.reads == 1,
            "foreign output slot was followed to the pool");
    validation_stack_bytes[0x80] ^= std::uint8_t{1};

    ClimateD3D12RequestCapture incomplete_layout;
    reach_staging(incomplete_layout, validation_regs.ordinal);
    memory.ranges[descriptor_range].bytes = cleared;
    memory.ranges[layout_range].bytes = staging.validated.layout.bytes.first(0x20);
    require(!incomplete_layout.observe_staging_validation(validation_regs, read, &memory),
            "truncated footprint row admitted");
    memory.ranges[layout_range] = staging.validated.layout;
    memory.ranges[descriptor_range] = staging.allocated.descriptor;

    ClimateD3D12RequestCapture stage_bypass;
    reach_staging(stage_bypass, reserve_regs.ordinal);
    require(!stage_bypass.append(ClimateCaptured{reserve_regs.ordinal, staging.reserve}),
            "prebuilt reservation bypassed the scoped reader");

    ClimateD3D12RequestCapture overlap;
    reach_staging(overlap, reserve_regs.ordinal);
    require(overlap.observe_staging_reserve(reserve_regs, read, &memory), "overlap fixture refused reservation");
    const ClimateCaptureInvalidation overlapping_range{
        reserve_regs.ordinal + 1, ClimateCaptureChange::staging_range_changed,
        staging.reserve.resource, staging.reserve.first_byte, 1
    };
    require(!overlap.append(ClimateCaptured{overlapping_range.ordinal, overlapping_range}),
            "overlapping reuse survived to the next staging read");
    memory.reads = 0;
    require(!overlap.observe_staging_advance(advance_regs, read, &memory) && memory.reads == 0
            && !overlap.finish(baseline, through, true), "overlapping reuse left an active staging candidate");

    ClimateD3D12RequestCapture disposed_layout;
    reach_staging(disposed_layout, map_regs.ordinal);
    const ClimateCaptureInvalidation disposition{
        map_regs.ordinal, ClimateCaptureChange::staging_pool_layout_disposed, staging.allocated.pool
    };
    require(!disposed_layout.append(ClimateCaptured{disposition.ordinal, disposition})
            && !disposed_layout.observe_staging_map(map_regs), "disposed pool layout left an active staging candidate");

    const auto refuses_copy = [&](const ClimateCaptured<NativeClimateCopyCall>& attempt,
                                  std::size_t expected_reads, std::size_t expected_pixel_reads = 0) {
        ClimateD3D12RequestCapture candidate;
        reach_staging(candidate, copy_call.ordinal);
        return !candidate.observe_copy_call(attempt, read, &memory)
            && memory.reads == expected_reads && memory.pixel_reads == expected_pixel_reads
            && !candidate.observe_copy_return(copy_return) && !candidate.finish(baseline, through, true);
    };
    auto wrong_copy = copy_call;
    ++wrong_copy.payload.instruction_rva;
    require(refuses_copy(wrong_copy, 0), "unrelated COM instruction reached a read");
    wrong_copy = copy_call;
    ++wrong_copy.payload.destination;
    require(refuses_copy(wrong_copy, 0), "non-stack destination reached a read");
    wrong_copy = copy_call;
    ++wrong_copy.payload.destination_y;
    require(refuses_copy(wrong_copy, 0), "nonzero destination Y reached a read");
    copy_stack_bytes[0x108] ^= 1;
    require(refuses_copy(copy_call, 1), "another dispatch reached the copy arguments");
    copy_stack_bytes[0x108] ^= 1;
    copy_stack_bytes[0x20] = 1;
    require(refuses_copy(copy_call, 2), "nonzero destination Z reached the list");
    copy_stack_bytes[0x20] = 0;
    copy_stack_bytes[0x30] = 1;
    require(refuses_copy(copy_call, 2), "a source box reached the list");
    copy_stack_bytes[0x30] = 0;
    copy_stack_bytes[0x28] ^= 1;
    require(refuses_copy(copy_call, 2), "non-stack source reached the list");
    copy_stack_bytes[0x28] ^= 1;
    wrong_copy = copy_call;
    ++wrong_copy.payload.list_receiver;
    require(refuses_copy(wrong_copy, 4), "foreign list receiver reached the COM table");
    wrong_copy = copy_call;
    ++wrong_copy.payload.target;
    require(refuses_copy(wrong_copy, 6), "unrelated method reached the copy locations");
    copy_stack_bytes[0xa8 + 0x10] = 1;
    require(refuses_copy(copy_call, 10), "wrong destination subresource reached staging");
    copy_stack_bytes[0xa8 + 0x10] = 0;
    copy_stack_bytes[0x78 + 0x28] ^= 1;
    require(refuses_copy(copy_call, 10), "unaligned copy row pitch reached staging");
    copy_stack_bytes[0x78 + 0x28] ^= 1;
    copy_stack_bytes[0x78 + 0x11] ^= 2;
    require(refuses_copy(copy_call, 10), "a mismatched placed footprint reached staging");
    copy_stack_bytes[0x78 + 0x11] ^= 2;
    memory.ranges[pixels_range].bytes = std::span(transient_pixels).first(transient_pixels.size() - 1);
    require(refuses_copy(copy_call, 13, 1), "a partial mapped copy was retained");
    memory.ranges[pixels_range].bytes = transient_pixels;

    Bytes out_of_bounds_layout(staging.validated.layout.bytes.begin(), staging.validated.layout.bytes.end());
    const auto layout_offset = native_bytes::value_at<std::uint64_t>(staging.validated.layout.bytes, 8);
    write_u64(out_of_bounds_layout, 8, layout_offset + 0x200);
    memory.ranges[layout_range].bytes = out_of_bounds_layout;
    const auto source_offset = native_bytes::value_at<std::uint64_t>(recorded.copy.source.bytes, 0x10);
    write_u64(copy_stack_bytes, 0x78 + 0x10, source_offset + 0x200);
    require(refuses_copy(copy_call, 10), "a valid footprint exceeded its reservation and reached staging");
    write_u64(copy_stack_bytes, 0x78 + 0x10, source_offset);
    memory.ranges[layout_range] = staging.validated.layout;

    ClimateD3D12RequestCapture changed_mapping;
    reach_staging(changed_mapping, copy_call.ordinal);
    Bytes remapped_buffer(staging.validated.buffer.bytes.begin(), staging.validated.buffer.bytes.end());
    remapped_buffer[0xc8] ^= 1;
    memory.ranges[buffer_range].bytes = remapped_buffer;
    require(!changed_mapping.observe_copy_call(copy_call, read, &memory) && memory.reads == 12
            && memory.pixel_reads == 0, "a changed buffer mapping reached the pixel read");
    memory.ranges[buffer_range] = staging.validated.buffer;

    ClimateD3D12RequestCapture record_bypass;
    reach_staging(record_bypass, copy_call.ordinal);
    require(!record_bypass.append(Recorded{copy_call.ordinal, recorded}) && memory.reads == 0,
            "prebuilt copy bypassed the scoped reader");

    ClimateD3D12RequestCapture foreign_return;
    reach_staging(foreign_return, copy_call.ordinal);
    auto wrong_copy_return = copy_return;
    ++wrong_copy_return.payload.stack_pointer;
    require(foreign_return.observe_copy_call(copy_call, read, &memory)
            && !foreign_return.observe_copy_return(wrong_copy_return)
            && !foreign_return.observe_worker_return(return_regs, read, &memory),
            "a return on another stack completed the copy");

    ClimateD3D12RequestCapture missing_return;
    reach_staging(missing_return, copy_call.ordinal);
    require(missing_return.observe_copy_call(copy_call, read, &memory)
            && missing_return.append(ClimateCaptured{copy_return.ordinal, std::monostate{}})
            && !missing_return.observe_worker_return(return_regs, read, &memory)
            && !missing_return.finish(baseline, through, true),
            "a missing COM return produced a map");

    ClimateD3D12RequestCapture reused_at_return;
    reach_staging(reused_at_return, copy_call.ordinal);
    const ClimateCaptureInvalidation reuse_during_call{
        copy_return.ordinal, ClimateCaptureChange::staging_range_changed, staging.reserve.resource,
        staging.reserve.first_byte, staging.reserve.byte_count
    };
    require(reused_at_return.observe_copy_call(copy_call, read, &memory)
            && !reused_at_return.append(ClimateCaptured{reuse_during_call.ordinal, reuse_during_call})
            && !reused_at_return.observe_copy_return(copy_return), "staging reuse during the COM call survived");

    ClimateD3D12RequestCapture failed_record;
    reach_staging(failed_record, record_return_regs.ordinal);
    auto wrong_record = record_return_regs;
    wrong_record.payload.result = 0;
    require(!failed_record.observe_record_return(wrong_record), "failed wrapper advanced to timeline merge");

    ClimateD3D12RequestCapture wrong_pair;
    reach_staging(wrong_pair, merge_regs.ordinal);
    auto wrong_merge = merge_regs;
    ++wrong_merge.payload.timeline_argument;
    require(!wrong_pair.observe_timeline_merge(wrong_merge, read, &memory) && memory.reads == 0,
            "foreign timeline argument reached a read");

    ClimateD3D12RequestCapture unbounded_slot;
    reach_staging(unbounded_slot, merge_regs.ordinal);
    const auto old_slot_byte = queue_bytes[0x4c];
    queue_bytes[0x4c] = 3;
    require(!unbounded_slot.observe_timeline_merge(merge_regs, read, &memory) && memory.timeline_entry_reads == 0,
            "invalid native slot reached an entry read");
    queue_bytes[0x4c] = old_slot_byte;

    ClimateD3D12RequestCapture wrong_index;
    reach_staging(wrong_index, index_regs.ordinal);
    auto other_index = index_regs;
    ++other_index.payload.index;
    require(!wrong_index.observe_timeline_index(other_index), "different AX slot advanced to index publication");

    ClimateD3D12RequestCapture unstored_index;
    reach_staging(unstored_index, store_regs.ordinal);
    Bytes wrong_texture(name.graphics_texture.bytes.begin(), name.graphics_texture.bytes.end());
    wrong_texture[0xaa] ^= 1;
    memory.ranges[graphics_range].bytes = wrong_texture;
    memory.ranges[timeline_entry_range].bytes = after_entry;
    require(!unstored_index.observe_timeline_store(store_regs, read, &memory), "wrong published index accepted");
    memory.ranges[graphics_range] = name.graphics_texture;
    memory.ranges[timeline_entry_range].bytes = before_entry;

    ClimateD3D12RequestCapture changed_merge_value;
    reach_staging(changed_merge_value, store_regs.ordinal);
    Bytes invented_entry = after_entry;
    invented_entry[8] ^= 2;
    memory.ranges[timeline_entry_range].bytes = invented_entry;
    require(!changed_merge_value.observe_timeline_store(store_regs, read, &memory),
            "invented post-merge value accepted");
    memory.ranges[timeline_entry_range].bytes = before_entry;

    ClimateD3D12RequestCapture previous_foreign_timeline;
    before_entry[0] ^= 1;
    reach_staging(previous_foreign_timeline, store_regs.ordinal);
    memory.ranges[timeline_entry_range].bytes = after_entry;
    require(!previous_foreign_timeline.observe_timeline_store(store_regs, read, &memory),
            "larger value borrowed from a different timeline");
    before_entry[0] ^= 1;
    memory.ranges[timeline_entry_range].bytes = before_entry;

    ClimateD3D12RequestCapture first_demand;
    auto empty_entry = before_entry;
    std::ranges::fill(before_entry, std::uint8_t{0});
    reach_staging(first_demand, store_regs.ordinal);
    Bytes initial_entry = after_entry;
    write_u64(initial_entry, 8, native_bytes::value_at<std::uint64_t>(command_context.bytes, 0x5b8));
    memory.ranges[timeline_entry_range].bytes = initial_entry;
    require(first_demand.observe_timeline_store(store_regs, read, &memory),
            "qualified new timeline entry was refused");
    for (const auto& event : before_result) {
        const auto ordinal = ordinal_of(event);
        if (ordinal > store_regs.ordinal && ordinal < close_call.ordinal) {
            require(feed_one(first_demand, event), "new timeline could not reach Close");
        }
    }
    require(first_demand.observe_close_call(close_call, read, &memory), "new timeline did not advance to Close");
    std::ranges::copy(empty_entry, before_entry.begin());
    memory.ranges[timeline_entry_range].bytes = before_entry;

    ClimateD3D12RequestCapture retired_timeline;
    reach_staging(retired_timeline, merge_regs.ordinal);
    const ClimateCaptureInvalidation retired{
        merge_regs.ordinal, ClimateCaptureChange::timeline_retired, linked.timeline.address
    };
    require(!retired_timeline.append(ClimateCaptured{retired.ordinal, retired})
            && !retired_timeline.observe_timeline_merge(merge_regs, read, &memory) && memory.reads == 0,
            "retired timeline reached another memory read");

    ClimateD3D12RequestCapture timeline_bypass;
    reach_staging(timeline_bypass, store_regs.ordinal);
    require(!timeline_bypass.append(*timeline_event) && memory.reads == 0,
            "prebuilt timeline bypassed the scoped reader");

    ClimateD3D12RequestCapture wrong_close_path;
    reach_staging(wrong_close_path, close_call.ordinal);
    close_stack_bytes[0x98] ^= 1;
    require(!wrong_close_path.observe_close_call(close_call, read, &memory) && memory.reads == 2,
            "unrelated Close reached the command list");
    close_stack_bytes[0x98] ^= 1;

    const auto refuses_return = [&](const ClimateCaptured<NativeClimateSubmissionReturn>& returned) {
        ClimateD3D12RequestCapture candidate;
        reach_staging(candidate, returned.ordinal);
        return !candidate.observe_submission_return(returned)
            && !candidate.observe_worker_return(return_regs, read, &memory) && memory.reads == 0;
    };
    auto failed_return = close_return;
    failed_return.payload.result = -1;
    require(refuses_return(failed_return), "failed Close advanced to Execute");
    failed_return = execute_return;
    ++failed_return.payload.stack_pointer;
    require(refuses_return(failed_return), "another Execute frame advanced to Signal");
    failed_return = signal_return;
    failed_return.payload.result = -1;
    require(refuses_return(failed_return), "failed Signal advanced to worker success");

    const auto refuses_execute = [&](const ClimateCaptured<NativeClimateExecuteCall>& call, std::size_t reads,
                                     std::size_t list_reads) {
        ClimateD3D12RequestCapture candidate;
        reach_staging(candidate, call.ordinal);
        return !candidate.observe_execute_call(call, read, &memory)
            && memory.reads == reads && memory.list_reads == list_reads;
    };
    auto wrong_execute = execute_call;
    wrong_execute.payload.count = 65;
    require(refuses_execute(wrong_execute, 0, 0), "oversized Execute reached the reader");
    wrong_execute = execute_call;
    ++wrong_execute.payload.recording_generation;
    require(refuses_execute(wrong_execute, 0, 0), "replaced list generation reached the reader");
    wrong_execute = execute_call;
    ++wrong_execute.payload.queue;
    require(refuses_execute(wrong_execute, 0, 0), "foreign queue reached the reader");
    execute_stack_bytes[0xb8] ^= 1;
    require(refuses_execute(execute_call, 1, 0), "another dispatch reached the list header");
    execute_stack_bytes[0xb8] ^= 1;
    execute_stack_bytes[0x28] ^= 1;
    require(refuses_execute(execute_call, 2, 0), "another array count reached native objects");
    execute_stack_bytes[0x28] ^= 1;
    context_bytes[0x8d0] ^= 1;
    require(refuses_execute(execute_call, 3, 0), "a mismatched auxiliary count reached the queue");
    context_bytes[0x8d0] ^= 1;
    queue_bytes[0x4e] = 1;
    require(refuses_execute(execute_call, 4, 0), "non-direct queue reached the native array");
    queue_bytes[0x4e] = 2;
    queue_table_bytes[0x50] ^= 1;
    require(refuses_execute(execute_call, 6, 0), "different Execute method reached the native array");
    queue_table_bytes[0x50] ^= 1;
    write_u64(execute_stack_bytes, 0x30, submit.executed_lists.back());
    require(refuses_execute(execute_call, 8, 1), "duplicate candidate list admitted");
    write_u64(execute_stack_bytes, 0x30, submit.executed_lists.front());
    memory.short_list = true;
    require(refuses_execute(execute_call, 8, 1), "partial Execute array admitted");
    memory.short_list = false;

    ClimateD3D12RequestCapture grown_array;
    reach_staging(grown_array, execute_call.ordinal);
    auto heap_call = execute_call;
    heap_call.payload.count = 9;
    heap_call.payload.lists = 0x790000;
    std::array<std::uint8_t, 9 * 8> heap_lists{};
    for (std::size_t i = 0; i + 1 < heap_call.payload.count; ++i) {
        write_u64(heap_lists, i * 8, 0x7a0000 + i * 0x100);
    }
    write_u64(heap_lists, (heap_call.payload.count - 1) * 8, submit.executed_lists.back());
    const auto original_stack_range = memory.ranges[reserve_frame_range];
    memory.ranges[reserve_frame_range] = {heap_call.payload.lists, heap_lists};
    write_u64(execute_stack_bytes, 0x20, heap_call.payload.lists);
    write_u64(execute_stack_bytes, 0x28, (std::uint64_t{16} << 32) | heap_call.payload.count);
    context_bytes[0x8d0] = 8;
    require(grown_array.observe_execute_call(heap_call, read, &memory)
            && grown_array.observe_submission_return(execute_return), "qualified heap-backed Execute refused");
    memory.ranges[reserve_frame_range] = original_stack_range;
    write_u64(execute_stack_bytes, 0x20, array_address);
    write_u64(execute_stack_bytes, 0x28, (std::uint64_t{8} << 32) | count);
    context_bytes[0x8d0] = static_cast<std::uint8_t>(auxiliary_count);

    ClimateD3D12RequestCapture reset_while_executing;
    reach_staging(reset_while_executing, execute_return.ordinal);
    const ClimateCaptureInvalidation reset{
        execute_return.ordinal, ClimateCaptureChange::command_list_reset, submit.record_list.address
    };
    require(!reset_while_executing.append(ClimateCaptured{reset.ordinal, reset})
            && !reset_while_executing.observe_submission_return(execute_return), "list reset survived Execute");

    const auto refuses_signal = [&](const ClimateCaptured<NativeClimateSignalCall>& call, std::size_t reads) {
        ClimateD3D12RequestCapture candidate;
        reach_staging(candidate, call.ordinal);
        return !candidate.observe_signal_call(call, read, &memory) && memory.reads == reads;
    };
    auto wrong_signal = signal_call;
    ++wrong_signal.payload.value;
    require(refuses_signal(wrong_signal, 0), "unrelated fence value reached the reader");
    wrong_signal = signal_call;
    ++wrong_signal.payload.fence;
    require(refuses_signal(wrong_signal, 6), "unrelated native fence admitted");
    signal_stack_bytes[0x28] ^= 1;
    require(refuses_signal(signal_call, 1), "another Signal dispatch reached the queue");
    signal_stack_bytes[0x28] ^= 1;

    for (const auto ordinal : {close_call.ordinal, execute_call.ordinal, signal_call.ordinal}) {
        ClimateD3D12RequestCapture bypass_submission;
        reach_staging(bypass_submission, ordinal);
        const auto prebuilt = std::ranges::find_if(shifted, [=](const auto& event) {
            return ordinal_of(event) == ordinal + 1;
        });
        require(prebuilt != shifted.end(), "submission fixture is missing");
        auto bypass = *prebuilt;
        std::visit([ordinal](auto& item) { item.ordinal = ordinal; }, bypass);
        require(!bypass_submission.append(bypass) && memory.reads == 0,
                "prebuilt submission record bypassed its scoped reader");
    }

    const auto start = [&](ClimateD3D12RequestCapture& candidate) {
        require(open(candidate, request) && candidate.observe_upload(upload_regs, read, &memory),
                "worker return fixture did not start");
        feed(candidate, before_result);
    };
    const auto refuses_result = [&](const ClimateCaptured<NativeClimateWorkerReturn>& observation,
                                    std::size_t expected_reads) {
        ClimateD3D12RequestCapture candidate;
        start(candidate);
        memory.reads = 0;
        return !candidate.observe_worker_return(observation, read, &memory) && memory.reads == expected_reads
            && !candidate.observe_worker_return(return_regs, read, &memory) && !candidate.finish(baseline, through, true);
    };
    auto wrong_return = return_regs;
    wrong_return.payload.result = 0;
    require(refuses_result(wrong_return, 0), "failed AL result read owner or left a candidate");
    wrong_return.payload.result = 2;
    require(refuses_result(wrong_return, 0), "unrecognized AL result read or admitted an owner");
    wrong_return = return_regs;
    ++wrong_return.payload.frame.thread;
    require(refuses_result(wrong_return, 0), "worker return from another thread admitted or read");
    wrong_return = return_regs;
    ++wrong_return.ordinal;
    require(refuses_result(wrong_return, 0), "out-of-order worker return read owner");
    memory.ranges[owner_range].bytes = name.owner.bytes.first(0x78);
    require(refuses_result(return_regs, 1), "worker result admitted without a complete file-child slot");
    memory.ranges[owner_range] = name.owner;

    ClimateD3D12RequestCapture bypass;
    start(bypass);
    require(!bypass.append(result) && !bypass.finish(baseline, through, true), "generic worker return bypass admitted");

    const auto reach_name = [&](ClimateD3D12RequestCapture& candidate) {
        start(candidate);
        require(candidate.observe_worker_return(return_regs, read, &memory), "name fixture refused worker return");
        feed(candidate, before_name);
    };
    const auto refuses_name = [&](const ClimateCaptured<NativeClimateNameStore>& observation,
                                  std::size_t expected_reads) {
        ClimateD3D12RequestCapture candidate;
        reach_name(candidate);
        memory.reads = 0;
        return !candidate.observe_name(observation, read, &memory) && memory.reads == expected_reads
            && !candidate.observe_name(name_regs, read, &memory) && !candidate.finish(baseline, through, true);
    };
    auto wrong_name = name_regs;
    --wrong_name.payload.next_rva;
    require(refuses_name(wrong_name, 0), "pre-store name observation admitted or read");
    wrong_name = name_regs;
    ++wrong_name.payload.owner_slot;
    require(refuses_name(wrong_name, 0), "wrong RSI owner slot admitted or read");
    wrong_name = name_regs;
    ++wrong_name.payload.owner_argument;
    require(refuses_name(wrong_name, 0), "different RCX owner admitted or read");
    memory.ranges[reference_bytes].bytes = name.named_reference.bytes.first(0x30);
    require(refuses_name(name_regs, 1), "short named reference admitted");
    memory.ranges[reference_bytes] = name.named_reference;

    ClimateD3D12RequestCapture replaced_child;
    reach_name(replaced_child);
    Bytes replaced_owner(name.owner.bytes.begin(), name.owner.bytes.end());
    replaced_owner[0x78] ^= std::uint8_t{1};
    memory.ranges[owner_range].bytes = replaced_owner;
    require(!replaced_child.observe_name(name_regs, read, &memory) && !replaced_child.finish(baseline, through, true),
            "changed retained file child produced a map");
    memory.ranges[owner_range] = name.owner;

    ClimateD3D12RequestCapture name_bypass;
    reach_name(name_bypass);
    require(!name_bypass.append(*named_event) && !name_bypass.finish(baseline, through, true),
            "generic named snapshot bypass admitted");

    const auto reach_fence = [&](ClimateD3D12RequestCapture& candidate, std::uint64_t stop) {
        reach_name(candidate);
        require(candidate.observe_name(name_regs, read, &memory), "fence fixture did not retain the name");
        for (const auto& event : after_name) {
            if (ordinal_of(event) >= stop) {
                break;
            }
            require(feed_one(candidate, event), "fence fixture refused an earlier observation");
        }
        memory.reads = 0;
        memory.timeline_entry_reads = 0;
    };

    ClimateD3D12RequestCapture unnamed_fence;
    reach_name(unnamed_fence);
    memory.reads = 0;
    auto early_fence = fence_call;
    early_fence.ordinal = name_regs.ordinal;
    require(!unnamed_fence.observe_fence_call(early_fence, read, &memory) && memory.reads == 0,
            "completion was observed before name retention");

    const auto refuses_fence_call = [&](const ClimateCaptured<NativeClimateFenceCall>& call, std::size_t reads) {
        ClimateD3D12RequestCapture candidate;
        reach_fence(candidate, call.ordinal);
        return !candidate.observe_fence_call(call, read, &memory) && memory.reads == reads;
    };
    auto wrong_fence = fence_call;
    ++wrong_fence.payload.timeline_generation;
    require(refuses_fence_call(wrong_fence, 0), "foreign timeline generation reached the reader");
    ++wrong_fence.payload.receiver;
    wrong_fence.payload.timeline_generation = fence_call.payload.timeline_generation;
    require(refuses_fence_call(wrong_fence, 0), "foreign native fence reached the reader");
    fence_stack_bytes[0x28] ^= 1;
    require(refuses_fence_call(fence_call, 1), "other getter frame reached native objects");
    fence_stack_bytes[0x28] ^= 1;
    getter_slot_bytes[0] ^= 1;
    require(refuses_fence_call(fence_call, 3), "another getter was treated as a fresh native fence call");
    getter_slot_bytes[0] ^= 1;

    ClimateD3D12RequestCapture removed_device;
    reach_fence(removed_device, fence_return.ordinal);
    auto removed = fence_return;
    removed.payload.value = std::numeric_limits<std::uint64_t>::max();
    require(!removed_device.observe_fence_result(removed) && !removed_device.finish(baseline, through, true),
            "native device-removal sentinel qualified");

    const auto refuses_snapshot = [&](const ClimateCaptured<NativeClimateFenceResult>& snapshot, std::size_t reads) {
        ClimateD3D12RequestCapture candidate;
        reach_fence(candidate, snapshot.ordinal);
        return !candidate.observe_fence_snapshot(snapshot, read, &memory) && memory.reads == reads;
    };
    auto wrong_snapshot = fence_snapshot;
    ++wrong_snapshot.payload.frame.invocation;
    require(refuses_snapshot(wrong_snapshot, 0), "return from another fence invocation reached the reader");
    wrong_snapshot = fence_snapshot;
    ++wrong_snapshot.payload.value;
    require(refuses_snapshot(wrong_snapshot, 0), "changed completed value reached the reader");
    wrong_snapshot = fence_snapshot;
    ++wrong_snapshot.payload.stack_pointer;
    require(refuses_snapshot(wrong_snapshot, 0), "unrelated outer getter stack reached the reader");

    ClimateD3D12RequestCapture overwritten_result;
    reach_fence(overwritten_result, fence_snapshot.ordinal);
    Bytes changed_timeline(native_timeline.bytes.begin(), native_timeline.bytes.end());
    changed_timeline[0x30] ^= 1;
    memory.ranges[timeline_range].bytes = changed_timeline;
    require(!overwritten_result.observe_fence_snapshot(fence_snapshot, read, &memory) && memory.reads == 1,
            "overwritten native result reached the resident texture");
    memory.ranges[timeline_range] = native_timeline;

    ClimateD3D12RequestCapture changed_slot;
    reach_fence(changed_slot, fence_snapshot.ordinal);
    Bytes changed_texture(name.graphics_texture.bytes.begin(), name.graphics_texture.bytes.end());
    changed_texture[0xaa] ^= 1;
    memory.ranges[graphics_range].bytes = changed_texture;
    require(!changed_slot.observe_fence_snapshot(fence_snapshot, read, &memory)
            && memory.timeline_entry_reads == 0, "changed resident index reached the old entry");
    memory.ranges[graphics_range] = name.graphics_texture;

    ClimateD3D12RequestCapture premature_reuse;
    reach_fence(premature_reuse, fence_call.ordinal);
    const ClimateCaptureInvalidation reuse{
        fence_call.ordinal, ClimateCaptureChange::staging_range_changed, staging.reserve.resource,
        staging.reserve.first_byte, staging.reserve.byte_count
    };
    require(!premature_reuse.append(ClimateCaptured{reuse.ordinal, reuse})
            && !premature_reuse.observe_fence_call(fence_call, read, &memory) && memory.reads == 0,
            "staging reuse before observed completion allowed a fence read");

    ClimateD3D12RequestCapture retry_poll;
    reach_fence(retry_poll, fence_call.ordinal);
    auto low_return = fence_return;
    auto low_snapshot = fence_snapshot;
    low_return.payload.value = low_snapshot.payload.value = poll.native_completed_value - 1;
    require(retry_poll.observe_fence_call(fence_call, read, &memory)
            && retry_poll.observe_fence_result(low_return)
            && retry_poll.observe_fence_snapshot(low_snapshot, read, &memory)
            && memory.timeline_entry_reads == 0, "incomplete fence sample failed to keep waiting");
    auto next_call = fence_call;
    auto next_result = fence_return;
    auto next_snapshot = fence_snapshot;
    next_call.ordinal = low_snapshot.ordinal + 1;
    next_result.ordinal = next_call.ordinal + 1;
    next_snapshot.ordinal = next_result.ordinal + 1;
    ++next_call.payload.frame.invocation;
    next_result.payload.frame = next_snapshot.payload.frame = next_call.payload.frame;
    memory.ranges[timeline_entry_range].bytes = after_entry;
    require(retry_poll.observe_fence_call(next_call, read, &memory)
            && retry_poll.observe_fence_result(next_result)
            && retry_poll.observe_fence_snapshot(next_snapshot, read, &memory)
            && retry_poll.finish(baseline, next_snapshot.ordinal, true).has_value(),
            "a later fresh completion could not finish the waiting capture");
    memory.ranges[timeline_entry_range].bytes = before_entry;

    for (const auto ordinal : {fence_return.ordinal, fence_snapshot.ordinal}) {
        ClimateD3D12RequestCapture bypass_fence;
        reach_fence(bypass_fence, ordinal);
        const auto prebuilt = std::ranges::find_if(shifted, [=](const auto& event) {
            return ordinal_of(event) == ordinal;
        });
        require(prebuilt != shifted.end() && !bypass_fence.append(*prebuilt),
                "prebuilt fence observation bypassed its native return");
    }

    std::array<std::uint8_t, 0x14> reset_holder{};
    std::ranges::copy(recorded.list.bytes.first(0x10), reset_holder.begin());
    constexpr std::uint64_t reset_target = 0x751000;
    write_u64(list_table_bytes, 0x50, reset_target);
    memory.ranges[list_range].bytes = reset_holder;
    constexpr std::uint64_t foreign_context = 0x900000, foreign_holder = 0x910000, foreign_receiver = 0x920000;
    constexpr std::uint64_t foreign_stack = 0x930000, foreign_array = 0x940000, foreign_base = 0x950000;
    constexpr std::uint64_t foreign_resource = 0x960000, resource_copy_target = 0x970000;
    const auto foreign_thread = frame.thread + 1;
    std::array<std::uint8_t, 0x8c8> foreign_context_bytes{};
    std::array<std::uint8_t, 0x14> foreign_holder_bytes{};
    std::array<std::uint8_t, 8> foreign_receiver_bytes{}, foreign_array_bytes{};
    std::array<std::uint8_t, 0xb4> foreign_stack_bytes{};
    write_u64(foreign_context_bytes, 0, name.image_base + 0x60be188);
    write_u64(foreign_context_bytes, 0x8c0, foreign_holder);
    write_u64(foreign_holder_bytes, 0, foreign_base);
    write_u64(foreign_holder_bytes, 8, foreign_receiver);
    write_u64(foreign_receiver_bytes, 0, list_table);
    write_u64(foreign_array_bytes, 0, foreign_base);
    write_u64(list_table_bytes, 0x88, resource_copy_target);
    memory.ranges[foreign_context_range] = {foreign_context, foreign_context_bytes};
    memory.ranges[foreign_holder_range] = {foreign_holder, foreign_holder_bytes};
    memory.ranges[foreign_receiver_range] = {foreign_receiver, foreign_receiver_bytes};
    memory.ranges[foreign_copy_stack_range] = {foreign_stack, foreign_stack_bytes};
    memory.ranges[foreign_array_range] = {foreign_array, foreign_array_bytes};
    const NativeClimateRegisters foreign_execute{
        .thread = foreign_thread, .rva = 0x3b80ef4, .rcx = submit.execute.receiver, .rdx = 1,
        .rdi = foreign_context, .r8 = foreign_array, .r9 = execute_target, .r13 = submit.queue.address
    };
    constexpr std::uint64_t auxiliary_context = 0x980000, auxiliary_holder = 0x990000, auxiliary_receiver = 0x9a0000;
    constexpr std::uint64_t resolve_target = 0x9b0000;
    auto auxiliary_context_bytes = foreign_context_bytes;
    auto auxiliary_holder_bytes = foreign_holder_bytes;
    auto auxiliary_receiver_bytes = foreign_receiver_bytes;
    write_u64(auxiliary_context_bytes, 0x8c0, auxiliary_holder);
    write_u64(auxiliary_holder_bytes, 0, submit.executed_lists.front());
    write_u64(auxiliary_holder_bytes, 8, auxiliary_receiver);
    write_u64(list_table_bytes, 0x98, resolve_target);
    memory.ranges[auxiliary_context_range] = {auxiliary_context, auxiliary_context_bytes};
    memory.ranges[auxiliary_holder_range] = {auxiliary_holder, auxiliary_holder_bytes};
    memory.ranges[auxiliary_receiver_range] = {auxiliary_receiver, auxiliary_receiver_bytes};

    constexpr std::uint64_t resource_backend = 0x9c0000, resource_device = 0x9d0000, resource_methods = 0x9e0000;
    constexpr std::uint64_t standard_target = 0x9f0000, extended_target = 0xa00000;
    const auto resource_stack = initial_stack - 0x158;
    const auto resource_descriptor = initial_stack + 0x68;
    const auto resource_output = name.graphics_texture.address + 0x100;
    const auto resource_address = submit.destination_resource;
    std::array<std::uint8_t, 0x158> resource_stack_bytes{};
    std::array<std::uint8_t, 0x930> resource_backend_bytes{};
    std::array<std::uint8_t, 8> resource_device_bytes{};
    std::array<std::uint8_t, 0x268> resource_methods_bytes{};
    std::array<std::uint8_t, 0x108> resource_graphics_bytes{};
    std::ranges::copy(name.graphics_texture.bytes.first(0x108), resource_graphics_bytes.begin());
    write_u64(resource_graphics_bytes, 8, resource_backend);
    write_u64(resource_graphics_bytes, 0x100, resource_address);
    write_u64(resource_backend_bytes, 0x918, resource_device);
    write_u64(resource_backend_bytes, 0x928, resource_device);
    write_u64(resource_device_bytes, 0, resource_methods);
    write_u64(resource_methods_bytes, 0xd8, standard_target);
    write_u64(resource_methods_bytes, 0x260, extended_target);
    write_u64(resource_stack_bytes, 0x30, name.image_base + 0x5f36ef8);
    write_u64(resource_stack_bytes, 0x38, resource_output);
    write_u64(resource_stack_bytes, 0x48, name.image_base + 0x5f36ef8);
    write_u64(resource_stack_bytes, 0x50, resource_output);
    write_u64(resource_stack_bytes, 0x70, 1);
    write_u64(resource_stack_bytes, 0x88, extended_target);
    write_u64(upload_return_bytes, 8, standard_target);
    write_u64(upload_return_bytes, 0x10, resource_descriptor);
    write_u64(upload_return_bytes, 0x68, 3);
    write_u64(upload_return_bytes, 0x78, climate_side);
    write_u64(upload_return_bytes, 0x80, (std::uint64_t{1} << 48) | (std::uint64_t{1} << 32) | climate_side);
    write_u64(upload_return_bytes, 0x88, (std::uint64_t{1} << 32) | 27);
    memory.ranges[graphics_range].bytes = resource_graphics_bytes;
    memory.ranges[resource_stack_range] = {resource_stack, resource_stack_bytes};
    memory.ranges[resource_backend_range] = {resource_backend, resource_backend_bytes};
    memory.ranges[resource_device_range] = {resource_device, resource_device_bytes};
    memory.ranges[resource_methods_range] = {resource_methods, resource_methods_bytes};

    const auto make_prior_poll = [&](std::uint32_t rva, std::uint64_t value) {
        return NativeClimateRegisters{.thread = foreign_thread, .rva = rva,
            .rax = rva == 0x3b74dd0 ? native_fence_table : value, .rbx = native_timeline.address,
            .rcx = poll.native_receiver, .rsp = fence_stack};
    };
    constexpr std::uint64_t prior_value = 9;
    auto prior_execute = foreign_execute;
    prior_execute.rsp = foreign_stack;
    const std::array prior_observations{
        make_prior_poll(0x3b74dd0, 0),
        make_prior_poll(0x3b74dd3, prior_value - 1),
        prior_execute,
        NativeClimateRegisters{.thread = foreign_thread, .rva = 0x3b80ef7,
            .rdi = foreign_context, .rsp = foreign_stack, .r13 = submit.queue.address},
        NativeClimateRegisters{.thread = foreign_thread, .rva = 0x3b80844,
            .rcx = submit.signal.receiver, .rdx = submit.signal_fence,
            .rsi = native_timeline.address, .rdi = submit.queue.address, .rsp = signal_stack,
            .r8 = prior_value, .r9 = signal_target},
        NativeClimateRegisters{.thread = foreign_thread, .rva = 0x3b80847, .rbx = prior_value,
            .rsi = native_timeline.address, .rdi = submit.queue.address, .rsp = signal_stack},
        make_prior_poll(0x3b74dd0, 0),
        make_prior_poll(0x3b74dd3, prior_value)
    };
    const std::array inventory{submit.queue.address};
    constexpr std::uint64_t preamble = 6 + prior_observations.size();
    const auto source_ordinal = [&](std::uint64_t ordinal) {
        return ordinal + preamble + (ordinal > request.ordinal ? 2 : 0);
    };
    const auto coverage = [&](std::uint64_t through_ordinal) {
        return ClimateObservationCoverage{1, source_ordinal(through_ordinal), true, true, true};
    };
    const auto seal = [&](ClimateObservationProducer& candidate, std::uint64_t last) {
        return candidate.finish(baseline, coverage(last));
    };
    const auto reset_list = [&](ClimateObservationProducer& candidate, std::uint64_t ordinal,
                                std::uint64_t command, std::uint64_t receiver, std::uint64_t holder,
                                bool with_holder, bool succeeds) {
        const NativeClimateRegisters call{
            .thread = foreign_thread, .rva = with_holder ? 0x3b76993u : 0x3b7699bu, .rcx = receiver,
            .rdi = command, .rsp = foreign_stack, .r8 = with_holder ? holder : 0, .r9 = reset_target
        };
        const NativeClimateRegisters result{
            .thread = foreign_thread, .rva = 0x3b7699e, .rax = succeeds ? 0u : 0x80004005u,
            .rdi = command, .rsp = foreign_stack
        };
        return candidate.observe(ClimateCaptured{ordinal, call}, read, &memory)
            && candidate.observe(ClimateCaptured{ordinal + 1, result}, read, &memory);
    };
    const NativeClimateRegisters request_registers{
        .thread = frame.thread, .worker_stack = worker_stack, .rva = 0x3a4fa90,
        .rdx = request.payload.descriptor_argument, .rsp = worker_stack, .r9 = request.payload.owner_argument
    };
    const auto send = [&](ClimateObservationProducer& producer, std::uint64_t ordinal, NativeClimateRegisters r) {
        return producer.observe(ClimateCaptured{source_ordinal(ordinal), r}, read, &memory);
    };
    const auto send_worker = [&](ClimateObservationProducer& producer, std::uint64_t ordinal, NativeClimateRegisters r) {
        r.thread = frame.thread;
        r.worker_stack = worker_stack;
        return send(producer, ordinal, r);
    };
    const auto reset_prior_lists = [&](ClimateObservationProducer& producer, std::optional<bool> auxiliary_reset,
                                       std::uint64_t offset) {
        if (!reset_list(producer, offset + 1, command_context.address, recorded.receiver, recorded.list.address,
                        reset_holder[0x10] == 5, true)
            || !reset_list(producer, offset + 3, foreign_context, foreign_receiver, foreign_holder, false, true)) {
            return false;
        }
        return auxiliary_reset
            ? reset_list(producer, offset + 5, auxiliary_context, auxiliary_receiver, auxiliary_holder, false, *auxiliary_reset)
            : producer.unrelated(offset + 5) && producer.unrelated(offset + 6);
    };
    const auto begin_prior_queue_window = [&](ClimateObservationProducer& producer, std::optional<bool> auxiliary_reset,
                                              std::span<const std::uint64_t> known_queues) {
        return producer.set_queue_inventory(known_queues, read, &memory) && reset_prior_lists(producer, auxiliary_reset, 0);
    };
    const auto feed_prior_work = [&](ClimateObservationProducer& producer, std::span<const NativeClimateRegisters> work,
                                     std::uint64_t offset = 0) {
        for (std::size_t i = 0; i < work.size(); ++i) {
            if (!producer.observe(ClimateCaptured{offset + 7 + i, work[i]}, read, &memory)) {
                return false;
            }
        }
        return true;
    };
    const auto start_request = [&](ClimateObservationProducer& producer, std::optional<bool> auxiliary_reset = true) {
        return begin_prior_queue_window(producer, auxiliary_reset, inventory)
            && feed_prior_work(producer, prior_observations) && send(producer, request.ordinal, request_registers);
    };
    const auto allocate_resource = [&](ClimateObservationProducer& producer, std::uint32_t route = standard_create,
                                       std::uint64_t initial_resource = 0, std::uint32_t result = 0,
                                       std::uint64_t result_stack_delta = 0, std::uint64_t offset = 0) {
        const auto ordinal = source_ordinal(request.ordinal) + offset + 1;
        const NativeClimateRegisters call{
            .thread = frame.thread, .worker_stack = worker_stack, .rva = route,
            .rbx = resource_output, .rcx = resource_device, .rdx = resource_stack + 0x70,
            .rsi = name.graphics_texture.address, .rbp = resource_stack + 0x100, .rsp = resource_stack,
            .r9 = resource_descriptor, .r13 = resource_device
        };
        write_u64(resource_graphics_bytes, 0x100, initial_resource);
        write_u64(upload_return_bytes, 0, name.image_base + 0x416c602);
        const bool accepted = producer.observe(ClimateCaptured{ordinal, call}, read, &memory);
        write_u64(upload_return_bytes, 0, name.image_base + 0x416c631);
        write_u64(resource_graphics_bytes, 0x100, resource_address);
        const NativeClimateRegisters returned{
            .thread = frame.thread, .worker_stack = worker_stack, .rva = 0x416d53a, .rax = result,
            .rbx = resource_output, .rsi = name.graphics_texture.address, .rsp = resource_stack + result_stack_delta
        };
        return accepted && producer.observe(ClimateCaptured{ordinal + 1, returned}, read, &memory);
    };
    const auto start_producer = [&](ClimateObservationProducer& producer, std::optional<bool> auxiliary_reset = true,
                                    std::uint32_t create = standard_create) {
        return start_request(producer, auxiliary_reset) && allocate_resource(producer, create);
    };
    const auto send_upload = [&](ClimateObservationProducer& producer, std::uint64_t offset = 0) {
        return send_worker(producer, upload_regs.ordinal + offset, {
            .rva = 0x3c07520, .rcx = upload_regs.payload.receiver_argument, .rsp = initial_stack,
            .r8 = upload_regs.payload.source_argument
        });
    };
    auto later_signal_call = prior_observations[4];
    auto later_signal_return = prior_observations[5];
    later_signal_call.r8 = later_signal_return.rbx = poll.native_completed_value;
    const auto feed_registers = [&](ClimateObservationProducer& producer, const ClimateD3D12Event& event,
                                    std::uint64_t offset = 0, bool with_later_signal = true) {
        const auto ordinal = ordinal_of(event);
        const auto dispatch = ordinal + offset;
        const auto worker_event = [&](NativeClimateRegisters r) { return send_worker(producer, dispatch, r); };
        if (ordinal == upload_regs.ordinal) {
            return send_upload(producer, offset);
        }
        if (ordinal == acquire_regs.ordinal) {
            return worker_event({.rva = acquire_regs.payload.return_rva, .rax = command_context.address, .rsp = upload_stack});
        }
        if (ordinal == reserve_regs.ordinal) {
            return worker_event({.rva = staging.reserve.instruction_rva, .rbx = staging.reserve.buffer_owner,
                .rdi = staging.reserve.first_byte, .rbp = reserve_frame, .r12 = staging.reserve.byte_count});
        }
        if (ordinal == reserve_regs.ordinal + 1) {
            const auto reads = memory.reads;
            const bool ignored = send(producer, dispatch, {
                .thread = frame.thread, .worker_stack = worker_stack + 0x1000,
                .rva = acquire_regs.payload.return_rva, .rax = 1, .rsp = 1
            });
            require(memory.reads == reads, "unrelated worker frame triggered a read");
            return ignored;
        }
        if (ordinal == advance_regs.ordinal) {
            return worker_event({.rva = staging.advance.instruction_rva, .rax = staging.advance.next_byte,
                .rbx = staging.advance.buffer_owner, .rcx = staging.advance.cursor_owner});
        }
        if (ordinal == allocation_regs.ordinal) {
            return worker_event({.rva = staging.allocated.return_rva, .rax = 1,
                .rsp = upload_stack, .r15 = command_context.address});
        }
        if (ordinal == staging_copy_regs.ordinal) {
            return worker_event({.rva = linked.staging_return_rva, .rsp = upload_stack,
                .r14 = name.graphics_texture.address, .r15 = command_context.address});
        }
        if (ordinal == map_regs.ordinal) {
            return worker_event({.rva = staging.validated.map_return_rva, .rax = staging.validated.mapped_base,
                .rbx = staging.validated.descriptor, .rsi = staging.validated.selected_slot.address});
        }
        if (ordinal == validation_regs.ordinal) {
            memory.ranges[descriptor_range].bytes = cleared;
            const bool accepted = worker_event({.rva = staging.validated.return_rva, .rax = 1,
                .rdi = command_context.address, .rsp = validation_stack});
            memory.ranges[descriptor_range] = staging.allocated.descriptor;
            return accepted;
        }
        if (ordinal == copy_call.ordinal) {
            return worker_event({.rva = 0x3b7f71f, .rbx = command_context.address, .rcx = recorded.receiver,
                .rdx = destination_address, .rsp = copy_stack, .r10 = copy_target});
        }
        if (ordinal == copy_return.ordinal) {
            return worker_event({.rva = recorded.return_rva, .rbx = command_context.address, .rsp = copy_stack});
        }
        if (ordinal == record_return_regs.ordinal) {
            return worker_event({.rva = linked.record_return_rva, .rax = 1,
                .rsp = upload_stack, .r15 = command_context.address});
        }
        if (ordinal == merge_regs.ordinal) {
            return worker_event({.rva = 0x3c07acc, .rcx = name.graphics_texture.address,
                .rdx = linked.timeline_argument, .rsp = upload_stack, .r15 = command_context.address});
        }
        if (ordinal == index_regs.ordinal || ordinal == store_regs.ordinal) {
            if (ordinal == store_regs.ordinal) {
                memory.ranges[timeline_entry_range].bytes = after_entry;
            }
            const bool accepted = worker_event({
                .rva = ordinal == index_regs.ordinal ? index_regs.payload.instruction_rva : store_regs.payload.instruction_rva,
                .rax = slot, .rbx = name.graphics_texture.address, .rsp = upload_stack, .r15 = command_context.address
            });
            memory.ranges[timeline_entry_range].bytes = before_entry;
            return accepted;
        }
        if (ordinal == close_call.ordinal) {
            return worker_event({.rva = 0x3b76d25, .rbx = command_context.address,
                .rcx = recorded.receiver, .rdx = list_table, .rsp = close_stack});
        }
        if (ordinal == close_return.ordinal) {
            return worker_event({.rva = submit.close.return_rva, .rax = static_cast<std::uint32_t>(submit.close_result),
                .rbx = command_context.address, .rsp = close_stack});
        }
        if (ordinal == execute_call.ordinal) {
            return worker_event({.rva = 0x3b80ef4, .rcx = submit.execute.receiver, .rdx = count,
                .rdi = command_context.address, .rsp = execute_stack, .r8 = array_address,
                .r9 = execute_target, .r13 = submit.queue.address});
        }
        if (ordinal == execute_return.ordinal) {
            return worker_event({.rva = submit.execute.return_rva, .rdi = command_context.address, .rsp = execute_stack});
        }
        if (ordinal == signal_call.ordinal) {
            return worker_event({.rva = 0x3b80844, .rcx = submit.signal.receiver, .rdx = submit.signal_fence,
                .rsi = native_timeline.address, .rdi = submit.queue.address, .rsp = signal_stack,
                .r8 = submit.signal_value, .r9 = signal_target});
        }
        if (ordinal == signal_return.ordinal) {
            return worker_event({.rva = submit.signal.return_rva, .rax = static_cast<std::uint32_t>(submit.signal_result),
                .rbx = submit.signal_value, .rsi = native_timeline.address, .rdi = submit.queue.address, .rsp = signal_stack});
        }
        if (with_later_signal && ordinal == return_regs.ordinal + 1) {
            return send(producer, dispatch, later_signal_call);
        }
        if (with_later_signal && ordinal == return_regs.ordinal + 2) {
            return send(producer, dispatch, later_signal_return);
        }
        if (ordinal == return_regs.ordinal) {
            return worker_event({.rva = return_regs.payload.return_rva, .rax = 1, .rsp = worker_stack + 8});
        }
        if (ordinal == name_regs.ordinal) {
            return send(producer, dispatch, {.thread = frame.thread + 1, .rva = name_regs.payload.next_rva,
                .rcx = name.owner.address, .rsi = name_regs.payload.owner_slot, .rdi = name.named_reference.address});
        }
        if (ordinal == fence_call.ordinal) {
            return send(producer, dispatch, {.thread = poll_frame.thread, .rva = 0x3b74dd0,
                .rax = native_fence_table, .rbx = native_timeline.address, .rcx = poll.native_receiver, .rsp = fence_stack});
        }
        if (ordinal == fence_return.ordinal) {
            return send(producer, dispatch, {.thread = poll_frame.thread, .rva = poll.native_return_rva,
                .rax = poll.native_completed_value, .rbx = native_timeline.address, .rsp = fence_stack});
        }
        if (ordinal == fence_snapshot.ordinal) {
            memory.ranges[timeline_entry_range].bytes = after_entry;
            const bool accepted = send(producer, dispatch, {.thread = poll_frame.thread, .rva = poll.getter_return_rva,
                .rax = poll.native_completed_value, .rdi = native_timeline.address, .rsp = fence_stack + 0x30});
            memory.ranges[timeline_entry_range].bytes = before_entry;
            return accepted;
        }
        if (const auto* change = std::get_if<ClimateCaptured<ClimateCaptureInvalidation>>(&event)) {
            auto shifted_change = change->payload;
            shifted_change.ordinal = source_ordinal(dispatch);
            return producer.invalidate(shifted_change);
        }
        require(std::holds_alternative<ClimateCaptured<std::monostate>>(event), "raw fixture missed a candidate site");
        return producer.unrelated(source_ordinal(dispatch));
    };
    const auto replay_registers = [&](ClimateObservationProducer& producer, std::uint32_t create = standard_create) {
        require(start_producer(producer, true, create), "register producer refused the ordinary worker");
        for (const auto& event : shifted) {
            if (!feed_registers(producer, event)) {
                throw std::runtime_error("register producer refused ordinal " + std::to_string(ordinal_of(event)));
            }
        }
    };
    ClimateObservationProducer producer(name.image_base);
    replay_registers(producer);
    const auto from_registers = seal(producer, through);
    auto producer_lifetime = result.payload.lifetime;
    producer_lifetime.generation = source_ordinal(request.ordinal);
    require(from_registers && from_registers->texture() == producer_lifetime
            && std::ranges::equal(from_registers->cpu_words(), *decoded),
            "register producer did not seal an owned baseline with its assigned generation");
    require(!seal(producer, through) && !producer.unrelated(source_ordinal(through + 1)),
            "closed producer accepted a second seal or later event");

    // The copied timeline retains a value higher than the upload's own Signal.
    for (const auto later_result : {std::optional<std::uint32_t>{}, std::optional<std::uint32_t>{0x80004005u}}) {
        ClimateObservationProducer unexplained_advance(name.image_base);
        require(start_producer(unexplained_advance), "larger fence poll fixture could not start");
        later_signal_return.rax = later_result.value_or(0);
        for (const auto& event : shifted) {
            const bool accepted = feed_registers(unexplained_advance, event, 0, later_result.has_value());
            if (ordinal_of(event) == fence_return.ordinal) {
                require(!accepted, "larger fence poll admitted without a successful same-fence Signal");
                break;
            }
            require(accepted, "larger fence poll fixture failed before GetCompletedValue returned");
        }
        require(!seal(unexplained_advance, fence_return.ordinal), "unexplained fence completion certified an upload");
    }
    later_signal_return.rax = 0;

    ClimateObservationProducer mismatched_later_signal(name.image_base);
    require(start_producer(mismatched_later_signal), "mismatched later Signal fixture could not start");
    later_signal_return.rsp += 8;
    for (const auto& event : shifted) {
        const bool accepted = feed_registers(mismatched_later_signal, event);
        if (ordinal_of(event) == return_regs.ordinal + 2) {
            require(!accepted, "later Signal accepted a return from another stack");
            break;
        }
        require(accepted, "mismatched later Signal fixture failed before its return");
    }
    later_signal_return.rsp -= 8;

    auto previously_completed = prior_observations;
    previously_completed[4].r8 = previously_completed[5].rbx = previously_completed[7].rax = submit.signal_value;
    ClimateObservationProducer reused_fence_value(name.image_base);
    require(begin_prior_queue_window(reused_fence_value, true, inventory)
            && feed_prior_work(reused_fence_value, previously_completed)
            && send(reused_fence_value, request.ordinal, request_registers) && allocate_resource(reused_fence_value),
            "previously completed fence fixture could not start");
    for (const auto& event : shifted) {
        const bool accepted = feed_registers(reused_fence_value, event);
        if (ordinal_of(event) == signal_call.ordinal) {
            require(!accepted, "upload reused a fence value already completed before its Execute");
            break;
        }
        require(accepted, "previously completed fence fixture failed before Signal");
    }
    require(!seal(reused_fence_value, signal_call.ordinal), "reused fence value certified the upload");

    for (const auto other_value : {submit.signal_value - 1, submit.signal_value, submit.signal_value + 1}) {
        ClimateObservationProducer intervening_signal(name.image_base);
        require(start_producer(intervening_signal), "intervening Signal fixture could not start");
        auto other_call = prior_observations[4];
        auto other_return = prior_observations[5];
        other_call.r8 = other_return.rbx = other_value;
        for (const auto& event : shifted) {
            const auto ordinal = ordinal_of(event);
            if (ordinal == signal_call.ordinal) {
                require(send(intervening_signal, ordinal, other_call)
                        && send(intervening_signal, ordinal + 1, other_return),
                        "valid primary Signal from another worker was not recorded");
            }
            const auto offset = ordinal >= signal_call.ordinal ? 2 : 0;
            const bool accepted = feed_registers(intervening_signal, event, offset);
            if (ordinal == signal_call.ordinal && other_value >= submit.signal_value) {
                require(!accepted, "upload Signal did not advance past a competing primary Signal");
                break;
            }
            require(accepted, "a lower or absent competing Signal blocked an ordered upload");
        }
        require(seal(intervening_signal, through + 2).has_value() == (other_value < submit.signal_value),
                "intervening Signal produced the wrong publication result");
    }

    ClimateObservationProducer extended_creation(name.image_base);
    upload_return_bytes[0x88] = 28;
    upload_return_bytes[0x98] = 0x20;
    replay_registers(extended_creation, extended_create);
    require(seal(extended_creation, through).has_value(), "the extended committed allocation did not seal");
    upload_return_bytes[0x88] = 27;
    upload_return_bytes[0x98] = 0;

    const auto refuses_creation = [&](std::uint32_t route, std::uint64_t prior, std::uint32_t result, std::uint64_t stack_delta) {
        ClimateObservationProducer candidate(name.image_base);
        require(start_request(candidate), "resource refusal fixture could not start");
        return !allocate_resource(candidate, route, prior, result, stack_delta) && !send_upload(candidate);
    };
    require(refuses_creation(0x416d4be, 0, 0, 0), "unsupported resource creation was admitted");
    require(refuses_creation(standard_create, resource_address, 0, 0), "occupied resource output was admitted");
    require(refuses_creation(standard_create, 0, 0x80004005u, 0), "failed resource creation was admitted");
    require(refuses_creation(standard_create, 0, 0, 8), "resource result from another stack was admitted");
    for (const auto offset : {0x68u, 0x78u, 0x80u, 0x86u, 0x88u, 0x8cu, 0x94u, 0x98u}) {
        upload_return_bytes[offset] ^= 1;
        require(refuses_creation(standard_create, 0, 0, 0), "unsupported resource descriptor was admitted");
        upload_return_bytes[offset] ^= 1;
    }
    ClimateObservationProducer absent_creation(name.image_base);
    const auto first_creation_ordinal = source_ordinal(request.ordinal) + 1;
    require(start_request(absent_creation) && absent_creation.unrelated(first_creation_ordinal)
            && absent_creation.unrelated(first_creation_ordinal + 1) && !send_upload(absent_creation),
            "existing resource pointer replaced missing creation evidence");
    ClimateObservationProducer rebound_creation(name.image_base);
    require(start_producer(rebound_creation), "resource rebind fixture could not start");
    write_u64(resource_graphics_bytes, 0x100, resource_address + 8);
    require(!send_upload(rebound_creation), "initial upload accepted a different native resource");
    write_u64(resource_graphics_bytes, 0x100, resource_address);

    const auto prior_work_refuses = [&](const auto& work) {
        ClimateObservationProducer candidate(name.image_base);
        require(begin_prior_queue_window(candidate, true, inventory), "prior queue fixture could not start");
        return !feed_prior_work(candidate, work) || !send(candidate, request.ordinal, request_registers);
    };
    auto bad_prior_work = prior_observations;
    bad_prior_work[7].rax = prior_value - 1;
    require(prior_work_refuses(bad_prior_work), "an incomplete fresh poll certified earlier work");
    bad_prior_work = prior_observations;
    bad_prior_work[7].rax = prior_value + 1;
    require(prior_work_refuses(bad_prior_work), "an unexplained fence advance certified earlier work");
    bad_prior_work = prior_observations;
    bad_prior_work[5].rax = 0x80004005u;
    require(prior_work_refuses(bad_prior_work), "a failed Signal certified earlier work");
    bad_prior_work = prior_observations;
    bad_prior_work[5].rsp += 8;
    require(prior_work_refuses(bad_prior_work), "a mismatched Signal return certified earlier work");
    bad_prior_work = prior_observations;
    bad_prior_work[7].thread += 1;
    require(prior_work_refuses(bad_prior_work), "a mismatched poll return certified earlier work");
    bad_prior_work = prior_observations;
    bad_prior_work[1].rax = prior_value;
    require(prior_work_refuses(bad_prior_work), "a fence value already completed before Signal certified earlier work");
    bad_prior_work = prior_observations;
    bad_prior_work[2].r13 += 8;
    require(prior_work_refuses(bad_prior_work), "an unregistered Execute queue was admitted");
    bad_prior_work = prior_observations;
    std::rotate(bad_prior_work.begin() + 2, bad_prior_work.begin() + 4, bad_prior_work.end());
    require(prior_work_refuses(bad_prior_work), "a new Execute after Signal left a stale drain proof valid");

    constexpr std::uint64_t second_engine = 0xa10000, second_native = 0xa20000;
    constexpr std::uint64_t second_timeline = 0xa30000, second_fence = 0xa40000;
    auto second_queue_bytes = queue_bytes;
    std::array<std::uint8_t, 0x40> second_timeline_bytes{};
    std::ranges::copy(native_timeline.bytes.first(0x40), second_timeline_bytes.begin());
    write_u64(second_queue_bytes, 0x118, second_timeline);
    write_u64(second_queue_bytes, 0x3e8, second_native);
    write_u64(second_timeline_bytes, 8, second_engine);
    write_u64(second_timeline_bytes, 0x38, second_fence);
    memory.ranges[second_queue_range] = {second_engine, second_queue_bytes};
    memory.ranges[second_native_queue_range] = {second_native, native_queue_bytes};
    memory.ranges[second_timeline_range] = {second_timeline, second_timeline_bytes};
    memory.ranges[second_fence_range] = {second_fence, fence_receiver_bytes};
    const std::array two_queues{submit.queue.address, second_engine};
    ClimateObservationProducer undrained_queue(name.image_base);
    require(begin_prior_queue_window(undrained_queue, true, two_queues) && feed_prior_work(undrained_queue, prior_observations)
            && !send(undrained_queue, request.ordinal, request_registers), "one drained queue masked another unproven queue");
    ClimateObservationProducer duplicate_inventory(name.image_base);
    const std::array duplicate_queues{submit.queue.address, submit.queue.address};
    require(!duplicate_inventory.set_queue_inventory(duplicate_queues, read, &memory), "duplicate queue inventory admitted");
    ClimateObservationProducer shared_fence(name.image_base);
    require(begin_prior_queue_window(shared_fence, true, two_queues), "shared-fence fixture could not start");
    bad_prior_work = prior_observations;
    bad_prior_work[4].rdi = second_engine;
    bad_prior_work[4].rcx = second_native;
    require(!feed_prior_work(shared_fence, bad_prior_work), "another queue could signal a primary fence");

    constexpr std::uint64_t shared_backend = 0xa50000;
    std::array<std::uint8_t, 0xaa8> shared_backend_bytes{};
    write_u64(shared_backend_bytes, 0xaa0, submit.execute.receiver);
    memory.ranges[shared_queue_owner_range] = {shared_backend, shared_backend_bytes};
    for (const auto queue : {std::span(queue_bytes), std::span(second_queue_bytes)}) {
        write_u64(queue, 0x3d0, shared_backend);
        write_u64(queue, 0x3f0, shared_backend);
    }
    write_u64(second_queue_bytes, 0x3e8, submit.execute.receiver);

    auto alias_work = prior_observations;
    alias_work[2].r13 = second_engine;
    alias_work[3].r13 = second_engine;
    ClimateObservationProducer shared_copy_queue(name.image_base);
    require(begin_prior_queue_window(shared_copy_queue, true, two_queues)
            && feed_prior_work(shared_copy_queue, alias_work)
            && send(shared_copy_queue, request.ordinal, request_registers),
            "one owning fence did not drain submissions from both copy wrappers");

    {
        constexpr std::uint64_t birth_stack = 0xa60000;
        constexpr std::uint64_t queue_create_target = 0xa70000, fence_create_target = 0xa80000;
        std::array<std::uint8_t, 0x1a8> birth_stack_bytes{};
        std::array<std::uint8_t, 8> birth_backend_global{};
        auto birth_timeline = Bytes(native_timeline.bytes.begin(), native_timeline.bytes.end());
        memory.ranges[birth_stack_range] = {birth_stack, birth_stack_bytes};
        memory.ranges[birth_backend_global_range] = {name.image_base + 0x70ddb38, birth_backend_global};
        memory.ranges[timeline_range] = {native_timeline.address, birth_timeline};
        write_u64(birth_backend_global, 0, shared_backend);
        write_u64(shared_backend_bytes, 0, name.image_base + 0x6122fa8);
        write_u64(shared_backend_bytes, 0x918, resource_device);
        write_u64(birth_stack_bytes, 0x198, name.image_base + 0xf8e7ff5);
        write_u64(resource_methods_bytes, 0x40, queue_create_target);
        write_u64(resource_methods_bytes, 0x120, fence_create_target);

        const auto primary_output = submit.queue.address + 0x3e8;
        const NativeClimateRegisters queue_call{
            .thread = frame.thread, .rva = 0x11018f1b, .rax = resource_methods, .rbx = submit.queue.address,
            .rcx = resource_device, .rdx = birth_stack + 0x20, .rdi = primary_output, .rsp = birth_stack,
            .r8 = name.image_base + 0x60be950, .r9 = primary_output};
        auto queue_return = queue_call;
        queue_return.rva = 0x11018f1e;
        queue_return.rax = 0;
        auto queue_bound = queue_return;
        queue_bound.rva = 0x11018fa0;
        queue_bound.rax = submit.execute.receiver;
        auto alias_bound = queue_bound;
        alias_bound.rbx = second_engine;
        alias_bound.rdi = second_engine + 0x3e8;

        const auto birth = [&](ClimateQueueBirthCapture& capture, std::uint64_t ordinal,
                               const NativeClimateRegisters& registers) {
            return capture.observe(ClimateCaptured{ordinal, registers}, read, &memory);
        };
        const auto record_primary = [&](ClimateQueueBirthCapture& capture, std::uint64_t ordinal,
                                        std::span<std::uint8_t> wrapper, std::uint64_t engine,
                                        std::span<std::uint8_t> timeline_bytes, std::uint64_t timeline,
                                        std::uint64_t fence, bool observe_assignment = true) {
            const auto output = timeline + 0x38;
            write_u64(wrapper, 0, name.image_base + 0x5f83830);
            write_u64(wrapper, 8, 0);
            write_u64(wrapper, 0x118, 0);
            write_u64(wrapper, 0x3f0, 0);
            write_u64(birth_stack_bytes, 0x20, output);
            write_u64(timeline_bytes, 0x38, 0);
            NativeClimateRegisters call{
                .thread = frame.thread, .rva = 0x11b0dbff, .rcx = resource_device, .rdi = output,
                .rsp = birth_stack, .r9 = name.image_base + 0x6122f78, .r12 = fence_create_target,
                .r14 = timeline, .r15 = resource_device};
            const bool started = birth(capture, ordinal, call);
            write_u64(timeline_bytes, 0x38, fence);
            call.rva = 0x11b0dc02;
            const bool created = started && birth(capture, ordinal + 1, call);

            write_u64(wrapper, 0x118, timeline);
            write_u64(wrapper, 8, timeline);
            const NativeClimateRegisters assignment{
                .thread = frame.thread, .rva = 0xf8e802c, .rbx = timeline, .rcx = timeline, .rdi = engine,
                .rbp = shared_backend, .rsp = birth_stack + 0x1a0};
            const bool assigned = created && (!observe_assignment || birth(capture, ordinal + 2, assignment));
            write_u64(wrapper, 0, name.image_base + 0x60be910);
            write_u64(wrapper, 0x3f0, shared_backend);
            return assigned;
        };
        const auto first_primary = [&](ClimateQueueBirthCapture& capture, bool observe_assignment = true) {
            return record_primary(capture, 1, queue_bytes, submit.queue.address, birth_timeline,
                                  native_timeline.address, submit.signal_fence, observe_assignment);
        };
        const auto record_births = [&](ClimateQueueBirthCapture& capture) {
            const bool first = first_primary(capture);
            write_u64(queue_bytes, 0x3e8, 0);
            write_u64(shared_backend_bytes, 0xaa0, 0);
            write_u64(birth_stack_bytes, 0x20, 3);
            const bool started = first && birth(capture, 4, queue_call);
            write_u64(queue_bytes, 0x3e8, submit.execute.receiver);
            const bool created = started && birth(capture, 5, queue_return);
            write_u64(shared_backend_bytes, 0xaa0, submit.execute.receiver);
            return created && birth(capture, 6, queue_bound) && capture.unrelated(7)
                && record_primary(capture, 8, second_queue_bytes, second_engine, second_timeline_bytes,
                                  second_timeline, second_fence)
                && birth(capture, 11, alias_bound);
        };
        constexpr std::uint64_t startup_through = 11;
        const auto handoff = [&](ClimateObservationProducer& candidate, ClimateQueueBirthCapture& capture) {
            return candidate.begin_with_queue_births(capture, startup_through, read, &memory);
        };

        ClimateQueueBirthCapture captured(name.image_base);
        ClimateObservationProducer observed_producer(name.image_base);
        require(record_births(captured) && handoff(observed_producer, captured)
                && reset_prior_lists(observed_producer, true, startup_through)
                && feed_prior_work(observed_producer, alias_work, startup_through)
                && observed_producer.observe(ClimateCaptured{source_ordinal(request.ordinal) + startup_through,
                                                              request_registers}, read, &memory)
                && allocate_resource(observed_producer, standard_create, 0, 0, 0, startup_through),
                "observed inventory did not drain and admit the request");
        for (const auto& event : shifted) {
            require(feed_registers(observed_producer, event, startup_through),
                    "continuous source refused an upload event");
        }
        auto full_coverage = coverage(through);
        full_coverage.through_ordinal += startup_through;
        const auto observed_map = observed_producer.finish(baseline, full_coverage);
        require(observed_map && observed_map->texture().generation == source_ordinal(request.ordinal) + startup_through
                && std::ranges::equal(observed_map->cpu_words(), *decoded),
                "startup-to-upload coverage did not seal an owned baseline");
        ClimateObservationProducer reused_births(name.image_base);
        require(!handoff(reused_births, captured), "birth inventory transferred twice");

        ClimateQueueBirthCapture rebound_birth(name.image_base);
        require(record_births(rebound_birth), "rebound birth fixture did not match");
        write_u64(shared_backend_bytes, 0xaa0, second_native);
        ClimateObservationProducer rebound_births(name.image_base);
        require(!handoff(rebound_births, rebound_birth), "changed shared cache survived inventory sealing");
        write_u64(shared_backend_bytes, 0xaa0, submit.execute.receiver);

        ClimateQueueBirthCapture unbound_fence(name.image_base);
        require(record_births(unbound_fence), "unbound primary fence fixture did not match");
        write_u64(queue_bytes, 0x118, second_timeline);
        ClimateObservationProducer wrong_primary(name.image_base);
        require(!handoff(wrong_primary, unbound_fence), "another queue's fence survived inventory sealing");
        write_u64(queue_bytes, 0x118, native_timeline.address);

        ClimateQueueBirthCapture lost_birth(name.image_base);
        require(record_births(lost_birth), "lost birth fixture did not match");
        lost_birth.mark_lost();
        ClimateObservationProducer lost_startup(name.image_base);
        require(!handoff(lost_startup, lost_birth), "lost birth stream sealed");

        ClimateQueueBirthCapture late_boundary(name.image_base);
        ClimateObservationProducer missing_startup_tail(name.image_base);
        require(record_births(late_boundary)
                && !missing_startup_tail.begin_with_queue_births(late_boundary, startup_through + 1, read, &memory),
                "handoff accepted an unobserved startup tail");

        ClimateQueueBirthCapture early_boundary(name.image_base);
        ClimateObservationProducer missing_first_work(name.image_base);
        require(record_births(early_boundary) && handoff(missing_first_work, early_boundary)
                && !missing_first_work.unrelated(startup_through + 2),
                "handoff accepted a missing first work event");

        for (const NativeClimateRegisters& interruption : {
                 NativeClimateRegisters{.thread = frame.thread, .rva = 0x3b814f0,
                                        .rcx = native_timeline.address, .rsp = birth_stack},
                 NativeClimateRegisters{.thread = frame.thread, .rva = 0x411012e,
                                        .rbx = second_engine, .rsp = birth_stack},
                 alias_work[2]}) {
            ClimateQueueBirthCapture interrupted(name.image_base);
            ClimateObservationProducer refused_startup(name.image_base);
            require(record_births(interrupted) && !birth(interrupted, startup_through + 1, interruption)
                    && !refused_startup.begin_with_queue_births(interrupted, startup_through + 1, read, &memory),
                    "startup handed off after lifetime change, alternate wrapper or early GPU work");
        }

        ClimateQueueBirthCapture changed_during_handoff(name.image_base);
        require(record_births(changed_during_handoff), "changing handoff fixture did not start");
        struct ChangingHandoffRead {
            RequestMemory* memory;
            NativeRangeReader read;
            std::uint64_t address;
            std::uint64_t replacement;
            std::size_t hits = 0;
        } changing{&memory, read, primary_output, second_native};
        const auto changed_read = [](void* context, std::uint64_t address,
                                     std::span<std::uint8_t> destination) noexcept {
            auto& source = *static_cast<ChangingHandoffRead*>(context);
            if (address == source.address && destination.size() == sizeof(source.replacement)
                && ++source.hits > 1) {
                std::memcpy(destination.data(), &source.replacement, sizeof(source.replacement));
                return destination.size();
            }
            return source.read(source.memory, address, destination);
        };
        ClimateObservationProducer refused_rebind(name.image_base);
        require(!refused_rebind.begin_with_queue_births(changed_during_handoff, startup_through, changed_read, &changing)
                && changing.hits >= 3,
                "inventory import accepted a native receiver changed since sealing");

        ClimateQueueBirthCapture unknown_alias(name.image_base);
        require(record_primary(unknown_alias, 1, second_queue_bytes, second_engine, second_timeline_bytes,
                               second_timeline, second_fence)
                && !birth(unknown_alias, 4, alias_bound),
                "unobserved native queue was admitted through an alias");

        ClimateQueueBirthCapture missing_assignment(name.image_base);
        require(first_primary(missing_assignment, false), "unobserved assignment fixture could not create a fence");
        write_u64(queue_bytes, 0x3e8, 0);
        write_u64(birth_stack_bytes, 0x20, 3);
        require(!birth(missing_assignment, 3, queue_call),
                "matching memory accepted a primary assignment missing from the stream");

        ClimateQueueBirthCapture wrong_lane(name.image_base);
        require(first_primary(wrong_lane), "wrong-lane fixture could not assign a primary");
        write_u64(birth_stack_bytes, 0x20, 0);
        require(!birth(wrong_lane, 4, queue_call), "lane 2 accepted a direct descriptor");

        ClimateQueueBirthCapture failed_queue(name.image_base);
        ClimateQueueBirthCapture missing_birth_return(name.image_base);
        require(first_primary(failed_queue) && first_primary(missing_birth_return),
                "incomplete queue fixtures could not assign primaries");
        write_u64(birth_stack_bytes, 0x20, 3);
        require(birth(failed_queue, 4, queue_call) && birth(missing_birth_return, 4, queue_call),
                "incomplete queue fixtures could not start");
        write_u64(queue_bytes, 0x3e8, submit.execute.receiver);
        queue_return.rax = 0x80004005;
        require(!birth(failed_queue, 5, queue_return) && !birth(missing_birth_return, 6, queue_bound),
                "failed or lost native creation return was accepted");

        memory.ranges[timeline_range] = native_timeline;
        memory.ranges[birth_stack_range] = {};
        memory.ranges[birth_backend_global_range] = {};
    }

    ClimateObservationProducer late_alias(name.image_base);
    std::rotate(alias_work.begin() + 2, alias_work.begin() + 4, alias_work.end());
    require(begin_prior_queue_window(late_alias, true, two_queues) && feed_prior_work(late_alias, alias_work)
            && !send(late_alias, request.ordinal, request_registers),
            "later execution through an alias left the native queue drain valid");

    ClimateObservationProducer overlap_alias(name.image_base);
    alias_work = prior_observations;
    alias_work[2].r13 = second_engine;
    alias_work[3] = alias_work[4];
    require(begin_prior_queue_window(overlap_alias, true, two_queues) && !feed_prior_work(overlap_alias, alias_work),
            "overlapping Execute and Signal were ordered across separate wrappers");

    ClimateObservationProducer rebound_alias(name.image_base);
    alias_work = prior_observations;
    require(begin_prior_queue_window(rebound_alias, true, two_queues) && feed_prior_work(rebound_alias, alias_work),
            "shared queue rebound fixture could not start");
    write_u64(shared_backend_bytes, 0xaa0, second_native);
    require(!send(rebound_alias, request.ordinal, request_registers), "changed backend queue preserved alias evidence");
    write_u64(shared_backend_bytes, 0xaa0, submit.execute.receiver);

    ClimateObservationProducer unsupported_alias(name.image_base);
    second_queue_bytes[0x4e] = 1;
    require(!unsupported_alias.set_queue_inventory(two_queues, read, &memory),
            "a different lane aliased a native pointer without the pinned relationship");
    second_queue_bytes[0x4e] = 2;
    write_u64(second_queue_bytes, 0x3e8, second_native);

    ClimateObservationProducer rebound_queue(name.image_base);
    require(begin_prior_queue_window(rebound_queue, true, inventory) && feed_prior_work(rebound_queue, prior_observations),
            "queue rebind fixture could not drain its original identity");
    write_u64(queue_bytes, 0x3e8, second_native);
    require(!send(rebound_queue, request.ordinal, request_registers), "rebound queue retained the old drain proof");
    write_u64(queue_bytes, 0x3e8, submit.execute.receiver);

    for (auto incomplete : {
            ClimateObservationCoverage{1, source_ordinal(through), false, true, true},
            ClimateObservationCoverage{1, source_ordinal(through), true, false, true},
            ClimateObservationCoverage{1, source_ordinal(through), true, true, false},
            ClimateObservationCoverage{2, source_ordinal(through), true, true, true},
            ClimateObservationCoverage{1, source_ordinal(through + 1), true, true, true}
         }) {
        ClimateObservationProducer incomplete_coverage(name.image_base);
        replay_registers(incomplete_coverage);
        require(!incomplete_coverage.finish(baseline, incomplete), "register stream invented source coverage");
    }
    for (const auto auxiliary_reset : {std::optional<bool>{}, std::optional<bool>{false}}) {
        ClimateObservationProducer missing_auxiliary(name.image_base);
        require(start_producer(missing_auxiliary, auxiliary_reset), "missing auxiliary fixture could not start");
        for (const auto& event : shifted) {
            const bool accepted = feed_registers(missing_auxiliary, event);
            if (ordinal_of(event) == execute_call.ordinal) {
                require(!accepted, "Execute admitted a list without a successful Reset in the window");
                break;
            }
            require(accepted, "missing auxiliary fixture failed before Execute");
        }
        require(!seal(missing_auxiliary, execute_call.ordinal), "coverage receipt overrode unobserved auxiliary list");
    }

    ClimateObservationProducer lost_event(name.image_base);
    replay_registers(lost_event);
    lost_event.mark_lost();
    require(!seal(lost_event, through), "reported observation loss was ignored");

    ClimateObservationProducer skipped_event(name.image_base);
    require(start_producer(skipped_event) && !skipped_event.unrelated(source_ordinal(upload_regs.ordinal + 1))
            && !send_upload(skipped_event), "producer allowed an ordinal gap");

    ClimateObservationProducer nested_worker(name.image_base);
    require(start_producer(nested_worker) && !send(nested_worker, upload_regs.ordinal, request_registers),
            "producer admitted overlapping same-thread workers");

    ClimateObservationProducer wrong_factory_stack(name.image_base);
    require(start_producer(wrong_factory_stack), "wrong factory fixture did not start");
    upload_return_bytes[0x150] ^= 1;
    memory.reads = 0;
    require(!send_upload(wrong_factory_stack) && memory.reads == 3,
            "producer followed an initial-data call from another factory stack");
    upload_return_bytes[0x150] ^= 1;

    const auto feed_through = [&](ClimateObservationProducer& candidate, std::uint64_t last) {
        require(start_producer(candidate), "invalidation fixture could not start");
        for (const auto& event : shifted) {
            if (ordinal_of(event) > last) {
                break;
            }
            require(feed_registers(candidate, event), "invalidation fixture could not reach its callback");
        }
    };
    ClimateObservationProducer rebound_after_upload(name.image_base);
    feed_through(rebound_after_upload, copy_call.ordinal - 1);
    write_u64(resource_graphics_bytes, 0x100, resource_address + 8);
    require(!send_worker(rebound_after_upload, copy_call.ordinal, {
                .rva = 0x3b7f71f, .rbx = command_context.address, .rcx = recorded.receiver,
                .rdx = destination_address, .rsp = copy_stack, .r10 = copy_target
            }), "copy accepted a resource rebound after initial upload");
    write_u64(resource_graphics_bytes, 0x100, resource_address);

    const auto refuses_native_change = [&](std::uint64_t last, NativeClimateRegisters registers) {
        ClimateObservationProducer candidate(name.image_base);
        feed_through(candidate, last);
        registers.thread = frame.thread + 1;
        return !send(candidate, last + 1, registers) && !candidate.unrelated(source_ordinal(last + 2))
            && !seal(candidate, last + 1);
    };
    for (auto rva : {0x3b80910u, 0x3b80bc0u, 0x3b80c20u, 0x3b809c0u}) {
        require(refuses_native_change(upload_regs.ordinal, {.rva = rva, .rcx = submit.queue.address}),
                "queue swap, destruction, clear or initialization retained the old inventory");
    }
    require(refuses_native_change(upload_regs.ordinal, {.rva = 0x416b6a0, .rcx = name.graphics_texture.address}),
            "texture clear retained the old graphics lifetime");
    require(refuses_native_change(signal_return.ordinal, {.rva = 0x3b814f0, .rcx = native_timeline.address}),
            "fence destructor retained the old timeline lifetime");
    require(refuses_native_change(reserve_regs.ordinal, {.rva = 0x4144e30, .rcx = staging.validated.buffer.address}),
            "buffer destructor retained the staging resource");
    for (auto rva : {0x3b802d0u, 0x3b80750u}) {
        require(refuses_native_change(allocation_regs.ordinal, {.rva = rva, .rcx = staging.validated.pool.address}),
                "pool disposal retained the pending staging layout");
    }
    require(refuses_native_change(upload_regs.ordinal, {.rva = 0x416b6a0, .rcx = name.owner.address}),
            "untyped graphics receiver was treated as unrelated");
    require(refuses_native_change(upload_regs.ordinal, {.rva = 0x3b814f0}),
            "missing timeline receiver was treated as unrelated");

    NativeClimateRegisters reset_registers{.thread = frame.thread + 1, .rva = 0x3b7699b, .rcx = recorded.receiver,
        .rdi = command_context.address, .rsp = foreign_stack, .r9 = reset_target};
    require(refuses_native_change(copy_return.ordinal, reset_registers), "zero-R8 reset retained the recorded list");
    reset_registers.rva = 0x3b76993;
    reset_registers.r8 = recorded.list.address;
    reset_holder[0x10] = 5;
    require(refuses_native_change(copy_return.ordinal, reset_registers), "holder reset retained the recorded list");
    ClimateObservationProducer reset_after_execute(name.image_base);
    replay_registers(reset_after_execute);
    require(send(reset_after_execute, through + 1, reset_registers)
            && send(reset_after_execute, through + 2, {.thread = foreign_thread, .rva = 0x3b7699e,
                   .rdi = command_context.address, .rsp = foreign_stack})
            && seal(reset_after_execute, through + 2),
            "reset after execution invalidated the submitted copy");
    reset_registers.r8 = 0;
    require(refuses_native_change(copy_return.ordinal, reset_registers), "malformed Reset branch was treated as unrelated");
    reset_holder[0x10] = 0;

    NativeClimateRegisters foreign_reservation{
        .thread = frame.thread + 1, .rva = staging.reserve.instruction_rva, .rbx = staging.reserve.buffer_owner,
        .rdi = staging.reserve.first_byte, .r12 = staging.reserve.byte_count
    };
    require(refuses_native_change(reserve_regs.ordinal, foreign_reservation),
            "overlapping reservation retained the staging bytes");
    auto missing_buffer = foreign_reservation;
    missing_buffer.rbx = 1;
    require(refuses_native_change(reserve_regs.ordinal, missing_buffer),
            "unreadable foreign reservation was treated as unrelated");
    auto outside_capacity = foreign_reservation;
    outside_capacity.rdi = 0xffffffff;
    require(refuses_native_change(reserve_regs.ordinal, outside_capacity), "out-of-range reservation was admitted");

    ClimateObservationProducer unrelated_native_change(name.image_base);
    const auto nonoverlapping = reserve_regs.ordinal + 1;
    feed_through(unrelated_native_change, reserve_regs.ordinal);
    foreign_reservation.rdi = std::uint64_t{staging.reserve.first_byte} + staging.reserve.byte_count;
    foreign_reservation.r12 = 1;
    require(send(unrelated_native_change, nonoverlapping, foreign_reservation),
            "adjacent staging reservation invalidated nonoverlapping bytes");
    for (const auto& event : shifted) {
        if (ordinal_of(event) > nonoverlapping) {
            require(feed_registers(unrelated_native_change, event), "adjacent reservation prevented completion");
        }
    }
    foreign_reservation.rdi = staging.reserve.first_byte;
    require(send(unrelated_native_change, through + 1, foreign_reservation),
            "reservation after fresh fence completion invalidated completed staging");
    std::array<std::uint8_t, 8> other_graphics{};
    write_u64(other_graphics, 0, name.image_base + 0x6132b90);
    memory.ranges[request_range] = {descriptor_address, other_graphics};
    require(send(unrelated_native_change, through + 2, {
                .thread = frame.thread + 1, .rva = 0x416b6a0, .rcx = descriptor_address
            }) && seal(unrelated_native_change, through + 2),
            "unrelated graphics lifetime blocked the original capture");
    memory.ranges[request_range] = {descriptor_address, descriptor};

    for (auto rva : {0x3b7f71fu, 0x3b7e28fu, 0x3b7dd68u, 0x3b7f9b6u, 0x3b80ef4u}) {
        require(refuses_native_change(upload_regs.ordinal, {.rva = rva}),
                "unqualified copy or submission was treated as unrelated");
    }

    const auto recorded_by_foreign_list = [&](std::uint32_t rva, std::uint64_t resource) {
        NativeClimateRegisters registers{.thread = foreign_thread, .rva = rva,
            .rbx = foreign_context, .rcx = foreign_receiver, .rsp = foreign_stack, .r10 = copy_target};
        if (rva == 0x3b7dd68 || rva == 0x3b7f9b6) {
            registers.rax = list_table;
            registers.rdx = resource;
        } else {
            const auto offset = rva == 0x3b7f71f ? 0xa8u : 0x88u;
            write_u64(foreign_stack_bytes, offset, resource);
            registers.rdx = foreign_stack + offset;
        }
        return registers;
    };

    for (auto rva : {0x3b7f71fu, 0x3b7e28fu, 0x3b7dd68u, 0x3b7f9b6u}) {
        ClimateObservationProducer submitted_write(name.image_base);
        replay_registers(submitted_write);
        require(send(submitted_write, through + 1, recorded_by_foreign_list(rva, submit.destination_resource)),
                "qualified competing copy refused before submission");
        require(!send(submitted_write, through + 2, foreign_execute) && !seal(submitted_write, through + 2),
                "executed competing write admitted on a copy or resolve route");
    }

    ClimateObservationProducer unrelated_submission(name.image_base);
    replay_registers(unrelated_submission);
    require(send(unrelated_submission, through + 1, recorded_by_foreign_list(0x3b7f71f, foreign_resource))
            && send(unrelated_submission, through + 2, foreign_execute) && seal(unrelated_submission, through + 2),
            "submission to an unrelated resource invalidated the captured texture");

    const NativeClimateRegisters foreign_reset{
        .thread = foreign_thread, .rva = 0x3b7699b, .rcx = foreign_receiver,
        .rdi = foreign_context, .rsp = foreign_stack, .r9 = reset_target
    };
    NativeClimateRegisters reset_result{
        .thread = foreign_thread, .rva = 0x3b7699e, .rdi = foreign_context, .rsp = foreign_stack
    };
    for (const bool reset_succeeded : {true, false}) {
        ClimateObservationProducer recycled_list(name.image_base);
        replay_registers(recycled_list);
        reset_result.rax = reset_succeeded ? 0u : 0x80004005u;
        require(send(recycled_list, through + 1, recorded_by_foreign_list(0x3b7f71f, submit.destination_resource))
                && send(recycled_list, through + 2, foreign_reset) && send(recycled_list, through + 3, reset_result),
                "qualified Reset pair refused");
        const bool accepted = send(recycled_list, through + 4, foreign_execute);
        require(accepted == reset_succeeded && seal(recycled_list, through + 4).has_value() == reset_succeeded,
                "Reset success and failure did not distinguish the abandoned recording");
    }

    ClimateObservationProducer incomplete_reset(name.image_base);
    replay_registers(incomplete_reset);
    require(send(incomplete_reset, through + 1, recorded_by_foreign_list(0x3b7f71f, submit.destination_resource))
            && send(incomplete_reset, through + 2, foreign_reset) && !seal(incomplete_reset, through + 2),
            "an unpaired Reset on a tracked list admitted the capture");

    for (const auto before_write : {request.ordinal, copy_call.ordinal - 1}) {
        ClimateObservationProducer early_write(name.image_base);
        feed_through(early_write, before_write);
        require(send(early_write, before_write + 1, recorded_by_foreign_list(0x3b7e28f, submit.destination_resource))
                && send(early_write, before_write + 2, foreign_execute), "early submission was not retained");
        for (const auto& event : shifted) {
            if (ordinal_of(event) <= before_write) {
                continue;
            }
            const bool accepted = feed_registers(early_write, event, 2);
            if (ordinal_of(event) == copy_call.ordinal) {
                require(!accepted, "early submitted resource was lost before the candidate copy");
                break;
            }
            require(accepted, "early submission interrupted the fixture before the destination was identified");
        }
        require(!seal(early_write, copy_call.ordinal + 2), "early submission admitted the candidate");
    }

    for (const bool appears_in_array : {false, true}) {
        ClimateObservationProducer auxiliary_write(name.image_base);
        feed_through(auxiliary_write, execute_call.ordinal - 1);
        auto registers = recorded_by_foreign_list(0x3b7f71f, submit.destination_resource);
        if (appears_in_array) {
            registers.rbx = auxiliary_context;
            registers.rcx = auxiliary_receiver;
        }
        require(send(auxiliary_write, execute_call.ordinal, registers),
                "auxiliary-list write refused before Execute");
        for (const auto& event : shifted) {
            if (ordinal_of(event) < execute_call.ordinal) {
                continue;
            }
            const bool accepted = feed_registers(auxiliary_write, event, 1);
            if (appears_in_array && ordinal_of(event) == execute_call.ordinal) {
                require(!accepted, "the candidate's own Execute ignored its auxiliary list");
                break;
            }
            require(accepted, "an unsubmitted recording blocked an unrelated Execute");
        }
        require(seal(auxiliary_write, appears_in_array ? execute_call.ordinal + 1 : through + 1).has_value() != appears_in_array,
                "actual submitted array membership did not determine interference");
    }

    ClimateObservationProducer unknown_site(name.image_base);
    auto unknown = request_registers;
    ++unknown.rva;
    memory.reads = 0;
    require(!send(unknown_site, request.ordinal, unknown) && memory.reads == 0,
            "unclassified callback was silently admitted");
}

void check_native_owner(std::span<const std::uint8_t> baseline)
{
    constexpr std::uint64_t image_base = 0x140000000;
    constexpr char path[] = "texture/climate_texture_1.dds";
    std::array<std::uint8_t, sizeof(path)> path_text{};
    std::ranges::copy(path, path_text.begin());
    std::array<std::uint8_t, 8> path_string{};
    std::array<std::uint8_t, 0x38> reference{};
    std::array<std::uint8_t, 0x80> owner{};
    std::array<std::uint8_t, 0x30> file{};
    std::array<std::uint8_t, 0x108> graphics{};
    const auto put = [](auto& data, std::size_t offset, std::uint64_t word) {
        for (std::size_t i = 0; i < sizeof(word); ++i) {
            data[offset + i] = static_cast<std::uint8_t>(word >> (8 * i));
        }
    };
    const pywel::NativeClimateTextureCopy copy{
        image_base, 9, {0x110000, reference}, {0x120000, path_string},
        {0x130000, path_text}, {0x140000, owner}, {0x150000, file}, {0x160000, graphics}
    };
    put(reference, 0, image_base + 0x5ff4828);
    put(reference, 0x28, copy.path_string.address);
    put(reference, 0x30, copy.owner.address);
    put(path_string, 0, copy.path_text.address);
    put(owner, 0x30, copy.graphics_texture.address);
    put(owner, 0x78, copy.file_texture.address);
    put(file, 0, image_base + 0x60c5fa8);
    put(file, 0x28, copy.owner.address);
    graphics[0xae] = 1;
    const pywel::ClimateTextureLoadResult load{
        0x3a4fa27, true, {copy.owner.address, copy.file_texture.address, copy.graphics_texture.address, 9}
    };
    using pywel::qualify_climate_texture_owner;
    const auto named = qualify_climate_texture_owner(load, copy);
    require(named == load.lifetime, "matching named owner refused");

    std::array<std::uint8_t, 0x10> source{};
    put(source, 0, 0x180000);
    put(owner, 0, image_base + 0x6132cc0);
    put(graphics, 0, image_base + 0x6132b90);
    put(graphics, 0x10, copy.owner.address);
    const pywel::NativeClimateD3D12UploadCall upload{
        image_base, named->generation, 7, 0x416c631, copy.graphics_texture.address, 0x170000,
        copy.owner, copy.graphics_texture, {0x170000, source}
    };
    using pywel::matches_d3d12_climate_upload_call;
    graphics[0xae] = 0;
    require(matches_d3d12_climate_upload_call(*named, upload), "matching D3D12 initial-data call refused");
    graphics[0xae] = 1;

    std::array<std::uint8_t, 0x8c8> context{};
    std::array<std::uint8_t, 0x10> timeline{};
    std::array<std::uint8_t, 0x50> slot_owner{};
    std::array<std::uint8_t, 0x10> entry{};
    constexpr std::uint64_t context_address = 0x190000;
    constexpr std::uint64_t timeline_address = 0x1a0000;
    constexpr std::uint64_t slot_owner_address = 0x1b0000;
    constexpr std::uint64_t list_address = 0x1c0000;
    put(context, 0x538, 0x1d0000);
    put(context, 0x5b0, timeline_address);
    put(context, 0x5b8, 17);
    put(timeline, 8, slot_owner_address);
    slot_owner[0x4c] = 1;
    put(graphics, 0x20, list_address);
    put(graphics, 0x28, 3);
    graphics[0xaa] = 1;
    put(entry, 0, timeline_address);
    put(entry, 8, 21);
    const auto previous_entry = entry;
    const pywel::NativeClimateD3D12TimelineCopy linked{
        upload.upload_id, 0x3c076f0, 0x3c0796f, 0x3c0798b, 0x3c07ad1, true,
        context_address, context_address, copy.graphics_texture.address, context_address + 0x5b0, 32,
        {context_address, context}, copy.graphics_texture, {timeline_address, timeline},
        {slot_owner_address, slot_owner}, {list_address + 0x10, entry}, {list_address + 0x10, previous_entry}
    };
    using pywel::match_d3d12_climate_timeline_link;
    const auto demand = match_d3d12_climate_timeline_link(*named, upload, linked);
    require(demand && demand->texture == *named && demand->timeline == timeline_address
            && demand->timeline_generation == 32 && demand->required_value == 21,
            "matching merged native timeline demand was refused");
    std::array<std::uint8_t, 0x40> polled_timeline{};
    constexpr std::uint64_t native_fence = 0x1ac000;
    put(polled_timeline, 0, upload.image_base + 0x60be980);
    put(polled_timeline, 8, slot_owner_address);
    put(polled_timeline, 0x28, 24);
    put(polled_timeline, 0x30, 21);
    put(polled_timeline, 0x38, native_fence);
    const pywel::NativeClimateD3D12FencePoll poll{
        *named, upload.upload_id, 32, 0x33ba094, 0x3b74dd3, timeline_address,
        native_fence, 21, linked.entry, {timeline_address, polled_timeline}, 50, 51
    };
    using pywel::matches_d3d12_climate_fence_poll;
    require(matches_d3d12_climate_fence_poll(*demand, poll), "fresh native fence completion was refused");
    auto wrong_poll = poll;
    wrong_poll.texture.generation++;
    require(!matches_d3d12_climate_fence_poll(*demand, wrong_poll), "reused texture address accepted");
    wrong_poll = poll;
    wrong_poll.timeline_generation++;
    require(!matches_d3d12_climate_fence_poll(*demand, wrong_poll), "reused timeline address accepted");
    wrong_poll = poll;
    wrong_poll.upload_id++;
    require(!matches_d3d12_climate_fence_poll(*demand, wrong_poll), "poll from another upload accepted");
    wrong_poll = poll;
    wrong_poll.native_receiver++;
    require(!matches_d3d12_climate_fence_poll(*demand, wrong_poll), "unrelated native fence accepted");
    wrong_poll = poll;
    wrong_poll.getter_return_rva = 0x3c07a66;
    require(!matches_d3d12_climate_fence_poll(*demand, wrong_poll), "dependency fallback accepted as a poll");
    wrong_poll = poll;
    wrong_poll.snapshot_ordinal = poll.native_return_ordinal;
    require(!matches_d3d12_climate_fence_poll(*demand, wrong_poll), "snapshot without a prior native return accepted");
    wrong_poll = poll;
    wrong_poll.entry.address += 0x10;
    require(!matches_d3d12_climate_fence_poll(*demand, wrong_poll), "poll of a different texture slot accepted");
    wrong_poll = poll;
    wrong_poll.native_completed_value = 20;
    put(polled_timeline, 0x30, 20);
    require(!matches_d3d12_climate_fence_poll(*demand, wrong_poll), "higher cache accepted over an incomplete native read");
    wrong_poll.native_completed_value = std::numeric_limits<std::uint64_t>::max();
    put(polled_timeline, 0x28, wrong_poll.native_completed_value);
    put(polled_timeline, 0x30, wrong_poll.native_completed_value);
    require(!matches_d3d12_climate_fence_poll(*demand, wrong_poll), "device removal sentinel accepted");

    put(polled_timeline, 0x28, 0);
    put(polled_timeline, 0x30, 21);
    require(matches_d3d12_climate_fence_poll(*demand, poll), "native completion depended on the outer cache");
    std::array<std::uint8_t, 0x120> queue{};
    std::array<std::uint8_t, 0x10> command_list{};
    constexpr std::uint64_t command_list_address = 0x1e0000;
    constexpr std::uint64_t base_list = 0x1e1000;
    constexpr std::uint64_t graphics_list = 0x1e2000;
    constexpr std::uint64_t native_queue = 0x1e3000;
    constexpr std::uint64_t destination = 0x1e4000;
    const std::array<std::uint64_t, 2> submitted_lists{0x1e5000, base_list};
    put(graphics, 0x100, destination);
    put(context, 0, image_base + 0x60be188);
    put(context, 0x20, slot_owner_address);
    put(context, 0x8c0, command_list_address);
    put(queue, 0, image_base + 0x60be910);
    queue[0x4e] = 2;
    put(queue, 0x118, timeline_address);
    put(command_list, 0, base_list);
    put(command_list, 8, graphics_list);
    const pywel::NativeClimateD3D12DirectSubmission submit{
        upload.upload_id, 15, 15, 0x3ba490d, 0x33bd953, 0x33bd98d,
        {0x3b7f722, 10, graphics_list}, {0x3b76d28, 20, graphics_list},
        {0x3b80ef7, 30, native_queue}, {0x3b80847, 40, native_queue},
        0, 0, destination, native_fence, 17, copy.graphics_texture, {context_address, context},
        {slot_owner_address, queue}, {command_list_address, command_list},
        {command_list_address, command_list}, submitted_lists
    };
    using pywel::matches_d3d12_climate_direct_completion;
    require(matches_d3d12_climate_direct_completion(*demand, submit, poll),
            "direct submission refused with a later matching fence poll");
    auto wrong_submit = submit;
    wrong_submit.execute_generation++;
    require(!matches_d3d12_climate_direct_completion(*demand, wrong_submit, poll), "reset command list accepted");
    wrong_submit = submit;
    wrong_submit.destination_resource++;
    require(!matches_d3d12_climate_direct_completion(*demand, wrong_submit, poll), "another destination accepted");
    wrong_submit = submit;
    wrong_submit.close_result = -1;
    require(!matches_d3d12_climate_direct_completion(*demand, wrong_submit, poll), "failed command list close accepted");
    wrong_submit = submit;
    wrong_submit.executed_lists = wrong_submit.executed_lists.first(1);
    require(!matches_d3d12_climate_direct_completion(*demand, wrong_submit, poll), "missing command list accepted");
    wrong_submit = submit;
    wrong_submit.signal.receiver++;
    require(!matches_d3d12_climate_direct_completion(*demand, wrong_submit, poll), "signal from another queue accepted");
    wrong_submit = submit;
    wrong_submit.signal.ordinal = wrong_submit.execute.ordinal;
    require(!matches_d3d12_climate_direct_completion(*demand, wrong_submit, poll), "unordered signal accepted");
    wrong_submit = submit;
    wrong_submit.signal_result = -1;
    require(!matches_d3d12_climate_direct_completion(*demand, wrong_submit, poll), "failed signal accepted");
    wrong_submit = submit;
    wrong_submit.signal_value = demand->required_value;
    require(!matches_d3d12_climate_direct_completion(*demand, wrong_submit, poll), "merged demand used as signal value");
    wrong_submit = submit;
    wrong_submit.signal_fence++;
    require(!matches_d3d12_climate_direct_completion(*demand, wrong_submit, poll), "unrelated signal fence accepted");
    wrong_poll = poll;
    wrong_poll.native_return_ordinal = submit.signal.ordinal - 1;
    require(!matches_d3d12_climate_direct_completion(*demand, submit, wrong_poll), "poll before signal accepted");
    wrong_submit = submit;
    wrong_submit.signal_dispatch_return_rva = 0x33bd7dd;
    require(!matches_d3d12_climate_direct_completion(*demand, wrong_submit, poll), "signal before Execute accepted");

    std::array<std::uint8_t, 0x30> source_location{};
    std::array<std::uint8_t, 0x18> destination_location{};
    constexpr std::uint64_t staging_resource = 0x1f0000;
    constexpr std::uint64_t staging_first_byte = 0xe00;
    constexpr std::size_t upload_offset = 0x200;
    constexpr std::size_t pitch = 2304;
    constexpr std::size_t row_bytes = pywel::climate_side * 4;
    put(source_location, 0, staging_resource);
    put(source_location, 8, 1);
    put(source_location, 0x10, staging_first_byte + upload_offset);
    put(source_location, 0x18, 28);
    put(source_location, 0x1c, pywel::climate_side);
    put(source_location, 0x20, pywel::climate_side);
    put(source_location, 0x24, 1);
    put(source_location, 0x28, pitch);
    put(destination_location, 0, destination);
    std::vector<std::uint8_t> staging(upload_offset + (pywel::climate_side - 1) * pitch + row_bytes);
    for (std::size_t row = 0; row < pywel::climate_side; ++row) {
        std::ranges::copy(baseline.subspan(128 + row * row_bytes, row_bytes),
                          staging.data() + upload_offset + row * pitch);
    }
    using pywel::ClimateCaptureChange;
    using pywel::ClimateCaptureInvalidation;
    const std::array changes{
        ClimateCaptureInvalidation{33, ClimateCaptureChange::command_list_reset, command_list_address},
        ClimateCaptureInvalidation{43, ClimateCaptureChange::staging_range_changed, staging_resource, 0, staging_first_byte},
        ClimateCaptureInvalidation{54, ClimateCaptureChange::staging_range_changed, staging_resource, staging_first_byte, 512},
        ClimateCaptureInvalidation{55, ClimateCaptureChange::texture_retired, 0x1f1000}
    };
    std::array<std::uint8_t, 0x20> staging_descriptor{}, staging_slot{};
    std::array<std::uint8_t, 0x40> staging_pool{}, staging_owner{};
    std::array<std::uint8_t, 0xe0> staging_buffer{};
    std::array<std::uint8_t, 0x10> footprint_group{};
    std::array<std::uint8_t, 0x28> staging_layout{};
    constexpr std::uint64_t pool_address = 0x1d0000;
    constexpr std::uint64_t slots_address = 0x200000;
    constexpr std::uint64_t buffer_owner_address = 0x210000;
    constexpr std::uint64_t buffer_address = 0x220000;
    constexpr std::uint64_t footprints_address = 0x230000;
    constexpr std::uint64_t layout_address = 0x240000;
    constexpr std::uint64_t descriptor_address = 0x250000;
    constexpr std::uint64_t mapped_base = 0x300000;
    constexpr auto staging_pointer = mapped_base + staging_first_byte;
    put(staging_descriptor, 0, staging_pointer);
    put(staging_descriptor, 8, 1);
    put(staging_descriptor, 0x18, buffer_owner_address);
    put(staging_pool, 0, image_base + 0x60be960);
    put(staging_pool, 0x10, context_address);
    put(staging_pool, 0x18, slots_address);
    put(staging_pool, 0x20, 2);
    put(staging_pool, 0x30, footprints_address);
    put(staging_pool, 0x38, 3);
    put(staging_slot, 0, named->owner);
    put(staging_slot, 8, buffer_owner_address);
    const auto staging_count = static_cast<std::uint32_t>(staging.size());
    const auto staging_start = static_cast<std::uint32_t>(staging_first_byte);
    put(staging_slot, 0x10, staging_count);
    put(staging_slot, 0x14, staging_start);
    staging_slot[0x1c] = 2;
    put(staging_owner, 0x30, buffer_address);
    put(staging_buffer, 0, image_base + 0x6131aa8);
    put(staging_buffer, 0xb4, 2 * 1024 * 1024);
    put(staging_buffer, 0xc8, mapped_base);
    put(staging_buffer, 0xd8, staging_resource);
    put(footprint_group, 0, layout_address);
    put(footprint_group, 8, 1);
    put(staging_layout, 8, upload_offset);
    std::ranges::copy(std::span(source_location).subspan(0x18, 0x14), staging_layout.begin() + 0x10);
    const pywel::NativeClimateD3D12Replay replay{
        1, 15, 44, 47, 56, load, copy, upload, linked, submit, poll,
        {2, 4, 5, 7,
         {0x2f02769, 0x3ba4586, 0x260000, buffer_owner_address, staging_resource, staging_start, staging_count},
         {0x2f027ac, 0x260000, buffer_owner_address, staging_start + staging_count},
         {0x3c07910, true, pool_address, {descriptor_address, staging_descriptor}},
         {0x3ba4856, 0x3ba47b9, true, descriptor_address, staging_pointer, mapped_base, {pool_address, staging_pool},
          {slots_address + 0x20, staging_slot}, {buffer_owner_address, staging_owner},
          {buffer_address, staging_buffer}, {footprints_address + 0x20, footprint_group}, {layout_address, staging_layout}}},
        {submit.record.ordinal, {0x1f2000, destination_location}, {0x1f3000, source_location}, 0, 0, 0, 0,
         staging_resource, staging_first_byte, staging_pointer, staging}, changes
    };
    const auto decoded = pywel::decode_climate_grid(baseline);
    using pywel::OriginalClimateMap;
    const auto replayed = OriginalClimateMap::replay_d3d12(baseline, replay);
    require(replayed && replayed->texture() == *named && decoded
            && std::ranges::equal(replayed->cpu_words(), *decoded),
            "qualified direct copy did not admit the original climate map");

    using namespace pywel;
    std::vector<ClimateD3D12Event> events(replay.captured_through);
    const auto add = [&](std::uint64_t ordinal, const auto& payload) {
        events[ordinal - 1] = ClimateCaptured{ordinal, payload};
    };
    for (std::uint64_t ordinal = replay.began; ordinal <= replay.captured_through; ++ordinal) {
        add(ordinal, std::monostate{});
    }
    add(replay.began, upload);
    add(replay.staging.reserve_ordinal, replay.staging.reserve);
    add(replay.staging.advance_ordinal, replay.staging.advance);
    add(replay.staging.allocation_ordinal, replay.staging.allocated);
    add(replay.staging.validation_ordinal, replay.staging.validated);
    add(submit.record.ordinal, ClimateCopyRecorded{
        submit.record.return_rva, submit.record_dispatch_return_rva, submit.record.receiver,
        submit.upload_id, submit.record_generation, submit.destination_resource,
        submit.graphics, submit.context, submit.record_list, replay.copy
    });
    add(replay.timeline_stored, linked);
    add(submit.close.ordinal, ClimateListClosed{submit.close.return_rva, submit.close.receiver, submit.close_result});
    add(submit.execute.ordinal, ClimateListsExecuted{
        submit.execute.return_rva, submit.execute_dispatch_return_rva, submit.execute.receiver,
        submit.execute_generation, submit.queue, submit.execute_list, submit.executed_lists
    });
    add(submit.signal.ordinal, ClimateFenceSignalled{
        submit.signal.return_rva, submit.signal_dispatch_return_rva, submit.signal.receiver,
        submit.signal_fence, submit.signal_value, submit.signal_result
    });
    add(replay.load_returned, load);
    add(replay.name_resolved, copy);
    add(poll.native_return_ordinal, ClimateFenceValueReturned{
        poll.native_return_rva, poll.native_receiver, poll.native_completed_value
    });
    add(poll.snapshot_ordinal, poll);
    for (const auto& change : changes) {
        add(change.ordinal, change);
    }
    const auto disposed = [&](std::uint64_t ordinal) {
        return ClimateCaptureInvalidation{ordinal, ClimateCaptureChange::staging_pool_layout_disposed, pool_address};
    };
    const auto retired = [&](std::uint64_t ordinal) {
        return ClimateCaptureInvalidation{ordinal, ClimateCaptureChange::staging_resource_retired, staging_resource};
    };
    add(16, disposed(16));
    add(52, retired(52));
    const auto collect = [&](bool lossless = true) {
        return OriginalClimateMap::replay_d3d12_capture(baseline, events, replay.captured_through, lossless);
    };
    const auto collected = collect();
    require(collected && collected->texture() == *named && decoded
            && std::ranges::equal(collected->cpu_words(), *decoded),
            "contiguous capture with post-record layout disposal and post-fence retirement refused");
    check_request_bridge(baseline, events, copy, replay.staging,
                         std::get<ClimateCaptured<ClimateCopyRecorded>>(events[submit.record.ordinal - 1]).payload,
                         submit, poll, linked);
    require(!collect(false), "producer-reported loss accepted");
    require(!OriginalClimateMap::replay_d3d12_capture(baseline, std::span(events).first(events.size() - 1),
                                                     replay.captured_through, true), "truncated window accepted");
    events[8] = ClimateCaptured{std::uint64_t{10}, std::monostate{}};
    require(!collect(), "missing ordinal accepted");
    add(9, replay.staging.allocated);
    require(!collect(), "duplicate allocation accepted");
    add(9, disposed(9));
    require(!collect(), "pool layout disposed before copy accepted");
    add(9, std::monostate{});

    add(3, ClimateCaptureInvalidation{3, ClimateCaptureChange::staging_range_changed, staging_resource,
                                      staging_first_byte, 512});
    require(!collect(), "overlapping reuse between reservation and allocation return accepted");
    add(3, std::monostate{});
    add(41, retired(41));
    require(!collect(), "staging retirement before fence completion accepted");
    add(41, std::monostate{});

    add(replay.staging.advance_ordinal, std::monostate{});
    require(!collect(), "missing cursor update accepted");
    auto bad_advance = replay.staging.advance;
    ++bad_advance.next_byte;
    add(replay.staging.advance_ordinal, bad_advance);
    require(!collect(), "wrong reservation end accepted");
    bad_advance = replay.staging.advance;
    ++bad_advance.cursor_owner;
    add(replay.staging.advance_ordinal, bad_advance);
    require(!collect(), "wrong reservation cursor accepted");
    add(replay.staging.advance_ordinal, replay.staging.advance);

    auto bad_reserve = replay.staging.reserve;
    bad_reserve.caller_return_rva = 0x3ba4527;
    add(replay.staging.reserve_ordinal, bad_reserve);
    require(!collect(), "reservation from a different pool path accepted");
    bad_reserve = replay.staging.reserve;
    ++bad_reserve.buffer_owner;
    bad_advance = replay.staging.advance;
    ++bad_advance.buffer_owner;
    add(replay.staging.reserve_ordinal, bad_reserve);
    add(replay.staging.advance_ordinal, bad_advance);
    require(!collect(), "reservation on another buffer owner accepted");
    bad_reserve = replay.staging.reserve;
    ++bad_reserve.resource;
    add(replay.staging.advance_ordinal, replay.staging.advance);
    add(replay.staging.reserve_ordinal, bad_reserve);
    require(!collect(), "reservation on another native resource accepted");
    add(replay.staging.reserve_ordinal, replay.staging.reserve);

    const auto close_event = events[submit.close.ordinal - 1];
    add(submit.close.ordinal, std::monostate{});
    require(!collect(), "missing Close event accepted");
    events[submit.close.ordinal - 1] = close_event;

    add(poll.native_return_ordinal, ClimateFenceValueReturned{
        poll.native_return_rva, poll.native_receiver, poll.native_completed_value - 1
    });
    require(!collect(), "compared fence value from another call accepted");
    add(poll.native_return_ordinal, ClimateFenceValueReturned{
        poll.native_return_rva, poll.native_receiver, poll.native_completed_value
    });
    auto too_many = events;
    for (std::uint64_t ordinal = replay.captured_through + 1; ordinal <= replay.captured_through + 256; ++ordinal) {
        too_many.emplace_back(ClimateCaptured{ordinal, disposed(ordinal)});
    }
    require(!OriginalClimateMap::replay_d3d12_capture(baseline, too_many, replay.captured_through + 256, true),
            "invalidation overflow accepted");
    auto full_window = events;
    for (std::uint64_t ordinal = replay.captured_through + 1; ordinal <= 4096; ++ordinal) {
        full_window.emplace_back(ClimateCaptured{ordinal, std::monostate{}});
    }
    require(OriginalClimateMap::replay_d3d12_capture(baseline, full_window, 4096, true).has_value(),
            "exact capture limit refused");
    full_window.emplace_back(ClimateCaptured{std::uint64_t{4097}, std::monostate{}});
    require(!OriginalClimateMap::replay_d3d12_capture(baseline, full_window, 4097, true),
            "capture window overflow accepted");

    ClimateD3D12Capture owned;
    for (const auto& event : events) {
        if (const auto* recorded = std::get_if<ClimateCaptured<ClimateCopyRecorded>>(&event)) {
            auto transient = *recorded;
            auto& bytes = transient.payload.copy.staging_bytes;
            Bytes pixels(bytes.begin(), bytes.end());
            auto& source_bytes = transient.payload.copy.source.bytes;
            Bytes arguments(source_bytes.begin(), source_bytes.end());
            bytes = pixels;
            source_bytes = arguments;
            require(owned.append(transient), "record snapshot refused");
            std::ranges::fill(pixels, std::uint8_t{0});
            std::ranges::fill(arguments, std::uint8_t{0});
        } else if (const auto* executed = std::get_if<ClimateCaptured<ClimateListsExecuted>>(&event)) {
            auto transient = *executed;
            auto& lists = transient.payload.lists;
            std::vector<std::uint64_t> array(lists.begin(), lists.end());
            lists = array;
            require(owned.append(transient), "Execute snapshot refused");
            std::ranges::fill(array, std::uint64_t{0});
        } else if (const auto* named_event = std::get_if<ClimateCaptured<NativeClimateTextureCopy>>(&event)) {
            auto transient = *named_event;
            auto& bytes = transient.payload.path_text.bytes;
            Bytes path_bytes(bytes.begin(), bytes.end());
            bytes = path_bytes;
            require(owned.append(transient), "name snapshot refused");
            std::ranges::fill(path_bytes, std::uint8_t{0});
        } else {
            require(owned.append(event), "candidate event refused");
        }
    }
    const auto owned_map = owned.finish(baseline, replay.captured_through, true);
    require(owned_map && owned_map->texture() == *named && std::ranges::equal(owned_map->cpu_words(), *decoded),
            "owned capture borrowed its expired staging, copy, Execute or name input");
    require(!owned.append(events.front()) && !owned.finish(baseline, replay.captured_through, true),
            "sealed capture accepted more work");

    ClimateD3D12Capture gap;
    require(gap.append(events[0]) && !gap.append(events[2]) && !gap.append(events[1])
            && !gap.finish(baseline, replay.captured_through, true),
            "ordinal gap did not discard the whole owned window");

    ClimateD3D12Capture incomplete_capture;
    auto short_record = std::get<ClimateCaptured<ClimateCopyRecorded>>(events[submit.record.ordinal - 1]);
    auto& short_pixels = short_record.payload.copy.staging_bytes;
    short_pixels = short_pixels.first(short_pixels.size() - 1);
    for (std::size_t i = 0; i < events.size(); ++i) {
        const bool appended = i + 1 == short_record.ordinal ? incomplete_capture.append(short_record)
            : incomplete_capture.append(events[i]);
        require(appended, "incomplete fixture refused before replay");
    }
    require(!incomplete_capture.finish(baseline, replay.captured_through, true),
            "short owned staging snapshot admitted");

    ClimateD3D12Capture stage_budget;
    const Bytes oversized_staging(ClimateD3D12Capture::snapshot_byte_limit + 1);
    auto large_record = std::get<ClimateCaptured<ClimateCopyRecorded>>(events[submit.record.ordinal - 1]);
    large_record.payload.copy.staging_bytes = oversized_staging;
    for (const auto& event : std::span(events).first(large_record.ordinal - 1)) {
        require(stage_budget.append(event), "stage budget fixture refused too early");
    }
    require(!stage_budget.append(large_record) && !stage_budget.append(events[large_record.ordinal - 1])
            && !stage_budget.finish(baseline, replay.captured_through, true),
            "oversized staging snapshot did not discard the owned capture");

    ClimateD3D12Capture list_budget;
    const std::vector<std::uint64_t> oversized_lists(
        ClimateD3D12Capture::snapshot_byte_limit / sizeof(std::uint64_t), base_list);
    auto large_execute = std::get<ClimateCaptured<ClimateListsExecuted>>(events[submit.execute.ordinal - 1]);
    large_execute.payload.lists = oversized_lists;
    for (const auto& event : std::span(events).first(large_execute.ordinal - 1)) {
        require(list_budget.append(event), "Execute budget fixture refused too early");
    }
    require(!list_budget.append(large_execute) && !list_budget.finish(baseline, replay.captured_through, true),
            "Execute list exceeded the shared payload budget");

    ClimateD3D12Capture event_budget;
    for (const auto& event : std::span(full_window).first(4096)) {
        require(event_budget.append(event), "exact owned event limit refused");
    }
    require(!event_budget.append(full_window.back()) && !event_budget.finish(baseline, 4096, true),
            "owned capture continued after overflowing the event budget");

    ClimateD3D12Capture dropped;
    for (const auto& event : events) {
        require(dropped.append(event), "drop fixture refused before seal");
    }
    require(!dropped.finish(baseline, replay.captured_through, false)
            && !dropped.finish(baseline, replay.captured_through, true),
            "producer-reported loss did not seal and discard the capture");

    auto wrong_replay = replay;
    wrong_replay.staging.validated.selected_slot.address += 0x20;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "unselected staging slot admitted");
    wrong_replay = replay;
    wrong_replay.staging.validated.succeeded = false;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "failed staging validation admitted");
    wrong_replay = replay;
    wrong_replay.copy.staging_capture_address++;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "staging bytes from an unrelated pointer admitted");
    wrong_replay = replay;
    wrong_replay.staging.validation_ordinal = submit.record.ordinal;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "staging validation after record admitted");
    wrong_replay = replay;
    wrong_replay.staging.validated.footprint_group.address -= 0x10;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "unselected native layout admitted");
    put(staging_layout, 8, upload_offset + 512);
    require(!OriginalClimateMap::replay_d3d12(baseline, replay), "source offset different from allocator layout admitted");
    put(staging_layout, 8, upload_offset);
    put(staging_buffer, 0xb4, staging.size());
    require(!OriginalClimateMap::replay_d3d12(baseline, replay), "allocation extending past buffer admitted");
    put(staging_buffer, 0xb4, 2 * 1024 * 1024);
    const std::array overwritten_before_record{
        ClimateCaptureInvalidation{6, ClimateCaptureChange::staging_range_changed,
                                   staging_resource, staging_first_byte, 512}
    };
    wrong_replay = replay;
    wrong_replay.invalidations = overwritten_before_record;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "overlapping reservation after allocation admitted");
    wrong_replay = replay;
    const std::array reset_before_execute{
        ClimateCaptureInvalidation{25, ClimateCaptureChange::command_list_reset, command_list_address}
    };
    wrong_replay.invalidations = reset_before_execute;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "reset between record and Execute accepted");
    const std::array reused_texture{
        ClimateCaptureInvalidation{51, ClimateCaptureChange::texture_retired, copy.graphics_texture.address}
    };
    wrong_replay.invalidations = reused_texture;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "retired texture at reused address accepted");
    const std::array reused_timeline{
        ClimateCaptureInvalidation{48, ClimateCaptureChange::timeline_retired, timeline_address}
    };
    wrong_replay.invalidations = reused_timeline;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "retired timeline accepted");
    const std::array written_texture{
        ClimateCaptureInvalidation{52, ClimateCaptureChange::texture_write_submitted, destination}
    };
    wrong_replay.invalidations = written_texture;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "superseded upload admitted");
    const std::array staging_reused{
        ClimateCaptureInvalidation{42, ClimateCaptureChange::staging_range_changed,
                                   staging_resource, staging_first_byte + upload_offset, 512}
    };
    wrong_replay.invalidations = staging_reused;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "staging range reused before completion");
    auto unsorted = changes;
    std::ranges::reverse(unsorted);
    wrong_replay.invalidations = unsorted;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "out-of-order invalidations accepted");
    wrong_replay = replay;
    wrong_replay.captured_through += 4096;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "expired replay admitted");
    wrong_replay = replay;
    wrong_replay.captured_through = poll.native_return_ordinal;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "replay ending before the comparison admitted");
    const std::array<ClimateCaptureInvalidation, 257> too_many_changes{};
    wrong_replay = replay;
    wrong_replay.invalidations = too_many_changes;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "oversized invalidation stream admitted");
    wrong_replay = replay;
    auto replaced_graphics = graphics;
    put(replaced_graphics, 0x100, destination + 8);
    wrong_replay.name.graphics_texture.bytes = replaced_graphics;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "changed native destination admitted");
    wrong_replay = replay;
    wrong_replay.copy.staging_resource++;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "unrelated staging allocation admitted");
    wrong_replay = replay;
    wrong_replay.copy.record_ordinal++;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "staging from another copy admitted");
    wrong_replay = replay;
    wrong_replay.copy.source_box = 0x1f4000;
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "partial copy admitted");
    wrong_replay = replay;
    wrong_replay.copy.staging_bytes = wrong_replay.copy.staging_bytes.first(staging.size() - 1);
    require(!OriginalClimateMap::replay_d3d12(baseline, wrong_replay), "incomplete staging bytes admitted");
    put(source_location, 0x28, pitch - 1);
    require(!OriginalClimateMap::replay_d3d12(baseline, replay), "unaligned row pitch admitted");
    put(source_location, 0x28, pitch);
    put(destination_location, 0x10, 1);
    require(!OriginalClimateMap::replay_d3d12(baseline, replay), "other subresource admitted");
    put(destination_location, 0x10, 0);
    staging.back() ^= 1;
    require(!OriginalClimateMap::replay_d3d12(baseline, replay), "different final staging pixel admitted");
    require(std::ranges::equal(replayed->cpu_words(), *decoded), "admitted map changed with staging bytes");

    auto wrong_link = linked;
    wrong_link.previous_entry = {};
    require(!match_d3d12_climate_timeline_link(*named, upload, wrong_link), "unverified larger value accepted");
    put(entry, 8, 17);
    require(match_d3d12_climate_timeline_link(*named, upload, wrong_link).has_value(),
            "exact native timeline demand should not need the earlier entry");
    put(entry, 8, 21);
    wrong_link = linked;
    wrong_link.upload_id++;
    require(!match_d3d12_climate_timeline_link(*named, upload, wrong_link), "other upload invocation accepted");
    wrong_link = linked;
    wrong_link.record_succeeded = false;
    require(!match_d3d12_climate_timeline_link(*named, upload, wrong_link), "failed command path accepted");
    wrong_link = linked;
    wrong_link.record_receiver++;
    require(!match_d3d12_climate_timeline_link(*named, upload, wrong_link), "unrelated record context accepted");
    wrong_link = linked;
    wrong_link.executed_index_store_rva = 0x3c07ad8;
    require(!match_d3d12_climate_timeline_link(*named, upload, wrong_link), "bypassable continuation accepted");
    wrong_link = linked;
    wrong_link.entry.address -= 0x10;
    require(!match_d3d12_climate_timeline_link(*named, upload, wrong_link), "wrong texture timeline slot accepted");
    put(source, 8, context_address);
    require(!match_d3d12_climate_timeline_link(*named, upload, linked), "borrowed context accepted as acquired");
    put(source, 8, 0);
    put(entry, 0, timeline_address + 8);
    require(!match_d3d12_climate_timeline_link(*named, upload, linked), "different timeline in same slot accepted");
    put(entry, 0, timeline_address);
    put(entry, 8, 16);
    require(!match_d3d12_climate_timeline_link(*named, upload, linked), "older timeline value accepted");
    put(entry, 8, std::numeric_limits<std::uint64_t>::max() - 1);
    require(!match_d3d12_climate_timeline_link(*named, upload, linked), "deferred timeline sentinel accepted");

    auto wrong_upload = upload;
    wrong_upload.return_rva = 0x3c059f7;
    require(!matches_d3d12_climate_upload_call(*named, wrong_upload), "backend readiness return accepted as upload");
    wrong_upload = upload;
    wrong_upload.generation--;
    require(!matches_d3d12_climate_upload_call(*named, wrong_upload), "stale upload at reused addresses accepted");
    wrong_upload = upload;
    wrong_upload.receiver = copy.owner.address;
    require(!matches_d3d12_climate_upload_call(*named, wrong_upload), "wrong upload receiver accepted");
    wrong_upload = upload;
    wrong_upload.source.address++;
    require(!matches_d3d12_climate_upload_call(*named, wrong_upload), "unrelated source descriptor accepted");
    wrong_upload = upload;
    wrong_upload.graphics_texture.bytes = wrong_upload.graphics_texture.bytes.first(0x17);
    require(!matches_d3d12_climate_upload_call(*named, wrong_upload), "truncated inner texture accepted");
    put(owner, 0, image_base + 0x60c5de8);
    require(!matches_d3d12_climate_upload_call(*named, upload), "wrong outer factory table accepted");
    put(owner, 0, image_base + 0x6132cc0);
    put(graphics, 0, image_base + 0x6132ec0);
    require(!matches_d3d12_climate_upload_call(*named, upload), "unqualified inner backend accepted");
    put(graphics, 0, image_base + 0x6132b90);
    put(graphics, 0x10, copy.owner.address + 8);
    require(!matches_d3d12_climate_upload_call(*named, upload), "foreign graphics backlink accepted");
    put(graphics, 0x10, copy.owner.address);
    put(source, 0, 0);
    require(!matches_d3d12_climate_upload_call(*named, upload), "missing initial data accepted");

    auto event = load;
    event.succeeded = false;
    require(!qualify_climate_texture_owner(event, copy), "failed loader result accepted");
    event = load;
    event.return_rva = 0x3a4d12e;
    require(!qualify_climate_texture_owner(event, copy), "unrelated loader return accepted");
    event = load;
    event.lifetime.generation--;
    require(!qualify_climate_texture_owner(event, copy), "retired lifetime accepted at the same addresses");
    event = load;
    event.lifetime.graphics_texture++;
    require(!qualify_climate_texture_owner(event, copy), "load result for another graphics texture accepted");

    auto incomplete = copy;
    incomplete.owner.bytes = incomplete.owner.bytes.first(0x7f);
    require(!qualify_climate_texture_owner(load, incomplete), "short owner accepted");
    incomplete = copy;
    incomplete.path_text.bytes = incomplete.path_text.bytes.first(sizeof(path) - 1);
    require(!qualify_climate_texture_owner(load, incomplete), "unterminated path accepted");
    path_text[0] = 'T';
    require(!qualify_climate_texture_owner(load, copy), "wrong named asset accepted");
    path_text[0] = 't';
    put(reference, 0x30, 0);
    require(!qualify_climate_texture_owner(load, copy), "cleared reference accepted");
    put(reference, 0x30, copy.owner.address);
    put(owner, 0x78, 0);
    require(!qualify_climate_texture_owner(load, copy), "missing file wrapper accepted");
    put(owner, 0x78, copy.file_texture.address);
    put(file, 0, image_base + 0x60c5d00);
    require(!qualify_climate_texture_owner(load, copy), "base wrapper table accepted");
    put(file, 0, image_base + 0x60c5fa8);
    put(file, 0x28, copy.owner.address + 8);
    require(!qualify_climate_texture_owner(load, copy), "foreign file wrapper backlink accepted");
    put(file, 0x28, copy.owner.address);
    graphics[0xae] = 0;
    require(!qualify_climate_texture_owner(load, copy), "unready graphics object accepted");
}

void check_transfer(const Bytes& baseline, const Bytes& winter)
{
    constexpr std::size_t pitch = 2304;
    constexpr std::size_t offset = 512;
    constexpr std::size_t row_bytes = 2048;
    // Omit padding after the last row to exercise the exact accessible limit.
    Bytes staging(offset + pitch * 511 + row_bytes, 0xcd);
    for (std::size_t row = 0; row < 512; ++row) {
        std::copy_n(baseline.data() + 128 + row * row_bytes, row_bytes,
                    staging.data() + offset + row * pitch);
    }
    const pywel::ClimateUploadObservation observation{
        "0002/texture/climate_texture_1.dds", pywel::ClimateUploadFormat::rgba8,
        512, 512, 1, 0, offset, pitch, staging
    };
    const auto original_staging = staging;
    const auto result = pywel::prepare_climate_transfer(baseline, winter, observation);
    require(result.has_value(), "exact climate observation refused");
    require(std::ranges::equal(result->rgba_rows, std::span(winter).subspan(128)),
            "RGBA payload differs from the winter DDS");
    const auto expected = pywel::decode_climate_grid(winter);
    require(expected && result->cpu_words == *expected, "CPU payload differs from the same winter DDS");
    require(staging == original_staging, "native observation was mutated");

    auto rejected = observation;
    rejected.bytes = observation.bytes.first(staging.size() - 1);
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "truncated upload accepted");
    rejected = observation;
    rejected.row_pitch = std::numeric_limits<std::size_t>::max();
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "overflowing row pitch accepted");
    rejected = observation;
    rejected.offset = std::numeric_limits<std::size_t>::max();
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "overflowing offset accepted");
    rejected = observation;
    rejected.height = 256;
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "partial upload accepted");
    rejected = observation;
    rejected.subresource = 1;
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "wrong subresource accepted");
    rejected = observation;
    rejected.format = pywel::ClimateUploadFormat::unknown;
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "unknown layout accepted");
    rejected = observation;
    rejected.asset = "0015/terrain/global/climate_texture_1.dds";
    require(!pywel::prepare_climate_transfer(baseline, winter, rejected), "wrong asset accepted");

    staging.back() ^= 1;
    require(!pywel::prepare_climate_transfer(baseline, winter, observation), "changed last upload byte accepted");
    staging.back() ^= 1;

    auto edited = winter;
    edited[129] ^= 1;
    require(!pywel::prepare_climate_transfer(baseline, edited, observation), "non-temperature change accepted");
    edited = baseline;
    for (std::size_t at = 128; at < edited.size(); at += 4) {
        if (edited[at] < 255) {
            ++edited[at];
            break;
        }
    }
    require(!pywel::prepare_climate_transfer(baseline, edited, observation), "warmer candidate accepted");
}

}  // namespace

int main(int argc, char** argv)
try {
    if (argc != 3) {
        std::cerr << "usage: test_climate_grid <baseline.dds> <winter.dds>\n";
        return 2;
    }
    const auto baseline = read_fixture(argv[1]);
    const auto winter = read_fixture(argv[2]);
    check_fixture(baseline);
    check_fixture(winter);
    check_native_owner(baseline);
    check_transfer(baseline, winter);
    check_day_high();

    const auto control_high = pywel::sample_climate_day_high(*pywel::decode_climate_grid(baseline), -10141, -4437);
    const auto winter_high = pywel::sample_climate_day_high(*pywel::decode_climate_grid(winter), -10141, -4437);
    require(control_high && winter_high, "marked Nas River position refused");
    std::cout << "Verified 524288 native-layout words, 16 malformed DDS checks, "
                 "the paired climate payload, 12 named-owner refusals, 9 D3D12 call refusals, 10 timeline refusals, "
                 "9 fence-poll refusals, 11 direct submission refusals, 25 replay refusals, "
                 "17 ordered capture refusals, owned transient input and 7 owned capture refusal cases, "
                 "24 request and register bridge refusal cases, 12 staging, 19 copy, 21 submission and 14 timeline bridge refusals, 14 fence bridge refusals, producer lifetime and stream checks, "
                 "10 upload or candidate refusals and 14 sampler cases\n"
              << "Nas River daily high in the supplied fixtures: "
              << *control_high << " / " << *winter_high << " C\n";
}
catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
