#pragma once

#include "native_frame_resources.hpp"

#include <memory>
#include <span>

struct ID3D12CommandQueue;
struct ID3D12DescriptorHeap;
struct ID3D12Device;
struct ID3D12GraphicsCommandList;
struct ID3D12Resource;

namespace pywel::menu {

struct AlmanacD3D12Target {
    ID3D12GraphicsCommandList* commands;
    std::uint32_t buffer_index;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t dxgi_format;
};

struct AlmanacD3D12Context {
    ID3D12CommandQueue* queue;
    ID3D12Device* device;
    std::uint32_t dxgi_format;
    std::uint32_t buffer_count;
};

// Streamline returns an owned native COM reference on success.
using AlmanacNativeInterface = std::int32_t (*)(void*, void**);

using AlmanacD3D12Draw = AlmanacRecordResult (*)(void*, const AlmanacD3D12Target&) noexcept;

// Uses the queue and swap chain supplied by the qualified frame owner.
// The caller must finish retirement before destroying a prepared backend.
class AlmanacD3D12Backend final : public AlmanacFrameBackend {
public:
    AlmanacD3D12Backend(AlmanacD3D12Draw draw, void* context,
                        AlmanacNativeInterface unwrap = nullptr) noexcept;
    ~AlmanacD3D12Backend() override;

    bool prepare(std::uint64_t queue, std::uint64_t chain, std::uint32_t buffer_count) noexcept override;
    AlmanacFrameCompletion completion() noexcept override;
    AlmanacFrameWait wait_for_completion(std::uint64_t value,
                                         std::uint32_t milliseconds) noexcept override;
    AlmanacRecordResult record(std::uint32_t buffer_index) noexcept override;
    void execute(std::uint32_t buffer_index) noexcept override;
    bool signal(std::uint64_t value) noexcept override;
    void release() noexcept override;
    // Borrowed until this backend releases the prepared frame resources.
    std::optional<AlmanacD3D12Context> prepared_context() const noexcept;

private:
    struct Resources;

    AlmanacD3D12Draw draw_;
    void* context_;
    AlmanacNativeInterface unwrap_;
    std::unique_ptr<Resources> resources_;
};

struct AlmanacFontBinding {
    ID3D12DescriptorHeap* heap;
    std::uint64_t gpu_descriptor;
};

enum class AlmanacFontSubmission { rejected, queued, queued_without_fence };
enum class AlmanacFontStatus { empty, pending, ready, unfenced, device_lost };

// Owns one immutable RGBA8 atlas on the qualified direct queue. Call submit
// and poll from the serialized maintenance path outside Present. Before
// destroying this object, retire all draws that used its binding and release it.
class AlmanacD3D12FontUpload {
public:
    static constexpr std::uint32_t max_dimension = 4096;

    AlmanacD3D12FontUpload() noexcept;
    ~AlmanacD3D12FontUpload();
    AlmanacD3D12FontUpload(const AlmanacD3D12FontUpload&) = delete;
    AlmanacD3D12FontUpload& operator=(const AlmanacD3D12FontUpload&) = delete;

    AlmanacFontSubmission submit(ID3D12CommandQueue* queue, std::uint32_t width,
                                 std::uint32_t height, std::span<const std::byte> rgba) noexcept;
    AlmanacFontStatus poll() noexcept;
    std::optional<AlmanacFontBinding> binding() const noexcept;
    // Call only after every submitted draw using this binding has retired.
    bool try_release() noexcept;
    // After the final referencing draw has been enqueued, poll retirement
    // outside Present. The first call inserts a marker on the same queue.
    bool try_release_after_draws() noexcept;

private:
    struct Resources;
    std::unique_ptr<Resources> resources_;
};

}  // namespace pywel::menu
