#pragma once

#include <atomic>
#include <cstdint>
#include <utility>

namespace pywel {

// Every potential caller must hold a path permit until all of its site
// instructions, gateway replay and native tail calls have finished. A
// refused path defers entry. This gate does not stop uncooperative callers.
class CooperativeFieldExecution {
    static constexpr std::uint64_t exclusive_bit = std::uint64_t{1} << 63;

    template<std::uint64_t units>
    class Permit {
    public:
        Permit(const Permit&) = delete;
        Permit& operator=(const Permit&) = delete;
        Permit(Permit&& other) noexcept : state_(std::exchange(other.state_, nullptr)) {}
        ~Permit()
        {
            if (state_) {
                state_->fetch_sub(units, std::memory_order_release);
            }
        }

        explicit operator bool() const noexcept { return state_ != nullptr; }

    private:
        friend class CooperativeFieldExecution;
        explicit Permit(std::atomic<std::uint64_t>* state) noexcept : state_(state) {}
        std::atomic<std::uint64_t>* state_;
    };

public:
    using Path = Permit<1>;
    using Exclusion = Permit<exclusive_bit>;

    [[nodiscard]] Path try_enter() noexcept
    {
        auto active = state_.load(std::memory_order_relaxed);
        while (active < exclusive_bit - 1) {
            if (state_.compare_exchange_weak(active, active + 1, std::memory_order_acq_rel,
                                             std::memory_order_relaxed)) {
                return Path(&state_);
            }
        }
        return Path(nullptr);
    }

    // The site backend retains this permit until its bytes and instruction
    // visibility have been verified, including through a failed finish().
    [[nodiscard]] Exclusion try_exclude() noexcept
    {
        std::uint64_t idle = 0;
        if (state_.compare_exchange_strong(idle, exclusive_bit, std::memory_order_acq_rel,
                                           std::memory_order_relaxed)) {
            return Exclusion(&state_);
        }
        return Exclusion(nullptr);
    }

private:
    std::atomic<std::uint64_t> state_{0};
};

}  // namespace pywel
