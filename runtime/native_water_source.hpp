#pragma once

#include "native_bytes.hpp"
#include "season_world.hpp"

namespace pywel {

struct PamiResourceLifetime {
    std::uint64_t header;
    // Issued by the collector when the native resource lifetime starts.
    std::uint64_t generation;

    bool operator==(const PamiResourceLifetime&) const = default;
};

struct RetainedPamiCopy;

inline constexpr std::uint32_t water_pami_constructed = 0x3a37da6;
inline constexpr std::uint32_t water_pami_destroy = 0x109ac140;

bool matches_native_water_pami_lifecycle_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

// The serialized observer keeps one generation per PAMI parent, even if
// several Meshes retain it. Its caller supplies dedicated, bounded storage.
class NativeWaterPamiLifetimeTrace {
public:
    NativeWaterPamiLifetimeTrace(std::uint64_t image, std::span<PamiResourceLifetime> storage) noexcept;
    NativeWaterPamiLifetimeTrace(const NativeWaterPamiLifetimeTrace&) = delete;
    NativeWaterPamiLifetimeTrace& operator=(const NativeWaterPamiLifetimeTrace&) = delete;

    bool constructed(std::uint32_t rva, std::uint64_t parent, CopiedNativeBytes copy) noexcept;
    bool capture_constructed(std::uint32_t rva, std::uint64_t parent, NativeRangeReader read, void* context) noexcept;
    bool retire(std::uint32_t rva, std::uint64_t parent) noexcept;
    std::optional<PamiResourceLifetime> sample(std::uint64_t header) const noexcept;
    std::optional<std::string_view> current_path(const RetainedPamiCopy& copy) const noexcept;
    void report_loss() noexcept;

private:
    const std::uint64_t image_;
    const std::span<PamiResourceLifetime> slots_;
    std::uint64_t generation_ = 0;
};

struct NativeWaterSourceCopy {
    std::uint64_t image_base;
    std::uint32_t initialization_return_rva;
    std::uint64_t resource_generation;
    // One generation per Scene lifetime, separate from a shared PAMI.
    std::uint64_t scene_generation;
    CopiedNativeBytes scene;
    CopiedNativeBytes component_list;
    CopiedNativeBytes mesh;
    CopiedNativeBytes mesh_scene_link;
    CopiedNativeBytes path_string;
    CopiedNativeBytes path_text;
};

struct NativeWaterSceneLifetime {
    PamiResourceLifetime resource;
    std::uint64_t scene_address;
    std::uint64_t scene_generation;
    std::uint64_t mesh_address;

    bool operator==(const NativeWaterSceneLifetime&) const = default;
};

struct ObservedWaterSource {
    std::uint64_t image_base;
    PamiResourceLifetime resource;
    std::string_view pami_path;
    std::array<std::uint8_t, 16> scene_uuid;
    std::uint64_t scene_address;
    std::uint64_t scene_generation;
    std::uint64_t mesh_address;

    NativeWaterSceneLifetime lifetime() const noexcept
    {
        return {resource, scene_address, scene_generation, mesh_address};
    }
};

inline constexpr std::uint32_t water_mesh_init_selector_return = 0x36e37f9;
inline constexpr std::uint32_t water_mesh_update_selector_return = 0x36e3d31;
inline constexpr std::uint32_t water_scene_owner_store = 0x38eaa09;
inline constexpr std::uint32_t water_scene_owner_retained = 0x38eaa1e;
inline constexpr std::uint32_t water_scene_remove = 0x3de6500;
inline constexpr std::uint32_t water_scene_destroy = 0x50c8c0;
inline constexpr std::uint32_t water_scene_attachment_registration = 0x38ea1fe;
inline constexpr std::array<std::uint32_t, 3> water_mesh_registration_returns{0x36e49c7, 0x36e49fe, 0x36e4a2c};


struct NativeWaterSceneBoundary {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t scene;
    std::uint32_t thread = 0;
};

struct NativeWaterMeshSelectorReturn {
    std::uint32_t rva;
    std::uint64_t mesh;
};

struct NativeWaterAttachmentRegistration {
    std::uint32_t rva;
    std::uint64_t mesh;
    std::uint64_t scene;
    std::uint64_t attachment;
};

struct NativeWaterSceneOwnerCopy {
    CopiedNativeBytes scene;
    CopiedNativeBytes link;
    CopiedNativeBytes header;
};

struct NativeWaterMeshStorage;
struct NativeWaterMeshCopy;

bool matches_native_water_scene_lifecycle_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

// Tracks streamed Scenes from serialized native owner events. The caller
// protects the live ranges while copying and supplies bounded storage. Only
// scalar identities are retained between callbacks.
class NativeWaterSceneLifetimeTrace {
public:
    struct Slot {
        std::uint64_t scene;
        std::uint64_t link;
        std::uint64_t owner;
        std::uint64_t pending_stack;
        std::uint64_t generation;
        std::uint32_t pending_thread;
    };

    NativeWaterSceneLifetimeTrace(std::uint64_t image, std::span<Slot> storage) noexcept;
    NativeWaterSceneLifetimeTrace(const NativeWaterSceneLifetimeTrace&) = delete;
    NativeWaterSceneLifetimeTrace& operator=(const NativeWaterSceneLifetimeTrace&) = delete;

    bool begin(NativeWaterSceneBoundary event, std::uint64_t destination, std::uint64_t link) noexcept;
    bool complete(NativeWaterSceneBoundary event, const NativeWaterSceneOwnerCopy& owner) noexcept;
    bool capture_retained(NativeWaterSceneBoundary event, NativeRangeReader read, void* context) noexcept;
    // The native selector still owns the Mesh, its Scene and retained PAMI.
    // Keep the supplied storage intact until the caller consumes the views.
    std::optional<NativeWaterMeshCopy> capture_selector(
        NativeWaterMeshSelectorReturn event, const NativeWaterPamiLifetimeTrace& pami,
        NativeRangeReader read, void* context, NativeWaterMeshStorage& storage) const noexcept;
    // The qualified Mesh parent and Scene registration own this attachment.
    // Copy only the exact attachment passed by that native call.
    std::optional<NativeWaterMeshCopy> capture_registration(
        NativeWaterAttachmentRegistration event, const NativeWaterPamiLifetimeTrace& pami,
        NativeRangeReader read, void* context, NativeWaterMeshStorage& storage) const noexcept;
    bool retire(NativeWaterSceneBoundary event) noexcept;
    void report_loss() noexcept;

    std::optional<std::uint64_t> active_generation(std::uint64_t scene) const noexcept;
    std::optional<ObservedWaterSource> current(std::uint64_t sampled_generation, NativeWaterSourceCopy source,
                                               CopiedNativeBytes link, CopiedNativeBytes header) const noexcept;

    std::optional<ObservedWaterSource> current_at_selector(
        std::uint64_t sampled_generation, NativeWaterMeshSelectorReturn event, NativeWaterSourceCopy source,
        CopiedNativeBytes link, CopiedNativeBytes header, const NativeWaterPamiLifetimeTrace& pami,
        const RetainedPamiCopy& retained) const noexcept;

private:
    std::optional<NativeWaterMeshCopy> capture_mesh(NativeWaterAttachmentRegistration event,
        const NativeWaterPamiLifetimeTrace& pami, NativeRangeReader read, void* context,
        NativeWaterMeshStorage& storage) const noexcept;
    std::optional<ObservedWaterSource> current_mesh(
        std::uint64_t sampled_generation, NativeWaterSourceCopy source, CopiedNativeBytes link,
        CopiedNativeBytes header, const NativeWaterPamiLifetimeTrace& pami,
        const RetainedPamiCopy& retained) const noexcept;
    bool owns(std::uint64_t sampled_generation, const NativeWaterSourceCopy& source,
              CopiedNativeBytes link, CopiedNativeBytes header) const noexcept;

    Slot* find(std::uint64_t scene) const noexcept;
    static bool matches_pending(const Slot& slot, NativeWaterSceneBoundary event) noexcept;

    const std::uint64_t image_;
    const std::span<Slot> slots_;
    std::uint64_t generation_ = 0;
};

enum class NativeWaterAttachmentRole { cold, summer };

struct NativeWaterAttachmentCopy {
    std::uint32_t observation_rva;
    std::uint64_t scene_generation;
    std::uint64_t resource_generation;
    // One collector-issued generation for the concrete attachment lifetime.
    std::uint64_t attachment_generation;
    CopiedNativeBytes mesh;
    CopiedNativeBytes mesh_scene_link;
    CopiedNativeBytes attachment;
    CopiedNativeBytes attachment_mesh_link;
};

struct NativeWaterMeshStorage {
    std::array<std::uint8_t, 0x250> mesh;
    std::array<std::uint8_t, 0x10> mesh_scene_link;
    std::array<std::uint8_t, 0x21c> scene;
    std::array<std::uint8_t, 0x10> scene_owner_link;
    std::array<std::uint8_t, 0x16> scene_owner_header;
    std::array<std::uint8_t, 64 * sizeof(std::uint64_t)> components;
    std::array<std::uint8_t, 0x1e0> pami_parent;
    std::array<std::uint8_t, 8> mesh_path_string, pami_path_string;
    std::array<std::uint8_t, 256> mesh_path, pami_path;
    std::array<std::array<std::uint8_t, 0x30>, 2> attachments;
    std::array<std::array<std::uint8_t, 0x10>, 2> attachment_mesh_links;
};

struct NativeWaterMeshCopy {
    ObservedWaterSource source;
    std::optional<NativeWaterAttachmentCopy> cold;
    std::optional<NativeWaterAttachmentCopy> summer;
};

struct ObservedWaterAttachment {
    NativeWaterAttachmentRole role;
    std::uint64_t image_base;
    std::uint64_t address;
    std::uint64_t generation;
    NativeWaterSceneLifetime source;

