#pragma once

#include "native_bytes.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace pywel {

inline constexpr std::size_t climate_side = 512;
inline constexpr std::size_t climate_texels = climate_side * climate_side;
inline constexpr std::size_t climate_dds_bytes = 128 + climate_texels * 4;

bool valid_climate_dds(std::span<const std::uint8_t> dds);

// The native CPU layout reverses row order and puts file byte 0 in bits 24-31.
std::optional<std::vector<std::uint32_t>> decode_climate_grid(std::span<const std::uint8_t> dds);

// Sample the default 80-unit map using the 2.04.08 CPU sampler geometry.
std::optional<float> sample_climate_day_high(
    std::span<const std::uint32_t> words, float world_x, float world_z) noexcept;
// The containing CPU texel, using the same negative-boundary rule as the sampler.
std::optional<std::size_t> climate_cell_at(float world_x, float world_z) noexcept;
struct ClimateSampleFootprint {
    // Two CPU row starts. Within each row the words are in ascending column order.
    std::array<std::size_t, 2> rows;
    float toward_center_x, toward_second_row;
    bool center_on_right;
    float interpolate(const std::array<float, 4>& values) const noexcept;
    float day_high(const std::array<std::uint32_t, 4>& words) const noexcept;
};
std::optional<ClimateSampleFootprint> climate_sample_footprint(float world_x, float world_z) noexcept;

struct ClimateTextureLifetime {
    std::uint64_t owner;
    std::uint64_t file_texture;
    std::uint64_t graphics_texture;
    std::uint64_t generation;

    bool operator==(const ClimateTextureLifetime&) const = default;
};

struct ClimateTextureLoadResult {
    std::uint32_t return_rva;
    bool succeeded;
    ClimateTextureLifetime lifetime;
};

struct NativeClimateTextureCopy {
    std::uint64_t image_base;
    std::uint64_t generation;
    CopiedNativeBytes named_reference;
    CopiedNativeBytes path_string;
    CopiedNativeBytes path_text;
    CopiedNativeBytes owner;
    CopiedNativeBytes file_texture;
    CopiedNativeBytes graphics_texture;
};

// Match the positive 2.04.08 file-texture load result to a later named
// reference and its still-owned copies. A collector assigns the generation
// to the owner and its current texture link, changing it on replacement.
// This establishes a named owner and engine readiness, not a GPU fence.
std::optional<ClimateTextureLifetime> qualify_climate_texture_owner(
    const ClimateTextureLoadResult& load, const NativeClimateTextureCopy& copy) noexcept;

struct NativeClimateD3D12UploadCall {
    std::uint64_t image_base;
    std::uint64_t generation;
    // Issued once for this native initial-data invocation.
    std::uint64_t upload_id;
    std::uint32_t return_rva;
    std::uint64_t receiver;
    std::uint64_t source_argument;
    CopiedNativeBytes owner;
    CopiedNativeBytes graphics_texture;
    CopiedNativeBytes source;
};

// Match the optional initial-data call to a separately qualified named
// lifetime. This observes invocation before staging, submission or completion.
bool matches_d3d12_climate_upload_call(
    const ClimateTextureLifetime& named, const NativeClimateD3D12UploadCall& call) noexcept;

struct NativeClimateD3D12TimelineCopy {
    std::uint64_t upload_id;
    std::uint32_t context_return_rva;
    std::uint32_t staging_return_rva;
    std::uint32_t record_return_rva;
    std::uint32_t executed_index_store_rva;
    bool record_succeeded;
    std::uint64_t acquired_context;
    std::uint64_t record_receiver;
    std::uint64_t timeline_receiver;
    std::uint64_t timeline_argument;
    std::uint64_t timeline_generation;
    CopiedNativeBytes context;
    CopiedNativeBytes texture;
    CopiedNativeBytes timeline;
    CopiedNativeBytes slot_owner;
    CopiedNativeBytes entry;
    // Required for an entry retaining a larger value from before this call.
    CopiedNativeBytes previous_entry;
};

struct ClimateD3D12TimelineLink {
    ClimateTextureLifetime texture;
    std::uint64_t upload_id;
    std::uint64_t timeline;
    std::uint64_t timeline_generation;
    std::uint64_t required_value;
    std::uint64_t image_base;
    std::uint64_t entry_address;
    std::uint64_t context;
    std::uint64_t context_value;
};

