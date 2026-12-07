#pragma once

#include "field_relay.hpp"

namespace pywel {

struct FieldRedirectBackend {
    void* context;
    // Exclude execution and other writers from all planned site spans.
    bool (*acquire)(void*) noexcept;
    // Synchronize any writes and release exclusion. False keeps it held
    // and permits another attempt to read, write, or finish.
    bool (*finish)(void*) noexcept;
    NativeRangeReader read;
    // False may leave a partial write. Only bytes in the supplied span
    // may change, and only to their corresponding supplied values.
    bool (*write)(void*, std::uint64_t, std::span<const std::uint8_t>) noexcept;
};

enum class FieldRedirectState { idle, redirected, barrier_held };

// The detached transaction owns site bytes only. The caller supplies a
// matching, retained gateway registration and proves old relay paths are
// drained separately. Serialize calls and retain the backend until idle.
class FieldRedirectTransaction {
public:
    FieldRedirectTransaction(std::span<const FieldRelayCode> plan, FieldRedirectBackend backend) noexcept;
    FieldRedirectTransaction(const FieldRedirectTransaction&) = delete;
    FieldRedirectTransaction& operator=(const FieldRedirectTransaction&) = delete;

    // Optional preparation runs under site exclusion after the original
    // bytes match and before the first redirect write. The caller owns any
    // resources the preparation acquires, including on failure.
    bool install(bool (*prepare)(void*) noexcept = nullptr, void* context = nullptr) noexcept;
    bool restore() noexcept;
    FieldRedirectState state() const noexcept;

private:
    bool valid_plan() const noexcept;
    bool acquire() noexcept;
    bool finish() noexcept;
    bool matches(const FieldRelayCode& relay, const std::array<std::uint8_t, 9>& bytes) const noexcept;
    bool restore_held() noexcept;

    std::array<FieldRelayCode, water_transport_relay_count> storage_{};
    const std::span<const FieldRelayCode> plan_;
    const FieldRedirectBackend backend_;
    std::size_t pending_sites_ = 0;
    bool held_ = false;
    bool owns_held_spans_ = false;
};

}  // namespace pywel