    bool operator==(const ObservedWaterAttachment&) const = default;
};

// Identify a selected attachment from the named PAMI Mesh. The caller owns
// all copies and generations. A selected object does not establish physics readiness.
std::optional<ObservedWaterAttachment> match_native_water_attachment(
    const ObservedWaterSource& source, const NativeWaterAttachmentCopy& copy) noexcept;

inline constexpr std::uint32_t water_mesh_destroy = 0x36e1110;
inline constexpr std::uint32_t water_mesh_release_primary = 0x36e4adf;
inline constexpr std::uint32_t water_mesh_release_companion = 0x36e4b28;
inline constexpr std::uint32_t water_cold_cleanup = 0x3a04150;
inline constexpr std::uint32_t water_summer_cleanup = 0x3a30ff0;
inline constexpr std::uint32_t water_cold_destroy = 0x3a02ad0;
inline constexpr std::uint32_t water_summer_destroy = 0x3a307a0;

bool matches_native_water_attachment_lifecycle_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;
bool matches_native_water_attachment_registration_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

struct NativeWaterSceneRegistrationRoute {
    std::uint64_t slot;
    std::uint64_t original;

    bool operator==(const NativeWaterSceneRegistrationRoute&) const = default;
};

std::optional<NativeWaterSceneRegistrationRoute> inspect_native_water_scene_registration_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

std::optional<NativeWaterAttachmentRegistration> match_native_water_mesh_scene_call(
    std::uint64_t image, std::uint64_t caller, std::uint64_t mesh, std::uint64_t scene,
    std::uint64_t attachment, std::uint8_t flag0, std::uint8_t flag1) noexcept;

std::optional<std::uint64_t> read_native_water_mesh_registration_parent(
    std::uint64_t image, std::uint64_t return_slot, NativeRangeReader read, void* context) noexcept;

// A serialized observer for one selected Mesh slot. Select and current
// require fresh Scene and resource observations from the callback owner.
class NativeWaterAttachmentLifetimeTrace {
public:
    explicit NativeWaterAttachmentLifetimeTrace(NativeWaterAttachmentRole role) noexcept : role_(role) {}

    std::optional<ObservedWaterAttachment> select(const ObservedWaterSource& source,
                                                  NativeWaterAttachmentCopy copy) noexcept;
    std::optional<std::uint64_t> active_generation() const noexcept;
    // An identity witness for retirement and later fresh-copy matching.
    std::optional<ObservedWaterAttachment> observed() const noexcept { return active_; }
    std::optional<ObservedWaterAttachment> current(const ObservedWaterSource& source,
                                                   const NativeWaterAttachmentCopy& copy) const noexcept;
    bool retire(std::uint32_t rva, std::uint64_t receiver) noexcept;
    void report_loss() noexcept;

private:
    const NativeWaterAttachmentRole role_;
    std::uint64_t generation_ = 0;
    std::optional<ObservedWaterAttachment> active_;
};

struct NativeWaterTokenWriteCopy {
    // The collector witnesses this instruction executing before copying.
    std::uint32_t executed_store_rva;
    std::uint64_t attachment_generation;
    // Issued once for the native factory invocation that reached this store.
    std::uint64_t creation_id;
    std::uint64_t factory_result;
    CopiedNativeBytes attachment;
    // Summer only. Copy the single entry just appended, at its native address.
    CopiedNativeBytes appended_token;
};

struct ObservedWaterToken {
    ObservedWaterAttachment attachment;
    std::uint64_t token;
    std::uint64_t creation_id;

    bool operator==(const ObservedWaterToken&) const = default;
};

// Match one token store from the same attachment lifetime. A matching token
// is an opaque identity for a later owner check.
std::optional<ObservedWaterToken> match_native_water_token_write(
    const ObservedWaterAttachment& selected, const NativeWaterTokenWriteCopy& copy) noexcept;

// An identity issued after the native initializer publishes its World.
// It contains no borrowed bytes and is not a protected membership copy.
struct NativeWaterWorldIdentity {
    std::uint64_t address;
    std::uint64_t generation;

    bool operator==(const NativeWaterWorldIdentity&) const = default;
};

struct NativePhysicsWorldCopy {
    // One collector-issued generation per native world lifetime.
    std::uint64_t generation;
    CopiedNativeBytes context_slot;
    CopiedNativeBytes context;
    CopiedNativeBytes fallback_slot;
    CopiedNativeBytes world;
};

inline constexpr std::uint32_t water_world_initialize = 0x3ce9ad0;
inline constexpr std::uint32_t water_world_initialized = 0x3ceafe1;
inline constexpr std::uint32_t water_world_teardown_call = 0x3ce9162;
inline constexpr std::uint32_t water_world_context_delete_call = 0x3d25bb8;

struct NativeWaterWorldLifecycleBoundary {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t receiver;
    std::uint32_t thread = 0;
};

struct NativeWaterWorldOwnerCopy {
    CopiedNativeBytes published_owner;
    CopiedNativeBytes owner;
    CopiedNativeBytes context_link;
    NativePhysicsWorldCopy physics;
};

struct NativeWaterWorldOwnerStorage {
    std::array<std::uint8_t, 8> published_owner, owner, context_link, context_slot, fallback_slot;
    std::array<std::uint8_t, 0x68> context;
    std::array<std::uint8_t, 0x28> world;
};

// Call only while the native callback owner protects the World and context.
// The returned views are valid while the supplied storage remains unchanged.
std::optional<NativeWaterWorldOwnerCopy> copy_native_water_world_owner(
    std::uint64_t image, std::uint64_t owner, NativeRangeReader read, void* context,
    NativeWaterWorldOwnerStorage& storage) noexcept;

bool matches_native_water_world_lifecycle_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

struct NativeWaterWorldInitializerRoute {
    std::uint64_t slot;
    std::uint64_t original;

    bool operator==(const NativeWaterWorldInitializerRoute&) const = default;
};

std::optional<NativeWaterWorldInitializerRoute> inspect_native_water_world_initializer_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

struct NativeWaterWorldOwnerRoute {
    NativeWaterWorldInitializerRoute initialize;
    std::uint64_t destroy_slot;
    std::uint64_t destroy_original;
    std::uint64_t initialize_return;

    bool operator==(const NativeWaterWorldOwnerRoute&) const = default;
};

std::optional<NativeWaterWorldOwnerRoute> inspect_native_water_world_owner_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

struct NativeWaterWorldInitializerInvocation {
    std::uint64_t marker;
    std::uint64_t receiver;
    std::uint32_t thread;

    bool operator==(const NativeWaterWorldInitializerInvocation&) const = default;
};

struct NativeWaterGuardedBodyReturn;

struct NativeWaterGuardedBodyWorldStorage {
    std::array<std::uint8_t, 8> context_slot, fallback_slot;
    std::array<std::uint8_t, 0x68> context;
    std::array<std::uint8_t, 0x128> world;
};

// Serialized callbacks from the qualified lifecycle sites. Copies must be
// owned by the caller for the current observation. A generation describes
// the observed lifetime and does not retain any native object or byte range.
class NativeWaterWorldLifetimeTrace {
public:
    explicit NativeWaterWorldLifetimeTrace(std::uint64_t image) noexcept : image_(image) {}

    bool begin(NativeWaterWorldLifecycleBoundary event) noexcept;
    bool complete(NativeWaterWorldLifecycleBoundary event, const NativeWaterWorldOwnerCopy& copy) noexcept;
    bool capture_completed(NativeWaterWorldLifecycleBoundary event, NativeRangeReader read, void* context) noexcept;
    bool begin_initializer(NativeWaterWorldInitializerInvocation invocation) noexcept;
    bool complete_initializer(NativeWaterWorldInitializerInvocation invocation, std::uint8_t result,
                              NativeRangeReader read, void* context) noexcept;
    bool retire(NativeWaterWorldLifecycleBoundary event) noexcept;
    bool retire_owner(std::uint64_t receiver) noexcept;
    void report_loss() noexcept;

    // Sample the generation before collecting fresh owner/world copies.
    std::optional<std::uint64_t> active_generation() const noexcept;
    std::optional<NativeWaterWorldIdentity> identity(std::uint64_t receiver) const noexcept;
    std::optional<NativePhysicsWorldCopy> current(std::uint64_t sampled_generation,
                                                  const NativeWaterWorldOwnerCopy& copy) const noexcept;
    // Call only inside a native scope that protects the current owner and world.
    // A matching receiver alone does not supply that protection.
    std::optional<NativePhysicsWorldCopy> copy_current(
        std::uint64_t receiver, NativeRangeReader read, void* context,
        NativeWaterWorldOwnerStorage& storage) const noexcept;
    // Only use at the mapped body getter return. The frame and shared scope
    // must qualify before reading the live default World header.
    std::optional<NativePhysicsWorldCopy> copy_guarded_body_world(
        NativeWaterWorldIdentity expected, NativeWaterGuardedBodyReturn event, NativeRangeReader read, void* context,
        NativeWaterGuardedBodyWorldStorage& storage) const noexcept;

private:
    static bool matches_pending(NativeWaterWorldLifecycleBoundary begin, NativeWaterWorldLifecycleBoundary end) noexcept;
    bool start() noexcept;
    bool publish(const NativeWaterWorldOwnerCopy& copy) noexcept;

    struct World {
        std::uint64_t owner;
        std::uint64_t context;
        std::uint64_t address;
    };
    const std::uint64_t image_;
    std::uint64_t generation_ = 0;
    std::optional<NativeWaterWorldLifecycleBoundary> pending_;
    std::optional<NativeWaterWorldInitializerInvocation> invocation_;
    std::optional<World> active_;
};

struct NativeWaterFactoryCopy {
    std::uint32_t creation_return_rva;
    std::uint64_t receiver;
    std::uint64_t factory_token;
    // The originating attachment captured in the same native creation call chain.
    std::uint64_t attachment;
    std::uint64_t attachment_generation;
    std::uint64_t creation_id;
};

struct BoundNativeWaterToken {
    ObservedWaterToken token;
    std::uint64_t world;
    std::uint64_t world_generation;