// Match the engine's retained timeline demand for this named texture and
// upload invocation. The caller copies the pair before context retirement.
// This does not prove command-list execution or completed GPU work.
std::optional<ClimateD3D12TimelineLink> match_d3d12_climate_timeline_link(
    const ClimateTextureLifetime& named, const NativeClimateD3D12UploadCall& upload,
    const NativeClimateD3D12TimelineCopy& copy) noexcept;

struct NativeClimateD3D12FencePoll {
    ClimateTextureLifetime texture;
    std::uint64_t upload_id;
    std::uint64_t timeline_generation;
    std::uint32_t getter_return_rva;
    std::uint32_t native_return_rva;
    std::uint64_t getter_receiver;
    std::uint64_t native_receiver;
    std::uint64_t native_completed_value;
    CopiedNativeBytes entry;
    // Copy after the native getter stores its actual result.
    CopiedNativeBytes timeline;
    std::uint64_t native_return_ordinal;
    std::uint64_t snapshot_ordinal;
};

// Match a fresh native completed-value read and the retained demand sampled
// at its enclosing getter return. The engine's completion cache is separate.
bool matches_d3d12_climate_fence_poll(
    const ClimateD3D12TimelineLink& link, const NativeClimateD3D12FencePoll& poll) noexcept;

struct NativeClimateD3D12Observation {
    std::uint32_t return_rva;
    std::uint64_t ordinal;
    std::uint64_t receiver;
};

struct NativeClimateD3D12DirectSubmission {
    std::uint64_t upload_id;
    // The collector correlates the same list recording, including Reset.
    std::uint64_t record_generation;
    std::uint64_t execute_generation;
    // Dispatch return sites on the respective captured call stacks.
    std::uint32_t record_dispatch_return_rva;
    std::uint32_t execute_dispatch_return_rva;
    std::uint32_t signal_dispatch_return_rva;
    NativeClimateD3D12Observation record;
    NativeClimateD3D12Observation close;
    NativeClimateD3D12Observation execute;
    NativeClimateD3D12Observation signal;
    std::int32_t close_result;
    std::int32_t signal_result;
    std::uint64_t destination_resource;
    std::uint64_t signal_fence;
    std::uint64_t signal_value;
    CopiedNativeBytes graphics;
    CopiedNativeBytes context;
    CopiedNativeBytes queue;
    CopiedNativeBytes record_list;
    CopiedNativeBytes execute_list;
    // Copied from the actual ExecuteCommandLists array, with its passed count.
    std::span<const std::uint64_t> executed_lists;
};

// Check observed recording, closure, Execute, Signal and a later poll on
// the direct owned-context lane 2 path. Ordinals come from one collector.
bool matches_d3d12_climate_direct_completion(
    const ClimateD3D12TimelineLink& link, const NativeClimateD3D12DirectSubmission& submit,
    const NativeClimateD3D12FencePoll& poll) noexcept;

enum class ClimateUploadFormat { unknown, rgba8 };

struct ClimateUploadObservation {
    std::string_view asset;
    ClimateUploadFormat format;
    std::size_t width, height, depth, subresource;
    std::size_t offset, row_pitch;
    std::span<const std::uint8_t> bytes;
};

struct ClimateTransfer {
    std::vector<std::uint32_t> cpu_words;
    std::vector<std::uint8_t> rgba_rows;
};

struct ClimateTexelRect {
    // DDS coordinates, with right and bottom exclusive.
    std::size_t left, top, right, bottom;

    bool operator==(const ClimateTexelRect&) const = default;
};

struct OwnedClimateUpload {
    ClimateTextureLifetime lifetime;
    ClimateUploadObservation observation;
};

struct ClimateStagingReserve {
    std::uint32_t instruction_rva, caller_return_rva;
    std::uint64_t cursor_owner, buffer_owner, resource;
    std::uint32_t first_byte, byte_count;
};

struct ClimateStagingAdvance {
    std::uint32_t instruction_rva;
    std::uint64_t cursor_owner, buffer_owner;
    std::uint32_t next_byte;
};

struct ClimateStagingAllocated {
    std::uint32_t return_rva;
    bool succeeded;
    std::uint64_t pool;
    // Descriptor at allocation return. The validator clears its first word.
    CopiedNativeBytes descriptor;
};

struct ClimateStagingValidated {
    std::uint32_t return_rva, map_return_rva;
    bool succeeded;
    std::uint64_t descriptor, pointer, mapped_base;
    CopiedNativeBytes pool, selected_slot, buffer_owner, buffer, footprint_group, layout;
};

