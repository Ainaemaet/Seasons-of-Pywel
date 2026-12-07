#pragma once

#include "nas_water_assets.hpp"
#include "native_bytes.hpp"
#include "native_water_pami_reference.hpp"

#include <array>
#include <optional>

namespace pywel {

inline constexpr std::uint32_t nas_water_queue_rva = 0x3e424b0;
inline constexpr std::uint32_t nas_water_queue_return = 0x40ccd00;
inline constexpr std::uint32_t nas_water_drain_rva = 0x3cd9850;
inline constexpr std::uint32_t nas_water_drain_return = 0x3ce9782;

struct NativeNasWaterLayout {
    std::uint32_t owner_global;
    std::uint32_t context_global;
    std::uint32_t fallback_global;
    std::uint32_t owner_table;
    std::uint32_t world_table;
    std::uint32_t interface_table;
    std::uint32_t main_thread_global;
    std::uint32_t tls_initialized;
    std::uint32_t tls_context;
    std::uint32_t queue;
    std::uint32_t queue_return;
    std::uint32_t drain;
    std::uint32_t drain_return;
};

inline constexpr NativeNasWaterLayout nas_water_retained_layout{
    0x70ddac8, 0x70dc2f0, 0x71ac260, 0x60e16a0, 0x60df460, 0x60df198,
    0x6ea5c78, 0xfa3d0, 0xfa3e0,
    nas_water_queue_rva, nas_water_queue_return, nas_water_drain_rva, nas_water_drain_return,
};

// Qualified from the pinned 26776744 executable's ownership, TLS and drain
// instructions. Selection requires the caller's exact executable admission.
// This read-only layout does not enable the native mutation adapter.
inline constexpr NativeNasWaterLayout nas_water_26776744_layout{
    0x7167cf8, 0x7166528, 0x7237410, 0x6162f98, 0x6160c90, 0x6160ca8,
    0x6f2fb54, 0xfa400, 0xfa410,
    0x3ec4260, 0x4151920, 0x3d5aee0, 0x3d6aef2,
};

// Stock Steam 2.06 World and queue layout. This profile supports the
// detached lineage checks until the resident mutation callbacks are ported.
inline constexpr NativeNasWaterLayout nas_water_27031466_layout{
    0x730bd60, 0x730a480, 0x73dca10, 0x62f0358, 0x62ee120, 0x62ede10,
    0x70d3f64, 0xfa4b0, 0xfa4c0,
    0x4027270, 0x42bff90, 0x3ebba30, 0x3ecbaae,
};

struct NativeNasWaterLineage {
    std::uint64_t physics_owner;
    std::uint64_t physics_queue;
    std::uint64_t world;

    bool operator==(const NativeNasWaterLineage&) const = default;
};

struct NativeNasWaterOwner {
    std::uint64_t manager;
    std::uint32_t thread;
    NativeNasWaterLineage lineage;

    bool operator==(const NativeNasWaterOwner&) const = default;
};

std::optional<NativeNasWaterLineage> inspect_nas_water_lineage(
    std::uint64_t image, std::uint32_t thread, std::uint64_t tls,
    NativeRangeReader read, void* context,
    const NativeNasWaterLayout& layout = nas_water_retained_layout) noexcept;

std::optional<NativeNasWaterLineage> inspect_nas_water_observer_lineage(
    std::uint64_t image, std::uint64_t tls, NativeRangeReader read, void* context,
    const NativeNasWaterLayout& layout = nas_water_retained_layout) noexcept;

std::optional<NativeNasWaterLineage> inspect_nas_water_default_lineage(
    std::uint64_t image, NativeRangeReader read, void* context,
    const NativeNasWaterLayout& layout = nas_water_retained_layout) noexcept;

bool matches_nas_water_queue_image(
    std::uint64_t image, NativeRangeReader read, void* context,
    const NativeNasWaterLayout& layout = nas_water_retained_layout) noexcept;

// Serialized by the qualified native main thread. The host rechecks the
// live lineage inside Api::admit during every synchronous owned operation.
class NativeNasWaterDonors {
public:
    std::optional<water_pami::Phase> observe_queue(const NativeNasWaterOwner& owner) noexcept;
    bool abandon_unentered_queue(const NativeNasWaterOwner& owner) noexcept;
    bool enter_queue(const NativeNasWaterOwner& before, const NativeNasWaterOwner& after) noexcept;
    bool enter_guarded(const NativeNasWaterOwner& owner, const water_pami::Phase& phase) noexcept;
    void prepare(const water_pami::Api& api, const water_pami::Family& liquid, const water_pami::Family& ice);
    const water_pami::Owner* surface_donor(const water_pami::Phase& phase, int mode) const noexcept;
    bool enter_drain(std::uint32_t thread, const NativeNasWaterLineage& lineage) noexcept;
    const NativeNasWaterOwner* draining_owner() const noexcept;
    water_pami::Phase draining_phase() const noexcept;
    void close() noexcept;
    bool release();
    void leave() noexcept;
    void drain_forwarded() noexcept;

    bool admits(water_pami::Action action, const water_pami::Phase& phase,
                const NativeNasWaterOwner& current) const noexcept;

private:
    enum class Interval { none, queue, guarded, drain };
    Interval interval_ = Interval::none;
    std::optional<NativeNasWaterOwner> owner_;
    water_pami::Phase phase_{};
    std::array<water_pami::Owner, std::tuple_size_v<NasWaterResourceFamilies>> donors_;
    bool closed_ = false;
    bool released_ = false;
    bool forwarded_ = false;
    bool entered_ = false;
};

}  // namespace pywel
