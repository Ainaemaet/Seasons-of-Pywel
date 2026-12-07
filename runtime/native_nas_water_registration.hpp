#pragma once

#include "native_bytes.hpp"
#include "native_water_scene_lease.hpp"

#include <atomic>
#include <array>
#include <mutex>
#include <optional>

namespace pywel {

inline constexpr std::uintptr_t nas_water_internal_create_rva = 0x3e3fc00;
inline constexpr std::uintptr_t nas_water_uuid_rva = 0x28df5d0;
inline constexpr std::uintptr_t nas_water_add_rva = 0x3e42640;
inline constexpr std::uintptr_t nas_water_add_return = 0x3e400ba;
inline constexpr std::uintptr_t nas_water_completion_rva = 0x3e42240;

struct NativeNasWaterRegistrationSites {
    std::uint32_t create;
    std::uint32_t uuid;
    std::uint32_t add;
    std::uint32_t add_return;
    std::uint32_t completion;
    std::array<std::uint8_t, 16> uuid_bytes;
};

inline constexpr NativeNasWaterRegistrationSites nas_water_retained_registration{
    nas_water_internal_create_rva, nas_water_uuid_rva, nas_water_add_rva, nas_water_add_return,
    nas_water_completion_rva,
    {0xe9,0xcb,0x33,0x58,0x0b,0xe9,0x42,0xa1,0x65,0x00,0x0f,0x8a,0x2a,0xcc,0x81,0x02},
};

// The new addresses are qualified offline. The live adapter also requires
// current Scene types, collision and retirement before it can select them.
inline constexpr NativeNasWaterRegistrationSites nas_water_26776744_registration{
    0x3ec19b0, 0x2941ee0, 0x3ec43f0, 0x3ec1e6a, 0x3ec3ff0,
    {0xe9,0xdb,0x03,0x3d,0x0b,0xe9,0xb5,0x80,0x3c,0xfe,0x71,0xc7,0x24,0xe9,0x7d,0x50},
};

// Verified against the normal UUID-to-factory wrapper, Add, and completion
// argument layout in Steam 2.06. This does not enable resident mutation.
inline constexpr NativeNasWaterRegistrationSites nas_water_27031466_registration{
    0x40249c0, 0x2a63e30, 0x4027400, 0x4024e7a, 0x4027000,
    {0xe9,0xcb,0xdd,0xb0,0xb,0xe4,0x95,0xb4,0xf,0x83,0x7d,0xeb,0xe4,0x1,0x2d,0xe9},
};

bool matches_nas_water_registration_image(
    std::uintptr_t image, NativeRangeReader read, void* context,
    const NativeNasWaterRegistrationSites& sites = nas_water_retained_registration) noexcept;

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
        std::uint32_t add_return = nas_water_add_return;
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
    friend class NativeNasWaterStage;
    bool reset_adopted(std::uintptr_t scene);
    bool reset_rolled_back();
    bool reset_drained();
    void clear_receipt();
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
