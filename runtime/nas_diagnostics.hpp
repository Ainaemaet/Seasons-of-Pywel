#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <span>

namespace pywel::nas_diagnostics {

enum class Kind : std::uint8_t { field_before = 1, field_after, collision, source, river, curtain, token_status, effect_source, effect_private, terrain_route };
inline constexpr bool is_water_transition(Kind kind, std::uint16_t code) noexcept
{
    if(kind!=Kind::terrain_route)return false;
    switch(code) {
    case 43:case 44:case 45:case 50:case 51:case 53:case 55:case 56:case 57:case 59:case 66:return true;
    default:return false;
    }
}
inline constexpr std::size_t maximum_values = 32;
struct Record {
    std::uint64_t sequence = 0, tick = 0;
    std::uint32_t thread = 0, volatile_mask = 0;
    Kind kind{};
    std::uint16_t code = 0;
    std::uint8_t count = 0;
    std::array<std::uint64_t, maximum_values> values{};
};

inline std::size_t format(const Record& record, std::span<char> output) noexcept
{
    if (record.count > maximum_values || output.empty()) return 0;
    auto length = std::snprintf(output.data(),output.size(),
        "Nas trace v=1 seq=%llu tick=%llu th=%lu kind=%u code=%u n=%u data=",
        static_cast<unsigned long long>(record.sequence),static_cast<unsigned long long>(record.tick),
        static_cast<unsigned long>(record.thread),static_cast<unsigned>(record.kind),
        static_cast<unsigned>(record.code),static_cast<unsigned>(record.count));
    if (length <= 0 || static_cast<std::size_t>(length) >= output.size()) return 0;
    for (unsigned i=0;i<record.count;++i) {
        const auto remaining=output.size()-static_cast<std::size_t>(length);
        const auto added=std::snprintf(output.data()+length,remaining,"%s%llx",i ? "," : "",
            static_cast<unsigned long long>(record.values[i]));
        if (added<=0 || static_cast<std::size_t>(added)>=remaining) return 0;
        length+=added;
    }
    return static_cast<std::size_t>(length);
}

// Producers never wait, allocate or write files while holding native ownership.
class History {
public:
    struct Stats {
        std::uint64_t produced=0, pending=0, dropped=0;
        std::uint64_t water_produced=0, water_pending=0, water_dropped=0;
    };
    static constexpr std::size_t capacity = 512;
    bool offer(Kind kind, std::uint16_t code, std::span<const std::uint64_t> values,
               std::uint32_t volatile_mask, std::uint64_t tick, std::uint32_t thread) noexcept
    {
        const auto key = static_cast<std::size_t>(kind);
        const bool water=is_water_transition(kind,code);
        const auto drop=[&]() {++dropped_;if(water)++water_dropped_;return false;};
        if (!key || key > static_cast<std::size_t>(Kind::terrain_route) || values.size() > maximum_values) return drop();
        if (lock_.test_and_set(std::memory_order_acquire)) return drop();
        Unlock unlock{lock_};
        Record* previous = nullptr;
        Record* destination = nullptr;
        for (auto& entry : last_) {
            if (!destination || !entry.sequence || (destination->sequence && entry.sequence < destination->sequence)) destination = &entry;
            if (!entry.sequence || entry.kind != kind || entry.thread != thread || entry.count == 0 || values.empty()
                || entry.values[0] != values[0]) continue;
            if (kind == Kind::token_status && (entry.count < 9 || values.size() < 9 || entry.values[8] != values[8])) continue;
            previous = &entry; destination = &entry; break;
        }
        bool same = previous && previous->code == code && previous->count == values.size()
            && previous->volatile_mask == volatile_mask;
        for (std::size_t i = 0; same && i < values.size(); ++i)
            if (!(volatile_mask & (std::uint32_t{1} << i)) && previous->values[i] != values[i]) same = false;
        // Periodic copies retain progress/time without flooding steady frames.
        if (same && tick >= previous->tick && tick - previous->tick < 5000) return true;
        if (count_ == capacity) return drop();
        Record record;
        record.sequence = ++sequence_;
        record.tick = tick; record.thread = thread; record.kind = kind; record.code = code;
        record.count = static_cast<std::uint8_t>(values.size()); record.volatile_mask = volatile_mask;
        for (std::size_t i = 0; i < values.size(); ++i) record.values[i] = values[i];
        records_[(first_ + count_) % capacity] = record;
        ++count_; *destination = record;
        if(water){++water_produced_;++water_pending_;}
        return true;
    }
    bool pop(Record& result) noexcept
    {
        if (lock_.test_and_set(std::memory_order_acquire)) return false;
        Unlock unlock{lock_};
        if (!count_) return false;
        result = records_[first_]; first_ = (first_ + 1) % capacity; --count_;
        if(is_water_transition(result.kind,result.code))--water_pending_;
        return true;
    }
    std::uint64_t dropped() const noexcept { return dropped_.load(std::memory_order_relaxed); }
    bool stats(Stats& result) noexcept
    {
        if (lock_.test_and_set(std::memory_order_acquire)) return false;
        Unlock unlock{lock_};
        result={sequence_,count_,dropped(),water_produced_,water_pending_,water_dropped_.load(std::memory_order_relaxed)};return true;
    }
private:
    struct Unlock {
        std::atomic_flag& lock;
        ~Unlock() { lock.clear(std::memory_order_release); }
    };
    std::atomic_flag lock_{};
    std::atomic<std::uint64_t> dropped_{};
    std::atomic<std::uint64_t> water_dropped_{};
    std::array<Record, capacity> records_{};
    std::array<Record, 64> last_{};
    std::size_t first_ = 0, count_ = 0;
    std::uint64_t sequence_ = 0;
    std::uint64_t water_produced_=0,water_pending_=0;
};

using Tick = std::uint64_t (*)() noexcept;
using Thread = std::uint32_t (*)() noexcept;
inline History history;
inline std::atomic<Tick> tick_source{};
inline std::atomic<Thread> thread_source{};
// Observation filters only. These addresses never grant native ownership.
inline std::array<std::atomic<std::uintptr_t>, 4> watched_attachments{};
inline thread_local unsigned owned_call_depth = 0;
struct OwnedCall {
    OwnedCall() noexcept { ++owned_call_depth; }
    ~OwnedCall() { --owned_call_depth; }
};
inline void clock(Tick tick, Thread thread) noexcept
{
    tick_source.store(tick, std::memory_order_release);
    thread_source.store(thread, std::memory_order_release);
}
inline void emit(Kind kind, std::uint16_t code, std::span<const std::uint64_t> values,
                 std::uint32_t volatile_mask = 0) noexcept
{
    const auto tick = tick_source.load(std::memory_order_acquire);
    const auto thread = thread_source.load(std::memory_order_acquire);
    history.offer(kind, code, values, volatile_mask, tick ? tick() : 0, thread ? thread() : 0);
}
struct Scope {
    Kind kind;
    std::uint16_t code;
    std::span<const std::uint64_t> values;
    ~Scope() { emit(kind, code, values); }
};

}  // namespace pywel::nas_diagnostics