    bool operator==(const BoundNativeWaterToken&) const = default;
};

// Bind a witnessed token store to the world that actually produced it.
std::optional<BoundNativeWaterToken> bind_native_water_factory_world(
    const ObservedWaterToken& token, const NativeWaterFactoryCopy& factory,
    const NativePhysicsWorldCopy& world) noexcept;

struct NativeWaterOwnedTokenCopy {
    CopiedNativeBytes attachment;
    // Summer only. The native index and a copy of that exact entry.
    std::uint32_t entry_index;
    CopiedNativeBytes entry;
};

// Revalidate a stored factory token against fresh lifetime and storage
// copies before supplying it to a native support or membership observer.
std::optional<BoundNativeWaterToken> current_native_water_token(
    const BoundNativeWaterToken& token, const ObservedWaterAttachment& attachment,
    const NativePhysicsWorldCopy& world, const NativeWaterOwnedTokenCopy& copy) noexcept;

inline constexpr std::uint32_t water_cold_factory_call = 0x3a03ba4;
inline constexpr std::uint32_t water_cold_alternate_factory_call = 0x3a0413e;
inline constexpr std::uint32_t water_summer_factory_call = 0x3a316aa;
inline constexpr std::uint32_t water_cold_token_store = 0x3a03ba9;
inline constexpr std::uint32_t water_cold_alternate_token_store = 0x3a04143;
inline constexpr std::uint32_t water_summer_token_store = 0x3a316f0;
inline constexpr std::uint32_t water_summer_count_increment = 0x3a316f4;
inline constexpr std::uint32_t water_factory_proxy_capture = 0x39e2a90;
inline constexpr std::uint32_t water_factory_world_capture = 0x3505a76;
inline constexpr std::uint32_t water_factory_proxy_call = 0x39e2a97;
inline constexpr std::uint32_t water_factory_proxy_return = 0x39e2a9a;
inline constexpr std::uint32_t water_factory_world_call = 0x3505a7d;
inline constexpr std::uint32_t water_factory_world_return = 0x3505a80;
inline constexpr std::uint32_t water_factory_world_entry = 0x4532c80;

struct NativeWaterFactoryAttachmentScope {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t attachment;
    std::uint64_t scene;
};

// Verify the factory's inner native calls and locate the active Scene
// entry return word. The caller must still identify the Mesh parent.
std::optional<std::uint64_t> read_native_water_factory_scene_return_slot(
    std::uint64_t image, NativeWaterFactoryAttachmentScope scope, NativeRangeReader read, void* context) noexcept;


struct NativeWaterFactoryFrame {
    std::uint64_t output = 0;
    std::uint64_t caller_return = 0;
    std::uint64_t cold_builder_return = 0;
    std::uint64_t world_address = 0;
};

struct NativeWaterFactoryDispatch {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t receiver;
    std::uint64_t target;
    std::uint64_t output;
    CopiedNativeBytes caller_return;
    CopiedNativeBytes cold_builder_return;
};

struct NativeWaterFactoryResult {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t returned_pointer;
    CopiedNativeBytes output;
};

bool matches_native_water_factory_route(std::uint64_t image, NativeRangeReader read, void* context) noexcept;

struct NativeWaterWorldFactoryRoute {
    std::uint64_t slot;
    std::uint64_t original;
    std::uint64_t caller_return;

    bool operator==(const NativeWaterWorldFactoryRoute&) const = default;
};

std::optional<NativeWaterWorldFactoryRoute> inspect_native_water_world_factory_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

// Validate the typed invocation while the original proxy caller is active.
// The returned address is the proxy's pre-call stack pointer.
std::optional<std::uint64_t> match_native_water_world_factory_invocation(
    std::uint64_t image, std::uint64_t caller_return, std::uint64_t return_slot,
    std::uint64_t output, std::uint64_t descriptor, std::uint64_t requested_token) noexcept;

// One in-flight creation on a serialized observer. Dispatch copies come from
// the live call frame and the store is witnessed executing. At dispatch and
// store, the World identity comes from the current native initializer record.
// Attachment copies remain scoped to the game owner at both observations.
class NativeWaterFactoryTrace {
public:
    explicit NativeWaterFactoryTrace(std::uint64_t image) noexcept : image_(image) {}

    bool begin(std::uint32_t rva, std::uint64_t stack, std::uint64_t attachment,
               const ObservedWaterAttachment& selected) noexcept;
    // These addresses are available only for the next exact native frame.
    std::optional<NativeWaterFactoryFrame> frame(std::uint32_t rva, std::uint64_t stack) const noexcept;
    bool dispatch_proxy(const NativeWaterFactoryDispatch& event) noexcept;
    bool dispatch_world(const NativeWaterFactoryDispatch& event, NativeWaterWorldIdentity world) noexcept;
    bool receive(const NativeWaterFactoryResult& result) noexcept;
    std::optional<BoundNativeWaterToken> store(std::uint64_t stack, const ObservedWaterAttachment& current,
                                              NativeWaterTokenWriteCopy copy, NativeWaterWorldIdentity world) noexcept;
    void report_loss() noexcept { pending_.reset(); }

private:
    enum class Stage { proxy_call, world_call, world_return, proxy_return, store };

    struct Pending {
        ObservedWaterAttachment selected;
        std::uint32_t store_rva;
        std::uint32_t proxy_caller;
        std::uint64_t root_stack;
        std::uint64_t proxy_stack;
        std::uint64_t world_stack;
        std::uint64_t world_receiver = 0;
        std::uint64_t world_generation = 0;
        std::uint64_t token = 0;
        Stage stage = Stage::proxy_call;
    };

    const std::uint64_t image_;
    std::uint64_t creation_ = 0;
    std::optional<Pending> pending_;
};

struct NativeWaterHandleResolution {
    std::uint32_t resolver_return_rva;
    std::uint64_t receiver;
    std::uint64_t token_argument;
    std::uint32_t handle;
    bool resolved;
};

struct NativeWaterMembershipCopy {
    std::uint32_t predicate_entry_rva;
    std::uint64_t receiver;
    std::uint64_t token_argument;
    bool predicate_result;
    // Only indirect tokens use the world-local resolver.
    std::optional<NativeWaterHandleResolution> resolution;
    CopiedNativeBytes page_pointer;
    CopiedNativeBytes body;
};

enum class NativeWaterMembership { absent, present, active };

struct NativeWaterMembershipRoute {
    std::array<std::uint64_t, 2> presence_slots;
    std::array<std::uint64_t, 2> active_slots;
    std::uint64_t presence_entry;
    std::uint64_t active_entry;
    std::array<std::uint32_t, 3> presence_returns;
    std::uint32_t active_return;
    std::array<std::uint64_t, 2> body_slots;
    std::uint64_t body_entry;
    std::uint32_t body_return;

    bool operator==(const NativeWaterMembershipRoute&) const = default;
};

// Qualify the native callback tables and consumers from bounded image copies.
// This function neither installs callbacks nor acquires a world lifetime.
std::optional<NativeWaterMembershipRoute> inspect_native_water_membership_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

struct NativeWaterGuardedPresenceCall {
    std::uint64_t return_slot;
    std::uint64_t tls_vector;
    std::uint64_t receiver;
};

// Verify the default world's fresh shared gate at this specific native
// presence call. This identifies the guard and receiver, not body lifetime.
bool matches_native_water_guarded_presence(
    std::uint64_t image, NativeWaterGuardedPresenceCall call, NativeRangeReader read, void* context) noexcept;

// Decode the verified concrete predicates from a single owned observation.
// An absent result describes membership at this observation.
std::optional<NativeWaterMembership> match_native_water_membership(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& copy,
    const NativePhysicsWorldCopy& world) noexcept;

struct NativeWaterMembershipSnapshot {
    CopiedNativeBytes resolver;
    // Indirect tokens use consecutive probe buckets in native lookup order.
    std::span<const CopiedNativeBytes> buckets;
    CopiedNativeBytes page_pointer;
    CopiedNativeBytes body;
};

// Decode copies taken together while the caller owns the resolver and body
// lifetimes. A missing or incomplete indirect lookup supplies no membership.
// The result describes this copy only.
std::optional<NativeWaterMembership> read_copied_native_water_membership(
    const BoundNativeWaterToken& token, const NativeWaterMembershipSnapshot& snapshot,
    const NativePhysicsWorldCopy& world) noexcept;

struct NativeWaterGuardedPresenceResult {
    NativeWaterGuardedPresenceCall call;
    std::uint64_t token_argument;
    bool present;
};

// Replay a direct-token result against a protected copy provider. The current
// binding, world copy and all provider ranges must belong to the same native
// observation. The guard check alone cannot supply that lifetime.
std::optional<NativeWaterMembership> replay_guarded_native_water_membership(
    const BoundNativeWaterToken& expected, const std::optional<BoundNativeWaterToken>& current,
    const NativePhysicsWorldCopy& world, NativeWaterGuardedPresenceResult result,
    NativeRangeReader read, void* context) noexcept;

inline constexpr std::uint32_t guarded_water_body_return = 0x35151e7;

struct NativeWaterGuardedBodyReturn {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t tls_block;
    std::uint64_t token_argument;
    std::uint64_t body;
};

// Check the mapped call chain, its TLS and shared scope, and the body getter.
// This supplies the instruction contract for a detached or installed observer.
bool matches_native_water_guarded_body_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

// Read one page slot and one body row only after the current token and exact
// guarded lookup are qualified. The caller owns the protected world and row
// ranges for this callback, including the current generation. The handle
// comes from the preceding successful presence check in the same lookup.
std::optional<NativeWaterMembership> capture_guarded_native_water_body(
    const BoundNativeWaterToken& expected, const std::optional<BoundNativeWaterToken>& current,
    const NativePhysicsWorldCopy& world, NativeWaterGuardedBodyReturn result, std::uint32_t observed_handle,
    NativeRangeReader read, void* context) noexcept;

struct NativeWaterQueuedRemovalCopy {
    std::uint32_t dispatch_call_rva;
    std::uint64_t receiver;
    std::uint64_t target;
    std::uint64_t token_argument;
    std::uint32_t token_count;
    std::uint32_t lane;
    CopiedNativeBytes record;
};

// Identify one opcode-3 command dispatched by the game to the bound world.
// The record supplies request identity. An actual row change is separate.
bool matches_native_water_queued_removal(const BoundNativeWaterToken& token,
                                         const NativePhysicsWorldCopy& world,
                                         const NativeWaterQueuedRemovalCopy& copy) noexcept;

struct NativeWaterQueuedRemovalRoute {
    std::uint64_t slot;
    std::uint64_t original;

