#include "native_nas_water_queue.hpp"

#include <algorithm>
#include <limits>

namespace pywel {
namespace {

// The project-authored Build 199 WaterPhysics197 lineage and TLS selection.
// Only the typed default/fallback World is admitted for this private run.
constexpr std::uint64_t owner_global = 0x70ddac8;
constexpr std::uint64_t context_global = 0x70dc2f0;
constexpr std::uint64_t fallback_global = 0x71ac260;
constexpr std::uint64_t owner_table = 0x60e16a0;
constexpr std::uint64_t world_table = 0x60df460;
constexpr std::uint64_t interface_table = 0x60df198;
constexpr std::uint64_t main_thread_global = 0x6ea5c78;
constexpr std::uint64_t queue_offset = 0x10750;
constexpr std::uint64_t tls_initialized = 0xfa3d0;
constexpr std::uint64_t tls_context = 0xfa3e0;
constexpr std::uint64_t tls_depth = tls_context + 0xd4;
constexpr std::uint64_t tls_world = tls_context + 0x98;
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
    NativeRangeReader read, void* context) noexcept
{
    std::uint32_t main = 0;
    if (!read || !thread || !address(image, 0x13cc4000)
        || !get(read, context, image + main_thread_global, main) || main != thread) {
        return std::nullopt;
    }
    return inspect_nas_water_observer_lineage(image, tls, read, context);
}

std::optional<NativeNasWaterLineage> inspect_nas_water_observer_lineage(
    std::uint64_t image, std::uint64_t tls, NativeRangeReader read, void* context) noexcept
{
    std::uint32_t initialized = 0, depth = 0;
    if (!read || !address(image, 0x13cc4000) || !address(tls, tls_depth + 4)
        || !get(read, context, tls + tls_initialized, initialized) || !(initialized & 1)
        || !get(read, context, tls + tls_depth, depth)) {
        return std::nullopt;
    }

    const auto lineage = inspect_nas_water_default_lineage(image, read, context);
    if (!lineage) {
        return std::nullopt;
    }
    if (depth) {
        std::uint64_t selected = 0;
        if (!get(read, context, tls + tls_world, selected) || selected != lineage->world) {
            return std::nullopt;
        }
    }
    return lineage;
}

std::optional<NativeNasWaterLineage> inspect_nas_water_default_lineage(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    if (!read || !address(image, 0x13cc4000)) {
        return std::nullopt;
    }
    NativeNasWaterLineage lineage{};
    std::uint64_t type = 0, native_context = 0, fallback = 0;
    if (!get(read, context, image + owner_global, lineage.physics_owner)
        || !address(lineage.physics_owner, queue_offset + 8)
        || !get(read, context, lineage.physics_owner, type) || type != image + owner_table
        || !get(read, context, lineage.physics_owner + queue_offset, lineage.physics_queue)
        || !address(lineage.physics_queue, 1)
        || !get(read, context, image + context_global, native_context) || !address(native_context, 0x68)
        || !get(read, context, native_context + 0x60, lineage.world) || !address(lineage.world, 0x20)
        || !get(read, context, image + fallback_global, fallback) || fallback != lineage.world
        || !get(read, context, lineage.world, type) || type != image + world_table
        || !get(read, context, lineage.world + 0x18, type) || type != image + interface_table) {
        return std::nullopt;
    }
    return lineage;
}

bool matches_nas_water_queue_image(std::uint64_t image, NativeRangeReader read, void* context) noexcept
{
    constexpr std::array<std::uint8_t, 16> queue{
        0x48, 0x89, 0x5c, 0x24, 0x10, 0x48, 0x89, 0x6c, 0x24, 0x18, 0x56, 0x57, 0x41, 0x54, 0x41, 0x56,
    };
    constexpr std::array<std::uint8_t, 16> drain{
        0x48, 0x89, 0x4c, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41,
    };
    constexpr std::array<std::uint8_t, 5> queue_call{0xe8, 0xb0, 0x57, 0xd7, 0xff};
    constexpr std::array<std::uint8_t, 5> drain_call{0xe8, 0xce, 0x00, 0xff, 0xff};
    return read && address(image, 0x13cc4000)
        && matches(read, context, image, nas_water_queue_rva, queue)
        && matches(read, context, image, nas_water_queue_return - 5, queue_call)
        && matches(read, context, image, nas_water_drain_rva, drain)
        && matches(read, context, image, nas_water_drain_return - 5, drain_call);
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
        closed_ = released_ = forwarded_ = false;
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

bool NativeNasWaterDonors::enter_queue(const NativeNasWaterOwner& before, const NativeNasWaterOwner& after) noexcept
{
    if (before != after || !observe_queue(before)) {
        return false;
    }
    interval_ = Interval::queue;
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
    if (interval_ != Interval::queue || closed_ || liquid.mode != 0 || !nas_water_ice_mode(ice.mode)) {
        return;
    }
    for (const auto* selected : {&liquid, &ice}) {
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

const water_pami::Owner* NativeNasWaterDonors::ice_donor(const water_pami::Phase& phase, int mode) const noexcept
{
    return nas_water_ice_mode(mode) && (interval_ == Interval::queue || interval_ == Interval::guarded)
        && !closed_ && phase_.Same(phase) ? &donors_[static_cast<std::size_t>(mode)] : nullptr;
}

bool NativeNasWaterDonors::enter_drain(std::uint32_t thread, const NativeNasWaterLineage& lineage) noexcept
{
    if (closed_ || !owner_) {
        return false;
    }
    closed_ = true;
    if (interval_ != Interval::none || !thread) {
        return false;
    }
    if (owner_->thread != thread || owner_->lineage != lineage) {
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
