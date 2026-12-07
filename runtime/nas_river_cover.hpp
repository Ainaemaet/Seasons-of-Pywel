#pragma once

#include "seasonal_policy.hpp"
#include "native_water_pami_reference.hpp"

#include <atomic>
#include <cstdint>

namespace pywel {

struct NasRiverCoverObservation {
    std::optional<IceCover> cover;
    std::uint64_t revision = 0;

    bool operator==(const NasRiverCoverObservation&) const noexcept = default;
};

// The capture window serializes phase changes and publication. Readers can
// sample the cover and its revision independently of that window's lock.
class NasResidentRiverCover {
public:
    void set_phase(std::optional<water_pami::Phase> phase) noexcept
    {
        if (phase && phase_ && phase_->Same(*phase)) return;
        if (!phase && !phase_) return;
        phase_ = phase;
        // The authored fallback may have been sampled while resident cover was
        // unknown. Changing queues must invalidate that sample as well.
        store(std::nullopt, true);
    }

    void publish(const water_pami::Phase& phase, std::optional<IceCover> cover) noexcept
    {
        if (phase_ && phase_->Same(phase)) store(cover);
    }

    NasRiverCoverObservation observation() const noexcept
    {
        const auto state = state_.load(std::memory_order_acquire);
        const auto encoded = state & cover_mask;
        const auto cover = encoded ? std::optional{static_cast<IceCover>(encoded - 1u)} : std::nullopt;
        return {cover, state >> 3u};
    }

private:
    void store(std::optional<IceCover> cover, bool phase_changed = false) noexcept
    {
        const auto encoded = cover ? 1u + static_cast<unsigned>(*cover) : 0u;
        const auto state = state_.load(std::memory_order_relaxed);
        if (phase_changed || (state & cover_mask) != encoded)
            state_.store(((state & ~cover_mask) + (cover_mask + 1u)) | encoded, std::memory_order_release);
    }

    static constexpr std::uint64_t cover_mask = 7u;
    std::optional<water_pami::Phase> phase_;
    std::atomic<std::uint64_t> state_{0};
};

}  // namespace pywel