    bool operator==(const NativeWaterQueuedRemovalRoute&) const = default;
};

// Qualify the default factory table and normal queue call chain on the pinned
// image. This only inspects the image and never installs a callback.
std::optional<NativeWaterQueuedRemovalRoute> inspect_native_water_queued_removal_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

struct NativeWaterQueuedRemovalScope {
    // Entry return slot of the concrete removal callback, before its prologue.
    std::uint64_t return_slot;
    std::uint64_t tls_vector;

    bool operator==(const NativeWaterQueuedRemovalScope&) const = default;
};

// Identify the normal mode-zero queue call under its outer exclusive scope.
// The provider owns the copied ranges. This witness is not row lifetime or
// evidence that the removal took effect.
bool matches_native_water_queued_removal_scope(
    const BoundNativeWaterToken& token, const NativePhysicsWorldCopy& world,
    const NativeWaterQueuedRemovalCopy& command, NativeWaterQueuedRemovalScope scope,
    NativeRangeReader read, void* context) noexcept;

inline constexpr std::uint32_t active_shape_predicate_entry = 0x3ccff96;
inline constexpr std::uint32_t active_shape_predicate_row = 0x3cd0016;
inline constexpr std::uint32_t active_shape_return_positive = 0x3cbcd79;
inline constexpr std::uint32_t active_shape_return_negative = 0x3cbce8d;

struct NativeWaterActivePredicateEntry {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t receiver;
    std::uint64_t token_argument;
};

struct NativeWaterActivePredicateResult {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t receiver;
    std::uint64_t page;
    std::uint64_t row_offset;
    std::uint32_t page_index;
    std::uint32_t handle;
};

struct NativeWaterActiveShapeReturn {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t receiver;
    std::uint8_t al;
};

struct ObservedNativeWaterRow {
    std::uint64_t body;
    std::uint32_t handle;

    bool operator==(const ObservedNativeWaterRow&) const = default;
};

// One synchronous forwarding call. The caller supplies fresh, protected
// membership copies before and after forwarding, plus the original caller
// frame. No native ranges are retained across the call.
class NativeWaterQueuedRemovalTrace {
public:
    NativeWaterQueuedRemovalTrace() = default;
    NativeWaterQueuedRemovalTrace(const NativeWaterQueuedRemovalTrace&) = delete;
    NativeWaterQueuedRemovalTrace& operator=(const NativeWaterQueuedRemovalTrace&) = delete;

    bool begin(const BoundNativeWaterToken& token, const NativePhysicsWorldCopy& world,
               const NativeWaterQueuedRemovalCopy& command, NativeWaterQueuedRemovalScope scope,
               const NativeWaterMembershipSnapshot& membership, NativeRangeReader read, void* context) noexcept;
    std::optional<ObservedNativeWaterRow> finish(
        const BoundNativeWaterToken& current, const NativePhysicsWorldCopy& world,
        const NativeWaterQueuedRemovalCopy& command, NativeWaterQueuedRemovalScope scope,
        const NativeWaterMembershipSnapshot& membership, NativeRangeReader read, void* context) noexcept;
    void report_loss() noexcept { pending_.reset(); }

private:
    struct Pending {
        BoundNativeWaterToken token;
        NativeWaterQueuedRemovalScope scope;
        ObservedNativeWaterRow row;
        std::uint64_t record;
        std::uint32_t lane;
    };
    std::optional<Pending> pending_;
};

struct NativeWaterRemovalArguments {
    void* receiver;
    const std::uint64_t* tokens;
    std::int32_t count;
    std::uint32_t lane;
};

struct NativeWaterQueuedRemovalRequest {
    std::uint64_t receiver;
    std::uint64_t token;
    std::uint32_t lane;

    bool operator==(const NativeWaterQueuedRemovalRequest&) const = default;
};

// The ordinary interpreter owns this single command until the slot returns.
// Copy it only after the stack and exclusive scope match. A request does not
// establish body membership or deactivation.
std::optional<NativeWaterQueuedRemovalRequest> read_native_water_queued_removal_request(
    std::uint64_t image, NativeWaterRemovalArguments arguments, NativeWaterQueuedRemovalScope scope,
    NativeRangeReader read, void* context) noexcept;

enum class NativeWaterRemovalPhase { entry, returned };

struct NativeWaterRemovalObservation {
    const BoundNativeWaterToken& token;
    const NativePhysicsWorldCopy& world;
    const NativeWaterQueuedRemovalCopy& command;
    const NativeWaterMembershipSnapshot& membership;
};

using NativeWaterRemovalMethod = void(void*, const std::uint64_t*, std::int32_t, std::uint32_t);
using NativeWaterRemovalCopySource = std::optional<NativeWaterRemovalObservation> (*)(
    void*, NativeWaterRemovalPhase, NativeWaterRemovalArguments, NativeWaterQueuedRemovalScope) noexcept;

// The native slot owner supplies the original method and protected copies.
// Always forward the original four arguments once. A missing observation
// suppresses the replay only. This function does not install a slot.
std::optional<ObservedNativeWaterRow> forward_native_water_removal(
    NativeWaterRemovalMethod& original, NativeWaterRemovalArguments arguments, NativeWaterQueuedRemovalScope scope,
    NativeWaterRemovalCopySource copies, NativeRangeReader read, void* context);

struct ObservedNativeWaterActiveCheck {
    std::uint64_t receiver;
    std::uint64_t key;
    std::optional<ObservedNativeWaterRow> row;
    std::optional<BoundNativeWaterToken> token;
};

struct ObservedNativeWaterActiveBody {
    BoundNativeWaterToken token;
    std::uint64_t body;
    std::uint32_t handle;
};

// One trace per observing thread. The collector supplies every predicate
// entry and either terminal branch, and reports missed events as loss.
// The active result describes the native check at that point in time.
class NativeWaterActiveBodyTrace {
public:
    NativeWaterActiveBodyTrace() = default;
    NativeWaterActiveBodyTrace(const NativeWaterActiveBodyTrace&) = delete;
    NativeWaterActiveBodyTrace& operator=(const NativeWaterActiveBodyTrace&) = delete;

    bool begin(NativeWaterActivePredicateEntry entry, const BoundNativeWaterToken& token) noexcept;
    std::optional<ObservedNativeWaterActiveBody> finish(
        NativeWaterActivePredicateResult result, const std::optional<BoundNativeWaterToken>& current) noexcept;
    bool begin_shape(NativeWaterActivePredicateEntry entry, const BoundNativeWaterToken& token,
                     NativeRangeReader read, void* context) noexcept;
    // The raw shape observation carries register values only. It does
    // not establish the world generation or extend a native lifetime.
    bool begin_shape(NativeWaterActivePredicateEntry entry, std::uint64_t image,
                     NativeRangeReader read, void* context) noexcept;
    bool capture_shape_row(NativeWaterActivePredicateResult row) noexcept;
    std::optional<ObservedNativeWaterActiveCheck> finish_shape_check(
        NativeWaterActiveShapeReturn result, const std::optional<BoundNativeWaterToken>& current) noexcept;
    std::optional<ObservedNativeWaterActiveBody> finish_shape(
        NativeWaterActiveShapeReturn result, const std::optional<BoundNativeWaterToken>& current) noexcept;
    void report_loss() noexcept { pending_.reset(); }

private:
    struct Pending {
        NativeWaterActivePredicateEntry entry;
        std::optional<BoundNativeWaterToken> token;
        std::optional<NativeWaterActivePredicateResult> shape_row;
    };
    bool begin_shape(NativeWaterActivePredicateEntry entry, std::uint64_t image,
                     std::optional<BoundNativeWaterToken> token, NativeRangeReader read, void* context) noexcept;
    std::optional<Pending> pending_;
};

struct NativeWaterBodyDeactivationEntry {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t receiver;
    std::uint64_t batch_entry;
    std::uint32_t handle;
};

struct NativeWaterBodyDeactivationStore {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t receiver;
    std::uint64_t batch_entry;
    std::uint64_t body;
    std::uint32_t row_index;
};

struct ObservedNativeWaterBodyDeactivation {
    std::uint64_t world;
    std::uint64_t body;
    std::uint32_t handle;

    bool invalidates(const ObservedNativeWaterActiveBody& active) const noexcept;
};

// One trace per observing thread. Feed the complete batch loop in native
// order and report lost events. Consume the result before the native store.
class NativeWaterBodyDeactivationTrace {
public:
    NativeWaterBodyDeactivationTrace() = default;
    NativeWaterBodyDeactivationTrace(const NativeWaterBodyDeactivationTrace&) = delete;
    NativeWaterBodyDeactivationTrace& operator=(const NativeWaterBodyDeactivationTrace&) = delete;

