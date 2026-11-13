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
    NativeRangeReader read, void* context) noexcept;

std::optional<NativeNasWaterLineage> inspect_nas_water_observer_lineage(
    std::uint64_t image, std::uint64_t tls, NativeRangeReader read, void* context) noexcept;

std::optional<NativeNasWaterLineage> inspect_nas_water_default_lineage(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

bool matches_nas_water_queue_image(std::uint64_t image, NativeRangeReader read, void* context) noexcept;

// Serialized by the qualified native main thread. The host rechecks the
// live lineage inside Api::admit during every synchronous owned operation.
class NativeNasWaterDonors {
public:
    std::optional<water_pami::Phase> observe_queue(const NativeNasWaterOwner& owner) noexcept;
    bool enter_queue(const NativeNasWaterOwner& before, const NativeNasWaterOwner& after) noexcept;
    bool enter_guarded(const NativeNasWaterOwner& owner, const water_pami::Phase& phase) noexcept;
    void prepare(const water_pami::Api& api, const water_pami::Family& liquid, const water_pami::Family& ice);
    const water_pami::Owner* firm_donor(const water_pami::Phase& phase, int mode) const noexcept;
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
};

}  // namespace pywel
