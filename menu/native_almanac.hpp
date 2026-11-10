#pragma once

#include "almanac_window_input.hpp"
#include "d3d12_almanac_geometry.hpp"

namespace pywel::menu {

// The event source must serialize these calls and keep the game objects valid
// through accept_creation and prepare. Input has its own synchronization.
// The caller controls menu visibility.
class NativeAlmanac {
public:
    explicit NativeAlmanac(std::uint64_t window) noexcept;
    ~NativeAlmanac();
    NativeAlmanac(const NativeAlmanac&) = delete;
    NativeAlmanac& operator=(const NativeAlmanac&) = delete;

    AlmanacWindowInput& input() noexcept;
    bool accept_creation(const NativeAlmanacFrameCreation& creation, std::uint32_t buffer_count) noexcept;
    bool prepare(void* profile_module, const AlmanacGeometryBytecode& bytecode) noexcept;
    // Run maintenance outside Present between completed CPU frame callbacks.
    bool maintain() noexcept;
    AlmanacFrameResult draw(const NativeAlmanacPresent& present, std::uint32_t buffer_index) noexcept;

    bool begin_resize(const NativeAlmanacResizeBegin& resize) noexcept;
    bool observe_resize_call(const NativeAlmanacResizeDispatch& resize) noexcept;
    bool accept_resize(const NativeAlmanacResizeEnd& resize, std::uint32_t buffer_count) noexcept;
    bool begin_teardown(const NativeAlmanacTeardown& teardown) noexcept;
    // Poll outside Present and finish before resizing or destroying the owner.
    bool try_release_retired() noexcept;

private:
    struct Renderer;
    static AlmanacRecordResult record(void* context, const AlmanacD3D12Target& target) noexcept;

    AlmanacD3D12Backend backend_;
    NativeAlmanacFrameResources frames_;
    AlmanacWindowInput input_;
    std::unique_ptr<Renderer> renderer_;
    enum class Retirement { none, resize, teardown };
    Retirement retirement_ = Retirement::none;
    bool drawing_ = false;
};

}  // namespace pywel::menu