    bool begin(NativeWaterBodyDeactivationEntry entry) noexcept;
    std::optional<ObservedNativeWaterBodyDeactivation> before_store(NativeWaterBodyDeactivationStore store) noexcept;
    void report_loss() noexcept { pending_.reset(); }

private:
    std::optional<NativeWaterBodyDeactivationEntry> pending_;
};

struct NativeWaterShapeMassDispatchCopy {
    std::uint32_t active_return_rva;
    std::uint32_t body_return_rva;
    std::uint32_t dispatch_call_rva;
    std::uint64_t body_receiver;
    std::uint64_t body_token_argument;
    std::uint64_t returned_body;
    std::uint64_t shape_argument;
    std::uint64_t dispatch_target;
    std::optional<NativeWaterHandleResolution> body_resolution;
    CopiedNativeBytes shape;
    CopiedNativeBytes dispatch_table_slot;
    CopiedNativeBytes dispatch_entry;
};

struct ObservedWaterShapeMassDispatch {
    BoundNativeWaterToken token;
    std::uint32_t handle;
    std::uint64_t body;
    std::uint64_t shape;
    std::uint8_t shape_type;
    std::uint64_t target;
};

// The caller supplies one native invocation and copies taken under its
// lifetime guard. This identifies a mass-property dispatch input.
std::optional<ObservedWaterShapeMassDispatch> match_native_water_shape_mass_dispatch(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativeWaterShapeMassDispatchCopy& copy, const NativePhysicsWorldCopy& world) noexcept;

struct ObservedWaterBodyPose {
    ObservedWaterShapeMassDispatch shape;
    // World-space directions of the body's local X, Y and Z axes.
    std::array<std::array<double, 3>, 3> basis;
    std::array<double, 3> translation;
};

// Reads the body pose from the same active row as the matched shape. The
// translation preserves both stored parts of the native precise transform.
std::optional<ObservedWaterBodyPose> match_native_water_body_pose(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativeWaterShapeMassDispatchCopy& copy, const NativePhysicsWorldCopy& world) noexcept;

struct NativeWaterSurfaceHitCopy {
    std::uint32_t query_return_rva;
    std::uint32_t converter_return_rva;
    std::uint32_t classification_return_rva;
    std::uint32_t shape_return_rva;
    std::uint32_t body_return_rva;
    bool hit;
    std::uint32_t classification;
    std::uint64_t query_receiver;
    std::uint64_t classification_receiver;
    std::uint64_t classified_key;
    std::uint64_t query_output;
    std::uint64_t converter_input;
    std::uint64_t converter_output;
    std::uint64_t body_receiver;
    std::uint64_t body_key;
    std::uint64_t returned_body;
    std::uint64_t returned_top_shape;
    std::optional<NativeWaterHandleResolution> body_resolution;
    CopiedNativeBytes raw_hit;
    CopiedNativeBytes converted_hit;
    CopiedNativeBytes origin;
};

struct ObservedWaterSurfaceHit {
    BoundNativeWaterToken token;
    std::uint32_t handle;
    std::uint64_t body;
    std::uint64_t top_shape;
    std::array<float, 3> world_position;
};

// Copies come from one guarded query and its classification. The caller
// retains the native lifetimes. The position is from the first hit before
// the clearance query, in the converted packet's world coordinate frame.
std::optional<ObservedWaterSurfaceHit> match_native_water_surface_hit(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativeWaterSurfaceHitCopy& copy, const NativePhysicsWorldCopy& world) noexcept;

struct NativeSelectedPlayerCopy {
    CopiedNativeBytes actor;
    CopiedNativeBytes session_slot;
    CopiedNativeBytes session;
    CopiedNativeBytes actor_manager;
    CopiedNativeBytes selected_user;
};

inline constexpr std::uint32_t selected_player_guard_call = 0x5e21b6;
inline constexpr std::uint32_t selected_player_guard_return = 0x5e21bb;

struct NativeSelectedActorGuardCall {
    std::uint32_t rva;
    std::uint64_t stack;
    // RCX, RAX and RDX at the guard construction call.
    std::uint64_t actor;
    std::uint64_t selected_user;
    std::uint64_t guard_argument;
};

struct NativeSelectedActorGuardReturn {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t returned_guard;
};

struct ObservedNativeSelectedActor {
    std::uint64_t actor;
    std::uint64_t selected_user;
};

struct NativeSelectedActorRetentionRoute {
    std::array<std::uint64_t, 3> slots;
    std::uint64_t entry;
    std::uint32_t retain_return;
    std::uint32_t selection_return;

    bool operator==(const NativeSelectedActorRetentionRoute&) const = default;
};

std::optional<NativeSelectedActorRetentionRoute> inspect_native_selected_actor_retention_route(
    std::uint64_t image, NativeRangeReader read, void* context) noexcept;

inline constexpr std::uint64_t selected_actor_retention_parent_offset = 0x40;

struct NativeSelectedActorRetainedCall {
    // Address of the return word at entry to the virtual retain callback.
    std::uint64_t return_slot;
    std::uint64_t actor;
    std::uint32_t operation;
    std::uint32_t mask;
    std::uint8_t answer;
};

// Observe the accepted retain while the original lookup guard is still live.
// The result describes that selected invocation and carries no later lifetime.
std::optional<ObservedNativeSelectedActor> match_native_selected_actor_retained_call(
    std::uint64_t image, const NativeSelectedActorRetentionRoute& route,
    NativeSelectedActorRetainedCall call, NativeRangeReader read, void* context) noexcept;

// One instance per observing thread. Match the call after the game's
// selection check and finish synchronously while both actor guards are live.
// The result describes that invocation and does not pin selection or actor
// lifetime after the return callback.
class NativeSelectedActorTrace {
public:
    NativeSelectedActorTrace() = default;
    NativeSelectedActorTrace(const NativeSelectedActorTrace&) = delete;
    NativeSelectedActorTrace& operator=(const NativeSelectedActorTrace&) = delete;

