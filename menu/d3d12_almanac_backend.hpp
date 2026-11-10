#pragma once

#include "native_frame_resources.hpp"

#include <memory>

struct ID3D12GraphicsCommandList;

namespace pywel::menu {

struct AlmanacD3D12Target {
    ID3D12GraphicsCommandList* commands;
    std::uint32_t buffer_index;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t dxgi_format;
};

using AlmanacD3D12Draw = AlmanacRecordResult (*)(void*, const AlmanacD3D12Target&) noexcept;

// Uses the queue and swap chain supplied by the qualified frame owner.
// The caller must finish retirement before destroying a prepared backend.
class AlmanacD3D12Backend final : public AlmanacFrameBackend {
public:
    AlmanacD3D12Backend(AlmanacD3D12Draw draw, void* context) noexcept;
    ~AlmanacD3D12Backend() override;

    bool prepare(std::uint64_t queue, std::uint64_t chain, std::uint32_t buffer_count) noexcept override;
    AlmanacFrameCompletion completion() noexcept override;
    AlmanacRecordResult record(std::uint32_t buffer_index) noexcept override;
    void execute(std::uint32_t buffer_index) noexcept override;
    bool signal(std::uint64_t value) noexcept override;
    void release() noexcept override;

private:
    struct Resources;

    AlmanacD3D12Draw draw_;
    void* context_;
    std::unique_ptr<Resources> resources_;
};

}  // namespace pywel::menu
