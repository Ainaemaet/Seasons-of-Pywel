#include "native_nas_water_registration.hpp"

#include <array>
#include <limits>

namespace pywel {
namespace {

constexpr std::uintptr_t limit = 0x00007fffffff0000;
constexpr std::size_t request_size = 0x98;
thread_local NativeNasWaterRegistration* active_route = nullptr;

bool range(std::uintptr_t address, std::size_t size) noexcept
{
    return address >= 0x10000 && size && size <= limit && address <= limit - size;
}

struct Read {
    NativeRangeReader provider;
    void* context;

    bool operator()(void* out, std::uintptr_t address, std::size_t size) const noexcept
    {
        return provider && range(address, size)
            && provider(context, address, {static_cast<std::uint8_t*>(out), size}) == size;
    }

    template<class T> bool at(std::uintptr_t address, T& out) const noexcept
    {
        return (*this)(&out, address, sizeof(out));
    }
};

std::uintptr_t completion_scene(std::uintptr_t args, Read read) noexcept
{
    std::uint32_t count = 0;
    std::uintptr_t list = 0, first = 0, scene = 0;
    if (range(args, 0x18) && read.at(args + 4, count) && count && count <= 16
        && read.at(args + 0x10, list) && read.at(list, first) && range(first, 0x18)
        && read.at(first + 0x10, scene)) {
        return scene;
    }
    return 0;
}

bool forwarded(NativeNasWaterRegistration::Add add) noexcept
{
    using Add = NativeNasWaterRegistration::Add;
    return add == Add::forwarding || add == Add::accepted || add == Add::rejected;
}

template<std::size_t N>
bool matches(Read read, std::uintptr_t address, const std::array<std::uint8_t, N>& expected) noexcept
{
    std::array<std::uint8_t, N> actual{};
    return read.at(address, actual) && actual == expected;
}

}  // namespace

bool matches_nas_water_registration_image(
    std::uintptr_t image, NativeRangeReader provider, void* context,
    const NativeNasWaterRegistrationSites& sites) noexcept
{
    constexpr std::array<std::uint8_t, 16> create{
        0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x18,0x48,0x89,0x54,0x24,0x10,0x55,
    };
    constexpr std::array<std::uint8_t, 16> add{
        0x48,0x89,0x4c,0x24,0x08,0x55,0x53,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,
    };
    constexpr std::array<std::uint8_t, 16> completion{
        0x48,0x89,0x5c,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x48,0x89,0x7c,0x24,0x18,0x55,
    };
    const auto relative = sites.add - sites.add_return;
    const std::array<std::uint8_t, 5> call{0xe8, static_cast<std::uint8_t>(relative),
        static_cast<std::uint8_t>(relative >> 8), static_cast<std::uint8_t>(relative >> 16),
        static_cast<std::uint8_t>(relative >> 24)};
    const Read read{provider, context};
    return range(image, 0x13cc4000)
        && matches(read, image + sites.create, create)
        && matches(read, image + sites.uuid, sites.uuid_bytes)
        && matches(read, image + sites.add, add)
        && matches(read, image + sites.completion, completion)
        && matches(read, image + sites.add_return - call.size(), call);
}

bool NativeNasWaterRegistration::begin(const RouteApi& api, const Target& target)
{
    if (active_route || !range(api.image, 0x13cc4000) || !api.request.copy || !api.request.destroy
        || !api.request.requestVt || !api.request.sceneVt || !api.current || !api.add_return
        || !target.phase.Same(target.phase)
        || !range(target.scene, 0x59) || !range(target.collection, 0x3e) || !range(target.weak_slot, 8)
        || !api.current(target)) {
        return false;
    }
    const std::lock_guard lock(mutex_);
    if (receipt_.scene || attempt_ == (std::numeric_limits<std::uint64_t>::max)()) {
        return false;
    }
    ++attempt_;
    api_ = api;
    target_ = target;
    receipt_.scene = target.scene;
    route_open_ = true;
    active_route = this;
    return true;
}

void NativeNasWaterRegistration::end(std::uintptr_t scene)
{
    if (active_route != this) {
        return;
    }
    const std::lock_guard lock(mutex_);
    if (target_.scene == scene) {
        route_open_ = false;
        active_route = nullptr;
    }
}

void NativeNasWaterRegistration::factory_result(bool attempted, bool returned_scene)
{
    const std::lock_guard lock(mutex_);
    if (receipt_.scene && !receipt_.factory_attempted) {
        receipt_.factory_attempted = attempted;
        receipt_.factory_returned_scene = attempted && returned_scene;
    }
}

NativeNasWaterRegistration::Receipt NativeNasWaterRegistration::receipt() const
{
    const std::lock_guard lock(mutex_);
    return receipt_;
}

bool NativeNasWaterRegistration::dispatch(
    const Forwarding& native, std::uintptr_t caller, void* manager, void* request,
    NativeRangeReader read, void* context)
{
    return active_route ? active_route->route(native, caller, manager, request, read, context)
                        : native.add(manager, request);
}

bool NativeNasWaterRegistration::route(
    const Forwarding& native, std::uintptr_t caller, void* manager, void* request,
    NativeRangeReader provider, void* context)
{
    const auto error = native.get_error();
    const auto address = reinterpret_cast<std::uintptr_t>(request);
    const Read read{provider, context};
    std::uintptr_t header = 0;
    const bool candidate = range(address, request_size) && read.at(address + 0x10, header)
        && header == target_.scene + 0x28;
    const bool exact_call = caller == api_.image + api_.add_return
        && reinterpret_cast<std::uintptr_t>(manager) == target_.phase.manager;
    if (!candidate && !exact_call) {
        native.set_error(error);
        return native.add(manager, request);
    }
    {
        const std::lock_guard lock(mutex_);
        if (receipt_.add != Add::none) {
            native.set_error(error);
            return false;
        }
        receipt_.add = Add::refused;
    }

    alignas(16) std::array<std::uint8_t, request_size> copy{};
    std::uintptr_t cell = 0;
    if (!candidate || !exact_call || !api_.current(target_) || !read.at(target_.weak_slot, cell)
        || !water_scene_lease::CopyWithOwner(api_.request, copy.data(), address, cell, read)) {
        native.set_error(error);
        return false;
    }

    std::uintptr_t current_cell = 0, owner_header = 0;
    const bool valid = native_bytes::value_at<std::uintptr_t>(copy, 0) == api_.request.requestVt
        && native_bytes::value_at<std::uintptr_t>(copy, 0x10) == header
        && native_bytes::value_at<std::uintptr_t>(copy, 0x18) == cell
        && api_.current(target_) && read.at(target_.weak_slot, current_cell) && current_cell == cell
        && read.at(cell + 8, owner_header) && owner_header == target_.collection + 0x28;
    bool accepted = false;
    auto result_error = error;
    if (valid) {
        {
            const std::lock_guard lock(mutex_);
            receipt_.add = Add::forwarding;
            observed_scene_.store(target_.scene, std::memory_order_release);
        }
        native.set_error(error);
        accepted = native.add(manager, copy.data());
        result_error = native.get_error();
        {
            const std::lock_guard lock(mutex_);
            receipt_.add = accepted ? Add::accepted : Add::rejected;
        }
    }
    api_.request.destroy(copy.data());
    native.set_error(result_error);
    return accepted;
}

void NativeNasWaterRegistration::initialized(std::uintptr_t scene, Qualified current)
{
    if (!current || !scene || observed_scene_.load(std::memory_order_acquire) != scene) {
        return;
    }
    Target target;
    std::uint64_t attempt = 0;
    {
        const std::lock_guard lock(mutex_);
        if (receipt_.scene != scene || !forwarded(receipt_.add)) {
            return;
        }
        target = target_;
        attempt = attempt_;
    }
    if (current(target)) {
        const std::lock_guard lock(mutex_);
        if (attempt_ == attempt && receipt_.scene == scene) {
            receipt_.initialization_completed = true;
        }
    }
}

std::optional<NativeNasWaterRegistration::CompletionEntry> NativeNasWaterRegistration::completion_enter(
    std::uintptr_t args, std::uint8_t result, Qualified current, NativeRangeReader provider, void* context)
{
    if (!observed_scene_.load(std::memory_order_acquire)) {
        return std::nullopt;
    }
    Target target;
    std::uint64_t attempt = 0;
    {
        const std::lock_guard lock(mutex_);
        if (!forwarded(receipt_.add)) {
            return std::nullopt;
        }
        target = target_;
        attempt = attempt_;
    }
    const Read read{provider, context};
    std::uint8_t state = 0xff;
    if (!current || completion_scene(args, read) != target.scene || !current(target)
        || !read.at(target.scene + 0x58, state)) {
        return std::nullopt;
    }
    const std::lock_guard lock(mutex_);
    if (attempt_ != attempt || receipt_.scene != target.scene
        || completion_serial_ == (std::numeric_limits<std::uint64_t>::max)()) {
        return std::nullopt;
    }
    return CompletionEntry{target, attempt, ++completion_serial_, result, state};
}

void NativeNasWaterRegistration::completion_return(
    const CompletionEntry& entry, Qualified current, NativeRangeReader provider, void* context)
{
    std::uint8_t state = 0xff;
    if (!current || !current(entry.target) || !Read{provider, context}.at(entry.target.scene + 0x58, state)) {
        return;
    }
    const std::lock_guard lock(mutex_);
    if (entry.attempt == attempt_ && entry.target.scene == receipt_.scene && entry.serial <= completion_serial_
        && entry.serial && (!receipt_.completion || receipt_.completion->serial < entry.serial)) {
        receipt_.completion = Completion{entry.serial, entry.status, entry.scene_before, state};
    }
}

bool NativeNasWaterRegistration::reset_adopted(std::uintptr_t scene)
{
    const std::lock_guard lock(mutex_);
    if (route_open_ || !scene || receipt_.scene != scene || !receipt_.factory_returned_scene
        || receipt_.add != Add::accepted || !receipt_.initialization_completed) {
        return false;
    }
    clear_receipt();
    return true;
}

bool NativeNasWaterRegistration::reset_rolled_back()
{
    const std::lock_guard lock(mutex_);
    if (route_open_ || receipt_.add == Add::forwarding || !receipt_.factory_attempted || !receipt_.scene)
        return false;
    clear_receipt();
    return true;
}

bool NativeNasWaterRegistration::reset_drained()
{
    const std::lock_guard lock(mutex_);
    if (route_open_ || receipt_.add == Add::forwarding) return false;
    clear_receipt();
    return true;
}

bool NativeNasWaterRegistration::reset_unattempted()
{
    const std::lock_guard lock(mutex_);
    if (route_open_ || receipt_.factory_attempted || forwarded(receipt_.add)) {
        return false;
    }
    clear_receipt();
    return true;
}

void NativeNasWaterRegistration::clear_receipt()
{
    api_ = {};
    target_ = {};
    receipt_ = {};
    completion_serial_ = 0;
    observed_scene_.store(0, std::memory_order_release);
}

}  // namespace pywel