    bool begin(NativeSelectedActorGuardCall call) noexcept;
    std::optional<ObservedNativeSelectedActor> finish(
        std::uint64_t image, NativeSelectedActorGuardReturn result, NativeRangeReader read, void* context) noexcept;
    void report_loss() noexcept { pending_.reset(); }

private:
    std::optional<NativeSelectedActorGuardCall> pending_;
};

struct NativePlayerWaterSurfaceHitCopy {
    std::uint32_t fallback_return_rva;
    std::uint64_t fallback_receiver;
    std::uint32_t main_player_guard_return_rva;
    std::uint64_t main_player_guard_receiver;
    NativeWaterSurfaceHitCopy hit;
    CopiedNativeBytes status;
    CopiedNativeBytes actor_context;
    NativeSelectedPlayerCopy player;
    CopiedNativeBytes main_player_guard;
};

// The caller supplies the first hit nested in this status invocation and the
// matching selected-player witness, copied while the lifetimes are protected.
// This qualifies ownership for replay. It makes no locomotion decision.
std::optional<ObservedWaterSurfaceHit> match_native_player_water_surface_hit(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativePlayerWaterSurfaceHitCopy& copy, const NativePhysicsWorldCopy& world) noexcept;

struct NativeWaterClearanceCopy {
    std::uint64_t invocation;
    std::uint32_t query_return_rva;
    std::uint64_t receiver;
    std::uint64_t input_packet;
    std::uint64_t output_packet;
    std::uint8_t returned_al;
};

struct NativePlayerWaterFallbackCopy {
    // The collector associates the preserved first hit, second query, and
    // return stores with one protected fallback invocation.
    std::uint64_t invocation;
    NativePlayerWaterSurfaceHitCopy first;
    std::uint64_t first_query_input;
    NativeWaterClearanceCopy clearance;
    std::uint64_t completion_invocation;
    std::uint32_t after_output_stores_rva;
    std::uint8_t returned_al;
    // R8 and R9 from fallback entry. RDX is a separate input vector.
    std::uint64_t position_argument;
    std::uint64_t success_argument;
    CopiedNativeBytes position;
    CopiedNativeBytes success;
};

struct ObservedPlayerWaterFallback {
    ObservedWaterSurfaceHit first;
    std::uint64_t position_output;
    std::uint64_t success_output;
};

// Match one completed selected-player fallback. Copy the first hit before
// the clearance query reuses its packet. The result is a native contact
// observation and carries no AI, swimming, or footing decision.
std::optional<ObservedPlayerWaterFallback> match_native_player_water_fallback(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativePlayerWaterFallbackCopy& copy, const NativePhysicsWorldCopy& world) noexcept;

struct NativeWaterCorrectionGateCopy {
    std::uint32_t predicate_return_rva;
    std::uint64_t receiver;
    std::uint8_t returned_al;
    CopiedNativeBytes movement;
    CopiedNativeBytes context;
    CopiedNativeBytes status_owner;
    CopiedNativeBytes physics;
};

// Decode the cached-status branch of the exact position-correction caller.
// A present false result is a blocked correction. An empty result describes
// an unqualified observation, including a status that required recomputing.
std::optional<bool> match_native_water_correction_gate(const NativeWaterCorrectionGateCopy& copy) noexcept;

struct NativeWaterCorrectionHitCopy {
    // Copy the gate and hit from the same protected correction invocation.
    NativeWaterCorrectionGateCopy gate;
    NativeWaterSurfaceHitCopy hit;
    CopiedNativeBytes enabled_flag;
    CopiedNativeBytes session_slot;
    CopiedNativeBytes session;
    CopiedNativeBytes query_owner;
};

// Identify the active body hit by the cached-gate position correction query.
// The accepted hit classes do not identify a player or prove physical support.
std::optional<ObservedWaterSurfaceHit> match_native_water_correction_hit(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativeWaterCorrectionHitCopy& copy, const NativePhysicsWorldCopy& world) noexcept;

struct NativeWaterSupportCopy {
    std::uint32_t controller_return_rva;
    std::uint32_t worker_return_rva;
    std::uint32_t publication_return_rva;
    std::uint32_t key_store_rva;
    std::uint32_t subkey_store_rva;
    std::uint64_t controller_receiver;
    std::uint64_t publication_receiver;
    std::uint64_t controller_packet;
    std::uint64_t publication_packet;
    NativeWaterSurfaceHitCopy hit;
    CopiedNativeBytes physics;
    CopiedNativeBytes controller;
    CopiedNativeBytes query_slot;
    CopiedNativeBytes result_view;
    CopiedNativeBytes result_array;
    CopiedNativeBytes contact;
    CopiedNativeBytes support;
};

struct ObservedWaterSupport {
    ObservedWaterSurfaceHit hit;
    std::uint64_t physics;
    std::uint64_t record;
    std::uint64_t key;
    std::uint32_t subkey;
};

// The collector follows one protected controller invocation through the
// selected hit and both support stores, copying the result array before it
// is released. This identifies the published support for one physics object.
std::optional<ObservedWaterSupport> match_native_water_support(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativeWaterSupportCopy& copy, const NativePhysicsWorldCopy& world) noexcept;

struct NativePlayerWaterSupportCopy {
    // Collector-issued identity and sequence within one outer physics update.
    std::uint64_t update_invocation;
    std::uint64_t publication_sequence;
    std::uint32_t scheduled_return_rva;
    std::uint32_t movement_return_rva;
    std::uint32_t physics_update_return_rva;
    std::uint32_t substep_return_rva;
    std::uint32_t step_return_rva;
    std::uint64_t scheduler_receiver;
    std::uint64_t movement_owner_receiver;
    std::uint64_t movement_receiver;
    std::uint64_t physics_receiver;
    NativeSelectedPlayerCopy player;
    CopiedNativeBytes scheduler;
    CopiedNativeBytes scheduled_actor;
    CopiedNativeBytes actor_component;
    CopiedNativeBytes movement_owner;
    CopiedNativeBytes actor_root;
    CopiedNativeBytes movement;
    NativeWaterSupportCopy support;
};

struct ObservedPlayerWaterSupport {
    ObservedWaterSupport support;
    std::uint64_t actor;
    std::uint64_t session;
    std::uint64_t selected_user;
    std::uint64_t movement_owner;
    std::uint64_t movement;
    std::uint64_t actor_root;
    std::uint64_t update_invocation;
    std::uint64_t publication_sequence;
    bool movement_actor_verified = false;
};

// Copy the selection, owner chain and one nested physics substep under
// collector-provided lifetime protection. The result is that substep's
// publication. Later substeps can publish again in the same actor update.
std::optional<ObservedPlayerWaterSupport> match_native_player_water_support(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativePlayerWaterSupportCopy& copy, const NativePhysicsWorldCopy& world) noexcept;

struct NativeWaterMovementPhysicsCopy {
    CopiedNativeBytes actor_component;
    // The native constructor installs this same root as the movement context.
    CopiedNativeBytes actor_root;
    CopiedNativeBytes movement;
};

struct NativeWaterSupportCompletionCopy {
    std::uint64_t update_invocation;
    // Counts all support publications in this update, including resets.
    std::uint64_t last_publication_sequence;
    std::uint32_t return_rva;
    std::uint64_t physics_receiver;
    CopiedNativeBytes physics;
    CopiedNativeBytes support;
    NativeWaterMovementPhysicsCopy movement;
    NativeSelectedPlayerCopy player;
};

// The completion copies, movement chain, selection and membership come from one protected observation
// at the physics return. Supply the current lifetime from the collector,
// clearing it on matching Scene removal or attachment retirement. A collector
// that missed any publication in this update must withhold the completion.
bool matches_completed_native_player_water_support(
    const ObservedPlayerWaterSupport& sample, const NativeWaterSupportCompletionCopy& completion,
    const std::optional<BoundNativeWaterToken>& current, const NativeWaterMembershipCopy& active,
    const NativePhysicsWorldCopy& world) noexcept;

inline constexpr std::uint32_t support_scheduled_call = 0x999476;
inline constexpr std::uint32_t support_scheduled_return = 0x99947b;
inline constexpr std::uint64_t support_scheduler_frame_bytes = 0x138;
inline constexpr std::uint32_t support_scheduler_first_phase_return = 0x9a0708;
inline constexpr std::uint32_t support_scheduler_second_phase_return = 0x9a073d;
inline constexpr std::uint32_t support_movement_call = 0xb08784;
inline constexpr std::uint32_t support_movement_return = 0xb08789;
inline constexpr std::uint32_t support_movement_guard_return = 0x9664cd;
inline constexpr std::uint32_t support_physics_update_call = 0x9667bb;
inline constexpr std::uint32_t support_physics_update_return = 0x9667c0;
inline constexpr std::uint32_t support_physics_return_capture = 0x9667c8;
inline constexpr std::uint32_t support_contact_call = 0x397f0db;
inline constexpr std::uint32_t support_selected_hit = 0x1311bd7;
inline constexpr std::uint32_t support_publisher_entry = 0x397f710;
inline constexpr std::uint32_t support_publisher_capture = 0x397f719;
inline constexpr std::uint32_t support_after_key_store = 0x397f9c4;
inline constexpr std::uint32_t support_subkey_store = 0x397f9d1;
inline constexpr std::uint32_t support_after_subkey_store = support_subkey_store + 6;
inline constexpr std::uint32_t support_primary_key_load = 0xb0275b;
inline constexpr std::uint32_t support_primary_key_fallback = 0xb02768;
inline constexpr std::uint32_t support_primary_key_dispatch = 0xb02777;
inline constexpr std::uint64_t support_consumer_local_bytes = 0x78;
inline constexpr std::uint64_t support_physics_frame_bytes = 0x1a0;
inline constexpr std::uint64_t support_publisher_frame_bytes = 0x58;

struct NativeWaterPhysicsBoundary {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t physics;
};

struct NativeWaterContactCall {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t physics;
    std::uint64_t packet;
};

struct NativeWaterSelectedHit {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t packet;
    std::uint64_t entries;
    std::uint64_t entry_offset;
    std::uint32_t subkey;
};

struct NativeWaterPublisherEntry {
    NativeWaterPhysicsBoundary entry;
    std::uint32_t caller_return_rva;
    std::uint64_t packet;
};

struct NativeWaterSupportStoreResult {
    NativeWaterPhysicsBoundary boundary;
    // RDI, RCX and the stored value observed after the native write.
    std::uint64_t packet;
    std::uint64_t record_register;
    std::uint64_t value;
};

// Both results are captured in order inside the pending publisher invocation.
struct NativeWaterSupportStores {
    NativeWaterSupportStoreResult key;
    NativeWaterSupportStoreResult subkey;
    bool selected_hit_matched = false;
};

struct NativeWaterSchedulerBoundary {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t scheduler;
    std::uint64_t actor_slot;
    std::uint64_t movement_owner;
    std::uint32_t phase_return = 0;
};

struct NativeWaterMovementCall {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t movement_owner;
};

struct NativeWaterMovementGuardReturn {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t movement;
    std::uint64_t actor_slot;
    std::uint64_t guard;
    std::uint64_t physics;
};

struct NativeWaterPrimaryKeyLoad {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t movement_owner;
    std::uint64_t physics;
    std::uint64_t record;
};

struct NativeWaterPrimaryKeyRead {
    std::uint32_t rva;
    std::uint32_t caller_return_rva;
    std::uint64_t stack;
    std::uint64_t movement_owner;
    std::uint64_t physics;
    std::uint64_t record;
    std::uint64_t key;
};

inline constexpr std::uint32_t support_presence_entry = 0x3ccfef6;
inline constexpr std::uint32_t support_presence_row = 0x3ccff72;
inline constexpr std::uint32_t support_presence_return = 0x3509a9a;

struct NativeWaterSupportPresenceEntry {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t receiver;
    std::uint64_t key;
};

struct NativeWaterSupportPresenceRow {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint64_t receiver;
    std::uint64_t page;
    std::uint64_t row_offset;
    std::uint32_t handle;
};

struct NativeWaterSupportPresenceReturn {
    std::uint32_t rva;
    std::uint64_t stack;
    std::uint8_t al;
};

struct WaterSupportPublicationStamp {
    std::uint64_t update;
    std::uint64_t sequence;

    bool operator==(const WaterSupportPublicationStamp&) const = default;
};

// Scalars from the game's matched key and subkey stores. The later native
// consumer can confirm the record identity and key without rereading the subkey.
struct ObservedNativeWaterSupportPublication {
    WaterSupportPublicationStamp stamp;
    std::uint64_t record;
    std::uint64_t key;
    std::uint32_t subkey;
};

struct ObservedNativeWaterSupportPresence {
    std::optional<ObservedPlayerWaterSupport> support;
    std::uint64_t guarded_actor;
    std::uint64_t receiver;
    std::uint64_t key;
    std::optional<ObservedNativeWaterRow> row;
    bool present;
    bool completed_record_verified;
    std::optional<ObservedNativeWaterSupportPublication> publication;
};

// One instance per observing thread. Native boundaries and snapshots are
// supplied by the caller. Value-only evidence carries observations through
// the scheduler call. A record copy requires a separately protected return.
class NativeWaterSupportTrace {
public:
    NativeWaterSupportTrace() = default;
    NativeWaterSupportTrace(const NativeWaterSupportTrace&) = delete;
    NativeWaterSupportTrace& operator=(const NativeWaterSupportTrace&) = delete;