struct NativeClimateD3D12StagingAllocation {
    std::uint64_t reserve_ordinal, advance_ordinal, allocation_ordinal, validation_ordinal;
    ClimateStagingReserve reserve;
    ClimateStagingAdvance advance;
    ClimateStagingAllocated allocated;
    ClimateStagingValidated validated;
};

struct NativeClimateD3D12CopyBytes {
    // CopyTextureRegion arguments and staging bytes captured at record time.
    std::uint64_t record_ordinal;
    CopiedNativeBytes destination;
    CopiedNativeBytes source;
    std::uint32_t destination_x, destination_y, destination_z;
    std::uint64_t source_box;
    std::uint64_t staging_resource;
    std::uint64_t staging_first_byte;
    std::uint64_t staging_capture_address;
    std::span<const std::uint8_t> staging_bytes;
};

enum class ClimateCaptureChange {
    texture_retired, timeline_retired, command_list_reset, texture_write_submitted,
    staging_range_changed, staging_resource_retired, staging_pool_layout_disposed
};

struct ClimateCaptureInvalidation {
    std::uint64_t ordinal;
    ClimateCaptureChange change;
    // Graphics texture, engine timeline, list holder, native resource or staging pool.
    std::uint64_t object;
    // Only staging changes carry a resource-relative byte range.
    std::uint64_t first_byte = 0;
    std::uint64_t byte_count = 0;
};

struct NativeClimateD3D12Replay {
    // A collector supplies one ordered, lossless window. Invalidation events
    // describe other work and exclude the matched copy's own submission.
    std::uint64_t began, timeline_stored, load_returned, name_resolved, captured_through;
    ClimateTextureLoadResult load;
    NativeClimateTextureCopy name;
    NativeClimateD3D12UploadCall upload;
    NativeClimateD3D12TimelineCopy retained;
    NativeClimateD3D12DirectSubmission submission;
    NativeClimateD3D12FencePoll poll;
    NativeClimateD3D12StagingAllocation staging;
    NativeClimateD3D12CopyBytes copy;
    std::span<const ClimateCaptureInvalidation> invalidations;
};

struct ClimateCopyRecorded {
    std::uint32_t return_rva, dispatch_return_rva;
    std::uint64_t receiver, upload_id, recording_generation, destination_resource;
    CopiedNativeBytes graphics, context, list;
    NativeClimateD3D12CopyBytes copy;
};

struct ClimateListClosed {
    std::uint32_t return_rva;
    std::uint64_t receiver;
    std::int32_t result;
};

struct ClimateListsExecuted {
    std::uint32_t return_rva, dispatch_return_rva;
    std::uint64_t receiver, recording_generation;
    CopiedNativeBytes queue, list;
    std::span<const std::uint64_t> lists;
};

struct ClimateFenceSignalled {
    std::uint32_t return_rva, dispatch_return_rva;
    std::uint64_t receiver, fence, value;
    std::int32_t result;
};

struct ClimateFenceValueReturned {
    std::uint32_t return_rva;
    std::uint64_t receiver, value;
};

template<class Payload>
struct ClimateCaptured {
    std::uint64_t ordinal;
    Payload payload;
};

// One candidate upload and its observation window. Other observations still
// occupy an ordinal. This CPU contract relies on its caller for classification,
// immutable byte snapshots and a truthful indication of dropped observations.
using ClimateD3D12Event = std::variant<
    ClimateCaptured<std::monostate>, ClimateCaptured<ClimateCaptureInvalidation>,
    ClimateCaptured<NativeClimateD3D12UploadCall>, ClimateCaptured<ClimateStagingReserve>,
    ClimateCaptured<ClimateStagingAdvance>, ClimateCaptured<ClimateStagingAllocated>,
    ClimateCaptured<ClimateStagingValidated>, ClimateCaptured<ClimateCopyRecorded>,
    ClimateCaptured<NativeClimateD3D12TimelineCopy>, ClimateCaptured<ClimateListClosed>,
    ClimateCaptured<ClimateListsExecuted>, ClimateCaptured<ClimateFenceSignalled>,
    ClimateCaptured<ClimateTextureLoadResult>, ClimateCaptured<NativeClimateTextureCopy>,
    ClimateCaptured<ClimateFenceValueReturned>, ClimateCaptured<NativeClimateD3D12FencePoll>>;

class OriginalClimateMap {
public:
    // The adapter supplies independently qualified ownership for the texture
    // and for the immutable original upload. This retains its own pixel copy.
    static std::optional<OriginalClimateMap> admit(
        ClimateTextureLifetime texture, std::span<const std::uint8_t> baseline,
        const OwnedClimateUpload& original_upload);

