#pragma once

#include "almanac_window_input.hpp"
#include "d3d12_almanac_geometry.hpp"

#include <atomic>
#include <mutex>

namespace pywel::menu {

// Renderer calls serialize on a private mutex. The event source must still
// keep game objects valid through accept_creation and prepare, and finish
// retirement before the native resize call. Input has separate synchronization.
// Destruction requires all callbacks retired and all GPU resources released.
class NativeAlmanac {
public:
    explicit NativeAlmanac(std::uint64_t window, AlmanacNativeInterface unwrap = nullptr) noexcept;
    ~NativeAlmanac();
    NativeAlmanac(const NativeAlmanac&) = delete;
    NativeAlmanac& operator=(const NativeAlmanac&) = delete;

    AlmanacWindowInput& input() noexcept;
#ifdef PYWEL_ALMANAC_DIRECT2D
    void set_color_space(std::uint32_t space) noexcept;
#endif
    bool accept_creation(const NativeAlmanacFrameCreation& creation, std::uint32_t buffer_count) noexcept;
    bool prepare(void* profile_module, const AlmanacGeometryBytecode& bytecode) noexcept;
    // Run maintenance outside Present between completed CPU frame callbacks.
    bool maintain() noexcept;
    AlmanacFrameResult draw(const NativeAlmanacPresent& present, std::uint32_t buffer_index) noexcept;

    bool begin_resize(const NativeAlmanacResizeBegin& resize) noexcept;
    // Bounded outside-Present maintenance. On false, keep the native call held.
    bool wait_for_resize(std::uint32_t milliseconds) noexcept;
    bool observe_resize_call(const NativeAlmanacResizeDispatch& resize) noexcept;
    bool accept_resize(const NativeAlmanacResizeEnd& resize, std::uint32_t buffer_count) noexcept;
    bool begin_teardown(const NativeAlmanacTeardown& teardown) noexcept;
    // Poll outside Present and finish before resizing or destroying the owner.
    bool try_release_retired() noexcept;

private:
    struct Renderer;
    static AlmanacRecordResult record(void* context, const AlmanacD3D12Target& target) noexcept;

    std::mutex render_mutex_;
    AlmanacD3D12Backend backend_;
    NativeAlmanacFrameResources frames_;
    AlmanacWindowInput input_;
    std::unique_ptr<Renderer> renderer_;
    enum class Retirement { none, resize, teardown };
    Retirement retirement_ = Retirement::none;
    bool drawing_ = false;
#ifdef PYWEL_ALMANAC_DIRECT2D
    std::atomic<std::uint32_t> color_space_{UINT32_MAX};
#endif
};

}  // namespace pywel::menu