    // Supply every movement call on this route before its nested physics
    // call. A missed movement call or publisher must be reported as loss.
    bool movement_call(NativeWaterMovementCall call) noexcept;
    // Copies the actor-to-owner links while the native movement guard is held.
    // Player selection requires its own native observation.
    bool capture_movement_actor(NativeWaterMovementGuardReturn event, std::uint64_t image,
                                NativeRangeReader read, void* context) noexcept;
    bool begin(NativeWaterPhysicsBoundary entry) noexcept;
    // Copy only the worker-owned result key and subkey. These are value
    // observations of native support, with no water body or lifetime claim.
    bool contact_call(NativeWaterContactCall call, std::uint64_t image,
                      NativeRangeReader read, void* context) noexcept;
    bool capture_selected_hit(NativeWaterSelectedHit event, std::uint64_t image,
                              NativeRangeReader read, void* context) noexcept;
    std::optional<WaterSupportPublicationStamp> publisher(NativeWaterPublisherEntry entry) noexcept;
    bool capture_key(NativeWaterSupportStoreResult key) noexcept;
    std::optional<NativeWaterSupportStores> capture_subkey(NativeWaterSupportStoreResult subkey) noexcept;
    bool observe(WaterSupportPublicationStamp stamp, const BoundNativeWaterToken& token,
                 const NativeWaterMembershipCopy& active, NativePlayerWaterSupportCopy copy,
                 const NativeWaterSupportStores& stores, const NativePhysicsWorldCopy& world) noexcept;
    std::optional<ObservedPlayerWaterSupport> complete(
        NativeWaterPhysicsBoundary boundary, CopiedNativeBytes physics, CopiedNativeBytes support,
        NativeWaterMovementPhysicsCopy movement, const NativeSelectedPlayerCopy& player,
        const std::optional<BoundNativeWaterToken>& current,
        const NativeWaterMembershipCopy& active, const NativePhysicsWorldCopy& world) noexcept;
    // The game may corroborate the last observed primary key after the
    // physics return, even when no protected completion copies are available.
    void complete_without_copies(NativeWaterPhysicsBoundary boundary) noexcept;
    // The caller protects the physics object and current record at this
    // return. Confirm only the final native key/subkey from the last publisher.
    bool complete_observed_record(NativeWaterPhysicsBoundary boundary, std::uint64_t image,
                                  NativeRangeReader read, void* context) noexcept;
    // The primary load must be followed by the actual dispatch. The
    // alternate load or any intervening invalidation drops the expectation.
    bool capture_primary_key_load(NativeWaterPrimaryKeyLoad load) noexcept;
    // One-shot corroboration on the native consumer's primary-key branch.
    // This does not revalidate body membership or the selected player.
    bool confirm_primary_key(NativeWaterPrimaryKeyRead read) noexcept;
    bool capture_presence_entry(NativeWaterSupportPresenceEntry entry, std::uint64_t image,
                                NativeRangeReader read, void* context) noexcept;
    bool capture_presence_row(NativeWaterSupportPresenceRow row) noexcept;
    // Presence is the game's result in the consumer call. Active membership
    // must be observed separately before treating the body as active.
    std::optional<ObservedNativeWaterSupportPresence> capture_presence_return(
        NativeWaterSupportPresenceReturn result, const std::optional<BoundNativeWaterToken>& current,
        NativeRangeReader read, void* context) noexcept;
    void report_loss() noexcept;
    // The caller observed the end of the enclosing native scheduler call.
    void end_scheduler_call() noexcept;

private:
    struct MovementActor {
        std::uint64_t actor;
        std::uint64_t movement;
        std::uint64_t physics;
    };
    std::optional<NativeWaterMovementCall> movement_;
    std::optional<MovementActor> movement_actor_;
    std::optional<NativeWaterPhysicsBoundary> entry_;
    struct PendingPrimaryKey {
        NativeWaterPrimaryKeyRead expected;
        std::optional<ObservedPlayerWaterSupport> support;
        std::uint64_t guarded_actor;
        bool loaded_primary = false;
        bool completed_record_verified = false;
        std::optional<ObservedNativeWaterSupportPublication> publication{};
    };
    struct PendingSupportPresence {
        std::optional<ObservedPlayerWaterSupport> support;
        std::uint64_t consumer_stack;
        std::uint64_t key;
        std::uint64_t guarded_actor;
        std::uint64_t image = 0;
        std::uint64_t receiver = 0;
        std::optional<ObservedNativeWaterRow> row;
        bool completed_record_verified;
        std::optional<ObservedNativeWaterSupportPublication> publication;
    };
    struct ReturnedSupport {
        std::optional<NativeWaterMovementCall> movement;
        std::optional<ObservedPlayerWaterSupport> sample;
        std::optional<ObservedNativeWaterSupportPublication> contact;
    };
    std::optional<ReturnedSupport> finish_physics_update(NativeWaterPhysicsBoundary boundary) noexcept;
    void expect_primary_key(const NativeWaterMovementCall& movement, std::uint64_t physics,
                            std::uint64_t record, std::uint64_t key, std::uint64_t guarded_actor,
                            std::optional<ObservedPlayerWaterSupport> support,
                            std::optional<ObservedNativeWaterSupportPublication> publication) noexcept;
    std::optional<PendingPrimaryKey> expected_key_read_;
    std::optional<PendingSupportPresence> pending_presence_;
    WaterSupportPublicationStamp stamp_{};
    std::optional<NativeWaterPublisherEntry> support_publisher_;
    std::optional<NativeWaterSupportStoreResult> pending_key_;
    struct ContactKey {
        std::uint64_t key;
        std::uint32_t subkey;
    };
    struct PendingContact {
        NativeWaterContactCall call;
        std::optional<ContactKey> hit;
    };
    std::optional<PendingContact> contact_;
    std::optional<ContactKey> published_contact_;
    std::optional<ObservedNativeWaterSupportPublication> stored_contact_;
    bool lost_ = false;
    std::optional<ObservedPlayerWaterSupport> sample_;
};

struct NativeActorPhysicsModeWriteCopy {
    std::uint64_t image_base;
    std::uint32_t update_return_rva;
    std::uint32_t selector_return_rva;
    std::uint32_t setter_return_rva;
    std::uint32_t store_rva;
    std::uint64_t selector_receiver;
    std::uint64_t setter_receiver;
    std::uint8_t selector_mode;
    std::uint8_t setter_mode;
    CopiedNativeBytes actor;
    CopiedNativeBytes actor_component;
    CopiedNativeBytes actor_root;
    CopiedNativeBytes movement;
    CopiedNativeBytes context;
    CopiedNativeBytes physics_before;
    CopiedNativeBytes physics_after;
};

// Match a raw mode change from one protected actor update invocation. The
// actor link qualifies ownership only. No swimming or footing state is inferred.
std::optional<std::uint8_t> match_native_actor_physics_mode_write(
    const NativeActorPhysicsModeWriteCopy& copy) noexcept;

struct NativeActorSwimabilityCacheCopy {
    std::uint64_t image_base;
    std::uint32_t query_gate_return_rva;
    std::uint32_t actor_virtual_return_rva;
    std::uint64_t actor_virtual_receiver;
    std::uint64_t query_gate_receiver;
    std::uint8_t query_gate_al;
    std::uint8_t actor_result;
    std::uint8_t condition_result;
    CopiedNativeBytes condition;
    CopiedNativeBytes actor;
    CopiedNativeBytes actor_component;
    CopiedNativeBytes actor_root;
    CopiedNativeBytes status_owner;
};

// Match the already-fresh cache branch of AICondition_CheckSwimable.
// Results 0, 1, and 2 are native condition values. A collector must supply
// copies from one protected invocation and observe the exact virtual return.
std::optional<std::uint8_t> match_native_actor_swimability_cache(
    const NativeActorSwimabilityCacheCopy& copy) noexcept;

struct NativePlayerWaterStateWriteCopy {
    // Identifies the containing actor update in a collector trace.
    std::uint64_t update_invocation;
    std::uint64_t image_base;
    std::uint32_t selected_actor_return_rva;
    std::uint32_t status_read_rva;
    std::uint32_t water_test_return_rva;
    std::uint32_t state_store_rva;
    std::uint64_t selected_actor_receiver;
    std::uint64_t water_test_actor;
    std::uint64_t water_test_receiver;
    std::uint8_t selected_actor_al;
    std::uint8_t water_test_al;
    CopiedNativeBytes actor;
    CopiedNativeBytes actor_component;
    CopiedNativeBytes actor_root;
    CopiedNativeBytes selected_user;
    CopiedNativeBytes status_before;
    CopiedNativeBytes status_after;
};

struct ObservedPlayerWaterStateWrite {
    bool previous;
    bool current;
};

// Match one selected-player status read and write in the same protected
// actor update. This result can drive a native event on change. The record
// alone carries no water body identity or ice collision state.
std::optional<ObservedPlayerWaterStateWrite> match_native_player_water_state_write(
    const NativePlayerWaterStateWriteCopy& copy) noexcept;

struct NativePlayerWaterStatusPublicationCopy {
    std::uint64_t update_invocation;
    std::uint32_t build_return_rva;
    std::uint32_t state_update_return_rva;
    std::uint32_t worker_return_rva;
    std::uint32_t guard_return_rva;
    std::uint32_t after_copy_rva;
    std::uint64_t receiver;
    CopiedNativeBytes owner;
    CopiedNativeBytes working_record;
    CopiedNativeBytes published_record;
};

struct ObservedPlayerWaterStatusPublication {
    ObservedPlayerWaterStateWrite earlier_write;
    bool published_flag;
};

// Match the direct worker and the guarded copy after it returns. The earlier
// write used the previously published record. The collector supplies one update
// identity and takes the two record copies under the publication guard.
std::optional<ObservedPlayerWaterStatusPublication> match_native_player_water_status_publication(
    const NativePlayerWaterStateWriteCopy& earlier, const NativePlayerWaterStatusPublicationCopy& copy) noexcept;

struct NativeNavigationTileReadCopy {
    std::uint64_t image_base;
    std::uint64_t level_generation;
    std::uint32_t lookup_return_rva;
    std::uint32_t sample_call_rva;
    // R11 from the native table lookup, captured in this invocation.
    std::uint32_t lookup_index;
    std::uint64_t lookup_receiver;
    std::uint64_t lookup_result;
    std::uint64_t sample_receiver;
    std::array<std::int32_t, 3> coordinates;
    CopiedNativeBytes level;
    CopiedNativeBytes tile_slot;
    CopiedNativeBytes tile;
};

struct ObservedNavigationTileRead {
    std::uint64_t image_base;
    std::uint64_t level;
    std::uint64_t level_generation;
    std::uint64_t tile;
    std::array<std::int32_t, 3> coordinates;
};

// The caller supplies a single protected lookup and its immediately following
// sample dispatch. The tile identity only qualifies the navigation read.
std::optional<ObservedNavigationTileRead> match_native_navigation_tile_read(
    const NativeNavigationTileReadCopy& copy) noexcept;

struct NativeNavigationCacheCall {
    std::uint32_t return_rva;
    std::uint64_t receiver;
    std::uint64_t coordinate_argument;
    // Zero or one for a read, the selected cell pointer for a write.
    std::uint64_t result;
};

struct NativeNavigationGenerationCopy {
    std::uint32_t level_return_rva;
    std::uint32_t provider_return_rva;
    std::uint64_t level_argument;
    std::uint64_t provider_receiver;
    std::uint64_t provider_target;
    std::uint64_t sample_argument;
    CopiedNativeBytes provider_slot;
    CopiedNativeBytes published_owner_slot;
    CopiedNativeBytes provider;
    CopiedNativeBytes sample;
};

struct NativeNavigationCacheRefreshCopy {
    std::uint64_t level_generation;
    NativeNavigationGenerationCopy generation;
    std::uint64_t write_sample_argument;
    NativeNavigationCacheCall miss;
    NativeNavigationCacheCall write;
    NativeNavigationCacheCall read;
    CopiedNativeBytes level;
    CopiedNativeBytes tile;
    CopiedNativeBytes geometry;
    CopiedNativeBytes block;
    CopiedNativeBytes coordinates;
    CopiedNativeBytes cell;
    CopiedNativeBytes generated;
    std::array<std::uint8_t, 11> returned;
};

// Match the provider, writer and reader in one protected cache refresh.
// This qualifies a navigation sample, independently of physical water contact.
bool matches_native_navigation_cache_refresh(const ObservedNavigationTileRead& tile,
                                             const NativeNavigationCacheRefreshCopy& copy) noexcept;

struct NativeNavigationCacheResetSnapshot {
    CopiedNativeBytes block;
    CopiedNativeBytes cell;
    // Native counters at tile +0xb0 and level +0x134.
    std::uint32_t tile_occupancy;
    std::uint32_t level_occupancy;
};

struct NativeNavigationCacheResetCopy {
    std::uint64_t level;
    std::uint64_t tile;
    std::uint64_t level_generation;
    NativeNavigationCacheCall clear;
    CopiedNativeBytes coordinates;
    bool require_flag_0x40;
    NativeNavigationCacheResetSnapshot before;
    NativeNavigationCacheResetSnapshot after;
};

// Match a protected single-cell clear and the next miss for that retained
// block. The caller supplies ordered copies without intervening cell writes
// or lifetime changes, and stable tile and level counts across the clear.
bool matches_native_navigation_cache_reset(const ObservedNavigationTileRead& tile,
                                           const NativeNavigationCacheResetCopy& reset,
                                           const NativeNavigationCacheRefreshCopy& refresh) noexcept;

struct NativeNavigationBoundsKeyCopy {
    std::uint32_t query_return_rva;
    std::uint32_t key_store_rva;
    std::uint32_t hit_index;
    std::uint64_t query_receiver;
    std::uint64_t query_target;
    std::uint64_t queried_body;
    std::uint64_t output_argument;
    CopiedNativeBytes owner_slot;
    CopiedNativeBytes owner;
    CopiedNativeBytes owner_context;
    // The emitted slot and output header are copied immediately after append.
    CopiedNativeBytes output;
    CopiedNativeBytes emitted_entry;
};

// Match one key emitted by the direct SIMD bounds query for an active body.
bool matches_native_navigation_bounds_key(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativePhysicsWorldCopy& world, const NativeNavigationBoundsKeyCopy& copy,
    std::uint64_t candidate_key) noexcept;

struct NativeNavigationShapeSampleCopy {
    std::uint32_t sample_return_rva;
    std::uint32_t shape_return_rva;
    std::uint32_t body_return_rva;
    std::uint64_t provider_receiver;
    std::uint64_t body_receiver;
    std::uint64_t body_key;
    std::uint64_t returned_body;
    std::uint64_t candidate_argument;
    std::uint64_t sample_argument;
    std::uint32_t candidate_index;
    CopiedNativeBytes candidates;
    CopiedNativeBytes candidate;
    CopiedNativeBytes top_shape;
    std::optional<NativeWaterHandleResolution> body_resolution;
    std::array<std::uint8_t, 11> sample_before;
    std::array<std::uint8_t, 11> sample_after;
};

// Match a changed sample byte from one guarded contributor of the same
// provider invocation. Later contributors may update that byte again.
bool matches_native_navigation_shape_sample(
    const BoundNativeWaterToken& token, const NativeWaterMembershipCopy& active,
    const NativePhysicsWorldCopy& world, const NativeNavigationGenerationCopy& generation,
    const NativeNavigationShapeSampleCopy& copy) noexcept;

struct NativeWaterRetirementRequestCopy {
    std::uint32_t cleanup_call_rva;
    std::uint64_t attachment_generation;
    std::uint64_t token_list;
    std::uint32_t token_count;
    std::uint32_t token_index;
    std::uint32_t lane;
    CopiedNativeBytes attachment;
    CopiedNativeBytes token_argument;
};

struct NativePhysicsQueueCopy {
    // One collector-issued generation for this owner and queue pair.
    std::uint64_t generation;
    std::uint64_t queue_argument;
    CopiedNativeBytes published_owner_slot;
    CopiedNativeBytes owner;
    CopiedNativeBytes owner_queue_link;
};

struct ObservedWaterRetirementRequest {
    ObservedWaterToken token;
    std::uint64_t owner;
    std::uint64_t queue;
    std::uint64_t queue_generation;
    std::uint32_t lane;
};

// Match the token passed to the owner queue's request path while its source
// attachment and owner can still be observed. The request can take a direct path.
std::optional<ObservedWaterRetirementRequest> match_native_water_retirement_request(
    const ObservedWaterToken& token, const NativeWaterRetirementRequestCopy& request,
    const NativePhysicsQueueCopy& queue) noexcept;

struct NativeWaterDrainDispatchCopy {
    std::uint32_t drain_caller_return_rva;
    std::uint32_t dispatch_call_rva;
    std::uint64_t receiver;
    std::uint64_t target;
    std::uint64_t token_list;
    std::uint32_t token_count;
    std::uint32_t token_index;
    std::uint32_t lane;
    CopiedNativeBytes token_entry;
};

// Identify one copied token in the normal update's body-removal batch.
// Dispatch does not establish completion or prove which request supplied it.
bool matches_native_water_drain_dispatch(
    const ObservedWaterRetirementRequest& request, const NativeWaterDrainDispatchCopy& dispatch,
    const NativePhysicsQueueCopy& queue) noexcept;

struct NativeWaterRemovalCopy {
    std::uint32_t outer_return_rva;
    std::uint32_t consumer_return_rva;
    std::uint32_t removal_return_rva;
    std::uint64_t scene_generation;
    std::uint64_t owner_argument;
    std::uint64_t scene_argument;
    CopiedNativeBytes core;
    CopiedNativeBytes context;
    CopiedNativeBytes scene;
    CopiedNativeBytes owner_link;
    CopiedNativeBytes owner_header;
};

// Match a copied removal dispatch from the verified streaming call chain.
// The generation belongs to the dispatch's original Scene lifetime.
bool matches_streamed_water_scene_removal(
    const ObservedWaterSource& source, const NativeWaterRemovalCopy& removal) noexcept;

struct RetainedPamiCopy {
    PamiResourceLifetime resource;
    CopiedNativeBytes parent;
    CopiedNativeBytes path_string;
    CopiedNativeBytes path_text;
};

using PamiDigest = std::array<std::uint8_t, 32>;

struct DeliveredWaterAsset {
    PamiResourceLifetime resource;
    std::string_view pami_path;
    // Canonical drive-absolute path of the opened native PAZ, captured at
    // successful delivery. A loose replacement has no package receipt.
    std::string_view opened_paz_path;
    std::span<const std::uint8_t> package_descriptor;
    std::uint32_t decoded_bytes;
    PamiDigest decoded_sha256;
};

struct AuthoredWaterAsset {
    WaterArchiveRoot root;
    std::string_view pami_path;
    // Verified against the PAMT in this exact physical archive root.
    std::string_view absolute_paz_path;
    std::uint32_t byte_offset;
    std::uint32_t packed_bytes;
    std::uint32_t decoded_bytes;
    std::uint8_t packing;
    PamiDigest decoded_sha256;
};

// Decode copied 2.04.08 bytes from a caller-owned Scene initialization.
// The result views the caller's copied path buffer, even before delivery.
std::optional<ObservedWaterSource> decode_native_water_source(
    const NativeWaterSourceCopy& copy) noexcept;

// Require a completed native package observation and a catalog row selected
// for that root and path. Copy the parent and its retained path while the
// same resource lifetime is owned. The digest covers the decoded PAMI payload.
std::optional<AuthoredWaterIdentity> qualify_native_water_origin(
    const ObservedWaterSource& source, const RetainedPamiCopy& retained,
    const DeliveredWaterAsset& delivered, const AuthoredWaterAsset& authored) noexcept;

struct QualifiedNativeWaterSurface {
    AuthoredWaterIdentity placement;
    ObservedWaterBodyPose pose;
    std::array<float, 3> fluid_hit_position;
};

// Join matched observations while the collector owns the same Scene,
// attachment, world, body and shape. The placement views the copied source
// path. The mark must already use the hit's world coordinate frame.
// This qualifies one sample at the mark, independently of the opening area.
std::optional<QualifiedNativeWaterSurface> qualify_native_water_surface(
    const ObservedWaterSource& source, const RetainedPamiCopy& retained,
    const DeliveredWaterAsset& delivered, const AuthoredWaterAsset& authored,
    const ObservedWaterBodyPose& pose, const ObservedWaterSurfaceHit& hit,
    WaterFootprintPoint mark) noexcept;

}  // namespace pywel