    // Replay a bounded direct upload capture. The resulting map is an owned
    // snapshot qualified through the capture endpoint.
    static std::optional<OriginalClimateMap> replay_d3d12(
        std::span<const std::uint8_t> baseline, const NativeClimateD3D12Replay& replay);

    // Assemble the low-level replay from a contiguous event window beginning
    // at upload entry. captured_through is the producer's inclusive endpoint.
    static std::optional<OriginalClimateMap> replay_d3d12_capture(
        std::span<const std::uint8_t> baseline, std::span<const ClimateD3D12Event> events,
        std::uint64_t captured_through, bool lossless);

    ClimateTextureLifetime texture() const noexcept { return texture_; }
    std::span<const std::uint32_t> cpu_words() const noexcept { return original_.cpu_words; }
    std::optional<ClimateTransfer> prepare_shift(ClimateTexelRect area, float shift_c) const;

private:
    OriginalClimateMap(ClimateTextureLifetime texture, ClimateTransfer original);

    ClimateTextureLifetime texture_;
    ClimateTransfer original_;
};

// Owns the snapshots for one candidate. The caller supplies readable views
// through append() and serializes all access to the capture.
class ClimateD3D12Capture {
public:
    static constexpr std::size_t snapshot_byte_limit = 2 * 1024 * 1024;

    ClimateD3D12Capture() = default;
    ClimateD3D12Capture(const ClimateD3D12Capture&) = delete;
    ClimateD3D12Capture& operator=(const ClimateD3D12Capture&) = delete;

    bool expects_ordinal(std::uint64_t ordinal) const noexcept;

    // A rejected event discards the window. finish() seals it for one replay.
    bool append(ClimateD3D12Event event);
    std::optional<OriginalClimateMap> finish(std::span<const std::uint8_t> baseline,
                                             std::uint64_t captured_through, bool lossless);

private:
    bool retain(CopiedNativeBytes& copy);
    bool retain(std::span<const std::uint8_t>& bytes);
    bool retain(std::span<const std::uint64_t>& lists);

    std::unique_ptr<std::uint8_t[]> bytes_;
    std::vector<std::uint64_t> executed_lists_;
    std::vector<ClimateD3D12Event> events_;
    std::size_t snapshot_bytes_ = 0;
    std::size_t arena_bytes_ = 0;
    std::uint64_t last_ordinal_ = 0;
    bool closed_ = false;
};

struct ClimateWorkerFrame {
    std::uint64_t thread;
    // Assigned to this invocation, including when a stack address is reused.
    std::uint64_t invocation;

    bool operator==(const ClimateWorkerFrame&) const = default;
};

struct NativeClimateLoadRequest {
    std::uint64_t image_base;
    ClimateWorkerFrame frame;
    std::uint32_t return_rva;
    // RDX and R9 at entry to the ordinary texture worker.
    std::uint64_t descriptor_argument, owner_argument;
};

struct NativeClimateInitialData {
    ClimateWorkerFrame frame;
    std::uint32_t return_rva, factory_return_rva;
    // RCX and R8 at the initial-data callee entry.
    std::uint64_t receiver_argument, source_argument;
    std::uint64_t generation, upload_id;
};

struct NativeClimateContextAcquired {
    ClimateWorkerFrame frame;
    std::uint32_t return_rva;
    // RAX and RSP at the owned-context return.
    std::uint64_t command_context, stack_pointer;
};

struct NativeClimateStagingReserve {
    ClimateWorkerFrame frame;
    std::uint32_t instruction_rva, caller_return_rva;
    // RBP, RBX, EDI and R12D at the reservation output store.
    std::uint64_t stack_frame, buffer_owner;
    std::uint32_t first_byte, byte_count;
};

struct NativeClimateStagingAdvance {
    ClimateWorkerFrame frame;
    std::uint32_t instruction_rva;
    // RCX, RBX and EAX at the cursor store.
    std::uint64_t cursor_owner, buffer_owner;
    std::uint32_t next_byte;
};

struct NativeClimateStagingAllocationReturn {
    ClimateWorkerFrame frame;
    std::uint32_t return_rva;
    std::uint8_t result;
    // R15 and RSP at the allocator return.
    std::uint64_t command_context, stack_pointer;
};

struct NativeClimateStagingCopyReturn {
    ClimateWorkerFrame frame;
    std::uint32_t return_rva;
    // R15, R14 and RSP after the void staging data copy.
    std::uint64_t command_context, graphics_texture, stack_pointer;
};

