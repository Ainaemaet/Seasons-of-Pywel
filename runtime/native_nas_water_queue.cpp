#include "native_nas_water_queue.hpp"

#include <algorithm>
#include <limits>

namespace pywel {
namespace {

// Only the typed default/fallback World is admitted for this private run.
constexpr std::uint64_t queue_offset = 0x10750;
constexpr std::uint64_t address_limit = 0x00007fffffff0000;

bool address(std::uint64_t value, std::uint64_t bytes) noexcept
{
    return value >= 0x10000 && bytes && bytes <= address_limit && value <= address_limit - bytes;
}

template<class T>
bool get(NativeRangeReader read, void* context, std::uint64_t at, T& value) noexcept
{
    std::array<std::uint8_t, sizeof(T)> bytes{};
    if (!address(at, bytes.size()) || read(context, at, bytes) != bytes.size()) {
        return false;
    }
    value = native_bytes::value_at<T>(bytes, 0);
    return true;
}

template<std::size_t Size>
bool matches(NativeRangeReader read, void* context, std::uint64_t image, std::uint32_t rva,
             const std::array<std::uint8_t, Size>& expected) noexcept
{
    std::array<std::uint8_t, Size> bytes{};
    return read(context, image + rva, bytes) == bytes.size() && bytes == expected;
}

bool valid_owner(const NativeNasWaterOwner& owner) noexcept
{
    return owner.thread && address(owner.manager, 1) && address(owner.lineage.physics_owner, 1)
        && address(owner.lineage.physics_queue, 1) && address(owner.lineage.world, 1);
}

}  // namespace

std::optional<NativeNasWaterLineage> inspect_nas_water_lineage(
    std::uint64_t image, std::uint32_t thread, std::uint64_t tls,
    NativeRangeReader read, void* context, const NativeNasWaterLayout& layout) noexcept
{
    std::uint32_t main = 0;
    if (!read || !thread || !address(image, 0x13cc4000)
        || !get(read, context, image + layout.main_thread_global, main) || main != thread) {
        return std::nullopt;
    }
    return inspect_nas_water_observer_lineage(image, tls, read, context, layout);
}

std::optional<NativeNasWaterLineage> inspect_nas_water_observer_lineage(
    std::uint64_t image, std::uint64_t tls, NativeRangeReader read, void* context,
    const NativeNasWaterLayout& layout) noexcept
{
    const std::uint64_t tls_depth = std::uint64_t{layout.tls_context} + 0xd4;
    const std::uint64_t tls_world = std::uint64_t{layout.tls_context} + 0x98;
    std::uint32_t initialized = 0, depth = 0;
    if (!read || !address(image, 0x13cc4000) || !address(tls, tls_depth + 4)
        || !get(read, context, tls + layout.tls_initialized, initialized) || !(initialized & 1)
        || !get(read, context, tls + tls_depth, depth)) {
        return std::nullopt;
    }

    std::uint64_t selected = 0;
    if (depth && !get(read, context, tls + tls_world, selected)) {
        return std::nullopt;
    }
    const auto lineage = inspect_nas_water_default_lineage(image, read, context, layout);
    std::uint32_t confirmed_depth = 0;
    std::uint64_t confirmed_world = 0;
    if (!lineage || !get(read, context, tls + tls_depth, confirmed_depth) || confirmed_depth != depth
        || (depth && (selected != lineage->world
            || !get(read, context, tls + tls_world, confirmed_world) || confirmed_world != selected))) {
        return std::nullopt;
    }
    return lineage;
}

std::optional<NativeNasWaterLineage> inspect_nas_water_default_lineage(
    std::uint64_t image, NativeRangeReader read, void* context, const NativeNasWaterLayout& layout) noexcept
{
    if (!read || !address(image, 0x13cc4000)) {
        return std::nullopt;
    }
    NativeNasWaterLineage lineage{};
    std::uint64_t type = 0, native_context = 0, fallback = 0;
    if (!get(read, context, image + layout.owner_global, lineage.physics_owner)
        || !address(lineage.physics_owner, queue_offset + 8)
        || !get(read, context, lineage.physics_owner, type) || type != image + layout.owner_table
        || !get(read, context, lineage.physics_owner + queue_offset, lineage.physics_queue)
        || !address(lineage.physics_queue, 1)
        || !get(read, context, image + layout.context_global, native_context) || !address(native_context, 0x68)
        || !get(read, context, native_context + 0x60, lineage.world) || !address(lineage.world, 0x20)
        || !get(read, context, image + layout.fallback_global, fallback) || fallback != lineage.world
        || !get(read, context, lineage.world, type) || type != image + layout.world_table
        || !get(read, context, lineage.world + 0x18, type) || type != image + layout.interface_table) {
        return std::nullopt;
    }
    // Check the links after the type reads. A retiring World can still
    // have its expected tables after a new queue or owner is published.
    const auto retained = [&](std::uint64_t at, std::uint64_t expected) {
        std::uint64_t current = 0;
        return get(read, context, at, current) && current == expected;
    };
    if (!retained(lineage.physics_owner + queue_offset, lineage.physics_queue)
        || !retained(native_context + 0x60, lineage.world)
        || !retained(image + layout.fallback_global, lineage.world)
        || !retained(image + layout.context_global, native_context)
        || !retained(image + layout.owner_global, lineage.physics_owner)) {
        return std::nullopt;
    }
    return lineage;
}

bool matches_nas_water_queue_image(
    std::uint64_t image, NativeRangeReader read, void* context, const NativeNasWaterLayout& layout) noexcept
{
    constexpr std::array<std::uint8_t, 16> queue{
        0x48, 0x89, 0x5c, 0x24, 0x10, 0x48, 0x89, 0x6c, 0x24, 0x18, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56,
    };
    constexpr std::array<std::uint8_t, 16> drain{
        0x48, 0x89, 0x4c, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41,
    };
    const auto call = [](std::uint32_t target, std::uint32_t after) {
        const auto relative = target - after;
        return std::array<std::uint8_t, 5>{0xe8,
            static_cast<std::uint8_t>(relative), static_cast<std::uint8_t>(relative >> 8),
            static_cast<std::uint8_t>(relative >> 16), static_cast<std::uint8_t>(relative >> 24)};
    };
    if (!read || !address(image, 0x13cc4000)) return false;
    if (layout.queue == nas_water_27031466_layout.queue) {
        // This is the game thread test inside the scene registration path.
        // The nearby thread identity used by another subsystem has a separate slot.
        constexpr std::array<std::uint8_t, 10> main_compare{0x39,0x5,0xd3,0xca,0xa,0x3,0x74,0xb,0x41,0x80};
        constexpr std::uint32_t main_compare_rva = 0x402748b;
        constexpr std::uint32_t compare_end = main_compare_rva + 6;
        if (layout.main_thread_global != compare_end + native_bytes::value_at<std::uint32_t>(main_compare, 2)
            || !matches(read, context, image, main_compare_rva, main_compare)) return false;
    }
    return matches(read, context, image, layout.queue, queue)
        && matches(read, context, image, layout.queue_return - 5, call(layout.queue, layout.queue_return))
        && matches(read, context, image, layout.drain, drain)
        && matches(read, context, image, layout.drain_return - 5, call(layout.drain, layout.drain_return));
}

std::optional<water_pami::Phase> NativeNasWaterDonors::observe_queue(
    const NativeNasWaterOwner& owner) noexcept
{
    if (interval_ != Interval::none || !valid_owner(owner)) {
        return std::nullopt;
    }
    if (closed_) {
        if (!forwarded_ || (owner_ && owner_->lineage == owner.lineage)) {
            return std::nullopt;
        }
        owner_.reset();
        closed_ = released_ = forwarded_ = entered_ = false;
    }
    if (owner_ && *owner_ != owner) {
        // A different world without its verified drain cannot release old leases.
        closed_ = true;
        return std::nullopt;
    }
    if (!owner_) {
        if (phase_.generation == (std::numeric_limits<std::uint64_t>::max)()) {
            return std::nullopt;
        }
        owner_ = owner;
        phase_ = {owner.manager, phase_.generation + 1, owner.thread, true};
    }
    return phase_;
}

bool NativeNasWaterDonors::abandon_unentered_queue(const NativeNasWaterOwner& owner) noexcept
{
    // The host first withdraws the capture window and checks its Scene lease.
    // An interval that ran any native work still requires the normal drain.
    if (!entered_ && !closed_ && interval_ == Interval::none && owner_ == owner) {
        owner_.reset();
        return true;
    }
    return false;
}

bool NativeNasWaterDonors::enter_queue(const NativeNasWaterOwner& before, const NativeNasWaterOwner& after) noexcept
{
    if (before != after || !observe_queue(before)) {
        return false;
    }
    interval_ = Interval::queue;
    entered_ = true;
    return true;
}

bool NativeNasWaterDonors::enter_guarded(
    const NativeNasWaterOwner& owner, const water_pami::Phase& phase) noexcept
{
    if (interval_ != Interval::none || closed_ || !owner_ || *owner_ != owner || !phase_.Same(phase)) {
        return false;
    }
    interval_ = Interval::guarded;
    return true;
}

void NativeNasWaterDonors::prepare(const water_pami::Api& api,
                                   const water_pami::Family& liquid, const water_pami::Family& ice)
{
    if (interval_ != Interval::queue || closed_ || liquid.mode != 0 || (ice.mode != 0 && !nas_water_ice_mode(ice.mode))) {
        return;
    }
    for (const auto* selected : {&liquid, ice.mode ? &ice : nullptr}) {
        if (!selected) {
            continue;
        }
        const auto& family = *selected;
        auto& donor = donors_[static_cast<std::size_t>(family.mode)];
        if (!donor.Owned() && !donor.Init(api, phase_, family)) {
            continue;
        }
        if (donor.Prepared() && !donor.Requested()) {
            donor.Request(phase_, family);
        }
    }
}

const water_pami::Owner* NativeNasWaterDonors::surface_donor(const water_pami::Phase& phase, int mode) const noexcept
{
    return (mode == 0 || nas_water_ice_mode(mode)) && (interval_ == Interval::queue || interval_ == Interval::guarded)
        && !closed_ && phase_.Same(phase) ? &donors_[static_cast<std::size_t>(mode)] : nullptr;
}

bool NativeNasWaterDonors::enter_drain(std::uint32_t thread, const NativeNasWaterLineage& lineage) noexcept
{
    if (closed_ || !owner_ || owner_->thread != thread || owner_->lineage != lineage) {
        return false;
    }
    closed_ = true;
    if (interval_ != Interval::none) {
        return false;
    }
    interval_ = Interval::drain;
    return true;
}

const NativeNasWaterOwner* NativeNasWaterDonors::draining_owner() const noexcept
{
    return interval_ == Interval::drain ? &*owner_ : nullptr;
}

water_pami::Phase NativeNasWaterDonors::draining_phase() const noexcept
{
    return interval_ == Interval::drain ? phase_ : water_pami::Phase{};
}

void NativeNasWaterDonors::close() noexcept
{
    // A drain can precede the first qualified World during startup. With
    // no admitted owner there are no retained native references to quarantine.
    if (owner_) {
        closed_ = true;
    }
}

bool NativeNasWaterDonors::release()
{
    if (interval_ != Interval::drain) {
        return false;
    }
    bool all = true;
    for (auto& donor : donors_) {
        if (donor.Owned() && !donor.Release(phase_)) {
            all = false;
        }
    }
    released_ = all;
    return all;
}

void NativeNasWaterDonors::leave() noexcept
{
    interval_ = Interval::none;
}

void NativeNasWaterDonors::drain_forwarded() noexcept
{
    if (closed_ && released_ && interval_ == Interval::none) {
        forwarded_ = true;
    }
}

bool NativeNasWaterDonors::admits(water_pami::Action action, const water_pami::Phase& phase,
                                 const NativeNasWaterOwner& current) const noexcept
{
    if (!owner_ || *owner_ != current || !phase_.Same(phase)) {
        return false;
    }
    return (!closed_ && (interval_ == Interval::queue
                         || (interval_ == Interval::guarded && action == water_pami::Action::Inspect)))
        || (interval_ == Interval::drain && closed_ && action == water_pami::Action::Release);
}

}  // namespace pywel
