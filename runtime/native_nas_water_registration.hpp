#pragma once

#include "native_bytes.hpp"
#include "native_water_scene_lease.hpp"

#include <atomic>
#include <mutex>
#include <optional>

namespace pywel {

inline constexpr std::uintptr_t nas_water_internal_create_rva = 0x3e3fc00;
inline constexpr std::uintptr_t nas_water_uuid_rva = 0x28df5d0;
inline constexpr std::uintptr_t nas_water_add_rva = 0x3e42640;
inline constexpr std::uintptr_t nas_water_add_return = 0x3e400ba;
inline constexpr std::uintptr_t nas_water_completion_rva = 0x3e42240;

bool matches_nas_water_registration_image(std::uintptr_t image, NativeRangeReader read, void* context) noexcept;

// The factory route is synchronous and belongs to its queue thread. The
// completion receipt can be filled by a native worker while Add is forwarding.
class NativeNasWaterRegistration {
public:
    using Phase = water_pami::Phase;
    struct Target {
        Phase phase;
        std::uintptr_t scene;
        std::uintptr_t collection;
        std::uintptr_t weak_slot;
    };

    using Qualified = bool (*)(const Target&);

    struct RouteApi {
        std::uintptr_t image;
        water_scene_lease::Native request;
        Qualified current;
    };

    struct Forwarding {
        using Add = bool (*)(void*, void*);
        using GetError = std::uint32_t (*)();
        using SetError = void (*)(std::uint32_t);

        Add add;
        GetError get_error;
        SetError set_error;
    };

    enum class Add { none, refused, forwarding, rejected, accepted };

    struct Completion {
        std::uint64_t serial;
        std::uint8_t status;
        std::uint8_t scene_before;
        std::uint8_t scene_after;
    };

    struct Receipt {
        std::uintptr_t scene = 0;
        Add add = Add::none;
        bool factory_attempted = false;
        bool factory_returned_scene = false;
        bool initialization_completed = false;
        std::optional<Completion> completion;
    };

    struct CompletionEntry {
        Target target;
        std::uint64_t attempt;
        std::uint64_t serial;
        std::uint8_t status;
        std::uint8_t scene_before;
    };

    bool begin(const RouteApi& api, const Target& target);
    void end(std::uintptr_t scene);
    void factory_result(bool attempted, bool returned_scene);
    Receipt receipt() const;

    // Call from the exact native Add hook. When no private route matches, this
    // forwards the caller's original request and leaves its error state alone.
    static bool dispatch(const Forwarding& native, std::uintptr_t caller, void* manager, void* request,
                         NativeRangeReader read, void* context);

    void initialized(std::uintptr_t scene, Qualified current);
    std::optional<CompletionEntry> completion_enter(
        std::uintptr_t args, std::uint8_t result, Qualified current, NativeRangeReader read, void* context);
    void completion_return(const CompletionEntry& entry, Qualified current, NativeRangeReader read, void* context);

    bool reset_unattempted();

private:
    bool route(const Forwarding& native, std::uintptr_t caller, void* manager, void* request,
               NativeRangeReader read, void* context);

    mutable std::mutex mutex_;
    Target target_{};
    RouteApi api_{};
    Receipt receipt_{};
    std::uint64_t attempt_ = 0;
    std::uint64_t completion_serial_ = 0;
    std::atomic<std::uintptr_t> observed_scene_{0};
    bool route_open_ = false;
};

}  // namespace pywel