struct NativeClimateStagingMapReturn {
    ClimateWorkerFrame frame;
    std::uint32_t return_rva;
    // RAX, RBX and RSI at the validator's Map return.
    std::uint64_t mapped_base, descriptor, slot;
};

struct NativeClimateStagingValidationReturn {
    ClimateWorkerFrame frame;
    std::uint32_t return_rva;
    std::uint8_t result;
    // RDI and RSP at the validator return.
    std::uint64_t command_context, stack_pointer;
};

struct NativeClimateCopyCall {
    ClimateWorkerFrame frame;
    std::uint32_t instruction_rva;
    // RBX, RSP, R10, RCX, RDX, R8D and R9D before the COM call.
    std::uint64_t command_context, stack_pointer, target, list_receiver, destination;
    std::uint32_t destination_x, destination_y;
    // Assigned by the producer for this command-list recording.
    std::uint64_t recording_generation;
};

struct NativeClimateCopyReturn {
    ClimateWorkerFrame frame;
    std::uint32_t return_rva;
    // RBX and RSP at the first instruction after the void COM call.
    std::uint64_t command_context, stack_pointer;
};

struct NativeClimateRecordReturn {
    ClimateWorkerFrame frame;
    std::uint32_t return_rva;
    std::uint8_t result;
    // R15 and RSP at the recording wrapper return.
    std::uint64_t command_context, stack_pointer;
};

struct NativeClimateTimelineMergeCall {
    ClimateWorkerFrame frame;
    std::uint32_t instruction_rva;
    // R15, RSP, RCX and RDX before the retaining helper.
    std::uint64_t command_context, stack_pointer, graphics_texture, timeline_argument;
    std::uint64_t timeline_generation;
};

struct NativeClimateTimelineIndex {
    ClimateWorkerFrame frame;
    std::uint32_t instruction_rva;
    // R15, RSP, RBX and AX at the index store and just after it.
    std::uint64_t command_context, stack_pointer, graphics_texture;
    std::uint16_t index;
};

struct NativeClimateCloseCall {
    ClimateWorkerFrame frame;
    std::uint32_t instruction_rva;
    // RBX, RSP, RCX and RDX at the COM call.
    std::uint64_t command_context, stack_pointer, receiver, table;
};

struct NativeClimateExecuteCall {
    ClimateWorkerFrame frame;
    std::uint32_t instruction_rva;
    // RDI, RSP, R13, RCX, R9, R8 and EDX at the COM call.
    std::uint64_t command_context, stack_pointer, queue, receiver, target, lists;
    std::uint32_t count;
    std::uint64_t recording_generation;
};

struct NativeClimateSignalCall {
    ClimateWorkerFrame frame;
    std::uint32_t instruction_rva;
    // RSP, RDI, RSI, RCX, RDX, R9 and R8 at the COM call.
    std::uint64_t stack_pointer, queue, timeline, receiver, fence, target, value;
};

struct NativeClimateSubmissionReturn {
    ClimateWorkerFrame frame;
    std::uint32_t return_rva;
    // RSP and the saved context or queue register at the post-call site.
    // EAX is the HRESULT for Close and Signal. Execute returns void.
    std::uint64_t stack_pointer, owner;
    std::int32_t result;
};

struct NativeClimateFenceCall {
    // This polling invocation can run on a different thread from the upload.
    ClimateWorkerFrame frame;
    std::uint32_t instruction_rva;
    // RSP, RBX, RCX and RAX before the GetCompletedValue COM call.
    std::uint64_t stack_pointer, timeline, receiver, table;
    std::uint64_t timeline_generation;
};

struct NativeClimateFenceResult {
    ClimateWorkerFrame frame;
    std::uint32_t return_rva;
    // RSP, RAX and the timeline register (RBX in the COM wrapper, RDI in its caller).
    std::uint64_t stack_pointer, value, timeline;
};

struct NativeClimateWorkerReturn {
    ClimateWorkerFrame frame;
    std::uint32_t return_rva;
    std::uint8_t result;
};

struct NativeClimateNameStore {
    std::uint32_t next_rva;
    // RDI, RSI and RCX immediately after retaining the name's owner.
    std::uint64_t reference, owner_slot, owner_argument;
};

