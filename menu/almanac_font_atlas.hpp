#pragma once

#include "d3d12_almanac_backend.hpp"

#include <array>
#include <vector>

struct ImTextureData;

namespace pywel::menu {

// One private ImGui font atlas and one qualified direct queue. The owner
// serializes frame observation with maintenance and keeps the queue alive.
// Finish shutdown before destroying the bridge or replacing that queue.
class AlmanacFontAtlas {
public:
    explicit AlmanacFontAtlas(ID3D12CommandQueue& queue) noexcept;

    // Observe only during frame construction. Never submit or poll GPU work here.
    bool observe(std::span<ImTextureData* const> textures) noexcept;
    std::optional<AlmanacFontBinding> binding(std::uint64_t texture_id) const noexcept;

    // Call outside Present, after any preceding frame was submitted or discarded.
    bool maintain() noexcept;
    bool try_shutdown() noexcept;

private:
    enum class State { empty, captured, uploading, ready, published, discard, retire };

    struct Generation {
        AlmanacD3D12FontUpload upload;
        std::vector<std::byte> pixels;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        int atlas_id = 0;
        State state = State::empty;

        void clear() noexcept;
        void abandon() noexcept;
    };

    bool observe_texture(ImTextureData& texture) noexcept;
    void drop_atlas(int atlas_id) noexcept;

    ID3D12CommandQueue& queue_;
    std::array<Generation, 3> generations_{};
    bool stopping_ = false;
};

}  // namespace pywel::menu