// Selects one ordinary named worker before copying the generic upload. The
// producer serializes access and reports overlapping worker entries, including
// nested entries, while this candidate is active.
class ClimateD3D12RequestCapture {
public:
    bool begin(const ClimateCaptured<NativeClimateLoadRequest>& request, NativeRangeReader read,
               void* context) noexcept;
    bool observe_upload(const ClimateCaptured<NativeClimateInitialData>& observation,
                        NativeRangeReader read, void* context);
    bool observe_context_acquired(const ClimateCaptured<NativeClimateContextAcquired>& observation,
                                  NativeRangeReader read, void* context);
    bool observe_staging_reserve(const ClimateCaptured<NativeClimateStagingReserve>& observation,
                                 NativeRangeReader read, void* context);
    bool observe_staging_advance(const ClimateCaptured<NativeClimateStagingAdvance>& observation,
                                 NativeRangeReader read, void* context);
    bool observe_staging_allocation(const ClimateCaptured<NativeClimateStagingAllocationReturn>& observation,
                                    NativeRangeReader read, void* context);
    bool observe_staging_copy(const ClimateCaptured<NativeClimateStagingCopyReturn>& observation);
    bool observe_staging_map(const ClimateCaptured<NativeClimateStagingMapReturn>& observation);
    bool observe_staging_validation(const ClimateCaptured<NativeClimateStagingValidationReturn>& observation,
                                    NativeRangeReader read, void* context);
    bool observe_copy_call(const ClimateCaptured<NativeClimateCopyCall>& observation,
                           NativeRangeReader read, void* context);
    bool observe_copy_return(const ClimateCaptured<NativeClimateCopyReturn>& observation);
    bool observe_record_return(const ClimateCaptured<NativeClimateRecordReturn>& observation);
    bool observe_timeline_merge(const ClimateCaptured<NativeClimateTimelineMergeCall>& observation,
                                NativeRangeReader read, void* context);
    bool observe_timeline_index(const ClimateCaptured<NativeClimateTimelineIndex>& observation);
    bool observe_timeline_store(const ClimateCaptured<NativeClimateTimelineIndex>& observation,
                                NativeRangeReader read, void* context);
    bool observe_close_call(const ClimateCaptured<NativeClimateCloseCall>& observation,
                            NativeRangeReader read, void* context);
    bool observe_execute_call(const ClimateCaptured<NativeClimateExecuteCall>& observation,
                              NativeRangeReader read, void* context);
    bool observe_signal_call(const ClimateCaptured<NativeClimateSignalCall>& observation,
                             NativeRangeReader read, void* context);
    bool observe_submission_return(const ClimateCaptured<NativeClimateSubmissionReturn>& observation);
    bool observe_worker_return(const ClimateCaptured<NativeClimateWorkerReturn>& observation,
                               NativeRangeReader read, void* context);
    bool observe_name(const ClimateCaptured<NativeClimateNameStore>& observation,
                      NativeRangeReader read, void* context);
    bool observe_fence_call(const ClimateCaptured<NativeClimateFenceCall>& observation,
                            NativeRangeReader read, void* context);
    bool observe_fence_result(const ClimateCaptured<NativeClimateFenceResult>& observation);
    bool observe_fence_snapshot(const ClimateCaptured<NativeClimateFenceResult>& observation,
                                NativeRangeReader read, void* context);
    bool append(ClimateD3D12Event event);

    bool has_observed_completion() const noexcept;

    // lossless covers the request boundary through captured_through.
    std::optional<OriginalClimateMap> finish(std::span<const std::uint8_t> baseline,
                                             std::uint64_t captured_through, bool lossless);

private:
    friend class ClimateObservationProducer;

    enum class Phase { idle, requested, capturing, returned, named, closed };
    enum class StagingPhase { pending, reserved, advanced, allocated, copied, mapped, validated, calling, recorded };
    enum class TimelinePhase { waiting, recording_returned, merging, index_returned, stored };
    enum class SubmissionPhase { awaiting_close, closing, closed, executing, executed, signalling, signalled };

    enum class FencePhase { waiting, calling, returned, complete };

    bool refuse() noexcept;
    bool expects_staging(StagingPhase phase, ClimateWorkerFrame frame, std::uint64_t ordinal) const noexcept;
    bool expects_timeline(TimelinePhase phase, ClimateWorkerFrame frame, std::uint64_t ordinal) const noexcept;
    bool expects_submission(SubmissionPhase phase, ClimateWorkerFrame frame, std::uint64_t ordinal) const noexcept;

    struct TimelineSnapshot {
        std::array<std::uint8_t, 0x7f8> context{};
        std::array<std::uint8_t, 0xac> texture{};
        std::array<std::uint8_t, 0x10> timeline{}, entry{};
        std::array<std::uint8_t, 0x4e> owner{};
        std::uint64_t entry_address = 0;
        std::uint16_t slot = 0;
    };

    bool copy_timeline_entry(NativeRangeReader read, void* context, TimelineSnapshot& snapshot) const noexcept;

    ClimateD3D12Capture capture_;
    Phase phase_ = Phase::idle;
    ClimateWorkerFrame frame_{};
    std::uint64_t requested_at_ = 0;
    std::uint64_t image_base_ = 0;
    ClimateTextureLifetime texture_{};

    StagingPhase staging_phase_ = StagingPhase::pending;
    ClimateStagingReserve reserve_{};
    std::array<std::uint8_t, 0x28> staging_layout_{};
    std::uint64_t upload_id_ = 0;
    std::uint64_t upload_stack_ = 0;
    std::uint64_t copy_stack_pointer_ = 0;
    std::uint64_t staging_buffer_ = 0;
    std::uint64_t staging_context_ = 0;
    std::uint64_t staging_pool_ = 0;
    std::uint64_t staging_descriptor_ = 0;
    std::uint64_t staging_pointer_ = 0;
    std::uint64_t staging_slot_ = 0;
    std::uint64_t staging_mapped_base_ = 0;
    std::uint32_t staging_slot_index_ = 0;

    TimelinePhase timeline_phase_ = TimelinePhase::waiting;
    std::uint64_t timeline_generation_ = 0, timeline_entry_ = 0, retained_value_ = 0;
    std::uint16_t timeline_slot_ = 0;
    std::array<std::uint8_t, 0x10> previous_timeline_entry_{};

    SubmissionPhase submission_phase_ = SubmissionPhase::awaiting_close;
    std::uint64_t list_holder_ = 0, base_list_ = 0, graphics_list_ = 0, recording_generation_ = 0;
    std::uint64_t queue_ = 0, native_queue_ = 0, timeline_ = 0, timeline_value_ = 0, native_fence_ = 0;
    std::uint64_t submission_stack_ = 0;
    std::uint64_t destination_resource_ = 0;

    FencePhase fence_phase_ = FencePhase::waiting;
    ClimateWorkerFrame fence_frame_{};
    std::uint64_t fence_stack_ = 0, fence_value_ = 0, completed_at_ = 0;
};

struct NativeClimateRegisters {
    std::uint64_t thread = 0, worker_stack = 0;
    std::uint32_t rva = 0;
    std::uint64_t rax = 0, rbx = 0, rcx = 0, rdx = 0, rsi = 0, rdi = 0, rbp = 0, rsp = 0;
    std::uint64_t r8 = 0, r9 = 0, r10 = 0, r12 = 0, r13 = 0, r14 = 0, r15 = 0;
};

// A bounded startup stream of copied native queue and fence birth callbacks.
class ClimateQueueBirthCapture {
public:
    explicit ClimateQueueBirthCapture(std::uint64_t image_base) noexcept : image_base_(image_base) {}

    bool observe(const ClimateCaptured<NativeClimateRegisters>& observation, NativeRangeReader read, void* context);
    bool unrelated(std::uint64_t ordinal) noexcept;
    void mark_lost() noexcept { failed_ = true; }

private:
    friend class ClimateObservationProducer;

    bool accept_ordinal(std::uint64_t ordinal) noexcept;
    bool route(const NativeClimateRegisters& registers, NativeRangeReader read, void* context);
    std::span<const std::uint64_t> seal(NativeRangeReader read, void* context);

    struct Queue {
        std::uint64_t engine = 0, backend = 0, native = 0, thread = 0, stack = 0;
        bool bound = false;
    };
    struct Fence {
        std::uint64_t timeline = 0, engine = 0, backend = 0, native = 0, thread = 0, stack = 0;
        bool assigned = false;
    };
    std::array<Queue, 16> queues_{};
    std::array<Fence, 32> fences_{};
    std::array<std::uint64_t, 16> inventory_{};
    std::uint64_t image_base_ = 0, first_ordinal_ = 0, last_ordinal_ = 0;
    bool failed_ = false, closed_ = false;
};

struct ClimateObservationCoverage {
    std::uint64_t first_ordinal = 0, through_ordinal = 0;
    bool callbacks_complete = false;
    bool queue_inventory_complete = false;
    // Includes any work queued before observations began.
    bool primary_fence_writers_exclusive = false;
};

// One candidate on a serialized observation stream. The source associates
// nested callbacks with the ordinary worker's entry RSP and reports
// invalidations and losses. Ordinals are unique for the producer stream.
class ClimateObservationProducer {
public:
    explicit ClimateObservationProducer(std::uint64_t image_base) noexcept : image_base_(image_base) {}

    // Transfer the observed identities at a serialized boundary. The next event
    // must immediately follow startup_through and coverage spans both phases.
    bool begin_with_queue_births(ClimateQueueBirthCapture& startup, std::uint64_t startup_through,
                                 NativeRangeReader read, void* context);
    bool set_queue_inventory(std::span<const std::uint64_t> engine_queues, NativeRangeReader read, void* context);
    bool observe(const ClimateCaptured<NativeClimateRegisters>& observation, NativeRangeReader read, void* context);
    bool unrelated(std::uint64_t ordinal);
    bool invalidate(const ClimateCaptureInvalidation& event);
    void mark_lost() noexcept { failed_ = true; }

    // The source accounts for alternate writers and inventory completeness.
    // The producer derives drain evidence before selecting the worker.
    std::optional<OriginalClimateMap> finish(std::span<const std::uint8_t> baseline,
                                             const ClimateObservationCoverage& coverage);

private:
    bool accept_ordinal(std::uint64_t ordinal) noexcept;
    bool append_unrelated();
    bool route(const NativeClimateRegisters& registers, NativeRangeReader read, void* context);

    bool queues_drained(NativeRangeReader read, void* context) const;
    bool observe_prior_queue_work(const NativeClimateRegisters& registers, NativeRangeReader read, void* context);

    bool observe_resource_allocation(const NativeClimateRegisters& registers, NativeRangeReader read, void* context);
    bool observe_competing_copy(const NativeClimateRegisters& registers, NativeRangeReader read, void* context);
    bool check_submitted_writes(const NativeClimateRegisters& registers, bool belongs,
                                NativeRangeReader read, void* context);
    bool finish_list_reset(const NativeClimateRegisters& registers, NativeRangeReader read, void* context);

    bool knows_recording(std::uint64_t holder, std::uint64_t base, std::uint64_t receiver) const noexcept;

    struct RecordingList {
        std::uint64_t holder = 0, base = 0, receiver = 0;
        std::uint64_t reset_thread = 0, reset_stack = 0, reset_context = 0;
        bool established = false;
    };
    struct RecordedWrite {
        std::uint64_t base_list = 0, resource = 0;
    };
    std::array<RecordingList, 64> recordings_{};
    std::array<RecordedWrite, 64> writes_{};
    std::array<std::uint64_t, 64> early_submitted_resources_{};

    struct ResourceAllocation {
        std::uint64_t stack = 0, graphics = 0, resource = 0;
    } resource_allocation_{};

    enum class QueueOperation { idle, execute, signal, poll };
    struct ObservedQueue {
        std::uint64_t engine = 0, native = 0, timeline = 0, fence = 0;
        std::uint64_t shared_owner = 0;
        std::uint64_t thread = 0, stack = 0, argument = 0;
        std::uint64_t last_execute = 0, last_signal = 0;
        std::uint64_t signalled_value = 0, completed_value = 0;
        QueueOperation operation = QueueOperation::idle;
        bool sampled = false;
    };
    bool valid_queue_signal(const ObservedQueue& queue, const NativeClimateRegisters& registers,
                            NativeRangeReader read, void* context) const;

    std::array<ObservedQueue, 16> queues_{};
    std::size_t queue_count_ = 0;

    ClimateD3D12RequestCapture capture_;
    std::uint64_t image_base_;
    std::uint64_t first_ordinal_ = 0, last_ordinal_ = 0;
    ClimateWorkerFrame worker_{}, poll_{};
    std::uint64_t worker_stack_ = 0, owner_ = 0;
    std::uint64_t recording_generation_ = 0, timeline_generation_ = 0;
    std::uint64_t timeline_ = 0, fence_ = 0;
    bool capturing_ = false, returned_ = false, named_ = false;
    bool failed_ = false, closed_ = false;
};

// Generate both representations from the same admitted baseline. The caller
// supplies the original graphics copy for this texture lifetime.
std::optional<ClimateTransfer> prepare_climate_shift(
    std::span<const std::uint8_t> baseline, const ClimateUploadObservation& original_upload,
    ClimateTexelRect area, float shift_c);

// The baseline must come from the admitted local archive. The observation
// is an immutable copy of a completed named upload, including row padding.
std::optional<ClimateTransfer> prepare_climate_transfer(
    std::span<const std::uint8_t> baseline,
    std::span<const std::uint8_t> winter,
    const ClimateUploadObservation& upload);

}  // namespace pywel
