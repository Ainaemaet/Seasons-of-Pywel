#include "field_gateway_pages_windows.hpp"
#include "water_diagnostic_session_windows.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <functional>
#include <intrin.h>
#include <latch>
#include <limits>
#include <span>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr std::uint64_t image_base = 0x140000000;

class ImageFile {
public:
    explicit ImageFile(const wchar_t* path) : stream_(path, std::ios::binary) {}

    bool open()
    {
        IMAGE_DOS_HEADER dos{};
        IMAGE_NT_HEADERS64 nt{};
        if (!read(0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0
            || !read(static_cast<unsigned>(dos.e_lfanew), nt) || nt.Signature != IMAGE_NT_SIGNATURE
            || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC || nt.OptionalHeader.ImageBase != image_base
            || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 || !nt.FileHeader.NumberOfSections) {
            return false;
        }
        image_bytes_ = nt.OptionalHeader.SizeOfImage;
        const auto sections = static_cast<std::uint64_t>(dos.e_lfanew) + sizeof(DWORD)
            + sizeof(IMAGE_FILE_HEADER) + nt.FileHeader.SizeOfOptionalHeader;
        sections_.resize(nt.FileHeader.NumberOfSections);
        stream_.seekg(static_cast<std::streamoff>(sections));
        return static_cast<bool>(stream_.read(reinterpret_cast<char*>(sections_.data()),
            static_cast<std::streamsize>(sections_.size() * sizeof(IMAGE_SECTION_HEADER))));
    }

    static std::size_t read_image(void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept
    {
        auto& image = *static_cast<ImageFile*>(context);
        if (address < image_base || address - image_base > std::numeric_limits<std::uint32_t>::max()) {
            return 0;
        }
        const auto rva = address - image_base;
        for (const auto& section : image.sections_) {
            if (rva < section.VirtualAddress) {
                continue;
            }
            const auto offset = rva - section.VirtualAddress;
            if (offset >= section.SizeOfRawData || out.size() > section.SizeOfRawData - offset) {
                continue;
            }
            image.stream_.seekg(static_cast<std::streamoff>(section.PointerToRawData + offset));
            if (!image.stream_.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()))) {
                return 0;
            }
            if (rva <= image.alter_ && image.alter_ - rva < out.size()) {
                out[image.alter_ - rva] ^= 1;
            }
            return out.size();
        }
        return 0;
    }

    std::uint32_t image_bytes() const noexcept { return image_bytes_; }
    void alter(std::uint32_t rva) noexcept { alter_ = rva; }

private:
    template<class T>
    bool read(unsigned offset, T& out)
    {
        stream_.seekg(offset);
        return static_cast<bool>(stream_.read(reinterpret_cast<char*>(&out), sizeof(T)));
    }

    std::ifstream stream_;
    std::vector<IMAGE_SECTION_HEADER> sections_;
    std::uint32_t image_bytes_ = 0;
    std::uint32_t alter_ = 0;
};


class NonExecutingImage {
public:
    NonExecutingImage() = default;
    NonExecutingImage(const NonExecutingImage&) = delete;
    NonExecutingImage& operator=(const NonExecutingImage&) = delete;
    ~NonExecutingImage()
    {
        if (view_) {
            UnmapViewOfFile(view_);
        }
    }

    bool open(const wchar_t* path, std::uint32_t image_bytes) noexcept
    {
        const HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            return false;
        }
        const HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
        CloseHandle(file);
        if (!mapping) {
            return false;
        }
        view_ = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
        CloseHandle(mapping);
        image_bytes_ = image_bytes;
        return view_ != nullptr;
    }

    static std::size_t read_image(void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept
    {
        const auto& mapped = *static_cast<NonExecutingImage*>(context);
        if (!mapped.view_ || address < image_base || address - image_base >= mapped.image_bytes_
            || out.size() > mapped.image_bytes_ - (address - image_base)) {
            return 0;
        }
        const auto* source = static_cast<const std::uint8_t*>(mapped.view_) + (address - image_base);
        SIZE_T copied = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), source, out.data(), out.size(), &copied)) {
            return 0;
        }
        return copied;
    }

private:
    const void* view_ = nullptr;
    std::uint32_t image_bytes_ = 0;
};

using namespace pywel;
using Placements = std::array<WindowsFieldRelayPlacement, water_diagnostic_relay_count>;
using Plan = std::array<WindowsFieldRelay, water_diagnostic_relay_count>;

constexpr auto no_failure = water_transport_relay_count;
constexpr std::uint64_t actor_slot = 0x430000;
constexpr std::uint64_t actor = 0x420000;

struct Observations {
    static std::size_t read(void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept
    {
        auto& fixture = *static_cast<Observations*>(context);
        if (address == scheduler_stack + support_scheduler_frame_bytes && out.size() == sizeof(std::uint64_t)) {
            std::memcpy(out.data(), &fixture.phase, out.size());
            ++fixture.phase_reads;
            return out.size();
        }
        ++fixture.reads;
        if (address != actor_slot || out.size() != sizeof(actor)) {
            return 0;
        }
        std::memcpy(out.data(), &actor, out.size());
        return out.size();
    }

    static GatewaySnapshot scheduled() noexcept
    {
        GatewaySnapshot event{};
        event.rip = image_base + support_scheduled_call;
        event.rsp = scheduler_stack;
        event.gpr[12] = 0x440000;
        event.gpr[1] = actor_slot;
        event.gpr[2] = 0x450000;
        return event;
    }

    static constexpr std::uint64_t scheduler_stack = 0xa20000;
    std::uint64_t phase = image_base + support_scheduler_first_phase_return;
    unsigned phase_reads = 0;
    unsigned reads = 0;
};

class DetachedHost {
public:
    explicit DetachedHost(std::span<const WindowsFieldRelay> plan) noexcept : plan_(plan)
    {
        for (std::size_t i = 0; i < plan_.size(); ++i) {
            bytes[i] = plan[i].code.original;
        }
    }

    FieldGatewayRegistry registry() noexcept { return {this, add, remove}; }
    FieldRedirectBackend sites() noexcept { return {this, acquire, finish, read, write}; }
    FieldRelayPathDrain paths() noexcept { return {this, confirm_drain}; }

    bool exact(bool redirected) const noexcept
    {
        for (std::size_t i = 0; i < plan_.size(); ++i) {
            const auto& code = plan_[i].code;
            if (bytes[i] != (redirected ? code.redirect : code.original)) {
                return false;
            }
        }
        return true;
    }

    std::array<std::array<std::uint8_t, 9>, water_transport_relay_count> bytes{};
    std::size_t registered = 0;
    std::size_t writes = 0;
    std::size_t drain_checks = 0;
    std::size_t fail_add = no_failure;
    std::size_t fail_remove = no_failure;
    std::size_t fail_redirect = no_failure;
    bool held = false;
    bool published = false;
    bool allow_drain = false;
    bool fail_restore = false;
    bool mixed_release = false;
    FieldGatewayTarget staged_probe{};
    FieldGatewayRegistry windows_registry{};
    ImageFile* alter_image = nullptr;
    std::uint32_t alter_rva = 0;

private:
    std::size_t slot(std::uint64_t address, std::size_t length) const noexcept
    {
        for (std::size_t i = 0; i < plan_.size(); ++i) {
            if (address == plan_[i].code.site && length == plan_[i].code.site_size) {
                return i;
            }
        }
        return no_failure;
    }

    static bool add(void* context, std::size_t i, const WindowsFieldRelay& relay) noexcept
    {
        auto& host = *static_cast<DetachedHost*>(context);
        if (i != host.registered || i == host.fail_add
            || relay.code.site != host.plan_[i].code.site || relay.gateway != host.plan_[i].gateway
            || !relay.image.used
            || (host.windows_registry.add && !host.windows_registry.add(host.windows_registry.context, i, relay))) {
            return false;
        }
        if (host.staged_probe.observe) {
            const auto event = Observations::scheduled();
            host.staged_probe.observe(&event, host.staged_probe.context);
        }
        ++host.registered;
        return true;
    }

    static bool remove(void* context, std::size_t i) noexcept
    {
        auto& host = *static_cast<DetachedHost*>(context);
        if (host.held || i == host.fail_remove || i + 1 != host.registered || (host.published && !host.allow_drain)
            || (host.windows_registry.remove && !host.windows_registry.remove(host.windows_registry.context, i))) {
            return false;
        }
        --host.registered;
        return true;
    }

    static bool acquire(void* context) noexcept
    {
        auto& host = *static_cast<DetachedHost*>(context);
        if (host.held) {
            return false;
        }
        host.held = true;
        if (host.alter_image) {
            host.alter_image->alter(host.alter_rva);
        }
        return true;
    }

    static bool finish(void* context) noexcept
    {
        auto& host = *static_cast<DetachedHost*>(context);
        const bool complete = host.exact(true);
        const bool original = host.exact(false);
        host.mixed_release |= host.writes && !complete && !original;
        host.published |= complete;
        host.held = false;
        return true;
    }

    static std::size_t read(void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept
    {
        const auto& host = *static_cast<DetachedHost*>(context);
        const auto i = host.slot(address, out.size());
        if (!host.held || i == no_failure) {
            return 0;
        }
        std::copy_n(host.bytes[i].begin(), out.size(), out.begin());
        return out.size();
    }

    static bool write(void* context, std::uint64_t address, std::span<const std::uint8_t> in) noexcept
    {
        auto& host = *static_cast<DetachedHost*>(context);
        const auto i = host.slot(address, in.size());
        if (!host.held || i == no_failure || host.registered != host.plan_.size()) {
            return false;
        }
        const auto& code = host.plan_[i].code;
        const bool redirect = std::ranges::equal(in, std::span(code.redirect).first(in.size()));
        ++host.writes;
        if (redirect && i == host.fail_redirect) {
            std::copy_n(in.begin(), in.size() - 1, host.bytes[i].begin());
            return false;
        }
        if (!redirect && host.fail_restore) {
            return false;
        }
        std::ranges::copy(in, host.bytes[i].begin());
        return true;
    }

    static bool confirm_drain(void* context, std::span<const WindowsFieldRelay> relays) noexcept
    {
        auto& host = *static_cast<DetachedHost*>(context);
        ++host.drain_checks;
        return host.allow_drain && !host.held && host.exact(false)
            && std::ranges::equal(relays, host.plan_, [](const auto& left, const auto& right) {
                return left.code.site == right.code.site && left.gateway == right.gateway;
            });
    }

    const std::span<const WindowsFieldRelay> plan_;
};

bool verify_membership_route(ImageFile& image, NonExecutingImage& mapped)
{
    const auto disk = inspect_native_water_membership_route(image_base, ImageFile::read_image, &image);
    const auto loaded = inspect_native_water_membership_route(image_base, NonExecutingImage::read_image, &mapped);
    if (!disk || disk != loaded || disk->presence_slots != std::array{image_base + 0x60df000, image_base + 0x56b9ce8}
        || disk->active_slots != std::array{image_base + 0x60df008, image_base + 0x56b9cf0}
        || disk->presence_entry != image_base + 0x3ccfef0 || disk->active_entry != image_base + 0x3ccff90
        || disk->presence_returns != std::array{0x3509875u, 0x350988bu, 0x3509a55u}
        || disk->active_return != 0x3cbcd71 || disk->body_return != 0x3cbcd8d
        || disk->body_slots != std::array{image_base + 0x60df010, image_base + 0x56b9cf8}
        || disk->body_entry != image_base + 0x3ccfe70
        || inspect_native_water_membership_route(image_base + 0x1000, ImageFile::read_image, &image)
        || inspect_native_water_membership_route(image_base, nullptr, nullptr)) {
        return false;
    }
    for (const auto rva : {0x60df000u, 0x60df008u, 0x56b9ce8u, 0x56b9cf0u, 0x452fe24u, 0x3cf0167u,
                           0x3509872u, 0x3509888u, 0x3509a52u, 0x3cbcd6eu, 0x3ccff6bu, 0x3cd0016u,
                           0x60df010u, 0x56b9cf8u, 0x3cbcd87u, 0x3ccfe70u, 0x3ccfed2u,
                           0x35097a9u, 0x35099b1u, 0x35099f8u, 0x3509a34u, 0x3509a8au, 0x34eac53u, 0x1554821u}) {
        image.alter(rva);
        if (inspect_native_water_membership_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    if (!matches_native_water_guarded_body_route(image_base, ImageFile::read_image, &image)
        || !matches_native_water_guarded_body_route(image_base, NonExecutingImage::read_image, &mapped)
        || matches_native_water_guarded_body_route(image_base + 0x1000, ImageFile::read_image, &image)
        || matches_native_water_guarded_body_route(image_base, nullptr, nullptr)) {
        return false;
    }
    for (const auto rva : {0xb02777u, 0x5c29dfu, 0x5c2a25u, 0x3d0c940u, 0x3d0c982u, 0x3514e14u,
                          0x3514e3au, 0x3515139u, 0x3515181u, 0x35151e1u, guarded_water_body_return, 0x35152f9u}) {
        image.alter(rva);
        if (matches_native_water_guarded_body_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    return true;
}

bool verify_water_factory_plan(ImageFile& image, NonExecutingImage& mapped)
{
    constexpr std::array sites{water_cold_factory_call, water_cold_alternate_factory_call, water_summer_factory_call,
                               0x39e2a90u, 0x3505a76u, water_factory_world_return, water_factory_proxy_return,
                               0x3a03ba9u, 0x3a04143u, 0x3a316f0u};
    constexpr std::array targets{0x3a02f60u, 0x3a02f60u, 0x39e2540u};
    WindowsFieldGatewayPages pages;
    if (!pages.reserve(image_base, image.image_bytes(), sites.size())) {
        return false;
    }
    std::array<WindowsFieldRelayPlacement, water_factory_relay_count> placements{};
    for (std::size_t i = 0; i < sites.size(); ++i) {
        const auto placement = pages.placement(i, sites[i]);
        if (!placement) {
            return false;
        }
        placements[i] = *placement;
    }
    const FieldGatewayTarget quiet{[](const GatewaySnapshot*, void*) noexcept {}, nullptr};
    const auto plan = plan_windows_water_factory_relays(image_base, placements, quiet, ImageFile::read_image, &image);
    const auto mapped_plan = plan_windows_water_factory_relays(image_base, placements, quiet, NonExecutingImage::read_image, &mapped);
    if (!plan || !mapped_plan) {
        return false;
    }
    image.alter(0x5fa4c90);
    const bool altered_refused = !plan_windows_water_factory_relays(image_base, placements, quiet, ImageFile::read_image, &image);
    image.alter(0);
    if (!altered_refused) {
        return false;
    }

    const auto registry = pages.registry();
    FieldGatewayRegistrationSet registered(registry);
    auto bad = (*plan)[7];
    bad.image.bytes[0] ^= 1;
    // Registry add checks slot order. Verify the malformed prefix at its real slot below.
    for (std::size_t i = 0; i < plan->size(); ++i) {
        const auto& relay = (*plan)[i];
        const auto& code = relay.code;
        const auto& loaded = (*mapped_plan)[i].code;
        const bool prefix = i >= 7;
        if (code.site != image_base + sites[i] || code.original != loaded.original
            || code.redirect != loaded.redirect || code.resume != loaded.resume
            || (code.prefix_size != 0) != prefix || relay.image.prefix.has_value() != prefix
            || code.redirect[0] != 0xe8 || code.context_stack_bias != 8
            || (prefix && (code.replay_size != 1 || code.resume[0] != 0xc3))) {
            return false;
        }
        if (i < targets.size()) {
            std::int32_t delta = 0;
            std::memcpy(&delta, code.resume.data() + 1, sizeof(delta));
            if (code.site_size != 5 || code.replay_size != 5 || code.resume[0] != 0xe9
                || static_cast<std::int64_t>(code.replay + 5) + delta != static_cast<std::int64_t>(image_base + targets[i])) {
                return false;
            }
        }
    }
    if (!registered.prepare(std::span(*plan).first(7))) {
        registered.retire();
        return false;
    }
    if (registry.add(registry.context, 7, bad)) {
        registry.remove(registry.context, 7);
        registered.retire();
        return false;
    }
    if (!registered.retire() || !registered.prepare(*plan)) {
        registered.retire();
        return false;
    }
    bool exact_ranges = true;
    for (const auto& relay : *plan) {
        DWORD64 base = 0;
        const auto lookup = [&](const GatewayUnwindRange& range) {
            const auto* fn = RtlLookupFunctionEntry(relay.gateway + range.begin, &base, nullptr);
            return fn && base == relay.gateway && fn->BeginAddress == range.begin && fn->EndAddress == range.end;
        };
        exact_ranges = exact_ranges && (!relay.image.prefix || lookup(*relay.image.prefix))
            && std::ranges::all_of(relay.image.ranges, lookup);
    }
    return registered.retire() && pages.release() && exact_ranges;
}

bool verify_water_lifetime_plan(ImageFile& image, NonExecutingImage& mapped)
{
    constexpr std::array sites{
        water_world_init_capture, water_world_ready_capture, water_world_teardown_call,
        water_world_context_delete_call, water_pami_construct_capture, water_pami_destroy_capture,
        water_scene_owner_release, water_scene_owner_retained, water_scene_remove_capture,
        water_scene_destroy_capture, water_mesh_init_selector_capture, water_mesh_update_selector_return,
        water_mesh_release_primary, water_mesh_release_companion, water_mesh_destroy_capture,
        water_cold_cleanup_capture, water_summer_cleanup_capture, water_cold_destroy_capture, water_summer_destroy_capture,
        water_scene_attachment_registration,
    };
    WindowsFieldGatewayPages pages;
    if (!pages.reserve(image_base, image.image_bytes(), sites.size())) {
        return false;
    }
    std::array<WindowsFieldRelayPlacement, water_lifetime_relay_count> placements{};
    for (std::size_t i = 0; i < sites.size(); ++i) {
        const auto placement = pages.placement(i, sites[i]);
        if (!placement) {
            return false;
        }
        placements[i] = *placement;
    }

    const FieldGatewayTarget quiet{[](const GatewaySnapshot*, void*) noexcept {}, nullptr};
    const auto plan = plan_windows_water_lifetime_relays(image_base, placements, quiet, ImageFile::read_image, &image);
    const auto mapped_plan = plan_windows_water_lifetime_relays(image_base, placements, quiet, NonExecutingImage::read_image, &mapped);
    if (!plan || !mapped_plan) {
        return false;
    }
    for (auto changed : {water_world_ready_capture + 7, water_scene_destroy_capture, 0x590d548u,
                         0x38ea1a5u, 0x36e49c7u, 0x60951c8u, 0x3a040d0u,
                         0x60938b0u, 0x39e58c0u, 0x39e5931u, 0x10992667u,
                         water_scene_attachment_registration}) {
        image.alter(changed);
        const bool refused = !plan_windows_water_lifetime_relays(image_base, placements, quiet, ImageFile::read_image, &image);
        image.alter(0);
        if (!refused) {
            return false;
        }
    }
    for (std::size_t i = 0; i < plan->size(); ++i) {
        const auto& relay = (*plan)[i];
        const auto& code = relay.code;
        const auto& loaded = (*mapped_plan)[i].code;
        const bool prefix = sites[i] == water_world_ready_capture || sites[i] == water_pami_construct_capture;
        if (code.site != image_base + sites[i] || code.original != loaded.original
            || code.redirect != loaded.redirect || code.resume != loaded.resume
            || (code.prefix_size != 0) != prefix || relay.image.prefix.has_value() != prefix) {
            return false;
        }
    }
    const auto& registration = plan->back().code;
    std::int32_t target_delta = 0;
    std::memcpy(&target_delta, registration.resume.data() + 1, sizeof(target_delta));
    if (registration.resume[0] != 0xe9 || registration.replay_size != 5 || registration.context_stack_bias != 8
        || static_cast<std::int64_t>(registration.replay + 5) + target_delta != static_cast<std::int64_t>(image_base + 0x39e5890)) {
        return false;
    }

    FieldGatewayRegistrationSet registered(pages.registry());
    if (!registered.prepare(*plan)) {
        registered.retire();
        return false;
    }
    bool exact_ranges = true;
    for (const auto& relay : *plan) {
        const auto lookup = [&](const GatewayUnwindRange& range) {
            DWORD64 base = 0;
            const auto* fn = RtlLookupFunctionEntry(relay.gateway + range.begin, &base, nullptr);
            return fn && base == relay.gateway && fn->BeginAddress == range.begin && fn->EndAddress == range.end;
        };
        exact_ranges = exact_ranges && (!relay.image.prefix || lookup(*relay.image.prefix))
            && std::ranges::all_of(relay.image.ranges, lookup);
    }
    return registered.retire() && pages.release() && exact_ranges;
}

bool verify_water_lifetime_event()
{
    constexpr std::uint64_t owner = 0x410000, source = 0x610000, stack = 0xb00000, link = 0x630000;
    struct State {
        std::optional<WaterLifetimeGatewayEvent> event;
        unsigned reads = 0;
        bool readable = true;
    } state;
    const auto read = [](void* context, std::uint64_t address, std::span<std::uint8_t> dest) noexcept -> std::size_t {
        auto& state = *static_cast<State*>(context);
        ++state.reads;
        if (address != source || dest.size() != sizeof(link) || !state.readable) {
            return 0;
        }
        const auto value = link;
        std::memcpy(dest.data(), &value, sizeof(value));
        return dest.size();
    };
    const auto sink = [](void* context, const WaterLifetimeGatewayEvent& event) noexcept {
        static_cast<State*>(context)->event = event;
    };
    WindowsWaterLifetimeGatewayBinding binding(image_base, read, sink, &state);
    const auto target = binding.target();
    GatewaySnapshot snapshot{};
    snapshot.rsp = stack;
    const auto emit = [&](std::uint32_t rva) {
        snapshot.rip = image_base + rva;
        state.event.reset();
        target.observe(&snapshot, target.context);
    };

    snapshot.gpr[2] = owner;
    snapshot.gpr[10] = stack + 0x138;
    emit(water_world_init_capture);
    if (!state.event || state.event->thread != GetCurrentThreadId()
        || state.event->rva != water_world_initialize || state.event->stack != stack + 0x138
        || state.event->object != owner) {
        return false;
    }
    snapshot.gpr[10] -= 8;
    emit(water_world_init_capture);
    if (state.event) {
        return false;
    }

    snapshot.gpr[13] = owner;
    snapshot.flags = 0x40;
    emit(water_world_ready_capture);
    if (state.event) {
        return false;
    }
    snapshot.gpr[2] = 0;
    emit(water_world_ready_capture);
    if (!state.event || state.event->rva != water_world_initialized
        || state.event->object != owner || state.event->stack != stack) {
        return false;
    }

    snapshot.gpr[1] = owner + 0x78;
    snapshot.gpr[2] = owner + 0x78;
    snapshot.gpr[5] = source;
    snapshot.gpr[6] = owner;
    emit(water_scene_owner_release);
    if (!state.event || state.event->rva != water_scene_owner_store || state.event->object != owner
        || state.event->destination != owner + 0x78 || state.event->link != link || state.reads != 1) {
        return false;
    }
    state.readable = false;
    emit(water_scene_owner_release);
    if (!state.event || state.event->link || state.reads != 2) {
        return false;
    }
    snapshot.gpr[2] = owner;
    emit(water_scene_owner_release);
    return !state.event && state.reads == 2;
}

bool verify_water_lifetime_source()
{
    constexpr std::uint64_t stack = 0xb00000, owner = 0x410000, context = 0x420000, world = 0x430000;
    constexpr std::uint64_t scene = 0x510000, mesh = 0x520000, parent = 0x530000, cold = 0x540000, summer = 0x550000;
    constexpr std::uint64_t scene_link = 0x560000, scene_header = 0x570028, incoming_link = 0x580000;
    constexpr std::uint64_t mesh_link = 0x590000, attachment_link = 0x5a0000, components = 0x5b0000;
    constexpr std::uint64_t path_string = 0x5c0000, path_bytes = 0x5d0000;
    constexpr std::uint64_t root_stack = stack - 0x30, proxy_stack = root_stack - 0x370;
    constexpr std::uint64_t factory_stack = proxy_stack - 0x1d0, proxy_output = proxy_stack + 0x1c8;
    constexpr std::uint64_t world_output = factory_stack + 0x1e0, token = 0x8000000000012356;
    constexpr std::uint64_t summer_root = stack - 0xa30, summer_proxy = summer_root - 0x1c0;
    constexpr std::uint64_t summer_world_stack = summer_proxy - 0x1d0;
    constexpr std::uint64_t summer_proxy_output = summer_proxy + 0x1c8, summer_world_output = summer_world_stack + 0x1e0;
    constexpr std::uint64_t summer_entries = 0x5e0000, summer_token = 0x8000000000012360;
    constexpr std::uint64_t body_stack = 0xbc0000, tls = 0xc00000;
    constexpr std::uint64_t page_table = 0x450000, page = 0x460000;
    constexpr auto handle = static_cast<std::uint32_t>(token);
    constexpr auto page_slot = page_table + (handle / 42) * 8;
    constexpr auto body_row = page + (handle % 42) * 0xc0;
    constexpr std::string_view path = "leveldata/hda/hda_water_river_fixture.pami";
    constexpr std::array<std::uint8_t, 16> uuid{1, 2, 3, 4};
    std::array<std::uint8_t, 8> owner_slot{}, owner_table{}, context_link{}, context_slot{}, world_slot{};
    std::array<std::uint8_t, 0x68> context_bytes{};
    std::array<std::uint8_t, 0x128> world_bytes{};
    std::array<std::uint8_t, 8> body_caller{}, body_wrapper{}, body_consumer{}, body_page{};
    std::array<std::uint8_t, 1> body_guard{0x47};
    std::array<std::uint8_t, 4> physics_mode{};
    std::array<std::uint8_t, 0x8d> body_bytes{};
    std::array<std::uint8_t, 0x21c> scene_bytes{};
    std::array<std::uint8_t, 0x250> mesh_bytes{};
    std::array<std::uint8_t, 0x1e0> parent_bytes{};
    std::array<std::uint8_t, 0x1b8> cold_bytes{};
    std::array<std::uint8_t, 0x1c8> summer_bytes{};
    std::array<std::uint8_t, 8> proxy_method{}, factory_method{}, shared_return{}, cold_return{}, world_return{}, result{};
    std::array<std::uint8_t, 8> summer_shared_return{}, summer_result{}, cold_world_result{}, summer_world_result{};
    std::array<std::uint8_t, 0x10> scene_owner{}, weak_scene{}, weak_mesh{}, registration_parent{}, cold_parent{};
    std::array<std::uint8_t, 0x10> summer_parent{}, summer_helper{};
    std::array<std::uint8_t, 0x16> scene_owner_header{};
    std::array<std::uint8_t, 8> new_link{}, list{}, string{};
    std::array<std::uint8_t, path.size() + 1> text{};
    const auto put = [](auto& dest, std::size_t offset, auto value) {
        std::memcpy(dest.data() + offset, &value, sizeof(value));
    };
    put(owner_slot, 0, owner);
    put(owner_table, 0, image_base + 0x60e16a0);
    put(context_link, 0, context);
    put(context_slot, 0, context);
    put(world_slot, 0, world);
    put(context_bytes, 0x60, world);
    put(world_bytes, 0, image_base + 0x60df460);
    put(world_bytes, 0x18, image_base + 0x60df198);
    put(world_bytes, 0x20, image_base + 0x60def90);
    put(world_bytes, 0x40, page_table);
    put(world_bytes, 0x124, handle);
    put(body_caller, 0, image_base + 0x3d0c987);
    put(body_wrapper, 0, image_base + 0x5c2a2a);
    put(body_consumer, 0, image_base + support_primary_key_dispatch + 5);
    put(body_page, 0, page);
    put(body_bytes, 0x50, handle);
    body_bytes[0x54] = 2;
    body_bytes[0x8c] = 1;
    put(scene_bytes, 0, image_base + 0x590d1b8);
    put(scene_bytes, 0x78, scene_link);
    put(scene_bytes, 0x200, uuid);
    put(scene_bytes, 0x210, components);
    put(scene_bytes, 0x218, std::uint32_t{1});
    put(mesh_bytes, 0, image_base + 0x601c330);
    put(mesh_bytes, 0x60, mesh_link);
    put(mesh_bytes, 0x138, image_base + 0x6015150);
    put(mesh_bytes, 0x160, path_string);
    put(mesh_bytes, 0x168, parent + 0x28);
    put(mesh_bytes, 0x240, cold);
    put(mesh_bytes, 0x248, summer);
    put(parent_bytes, 0, image_base + 0x6096520);
    put(parent_bytes, 0x28, image_base + 0x6096508);
    put(parent_bytes, 0x1d8, path_string);
    parent_bytes[0x58] = 5;
    put(cold_bytes, 0, image_base + 0x6094e38);
    put(summer_bytes, 0, image_base + 0x6093528);
    put(cold_bytes, 0x28, attachment_link);
    put(summer_bytes, 0x28, attachment_link);
    summer_bytes[0x16] = 1;
    put(registration_parent, 0, image_base + water_mesh_registration_returns.front());
    put(registration_parent, 8, mesh);
    put(cold_parent, 0, cold);
    put(cold_parent, 8, image_base + 0x38ea20f);
    put(cold_bytes, 0x1b0, token);
    put(proxy_method, 0, image_base + 0x35058f0);
    put(factory_method, 0, image_base + 0x4532c80);
    put(shared_return, 0, image_base + 0x3a0356b);
    put(cold_return, 0, image_base + water_cold_alternate_token_store);
    put(world_return, 0, image_base + water_factory_proxy_return);
    put(result, 0, token);
    put(cold_world_result, 0, token);
    put(summer_parent, 0, summer);
    put(summer_parent, 8, image_base + 0x39e58c6);
    put(summer_helper, 0, summer);
    put(summer_helper, 8, image_base + 0x38ea203);
    put(summer_bytes, 0x1b8, summer_entries);
    put(summer_bytes, 0x1c0, std::uint32_t{2});
    put(summer_bytes, 0x1c4, std::uint32_t{3});
    put(summer_shared_return, 0, image_base + 0x3a316af);
    put(summer_result, 0, summer_token);
    put(new_link, 0, scene_link);
    put(scene_owner, 8, scene_header);
    put(weak_scene, 8, scene + 0x28);
    put(weak_mesh, 8, mesh + 0x28);
    put(list, 0, mesh);
    put(string, 0, path_bytes);
    std::memcpy(text.data(), path.data(), path.size());

    const std::array ranges{
        CopiedNativeBytes{image_base + 0x70ddac8, owner_slot}, CopiedNativeBytes{owner, owner_table},
        CopiedNativeBytes{owner + 0x340, context_link}, CopiedNativeBytes{image_base + 0x70dc2f0, context_slot},
        CopiedNativeBytes{image_base + 0x71ac260, world_slot}, CopiedNativeBytes{context, context_bytes},
        CopiedNativeBytes{world, world_bytes}, CopiedNativeBytes{scene, scene_bytes},
        CopiedNativeBytes{mesh, mesh_bytes}, CopiedNativeBytes{parent, parent_bytes}, CopiedNativeBytes{cold, cold_bytes},
        CopiedNativeBytes{summer, summer_bytes}, CopiedNativeBytes{scene_link, scene_owner},
        CopiedNativeBytes{scene_header, scene_owner_header}, CopiedNativeBytes{incoming_link, new_link},
        CopiedNativeBytes{mesh_link, weak_scene}, CopiedNativeBytes{attachment_link, weak_mesh},
        CopiedNativeBytes{components, list}, CopiedNativeBytes{path_string, string}, CopiedNativeBytes{path_bytes, text},
        CopiedNativeBytes{stack + 0x48, registration_parent}, CopiedNativeBytes{stack - 0x10, cold_parent},
        CopiedNativeBytes{image_base + 0x5fa4c90, proxy_method}, CopiedNativeBytes{image_base + 0x60df1f8, factory_method},
        CopiedNativeBytes{proxy_stack + 0x1b8, shared_return}, CopiedNativeBytes{root_stack - 8, cold_return},
        CopiedNativeBytes{proxy_stack - 8, world_return}, CopiedNativeBytes{proxy_output, result},
        CopiedNativeBytes{world_output, cold_world_result},
        CopiedNativeBytes{summer_root + 0x9f0, summer_parent},
        CopiedNativeBytes{summer_proxy + 0x1b8, summer_shared_return}, CopiedNativeBytes{summer_proxy - 8, world_return},
        CopiedNativeBytes{summer_proxy_output, summer_result}, CopiedNativeBytes{summer_world_output, summer_world_result},
        CopiedNativeBytes{summer_entries + 8, summer_result},
        CopiedNativeBytes{body_stack + 0x188, body_caller}, CopiedNativeBytes{body_stack + 0x1d8, body_wrapper},
        CopiedNativeBytes{body_stack + 0x218, body_consumer}, CopiedNativeBytes{body_stack + 0x1b0, body_guard},
        CopiedNativeBytes{tls + 0xfa4b0, physics_mode}, CopiedNativeBytes{page_slot, body_page},
        CopiedNativeBytes{body_row, body_bytes},
    };
    struct Memory {
        std::span<const CopiedNativeBytes> ranges;
        std::atomic<unsigned> reads{0};
        std::atomic<unsigned> world_reads{0};
        std::optional<BoundNativeWaterToken> delivered;
        unsigned full_headers = 0;
        unsigned row_reads = 0;
        bool short_header = false;
        std::uint64_t scene_stack = 0;
        std::array<std::uint8_t, 16> scene_return{};
    } memory{ranges, 0, 0, std::nullopt};
    const auto translate = [&](std::uint64_t value) noexcept {
        return memory.scene_stack && value >= summer_world_stack && value <= stack
            ? memory.scene_stack - (stack - value) : value;
    };
    const auto read = [](void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept -> std::size_t {
        auto& memory = *static_cast<Memory*>(context);
        ++memory.reads;
        if (memory.scene_stack) {
            if (address == memory.scene_stack + 0x48 && out.size() <= memory.scene_return.size()) {
                std::copy_n(memory.scene_return.begin(), out.size(), out.begin());
                return out.size();
            }
            if (address >= memory.scene_stack - (stack - summer_world_stack) && address < memory.scene_stack) {
                address = stack - (memory.scene_stack - address);
            }
        }
        if (address == image_base + 0x70ddac8 || address == image_base + 0x70dc2f0 || address == world) {
            ++memory.world_reads;
        }
        if (address == world && out.size() == 0x128) {
            ++memory.full_headers;
            if (memory.short_header) {
                return out.size() - 1;
            }
        }
        if (address == page_slot || address == body_row) {
            ++memory.row_reads;
        }
        for (const auto& range : memory.ranges) {
            if (address < range.address || address - range.address > range.bytes.size()) {
                continue;
            }
            const auto offset = static_cast<std::size_t>(address - range.address);
            if (out.size() <= range.bytes.size() - offset) {
                std::ranges::copy(range.bytes.subspan(offset, out.size()), out.begin());
                return out.size();
            }
        }
        return 0;
    };
    std::array<PamiResourceLifetime, 2> resources{};
    std::array<NativeWaterSceneLifetimeTrace::Slot, 2> scenes{};
    const auto sink = [](void* context, const BoundNativeWaterToken& token) noexcept {
        static_cast<Memory*>(context)->delivered = token;
    };
    std::array<std::optional<BoundNativeWaterToken>, 2> candidates{};
    WindowsWaterLifetimeSource source(image_base, {WaterArchiveRoot::base, path, uuid}, resources, scenes, read, &memory,
                                      WindowsWaterLifetimeSource::WorldEntry::inline_relay, sink, candidates);
    const auto target = source.target();
    if (!target.observe) {
        return false;
    }
    using Register = std::pair<std::size_t, std::uint64_t>;
    const auto emit = [&](std::uint32_t rva, std::initializer_list<Register> registers, std::uint64_t flags = 0) {
        GatewaySnapshot snap{};
        snap.rip = image_base + rva;
        snap.rsp = translate(stack);
        snap.flags = flags;
        for (const auto& [index, value] : registers) {
            snap.gpr[index] = value;
        }
        target.observe(&snap, target.context);
    };
    struct SceneCall {
        Memory& memory;
        const std::function<void()>& replay;
        std::uint64_t attachment;
        std::uint8_t flag0;
        bool unwind;
        unsigned calls = 0;
        bool valid = false;
    };
    static thread_local SceneCall* current_call = nullptr;
    const auto scene_method = [](void* scene_arg, void* attachment_arg, std::uint8_t flag0, std::uint8_t flag1) {
        auto& call = *current_call;
        ++call.calls;
        call.valid = reinterpret_cast<std::uintptr_t>(scene_arg) == scene
            && reinterpret_cast<std::uintptr_t>(attachment_arg) == call.attachment && flag0 == call.flag0 && !flag1;
        call.memory.scene_stack = reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress()) - 0x48;
        const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
        std::memcpy(call.memory.scene_return.data(), &caller, sizeof(caller));
        call.replay();
        if (call.unwind) {
            throw 23;
        }
    };
    std::uint64_t finished_scene_stack = 0;
    const auto forward_scene = [&](std::uint64_t caller, std::uint64_t attachment,
                                   const std::function<void()>& replay, std::uint8_t flag0 = 0, bool unwind = false) {
        SceneCall call{memory, replay, attachment, flag0, unwind};
        current_call = &call;
        bool valid_return = false;
        try {
            source.forward_scene_registration(scene_method, caller, mesh, reinterpret_cast<void*>(scene),
                                              reinterpret_cast<void*>(attachment), flag0, 0);
            valid_return = !unwind;
        } catch (int error) {
            valid_return = unwind && error == 23;
        }
        finished_scene_stack = std::exchange(memory.scene_stack, 0);
        current_call = nullptr;
        return valid_return && call.valid && call.calls == 1;
    };
    const auto begin = [&] { emit(water_world_init_capture, {{2, owner}, {10, stack + 0x138}}); };
    const auto ready = [&] { emit(water_world_ready_capture, {{13, owner}}, 0x40); };
    NativeWaterWorldOwnerStorage storage{};
    begin();
    std::jthread(ready).join();
    if (memory.reads || source.copy_world(world, storage)) {
        return false;
    }
    begin();
    ready();
    const auto observed_world = source.copy_world(world, storage);
    if (!observed_world || observed_world->generation != 1 || observed_world->world.address != world
        || source.copy_world(world + 8, storage)) {
        return false;
    }

    const auto publish_scene = [&] {
        emit(water_scene_owner_release, {{1, scene + 0x78}, {2, scene + 0x78}, {5, incoming_link}, {6, scene}});
        emit(water_scene_owner_retained, {{6, scene}});
    };
    const auto cold_identity = [&] { return source.observed_attachment(NativeWaterAttachmentRole::cold); };
    const auto summer_identity = [&] { return source.observed_attachment(NativeWaterAttachmentRole::summer); };
    const auto select = [&] { emit(water_mesh_update_selector_return, {{1, mesh}}); };
    std::jthread([&] {
        emit(water_pami_construct_capture, {{1, parent}});
        publish_scene();
    }).join();
    select();
    const auto first_summer = summer_identity();
    if (cold_identity() || !first_summer) {
        return false;
    }
    const auto register_cold = [&](std::uint64_t registration_scene) {
        emit(water_scene_attachment_registration, {{1, cold}, {2, cold}, {4, registration_scene}});
    };
    register_cold(scene);
    if (cold_identity()) {
        return false;
    }
    cold_bytes[0x16] = 1;
    put(registration_parent, 0, image_base + water_mesh_registration_returns.front() + 1);
    register_cold(scene);
    if (cold_identity()) {
        return false;
    }
    put(registration_parent, 0, image_base + water_mesh_registration_returns.front());
    emit(water_scene_attachment_registration, {{1, cold}, {2, summer}, {4, scene}});
    register_cold(scene + 8);
    if (cold_identity()) {
        return false;
    }
    constexpr auto cold_scene_caller = image_base + water_mesh_registration_returns.front();
    const auto retain_cold = [&] { register_cold(scene); };
    const auto before_early_exit = memory.reads.load();
    if (!forward_scene(cold_scene_caller, cold, [] {}) || memory.reads != before_early_exit || cold_identity()
        || !forward_scene(cold_scene_caller + 1, cold, retain_cold) || cold_identity()
        || !forward_scene(cold_scene_caller, cold, retain_cold, 1) || cold_identity()
        || !forward_scene(cold_scene_caller, summer, retain_cold) || cold_identity()
        || !forward_scene(cold_scene_caller, cold, [] {}, 0, true) || cold_identity()) {
        return false;
    }
    memory.scene_stack = finished_scene_stack;
    retain_cold();
    memory.scene_stack = 0;
    if (cold_identity()) {
        return false;
    }
    const auto misaligned = [&] {
        memory.scene_stack += 8;
        retain_cold();
        memory.scene_stack -= 8;
    };
    const auto wrong_return = [&] {
        memory.scene_return[0] ^= 1;
        retain_cold();
        memory.scene_return[0] ^= 1;
    };
    if (!forward_scene(cold_scene_caller, cold, misaligned) || cold_identity()
        || !forward_scene(cold_scene_caller, cold, wrong_return) || cold_identity()) {
        return false;
    }

    // The registration owns only the passed attachment. The independent
    // Summer observation must neither be read nor retired here.
    bool other_thread_refused = false;
    summer_bytes[0x16] = 0;
    const auto retained = forward_scene(cold_scene_caller, cold, [&] {
        std::jthread(retain_cold).join();
        other_thread_refused = !cold_identity();
        retain_cold();
    });
    summer_bytes[0x16] = 1;
    if (!retained || !other_thread_refused) {
        return false;
    }
    const auto first_cold = cold_identity();
    if (!first_cold || !first_summer || first_cold->address != cold || first_summer->address != summer
        || first_cold->source != first_summer->source || first_cold->source.scene_address != scene
        || summer_identity() != first_summer) {
        return false;
    }
    NativeWaterFactoryAttachmentScope factory{water_cold_alternate_factory_call, stack - 0x30, cold, scene};
    if (source.copy_factory_attachment(factory) != first_cold) {
        return false;
    }
    factory.rva = water_cold_alternate_token_store;
    if (source.copy_factory_attachment(factory) != first_cold) {
        return false;
    }
    factory.rva = water_cold_factory_call;
    const auto before_wrong_route = memory.reads.load();
    if (source.copy_factory_attachment(factory) || memory.reads != before_wrong_route) {
        return false;
    }
    factory.rva = water_cold_alternate_factory_call;
    put(cold_parent, 8, image_base + 0x38ea20f + 1);
    if (source.copy_factory_attachment(factory)) {
        return false;
    }
    put(cold_parent, 8, image_base + 0x38ea20f);
    put(registration_parent, 8, mesh + 8);
    if (source.copy_factory_attachment(factory)) {
        return false;
    }
    put(registration_parent, 8, mesh);
    cold_bytes[0x16] = 0;
    if (source.copy_factory_attachment(factory) || cold_identity() != first_cold) {
        return false;
    }
    cold_bytes[0x16] = 1;

    WindowsWaterFactoryGatewayBinding factory_binding(image_base, GetCurrentThreadId(), source.factory_source());
    auto factory_target = factory_binding.target();
    if (!factory_target.observe) {
        return false;
    }
    const auto emit_factory = [&](std::uint32_t rva, std::uint64_t at, std::initializer_list<Register> registers) {
        GatewaySnapshot snap{};
        snap.rip = image_base + rva;
        snap.rsp = translate(at);
        for (const auto& [index, value] : registers) {
            snap.gpr[index] = translate(value);
        }
        factory_target.observe(&snap, factory_target.context);
    };
    struct FactoryInvocation {
        std::uint64_t output;
        std::uint64_t descriptor;
        std::span<std::uint8_t, 8> native_output;
        std::uint64_t native_result;
        unsigned calls = 0;
        bool valid = false;
        bool fail = false;
        bool different_return = false;
    };
    static thread_local FactoryInvocation* invocation = nullptr;
    const auto factory_method_fixture = [](void* self, std::uint64_t* out, void* input, std::uint64_t requested) -> std::uint64_t* {
        auto& call = *invocation;
        ++call.calls;
        call.valid = reinterpret_cast<std::uintptr_t>(self) == world + 0x18
            && reinterpret_cast<std::uintptr_t>(out) == call.output
            && reinterpret_cast<std::uintptr_t>(input) == call.descriptor && requested == UINT64_MAX;
        if (call.fail) {
            throw 19;
        }
        std::memcpy(call.native_output.data(), &call.native_result, sizeof(call.native_result));
        return call.different_return ? nullptr : out;
    };
    enum class FactoryResult { success, different_return, unwound, wrong_caller, sentinel };
    const auto typed_factory = [&](std::uint64_t at, std::uint64_t output, std::uint64_t parent_stack,
                                   std::span<std::uint8_t, 8> native_output, std::uint64_t value,
                                   FactoryResult behavior = FactoryResult::success) {
        const bool different_return = behavior == FactoryResult::different_return;
        const bool fail = behavior == FactoryResult::unwound;
        FactoryInvocation call{translate(output), translate(parent_stack + 0x40), native_output,
                               behavior == FactoryResult::sentinel ? UINT64_MAX : value,
                               0, false, fail, different_return};
        put(native_output, 0, UINT64_MAX);
        invocation = &call;
        auto* const out = reinterpret_cast<std::uint64_t*>(call.output);
        const auto caller = image_base + water_factory_world_return + (behavior == FactoryResult::wrong_caller ? 1 : 0);
        bool returned = false;
        try {
            returned = factory_binding.forward_world_factory(
                factory_method_fixture, caller, translate(at) - 8, reinterpret_cast<void*>(world + 0x18), out,
                reinterpret_cast<void*>(call.descriptor), UINT64_MAX) == (different_return ? nullptr : out);
            returned = returned && !fail;
        } catch (int code) {
            returned = fail && code == 19;
        }
        invocation = nullptr;
        return returned && call.valid && call.calls == 1;
    };
    const auto enter_factory = [&] {
        emit_factory(water_cold_alternate_factory_call, root_stack, {{1, cold}, {2, cold}, {4, scene}});
        emit_factory(water_factory_proxy_capture, proxy_stack,
                     {{0, image_base + 0x5fa4c30}, {2, image_base + 0x6e90190}, {4, proxy_output - 0xc8}});
    };
    const auto run_factory = [&] {
        enter_factory();
        emit_factory(water_factory_world_capture, factory_stack,
                     {{0, image_base + 0x60df198}, {2, world + 0x18}, {4, world_output - 0xe0}});
        emit_factory(water_factory_world_return, factory_stack, {{0, world_output}});
        emit_factory(water_factory_proxy_return, proxy_stack, {{4, proxy_output - 0xc8}});
    };
    const auto finish_factory = [&](std::uint64_t key) {
        emit_factory(water_cold_alternate_token_store, root_stack, {{0, key}, {1, cold}, {4, scene}});
    };
    auto world_reads = memory.world_reads.load();
    const auto finish_typed_factory = [&] {
        emit_factory(water_factory_proxy_return, proxy_stack, {{4, proxy_output - 0xc8}});
        finish_factory(token);
    };
    for (const auto behavior : {FactoryResult::different_return, FactoryResult::unwound,
                                FactoryResult::wrong_caller, FactoryResult::sentinel}) {
        enter_factory();
        if (!typed_factory(factory_stack, world_output, proxy_stack, cold_world_result, token, behavior)) {
            return false;
        }
        finish_typed_factory();
        if (memory.delivered) {
            return false;
        }
    }
    bool cold_factory_finished = false;
    if (!forward_scene(cold_scene_caller, cold, [&] {
            enter_factory();
            cold_factory_finished = typed_factory(factory_stack, world_output, proxy_stack, cold_world_result, token)
                && !memory.delivered;
            finish_typed_factory();
        }) || !cold_factory_finished || !memory.delivered || memory.delivered->token.token != token || memory.delivered->token.attachment != *first_cold
        || memory.delivered->world != world || memory.delivered->world_generation != 1
        || memory.world_reads != world_reads) {
        return false;
    }
    const auto first_token = *memory.delivered;
    if (source.factory_candidate(token) != first_token || source.factory_candidate(summer_token)) {
        return false;
    }
    const NativeWaterGuardedBodyReturn body_event{guarded_water_body_return, body_stack, tls, token, body_row};
    NativeWaterGuardedBodyWorldStorage guarded_storage;
    const auto capture_world = [&] {
        return source.copy_guarded_body_world(first_token, body_event, guarded_storage);
    };
    if (memory.full_headers != 0) {
        return false;
    }
    body_guard[0] = 0x43;
    if (capture_world()) {
        return false;
    }
    body_guard[0] = 0x47;
    physics_mode[0] = 1;
    if (capture_world()) {
        return false;
    }
    physics_mode[0] = 0;
    body_consumer[0] ^= 1;
    if (capture_world()) {
        return false;
    }
    body_consumer[0] ^= 1;
    put(context_bytes, 0x60, world + 8);
    if (capture_world()) {
        return false;
    }
    put(context_bytes, 0x60, world);
    put(world_slot, 0, world + 8);
    if (capture_world() || memory.full_headers != 0 || memory.row_reads != 0) {
        return false;
    }
    put(world_slot, 0, world);
    memory.short_header = true;
    if (capture_world() || memory.full_headers != 1) {
        return false;
    }
    memory.short_header = false;
    const auto guarded_world = capture_world();
    if (!guarded_world || guarded_world->generation != first_token.world_generation || memory.full_headers != 2
        || memory.row_reads != 0
        || capture_guarded_native_water_body(first_token, first_token, *guarded_world, body_event, handle, read, &memory)
            != NativeWaterMembership::active
        || memory.row_reads != 2) {
        return false;
    }

    memory.delivered.reset();
    run_factory();
    emit(water_world_context_delete_call, {{2, context}});
    begin();
    ready();
    world_reads = memory.world_reads.load();
    finish_factory(token);
    if (memory.delivered || source.factory_candidate(token) || capture_world()
        || memory.world_reads != world_reads || memory.full_headers != 2) {
        return false;
    }
    run_factory();
    finish_factory(token);
    if (!memory.delivered || memory.delivered->world_generation != 2 || source.factory_candidate(token) != memory.delivered
        || memory.world_reads != world_reads) {
        return false;
    }

    const auto saved_cold_parent = cold_parent;
    cold_parent = summer_helper;
    NativeWaterFactoryAttachmentScope summer_scope{water_summer_factory_call, summer_root, summer, scene};
    if (source.copy_factory_attachment(summer_scope) != first_summer) {
        return false;
    }
    put(summer_parent, 8, image_base + 0x39e5937);
    if (source.copy_factory_attachment(summer_scope) != first_summer) {
        return false;
    }
    put(cold_parent, 8, image_base + 0x38ea203 + 1);
    if (source.copy_factory_attachment(summer_scope)) {
        return false;
    }
    cold_parent = summer_helper;
    const auto run_summer_factory = [&](std::uint64_t key, bool typed = false) {
        memory.delivered.reset();
        put(summer_result, 0, key);
        emit_factory(water_summer_factory_call, summer_root, {{4, scene}, {14, summer}});
        emit_factory(water_factory_proxy_capture, summer_proxy,
                     {{0, image_base + 0x5fa4c30}, {2, image_base + 0x6e90190}, {4, summer_proxy_output - 0xc8}});
        if (typed) {
            if (!typed_factory(summer_world_stack, summer_world_output, summer_proxy, summer_world_result, key)) {
                return false;
            }
        } else {
            put(summer_world_result, 0, key);
            emit_factory(water_factory_world_capture, summer_world_stack,
                         {{0, image_base + 0x60df198}, {2, world + 0x18}, {4, summer_world_output - 0xe0}});
            emit_factory(water_factory_world_return, summer_world_stack, {{0, summer_world_output}});
        }
        emit_factory(water_factory_proxy_return, summer_proxy, {{4, summer_proxy_output - 0xc8}});
        emit_factory(water_summer_token_store, summer_root,
                     {{0, summer_entries}, {3, 1}, {4, scene}, {5, summer + 0x1b8}, {6, key}, {14, summer}});
        return true;
    };
    bool summer_factory_finished = false;
    if (!forward_scene(image_base + water_mesh_registration_returns[1], summer, [&] {
            emit(water_scene_attachment_registration, {{1, summer}, {2, summer}, {4, scene}});
            summer_factory_finished = run_summer_factory(summer_token, true);
        }) || !summer_factory_finished || !memory.delivered || memory.delivered->token.token != summer_token
        || memory.delivered->token.attachment != *first_summer || memory.delivered->world_generation != 2
        || memory.world_reads != world_reads) {
        return false;
    }
    auto bound_summer = memory.delivered;
    if (source.factory_candidate(summer_token) != bound_summer) {
        return false;
    }
    const auto unknown_summer = summer_token + 1;
    run_summer_factory(unknown_summer);
    if (!memory.delivered || memory.delivered->token.token != unknown_summer || source.factory_candidate(unknown_summer)
        || source.factory_candidate(summer_token) != bound_summer) {
        return false;
    }
    const auto removal = source.removal_observer();
    if (!removal.deliver) {
        return false;
    }
    const auto before_removal = memory.reads.load();
    removal.deliver(removal.context, {world + 0x20, summer_token, 0});
    removal.deliver(removal.context, {world + 0x18, summer_token, 2});
    removal.deliver(removal.context, {world + 0x18, unknown_summer, 1});
    if (source.factory_candidate(summer_token) != bound_summer || memory.reads != before_removal) {
        return false;
    }
    std::jthread([&] { removal.deliver(removal.context, {world + 0x18, summer_token, 1}); }).join();
    if (source.factory_candidate(summer_token) || !source.factory_candidate(token) || memory.reads != before_removal) {
        return false;
    }
    run_summer_factory(unknown_summer);
    if (!memory.delivered || source.factory_candidate(unknown_summer) != memory.delivered) {
        return false;
    }
    removal.deliver(removal.context, {world + 0x18, unknown_summer, 0});
    run_summer_factory(summer_token);
    if (!memory.delivered || memory.delivered == bound_summer || source.factory_candidate(summer_token) != memory.delivered) {
        return false;
    }
    bound_summer = memory.delivered;
    run_summer_factory(token);
    if (!memory.delivered || memory.delivered->token.attachment != *first_summer
        || source.factory_candidate(token) || source.factory_candidate(summer_token) != bound_summer) {
        return false;
    }
    removal.deliver(removal.context, {world + 0x18, token, 0});
    cold_parent = saved_cold_parent;
    run_factory();
    finish_factory(token);
    if (!source.factory_candidate(token)) {
        return false;
    }
    put(cold_world_result, 0, summer_token);
    put(result, 0, summer_token);
    put(cold_bytes, 0x1b0, summer_token);
    run_factory();
    finish_factory(summer_token);
    if (!memory.delivered || memory.delivered->token.attachment != *first_cold
        || source.factory_candidate(token) || source.factory_candidate(summer_token)) {
        return false;
    }
    put(cold_world_result, 0, token);
    put(result, 0, token);
    put(cold_bytes, 0x1b0, token);
    run_factory();
    finish_factory(token);
    if (!source.factory_candidate(token) || source.factory_candidate(summer_token) != bound_summer) {
        return false;
    }
    emit(water_mesh_update_selector_return, {{1, mesh + 8}});
    if (cold_identity() != first_cold || summer_identity() != first_summer) {
        return false;
    }
    std::jthread([&] { emit(water_cold_cleanup_capture, {{2, cold}}); }).join();
    auto retired_cold = first_token;
    retired_cold.world_generation = 2;
    if (cold_identity() || source.copy_factory_attachment(factory) || summer_identity() != first_summer
        || source.factory_candidate(token) || source.factory_candidate(summer_token) != bound_summer
        || source.copy_guarded_body_world(retired_cold, body_event, guarded_storage) || memory.full_headers != 2) {
        return false;
    }
    select();
    const auto next_cold = cold_identity();
    if (!next_cold || next_cold->generation <= first_cold->generation || summer_identity() != first_summer) {
        return false;
    }
    std::array<WindowsWaterFactoryGatewayBinding::ThreadSlot, 2> thread_slots{};
    WindowsWaterFactoryGatewayBinding worker_factory(image_base, thread_slots, source.factory_source());
    factory_target = worker_factory.target();
    if (!factory_target.observe) {
        return false;
    }
    memory.delivered.reset();
    std::latch pending(1), finish_worker(1);
    std::jthread worker([&] {
        run_factory();
        pending.count_down();
        finish_worker.wait();
        finish_factory(token);
    });
    pending.wait();
    const auto before_orphan = memory.reads.load();
    finish_factory(token);
    const bool orphan_refused = !memory.delivered && memory.reads == before_orphan;

    run_factory();
    const auto before_exhausted = memory.reads.load();
    std::jthread([&] {
        run_factory();
        finish_factory(token);
    }).join();
    const bool full_refused = !memory.delivered && memory.reads == before_exhausted;

    finish_factory(token);
    const auto owner_token = memory.delivered;
    finish_worker.count_down();
    worker.join();
    const auto worker_token = memory.delivered;
    if (!orphan_refused || !full_refused || !owner_token || !worker_token
        || owner_token->token.creation_id >= worker_token->token.creation_id
        || source.factory_candidate(token) != worker_token) {
        return false;
    }

    const auto publish = source.factory_source();
    publish.deliver(publish.context, *owner_token);
    if (source.factory_candidate(token) != worker_token) {
        return false;
    }
    memory.delivered = worker_token;

    std::jthread([&] {
        run_factory();
        worker_factory.report_loss();
        finish_factory(token);
    }).join();
    if (memory.delivered != worker_token) {
        return false;
    }
    std::jthread([&] {
        run_factory();
        finish_factory(token);
    }).join();
    if (!memory.delivered || memory.delivered->token.creation_id <= worker_token->token.creation_id
        || source.factory_candidate(token) != memory.delivered) {
        return false;
    }

    emit(water_pami_destroy_capture, {{2, parent}});
    select();
    if (cold_identity() || summer_identity()) {
        return false;
    }
    emit(water_pami_construct_capture, {{1, parent}});
    select();
    const auto reused = summer_identity();
    if (!reused || reused->source.resource.generation <= first_summer->source.resource.generation) {
        return false;
    }
    emit(water_scene_remove_capture, {{3, scene}});
    select();
    if (cold_identity() || summer_identity()) {
        return false;
    }
    emit(water_world_context_delete_call, {{2, context}});
    if (source.copy_world(world, storage)) {
        return false;
    }
    begin();
    ready();
    source.report_loss();
    if (source.copy_world(world, storage) || cold_identity() || summer_identity()) {
        return false;
    }

    WindowsWaterLifetimeSource wrapped(image_base, {WaterArchiveRoot::base, path, uuid}, resources, scenes, read, &memory,
                                       WindowsWaterLifetimeSource::WorldEntry::typed_initializer);
    struct Forwarding {
        WindowsWaterLifetimeSource& source;
        void* temporary = nullptr;
        std::uint64_t configuration = 7;
        unsigned calls = 0;
        std::uint8_t result = 1;
        bool valid = true;
        bool cancel = false;
        bool fail = false;
    } fixture{wrapped};
    const auto original = [](void* receiver, std::uint8_t mode, void** temporary, std::uint64_t argument,
                             void* configuration, std::uint64_t sixth, std::uint64_t seventh) -> std::uint8_t {
        auto& data = *reinterpret_cast<Forwarding*>(argument);
        ++data.calls;
        NativeWaterWorldOwnerStorage storage{};
        data.valid &= reinterpret_cast<std::uint64_t>(receiver) == owner && mode == 0xa5
            && temporary == &data.temporary && configuration == &data.configuration && sixth == 6 && seventh == 7
            && !data.source.copy_world(world, storage);
        if (*temporary) {
            *temporary = nullptr;
        }
        if (data.cancel) {
            const auto target = data.source.target();
            GatewaySnapshot snap{};
            snap.rip = image_base + water_world_teardown_call;
            snap.rsp = stack;
            snap.gpr[2] = owner;
            target.observe(&snap, target.context);
        }
        if (data.fail) {
            throw 17;
        }
        return data.result;
    };
    const auto invoke = [&] {
        return wrapped.forward_world_initializer(original, reinterpret_cast<void*>(owner), 0xa5,
            &fixture.temporary, reinterpret_cast<std::uint64_t>(&fixture), &fixture.configuration, 6, 7);
    };
    fixture.temporary = &fixture.configuration;
    if (invoke() != 1 || fixture.temporary || fixture.calls != 1
        || !wrapped.copy_world(world, storage) || !fixture.valid) {
        return false;
    }
    fixture.result = 2;
    const auto before_failure = memory.reads.load();
    if (invoke() != 2 || wrapped.copy_world(world, storage) || memory.reads != before_failure) {
        return false;
    }
    fixture.result = 1;
    fixture.cancel = true;
    if (invoke() != 1 || wrapped.copy_world(world, storage)) {
        return false;
    }
    fixture.cancel = false;
    fixture.fail = true;
    try {
        invoke();
        return false;
    } catch (int result) {
        if (result != 17 || wrapped.copy_world(world, storage)) {
            return false;
        }
    }
    fixture.fail = false;
    if (invoke() != 1) {
        return false;
    }
    const auto after = wrapped.copy_world(world, storage);
    return fixture.valid && fixture.calls == 5 && after && after->generation == 2;
}

bool verify_scene_registration_route(ImageFile& image, NonExecutingImage& mapped)
{
    constexpr NativeWaterSceneRegistrationRoute route{image_base + 0x590d548, image_base + 0x38e9fb0};
    if (inspect_native_water_scene_registration_route(image_base, ImageFile::read_image, &image) != route
        || inspect_native_water_scene_registration_route(image_base, NonExecutingImage::read_image, &mapped) != route) {
        return false;
    }
    for (const auto rva : {0x590d548u, 0x38e9fe8u, 0x38ea235u, 0x38ea251u}) {
        image.alter(rva);
        if (inspect_native_water_scene_registration_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    return true;
}

bool verify_water_factory_route(ImageFile& image, NonExecutingImage& mapped)
{
    if (!matches_native_water_factory_route(image_base, ImageFile::read_image, &image)
        || !matches_native_water_factory_route(image_base, NonExecutingImage::read_image, &mapped)
        || matches_native_water_factory_route(image_base + 0x1000, ImageFile::read_image, &image)
        || matches_native_water_factory_route(image_base, nullptr, nullptr)) {
        return false;
    }
    for (const auto rva : {0x6e90190u, 0x5fa4c90u, 0x60df1f8u, water_cold_factory_call,
                           water_cold_alternate_factory_call, 0x3a02f6eu, 0x3a03566u, water_summer_factory_call,
                           0x3a316f0u, 0x39e2550u, 0x39e2a59u, water_factory_proxy_call, water_factory_proxy_return,
                           0x3505908u, water_factory_world_call, water_factory_world_return, 0x39e2ab6u, 0x453337cu}) {
        image.alter(rva);
        if (matches_native_water_factory_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    constexpr NativeWaterWorldFactoryRoute route{
        image_base + 0x60df1f8, image_base + water_factory_world_entry, image_base + water_factory_world_return,
    };
    if (inspect_native_water_world_factory_route(image_base, ImageFile::read_image, &image) != route
        || inspect_native_water_world_factory_route(image_base, NonExecutingImage::read_image, &mapped) != route) {
        return false;
    }
    for (const auto rva : {0x4532c85u, 0x4532cadu, 0x4532e94u, 0x453333au, 0x45337b1u, 0x45337e7u}) {
        image.alter(rva);
        if (inspect_native_water_world_factory_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    constexpr std::uint64_t stack = 0xb00000, output = stack + 0x1e0, descriptor = stack + 0x210;
    return match_native_water_world_factory_invocation(image_base, route.caller_return, stack - 8,
                                                        output, descriptor, UINT64_MAX) == stack
        && !match_native_water_world_factory_invocation(image_base, route.caller_return, stack - 8,
                                                        output + 8, descriptor, UINT64_MAX)
        && !match_native_water_world_factory_invocation(image_base, route.caller_return, stack - 8,
                                                        output, descriptor + 8, UINT64_MAX)
        && !match_native_water_world_factory_invocation(image_base, route.caller_return, stack - 8,
                                                        output, descriptor, UINT32_MAX)
        && !match_native_water_world_factory_invocation(image_base, route.caller_return, stack - 16,
                                                        output, descriptor, UINT64_MAX)
        && !match_native_water_world_factory_invocation(image_base, route.caller_return, UINT64_MAX - 7,
                                                        output, descriptor, UINT64_MAX);
}

bool verify_pami_lifecycle_route(ImageFile& image, NonExecutingImage& mapped)
{
    if (!matches_native_water_pami_lifecycle_route(image_base, ImageFile::read_image, &image)
        || !matches_native_water_pami_lifecycle_route(image_base, NonExecutingImage::read_image, &mapped)
        || matches_native_water_pami_lifecycle_route(image_base + 0x1000, ImageFile::read_image, &image)
        || matches_native_water_pami_lifecycle_route(image_base, nullptr, nullptr)) {
        return false;
    }
    for (const auto rva : {0x6096520u, 0x6096508u, 0x3a37c60u, 0x3a37cbbu, water_pami_constructed,
                           0x3a37dc0u, 0x3a3a97cu, 0x109abc9fu, water_pami_destroy, 0x3a378f0u}) {
        image.alter(rva);
        if (matches_native_water_pami_lifecycle_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    return true;
}

bool verify_attachment_lifecycle_route(ImageFile& image, NonExecutingImage& mapped)
{
    if (!matches_native_water_attachment_lifecycle_route(image_base, ImageFile::read_image, &image)
        || !matches_native_water_attachment_lifecycle_route(image_base, NonExecutingImage::read_image, &mapped)
        || matches_native_water_attachment_lifecycle_route(image_base + 0x1000, ImageFile::read_image, &image)
        || matches_native_water_attachment_lifecycle_route(image_base, nullptr, nullptr)) {
        return false;
    }
    for (const auto rva : {0x601c330u, 0x6094e38u, 0x6093528u, 0x60951f0u, 0x60938e0u,
                           0x36e37f9u, 0x36e3d31u, water_mesh_release_primary, water_mesh_release_companion,
                           water_cold_cleanup, water_summer_cleanup, water_cold_destroy, water_summer_destroy,
                           water_mesh_destroy}) {
        image.alter(rva);
        if (matches_native_water_attachment_lifecycle_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    return true;
}

bool verify_scene_lifecycle_route(ImageFile& image, NonExecutingImage& mapped)
{
    if (!matches_native_water_scene_lifecycle_route(image_base, ImageFile::read_image, &image)
        || !matches_native_water_scene_lifecycle_route(image_base, NonExecutingImage::read_image, &mapped)
        || matches_native_water_scene_lifecycle_route(image_base + 0x1000, ImageFile::read_image, &image)
        || matches_native_water_scene_lifecycle_route(image_base, nullptr, nullptr)) {
        return false;
    }
    for (const auto rva : {0x590d1b8u, 0x590d5b8u, 0x38ea9fcu, water_scene_owner_store, water_scene_owner_retained,
                           0x3df53e4u, 0x3df7507u, 0x3e44dd5u, water_scene_remove, water_scene_destroy}) {
        image.alter(rva);
        if (matches_native_water_scene_lifecycle_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    return true;
}

bool verify_world_lifecycle_route(ImageFile& image, NonExecutingImage& mapped)
{
    if (!matches_native_water_world_lifecycle_route(image_base, ImageFile::read_image, &image)
        || !matches_native_water_world_lifecycle_route(image_base, NonExecutingImage::read_image, &mapped)
        || matches_native_water_world_lifecycle_route(image_base + 0x1000, ImageFile::read_image, &image)
        || matches_native_water_world_lifecycle_route(image_base, nullptr, nullptr)) {
        return false;
    }
    for (const auto rva : {0x60e16a0u, 0x60e16a8u, 0x3cea3eau, water_world_initialize, 0x3cea54du,
                           0x3cea5d8u, 0x3cea5fau, water_world_initialized, water_world_teardown_call,
                           water_world_context_delete_call, 0x3cf018cu, 0x34eb842u, 0x34ec27cu, 0x3ce9989u}) {
        image.alter(rva);
        if (matches_native_water_world_lifecycle_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    constexpr NativeWaterWorldInitializerRoute expected{image_base + 0x60e16a8, image_base + water_world_initialize};
    if (inspect_native_water_world_initializer_route(image_base, ImageFile::read_image, &image) != expected
        || inspect_native_water_world_initializer_route(image_base, NonExecutingImage::read_image, &mapped) != expected) {
        return false;
    }
    for (const auto rva : {0x3ce9afbu, 0x3cea897u, 0x3ceabe1u, 0x3ceafdbu, 0x3ceaff5u}) {
        image.alter(rva);
        if (inspect_native_water_world_initializer_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    constexpr NativeWaterWorldOwnerRoute paired{
        expected, image_base + 0x60e16a0, image_base + 0x3ce90b0, image_base + 0x40c8e85,
    };
    if (inspect_native_water_world_owner_route(image_base, ImageFile::read_image, &image) != paired
        || inspect_native_water_world_owner_route(image_base, NonExecutingImage::read_image, &mapped) != paired) {
        return false;
    }
    for (const auto rva : {0x3ce90b0u, 0x3ce90bfu, 0x3ce90edu, 0x3ce9100u, 0x40c8e17u, 0x40c8e83u}) {
        image.alter(rva);
        if (inspect_native_water_world_owner_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    return true;
}

bool verify_world_lifetime()
{
    constexpr std::uint64_t stack = 0xb00000, owner = 0x410000, context = 0x420000, world = 0x430000;
    std::array<std::uint8_t, 8> published_owner{}, owner_header{}, owner_context{}, context_slot{}, fallback_slot{};
    std::array<std::uint8_t, 0x68> context_bytes{};
    std::array<std::uint8_t, 0x128> world_bytes{};
    const auto put = [](auto& bytes, std::size_t offset, std::uint64_t value) {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    };
    put(published_owner, 0, owner);
    put(owner_header, 0, image_base + 0x60e16a0);
    put(owner_context, 0, context);
    put(context_slot, 0, context);
    put(fallback_slot, 0, world);
    put(context_bytes, 0x60, world);
    put(world_bytes, 0, image_base + 0x60df460);
    put(world_bytes, 0x18, image_base + 0x60df198);
    put(world_bytes, 0x20, image_base + 0x60def90);
    const NativeWaterWorldOwnerCopy copies{
        {image_base + 0x70ddac8, published_owner}, {owner, owner_header}, {owner + 0x340, owner_context},
        {99, {image_base + 0x70dc2f0, context_slot}, {context, context_bytes},
         {image_base + 0x71ac260, fallback_slot}, {world, world_bytes}},
    };

    const std::array inputs{copies.published_owner, copies.owner, copies.context_link,
        copies.physics.context_slot, copies.physics.context, copies.physics.fallback_slot,
        CopiedNativeBytes{world, std::span(world_bytes).first(0x28)}};
    struct Reader {
        std::span<const CopiedNativeBytes> copies;
        unsigned reads = 0;
    } reader{inputs};
    const auto read = [](void* context, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept -> std::size_t {
        auto& reader = *static_cast<Reader*>(context);
        ++reader.reads;
        for (const auto& copy : reader.copies) {
            if (copy.address == address && copy.bytes.size() == bytes.size()) {
                std::ranges::copy(copy.bytes, bytes.begin());
                return bytes.size();
            }
        }
        return 0;
    };
    NativeWaterWorldOwnerStorage storage{};
    if (copy_native_water_world_owner(image_base, owner + 8, read, &reader, storage) || reader.reads != 1) {
        return false;
    }
    reader.reads = 0;
    const auto owned = copy_native_water_world_owner(image_base, owner, read, &reader, storage);
    if (!owned || reader.reads != 7 || owned->physics.generation || owned->physics.world.address != world) {
        return false;
    }

    NativeWaterWorldLifetimeTrace trace(image_base);
    const NativeWaterWorldLifecycleBoundary enter{water_world_initialize, stack, owner};
    const NativeWaterWorldLifecycleBoundary complete{water_world_initialized, stack - 0x138, owner};
    const NativeWaterWorldLifecycleBoundary teardown{water_world_teardown_call, stack, owner};
    const NativeWaterWorldLifecycleBoundary delete_context{water_world_context_delete_call, stack, context};
    if (trace.complete(complete, copies) || trace.active_generation() || trace.current(0, copies)
        || !trace.begin(enter)
        || trace.complete({complete.rva, complete.stack + 8, owner}, copies)
        || trace.complete(complete, copies) || !trace.begin(enter)) {
        return false;
    }
    put(owner_context, 0, context + 8);
    if (trace.complete(complete, copies) || trace.active_generation()) {
        return false;
    }

    put(owner_context, 0, context);
    if (!trace.begin(enter) || !trace.complete(complete, *owned) || trace.active_generation() != 1
        || trace.retire({teardown.rva, stack, owner + 8})) {
        return false;
    }
    const auto first = trace.current(1, copies);
    if (!first || first->generation != 1 || first->world.address != world || trace.current(99, copies)) {
        return false;
    }
    put(fallback_slot, 0, world + 8);
    if (trace.current(1, copies)) {
        return false;
    }

    put(fallback_slot, 0, world);
    if (!trace.retire(teardown) || trace.active_generation() || trace.current(1, copies)
        || !trace.begin(enter) || !trace.complete(complete, copies) || trace.active_generation() != 2
        || trace.current(1, copies) || !trace.current(2, copies)
        || !trace.retire(delete_context) || trace.current(2, copies)
        || !trace.begin(enter) || trace.begin(enter) || trace.complete(complete, copies)
        || !trace.begin(enter) || !trace.complete(complete, copies) || !trace.current(3, copies)) {
        return false;
    }
    trace.report_loss();
    return !trace.active_generation() && !trace.current(3, copies);
}

bool verify_queued_removal_route(ImageFile& image, NonExecutingImage& mapped)
{
    const auto disk = inspect_native_water_queued_removal_route(image_base, ImageFile::read_image, &image);
    const auto loaded = inspect_native_water_queued_removal_route(image_base, NonExecutingImage::read_image, &mapped);
    if (!disk || disk != loaded || disk->slot != image_base + 0x60df218 || disk->original != image_base + 0x453db40
        || inspect_native_water_queued_removal_route(image_base + 0x1000, ImageFile::read_image, &image)
        || inspect_native_water_queued_removal_route(image_base, nullptr, nullptr)) {
        return false;
    }
    for (const auto rva : {0x60df218u, 0x452aa5cu, 0x3cf015cu, 0x34ed1dcu, 0x452a070u, 0x453db40u, 0x453db6eu,
                           0x3cec4f9u, 0x3cec57au, 0x3cec59cu, 0x34ed782u, 0x452a11bu, 0x3ceca96u,
                           0x34eac53u, 0x34eac86u}) {
        image.alter(rva);
        if (inspect_native_water_queued_removal_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    return true;
}

bool verify_guarded_presence()
{
    constexpr std::uint64_t stack = 0xa20000, vector = 0xa40000, tls = 0xb20000;
    constexpr std::uint64_t owner = 0x420000, world = 0x450000;
    constexpr std::uint64_t table = 0x460000, page = 0x470000, row = page + 0x180;
    constexpr std::uint32_t handle = 0x1200002c;
    constexpr std::uint64_t token = (std::uint64_t{1} << 63) | handle;
    struct Fixture {
        std::uint64_t caller = image_base + 0x3509a55;
        std::uint64_t body_caller = image_base + 0x3d0c987;
        std::uint64_t wrapper_caller = image_base + 0x5c2a2a;
        std::uint64_t movement_caller = image_base + 0xb0277c;
        std::uint8_t descriptor = 0x47;
        std::uint32_t mode = 0;
        std::uint64_t owner_value = owner;
        unsigned world_reads = 0;
        std::uint64_t page_address = page;
        std::array<std::uint8_t, 0x8d> body{};
        std::size_t row_size = body.size();
        unsigned page_reads = 0;
        unsigned body_reads = 0;
    } fixture;
    const auto read = [](void* context, std::uint64_t at, std::span<std::uint8_t> bytes) noexcept -> std::size_t {
        auto& f = *static_cast<Fixture*>(context);
        const auto copy = [&](auto value) -> std::size_t {
            if (bytes.size() != sizeof(value)) {
                return 0;
            }
            std::memcpy(bytes.data(), &value, sizeof(value));
            return sizeof(value);
        };
        if (at == stack) {
            return copy(f.caller);
        }
        if (at == stack + 0x188) {
            return copy(f.body_caller);
        }
        if (at == stack + 0x1d8) {
            return copy(f.wrapper_caller);
        }
        if (at == stack + 0x218) {
            return copy(f.movement_caller);
        }
        if (at == stack + 0x178 || at == stack + 0x1b0) {
            return copy(f.descriptor);
        }
        if (at == vector) {
            return copy(tls);
        }
        if (at == tls + 0xfa4b0) {
            return copy(f.mode);
        }
        if (at == image_base + 0x70dc2f0) {
            ++f.world_reads;
            return copy(f.owner_value);
        }
        if (at == table + 8) {
            ++f.page_reads;
            return copy(f.page_address);
        }
        if (at == row && bytes.size() == f.body.size()) {
            ++f.body_reads;
            std::memcpy(bytes.data(), f.body.data(), f.row_size);
            return f.row_size;
        }
        return at == owner + 0x60 || at == owner + 0x68 ? copy(world) : 0;
    };
    constexpr NativeWaterGuardedPresenceCall call{stack, vector, world + 0x20};
    if (!matches_native_water_guarded_presence(image_base, call, read, &fixture) || fixture.world_reads != 1) {
        return false;
    }
    for (const auto flags : {0x42, 0x43, 0x46, 0x4f, 0xc7}) {
        fixture.descriptor = static_cast<std::uint8_t>(flags);
        if (matches_native_water_guarded_presence(image_base, call, read, &fixture)) {
            return false;
        }
    }
    fixture.descriptor = 0x47;
    fixture.mode = 1;
    if (matches_native_water_guarded_presence(image_base, call, read, &fixture) || fixture.world_reads != 1) {
        return false;
    }
    fixture.mode = 0;
    ++fixture.caller;
    if (matches_native_water_guarded_presence(image_base, call, read, &fixture) || fixture.world_reads != 1) {
        return false;
    }
    --fixture.caller;
    if (matches_native_water_guarded_presence(image_base, {stack, vector + 8, world + 0x20}, read, &fixture)
        || fixture.world_reads != 1
        || matches_native_water_guarded_presence(image_base, {stack, vector, world + 0x28}, read, &fixture)) {
        return false;
    }
    fixture.owner_value = 0;
    if (matches_native_water_guarded_presence(image_base, call, read, &fixture)) {
        return false;
    }
    fixture.owner_value = owner;

    const auto put = [](auto& bytes, std::size_t offset, auto value) {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    };
    std::array<std::uint8_t, 8> context_slot{}, fallback_slot{};
    std::array<std::uint8_t, 0x68> context{};
    std::array<std::uint8_t, 0x128> world_bytes{};
    put(context_slot, 0, owner);
    put(fallback_slot, 0, world);
    put(context, 0x60, world);
    put(world_bytes, 0, image_base + 0x60df460);
    put(world_bytes, 0x18, image_base + 0x60df198);
    put(world_bytes, 0x20, image_base + 0x60def90);
    put(world_bytes, 0x40, table);
    put(world_bytes, 0x124, std::uint32_t{44});
    put(fixture.body, 0x50, handle);
    fixture.body[0x54] = 2;
    fixture.body[0x8c] = 1;
    const NativePhysicsWorldCopy world_copy{
        7, {image_base + 0x70dc2f0, context_slot}, {owner, context},
        {image_base + 0x71ac260, fallback_slot}, {world, world_bytes}
    };
    const BoundNativeWaterToken expected{
        {{NativeWaterAttachmentRole::cold, image_base, 0x481000, 3, {{0x482000, 1}, 0x483000, 2, 0x484000}},
         token, 5},
        world, world_copy.generation
    };
    NativeWaterGuardedPresenceResult result{call, token, true};
    auto current = std::optional{expected};
    auto copied_world = world_copy;
    const auto replay = [&] {
        return replay_guarded_native_water_membership(expected, current, copied_world, result, read, &fixture);
    };
    NativeWaterGuardedBodyReturn body_return{guarded_water_body_return, stack, tls, token, row};
    const auto capture_body = [&] {
        return capture_guarded_native_water_body(expected, current, copied_world, body_return, handle, read, &fixture);
    };
    if (capture_body() != NativeWaterMembership::active || fixture.page_reads != 1 || fixture.body_reads != 1) {
        return false;
    }
    fixture.body[0x8c] = 0;
    if (capture_body() != NativeWaterMembership::present || fixture.page_reads != 2 || fixture.body_reads != 2) {
        return false;
    }
    fixture.body[0x8c] = 1;
    for (auto* changed : {&fixture.body_caller, &fixture.wrapper_caller, &fixture.movement_caller,
                          &body_return.token_argument, &body_return.tls_block}) {
        ++*changed;
        if (capture_body() || fixture.page_reads != 2 || fixture.body_reads != 2) {
            return false;
        }
        --*changed;
    }
    fixture.descriptor = 0x43;
    if (capture_body()) {
        return false;
    }
    fixture.descriptor = 0x47;
    fixture.mode = 1;
    if (capture_body()) {
        return false;
    }
    fixture.mode = 0;
    ++current->world_generation;
    if (capture_body() || fixture.page_reads != 2 || fixture.body_reads != 2) {
        return false;
    }
    current = expected;
    ++body_return.body;
    if (capture_body() || fixture.page_reads != 3 || fixture.body_reads != 2) {
        return false;
    }
    --body_return.body;
    fixture.page_address = page + 0x1000;
    if (capture_body() || fixture.page_reads != 4 || fixture.body_reads != 2) {
        return false;
    }
    fixture.page_address = page;
    --fixture.row_size;
    if (capture_body() || fixture.page_reads != 5 || fixture.body_reads != 3) {
        return false;
    }
    ++fixture.row_size;
    fixture.page_reads = 0;
    fixture.body_reads = 0;

    ++copied_world.generation;
    if (replay() || capture_body()) {
        return false;
    }
    copied_world = world_copy;
    ++current->token.attachment.source.scene_generation;
    if (replay()) {
        return false;
    }
    current = expected;
    ++current->token.attachment.generation;
    if (replay()) {
        return false;
    }
    current.reset();
    if (replay()) {
        return false;
    }
    current = expected;
    result.token_argument ^= std::uint64_t{1} << 49;
    if (replay()) {
        return false;
    }
    result.token_argument = token;
    fixture.owner_value += 8;
    if (replay()) {
        return false;
    }
    fixture.owner_value = owner;
    fixture.descriptor = 0x43;
    if (replay() || fixture.page_reads != 0 || fixture.body_reads != 0) {
        return false;
    }

    fixture.descriptor = 0x47;
    if (replay() != NativeWaterMembership::active || fixture.page_reads != 1 || fixture.body_reads != 1) {
        return false;
    }
    fixture.body[0x8c] = 0;
    if (replay() != NativeWaterMembership::present) {
        return false;
    }
    result.present = false;
    if (replay()) {
        return false;
    }
    put(fixture.body, 0x50, handle ^ 0x01000000u);
    if (replay() != NativeWaterMembership::absent) {
        return false;
    }
    result.present = true;
    if (replay()) {
        return false;
    }
    put(fixture.body, 0x50, handle);
    --fixture.row_size;
    if (replay()) {
        return false;
    }
    const auto row_reads = fixture.body_reads;
    fixture.page_address = 0;
    if (replay() || fixture.body_reads != row_reads) {
        return false;
    }
    put(world_bytes, 0x124, std::uint32_t{43});
    const auto page_reads = fixture.page_reads;
    if (replay()) {
        return false;
    }
    result.present = false;
    return replay() == NativeWaterMembership::absent
        && fixture.page_reads == page_reads && fixture.body_reads == row_reads;
}

bool verify_actor_retention_route(ImageFile& image, NonExecutingImage& mapped)
{
    const auto disk = inspect_native_selected_actor_retention_route(image_base, ImageFile::read_image, &image);
    const auto loaded = inspect_native_selected_actor_retention_route(image_base, NonExecutingImage::read_image, &mapped);
    if (!disk || disk != loaded
        || disk->slots != std::array{image_base + 0x5914908, image_base + 0x5914e18, image_base + 0x5915338}
        || disk->entry != image_base + 0x5adcf0 || disk->retain_return != 0x192d8c1
        || disk->selection_return != selected_player_guard_return
        || inspect_native_selected_actor_retention_route(image_base + 0x1000, ImageFile::read_image, &image)
        || inspect_native_selected_actor_retention_route(image_base, nullptr, nullptr)) {
        return false;
    }
    for (const auto rva : {0x5914908u, 0x5914e18u, 0x5915338u, 0x5e219bu, 0x5e21b6u, 0x192d843u,
                           0x192d8abu, 0x192d8c1u, 0x192d8d9u, 0x5adcf4u}) {
        image.alter(rva);
        if (inspect_native_selected_actor_retention_route(image_base, ImageFile::read_image, &image)) {
            return false;
        }
    }
    image.alter(0);
    return true;
}

struct ActorRetentionFixture {
    static constexpr std::uint64_t stack = 0xa40000;
    static constexpr std::uint64_t retained_actor = 0x432000;
    static constexpr std::uint64_t selected_user = 0x531000;

    static std::size_t read(void* context, std::uint64_t address, std::span<std::uint8_t> out) noexcept
    {
        auto& fixture = *static_cast<ActorRetentionFixture*>(context);
        if (address == stack && out.size() == fixture.frame.size()) {
            std::ranges::copy(fixture.frame, out.begin());
        } else if (address == stack + 0x160 && out.size() == fixture.guard.size()) {
            std::ranges::copy(fixture.guard, out.begin());
        } else if (address == retained_actor && out.size() == fixture.actor_bytes.size()) {
            ++fixture.actor_reads;
            std::ranges::copy(fixture.actor_bytes, out.begin());
        } else {
            return 0;
        }
        return out.size();
    }

    static void put(std::span<std::uint8_t> bytes, std::size_t offset, std::uint64_t value) noexcept
    {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    }

    std::array<std::uint8_t, 0x58> frame{};
    std::array<std::uint8_t, 0x11> guard{};
    std::array<std::uint8_t, 0xa8> actor_bytes{};
    unsigned actor_reads = 0;
};

bool verify_actor_retention_observation()
{
    using Fixture = ActorRetentionFixture;
    Fixture witness;
    Fixture::put(witness.frame, 0, image_base + 0x192d8c1);
    Fixture::put(witness.frame, 0x40, image_base + selected_player_guard_return);
    Fixture::put(witness.frame, 0x50, Fixture::stack + 0x140);
    Fixture::put(witness.guard, 0, image_base + 0x5900448);
    Fixture::put(witness.guard, 8, Fixture::retained_actor);
    witness.guard[0x10] = 1;
    Fixture::put(witness.actor_bytes, 0, image_base + 0x5914848);
    Fixture::put(witness.actor_bytes, 0xa0, Fixture::selected_user);
    witness.actor_bytes[0x94] = 1;
    const NativeSelectedActorRetainedCall call{Fixture::stack, Fixture::retained_actor, 4, 0x10, 1};
    const auto observe = [&](NativeSelectedActorRetainedCall input) {
        constexpr NativeSelectedActorRetentionRoute route{{}, 0, 0x192d8c1, selected_player_guard_return};
        return match_native_selected_actor_retained_call(image_base, route, input, Fixture::read, &witness);
    };

    const auto selected = observe(call);
    if (!selected || selected->actor != Fixture::retained_actor || selected->selected_user != Fixture::selected_user
        || witness.actor_reads != 1) {
        return false;
    }
    for (auto input : {NativeSelectedActorRetainedCall{Fixture::stack, Fixture::retained_actor, 4, 0x10, 0},
                       NativeSelectedActorRetainedCall{Fixture::stack, Fixture::retained_actor, 4, 0x20, 1},
                       NativeSelectedActorRetainedCall{Fixture::stack, Fixture::retained_actor, 3, 0x10, 1},
                       NativeSelectedActorRetainedCall{Fixture::stack, Fixture::retained_actor + 8, 4, 0x10, 1}}) {
        if (observe(input)) {
            return false;
        }
    }
    for (const auto offset : {0u, 0x40u, 0x50u}) {
        witness.frame[offset] ^= 1;
        if (observe(call)) {
            return false;
        }
        witness.frame[offset] ^= 1;
    }
    witness.guard[0x10] = 0;
    if (observe(call) || witness.actor_reads != 1) {
        return false;
    }
    witness.guard[0x10] = 1;
    witness.actor_bytes[0x94] = 0;
    if (observe(call)) {
        return false;
    }
    witness.actor_bytes[0x94] = 1;
    Fixture::put(witness.actor_bytes, 0xa0, 0);
    return !observe(call);
}

bool registered_ranges_match(std::span<const WindowsFieldRelay> plan, bool registered)
{
    for (const auto& relay : plan) {
        const auto matches_range = [&](const GatewayUnwindRange& expected) {
            DWORD64 base = 0;
            const auto* entry = RtlLookupFunctionEntry(relay.gateway + expected.begin, &base, nullptr);
            if (registered) {
                return entry && base == relay.gateway && entry->BeginAddress == expected.begin
                    && entry->EndAddress == expected.end && entry->UnwindData == expected.unwind;
            }
            return !entry;
        };
        if (!std::ranges::all_of(relay.image.ranges, matches_range)
            || (relay.image.prefix && !matches_range(*relay.image.prefix))) {
            return false;
        }
        MEMORY_BASIC_INFORMATION page{};
        if (!VirtualQuery(reinterpret_cast<void*>(relay.gateway), &page, sizeof(page))
            || page.Protect != PAGE_EXECUTE_READ) {
            return false;
        }
    }
    return true;
}

bool verify_session(ImageFile& image, const Placements& placements, const Plan& plan, WindowsFieldGatewayPages& pages)
{
    Observations observed;
    WindowsWaterDiagnosticBindings binding(image_base, 0, Observations::read, nullptr, &observed);
    DetachedHost host(plan);
    host.windows_registry = pages.registry();
    const auto target = binding.update_target();
    const auto event = Observations::scheduled();
    host.staged_probe = target;
    target.observe(&event, target.context);
    WindowsWaterDiagnosticSession without_drain(binding, placements, ImageFile::read_image, &image,
                                                host.registry(), host.sites(), {});
    if (without_drain.install() || !without_drain.retire() || host.registered || host.writes || observed.reads
        || binding.request_count_snapshot() || binding.take_count_snapshot()) {
        return false;
    }

    WindowsWaterDiagnosticSession session(binding, placements, ImageFile::read_image, &image,
                                         host.registry(), host.sites(), host.paths());
    if (!session.install() || session.state() != WindowsFieldRelayState::active || !host.exact(true)
        || host.held || host.registered != plan.size() || binding.counts() || observed.reads
        || pages.release() || !registered_ranges_match(plan, true)) {
        return false;
    }
    WindowsWaterDiagnosticSession duplicate(binding, placements, ImageFile::read_image, &image,
                                           host.registry(), host.sites(), host.paths());
    if (duplicate.install() || !duplicate.retire() || host.registered != plan.size()) {
        return false;
    }
    auto unrelated = event;
    unrelated.rip = image_base + support_scheduled_return;
    std::jthread early([&] { target.observe(&unrelated, target.context); });
    early.join();
    if (binding.counts() || observed.reads || !binding.request_count_snapshot() || binding.take_count_snapshot()) {
        return false;
    }
    ++observed.phase;
    std::jthread wrong_parent([&] { target.observe(&event, target.context); });
    wrong_parent.join();
    if (observed.phase_reads != 1 || observed.reads || binding.counts()) {
        return false;
    }
    --observed.phase;
    target.observe(&event, target.context);
    auto count = binding.counts();
    if (!count || count->scheduled != 1 || count->completed_calls || observed.reads != 1
        || binding.take_count_snapshot()) {
        return false;
    }
    std::jthread foreign([&] { target.observe(&event, target.context); });
    foreign.join();
    if (observed.reads != 1) {
        return false;
    }

    observed.phase = image_base + support_scheduler_second_phase_return;
    target.observe(&unrelated, target.context);
    observed.phase = image_base + support_scheduler_first_phase_return;
    target.observe(&unrelated, target.context);
    if (binding.take_count_snapshot()) {
        return false;
    }
    target.observe(&event, target.context);
    target.observe(&unrelated, target.context);
    bool got_snapshot = false;
    std::jthread reader([&] {
        const auto snapshot = binding.take_count_snapshot();
        got_snapshot = !binding.counts() && snapshot && snapshot->scheduled == 2
            && snapshot->completed_calls == 1 && snapshot->lost == 1 && !binding.take_count_snapshot();
    });
    reader.join();
    target.observe(&event, target.context);
    target.observe(&unrelated, target.context);
    if (!got_snapshot || observed.reads != 3 || binding.take_count_snapshot() || !binding.request_count_snapshot()
        || session.retire() || !host.exact(false) || host.registered != plan.size()
        || host.drain_checks != 1 || host.held || !registered_ranges_match(plan, true)) {
        return false;
    }
    target.observe(&event, target.context);
    target.observe(&unrelated, target.context);
    host.allow_drain = true;
    host.fail_remove = 7;
    if (observed.reads != 3 || binding.take_count_snapshot() || binding.request_count_snapshot()
        || session.retire() || host.registered != 8 || host.drain_checks != 2) {
        return false;
    }
    host.fail_remove = no_failure;
    return session.retire() && session.retire() && session.state() == WindowsFieldRelayState::retired
        && host.exact(false) && !host.registered && !host.mixed_release && registered_ranges_match(plan, false);
}

bool verify_failed_install(ImageFile& image, const Placements& placements, const Plan& plan)
{
    for (std::size_t i = 0; i < plan.size(); ++i) {
        Observations observed;
        WindowsWaterDiagnosticBindings binding(image_base, 0, Observations::read, nullptr, &observed);
        DetachedHost host(plan);
        host.fail_redirect = i;
        host.fail_restore = i == plan.size() - 1;
        WindowsWaterDiagnosticSession session(binding, placements, ImageFile::read_image, &image,
                                             host.registry(), host.sites(), host.paths());
        if (session.install()) {
            return false;
        }
        if (host.fail_restore) {
            if (!host.held || host.registered != plan.size() || session.retire() || host.drain_checks
                || session.state() != WindowsFieldRelayState::retiring) {
                return false;
            }
            host.fail_restore = false;
        }
        const auto target = binding.update_target();
        const auto event = Observations::scheduled();
        target.observe(&event, target.context);
        if (!session.retire() || !host.exact(false) || host.held || host.registered
            || host.published || host.mixed_release || host.drain_checks || observed.reads) {
            return false;
        }
    }

    Observations observed;
    WindowsWaterDiagnosticBindings binding(image_base, 0, Observations::read, nullptr, &observed);
    DetachedHost host(plan);
    host.fail_add = 9;
    host.fail_remove = 6;
    WindowsWaterDiagnosticSession session(binding, placements, ImageFile::read_image, &image,
                                         host.registry(), host.sites(), host.paths());
    if (session.install() || host.registered != 7 || host.writes || host.held || session.retire()) {
        return false;
    }
    host.fail_remove = no_failure;
    return session.retire() && host.exact(false) && !host.registered && !host.published;
}

struct DetachedFactorySlot {
    WindowsWaterFactorySlotBackend backend() noexcept
    {
        return {this, stage, open, retire,
                scene ? WindowsWaterSlotSet::factory_and_scene : WindowsWaterSlotSet::factory};
    }

    DetachedHost& host;
    WindowsWaterDiagnosticBindings& binding;
    WindowsWaterFactoryGatewayBinding& factory;
    WindowsWaterLifetimeSource* scene = nullptr;
    unsigned stage_calls = 0;
    unsigned open_calls = 0;
    unsigned retire_calls = 0;
    bool allow_stage = true;
    bool allow_open = true;
    bool allow_retire = true;
    bool held = false;
    bool valid = true;

private:
    static bool stage(void* context, std::uint64_t base, NativeWaterWorldFactoryRoute route,
                      WindowsWaterFactoryGatewayBinding& observer,
                      std::optional<WindowsWaterSceneSlotSource> scene_source) noexcept
    {
        auto& slot = *static_cast<DetachedFactorySlot*>(context);
        ++slot.stage_calls;
        slot.valid &= slot.host.held && !slot.host.writes && !slot.held
            && slot.host.registered == water_transport_slot_relay_count
            && base == image_base && &observer == &slot.factory
            && route == NativeWaterWorldFactoryRoute{
                image_base + 0x60df1f8, image_base + water_factory_world_entry, image_base + water_factory_world_return}
            && scene_source.has_value() == (slot.scene != nullptr) && !slot.binding.request_count_snapshot();
        if (scene_source) {
            slot.valid &= scene_source->observer == slot.scene
                && scene_source->route == NativeWaterSceneRegistrationRoute{image_base + 0x590d548, image_base + 0x38e9fb0};
        }
        slot.held = true;
        return slot.allow_stage && slot.valid;
    }

    static bool open(void* context) noexcept
    {
        auto& slot = *static_cast<DetachedFactorySlot*>(context);
        ++slot.open_calls;
        slot.valid &= slot.held && !slot.host.held && slot.host.exact(true)
            && !slot.binding.request_count_snapshot();
        return slot.allow_open && slot.valid;
    }

    static bool retire(void* context) noexcept
    {
        auto& slot = *static_cast<DetachedFactorySlot*>(context);
        ++slot.retire_calls;
        slot.valid &= slot.held && !slot.binding.request_count_snapshot();
        if (!slot.allow_retire) {
            return false;
        }
        slot.held = false;
        return slot.valid;
    }
};

bool verify_transport_session(ImageFile& image, NonExecutingImage& mapped,
                              std::span<const std::uint32_t, water_diagnostic_relay_count> diagnostic_sites)
{
    constexpr std::array lifetime_sites{
        water_world_init_capture, water_world_ready_capture, water_world_teardown_call,
        water_world_context_delete_call, water_pami_construct_capture, water_pami_destroy_capture,
        water_scene_owner_release, water_scene_owner_retained, water_scene_remove_capture,
        water_scene_destroy_capture, water_mesh_init_selector_capture, water_mesh_update_selector_return,
        water_mesh_release_primary, water_mesh_release_companion, water_mesh_destroy_capture,
        water_cold_cleanup_capture, water_summer_cleanup_capture, water_cold_destroy_capture, water_summer_destroy_capture,
        water_scene_attachment_registration,
    };
    constexpr std::array factory_sites{
        water_cold_factory_call, water_cold_alternate_factory_call, water_summer_factory_call,
        water_factory_proxy_capture, water_factory_world_capture, water_factory_world_return, water_factory_proxy_return,
        water_cold_token_store, water_cold_alternate_token_store, water_summer_token_store,
    };
    static_assert(lifetime_sites.size() == water_lifetime_relay_count && factory_sites.size() == water_factory_relay_count);
    constexpr auto factory_begin = water_diagnostic_relay_count + water_lifetime_relay_count;
    std::array<std::uint32_t, water_transport_relay_count> sites{};
    std::ranges::copy(diagnostic_sites, sites.begin());
    std::ranges::copy(lifetime_sites, sites.begin() + water_diagnostic_relay_count);
    std::ranges::copy(factory_sites, sites.begin() + factory_begin);

    WindowsFieldGatewayPages pages;
    if (pages.reserve(image_base, image.image_bytes(), sites.size() + 1)
        || !pages.reserve(image_base, image.image_bytes(), sites.size())) {
        return false;
    }
    std::array<WindowsFieldRelayPlacement, water_transport_relay_count> placements{};
    for (std::size_t i = 0; i < sites.size(); ++i) {
        const auto placement = pages.placement(i, sites[i]);
        if (!placement) {
            return false;
        }
        placements[i] = *placement;
    }

    Observations observed;
    std::array<PamiResourceLifetime, 1> pami{};
    std::array<NativeWaterSceneLifetimeTrace::Slot, 1> scenes{};
    std::array<std::optional<BoundNativeWaterToken>, 2> candidates{};
    WindowsWaterLifetimeSource lifetime(image_base, {WaterArchiveRoot::base, "leveldata/hda/test.pami", {}},
        pami, scenes, Observations::read, &observed, WindowsWaterLifetimeSource::WorldEntry::inline_relay, nullptr,
        candidates);
    std::array<WindowsWaterFactoryGatewayBinding::ThreadSlot, 2> threads{};
    WindowsWaterFactoryGatewayBinding factory(image_base, threads, lifetime.factory_source());
    WindowsWaterDiagnosticBindings binding(image_base, 0, Observations::read, nullptr, &observed, &lifetime);
    const auto plan = binding.plan_transport(placements, factory, ImageFile::read_image, &image);
    const auto mapped_plan = binding.plan_transport(placements, factory, NonExecutingImage::read_image, &mapped);
    if (!plan || !mapped_plan || !std::ranges::equal(*plan, *mapped_plan, [](const auto& disk, const auto& memory) {
            return disk.code.site == memory.code.site && disk.gateway == memory.gateway
                && disk.code.original == memory.code.original && disk.code.redirect == memory.code.redirect
                && disk.code.resume == memory.code.resume;
        })) {
        return false;
    }

    auto bad_placements = placements;
    bad_placements[factory_begin].gateway = bad_placements[0].gateway;
    WindowsWaterFactoryGatewayBinding wrong_source(image_base, GetCurrentThreadId(), {});
    if (binding.plan_transport(bad_placements, factory, ImageFile::read_image, &image)
        || binding.plan_transport(placements, wrong_source, ImageFile::read_image, &image)) {
        return false;
    }
    bad_placements[factory_begin] = placements[factory_begin];
    bad_placements[factory_begin].gateway = image_base + sites[0];
    if (binding.plan_transport(bad_placements, factory, ImageFile::read_image, &image)) {
        return false;
    }
    image.alter(water_scene_attachment_registration);
    const auto altered_refused = !binding.plan_transport(placements, factory, ImageFile::read_image, &image);
    image.alter(0);
    if (!altered_refused) {
        return false;
    }

    for (const auto failed_site : {std::size_t{0}, water_diagnostic_relay_count, factory_begin, sites.size() - 1}) {
        WindowsWaterDiagnosticBindings failing(image_base, 0, Observations::read, nullptr, &observed, &lifetime);
        DetachedHost host(*plan);
        host.fail_redirect = failed_site;
        host.fail_restore = failed_site == sites.size() - 1;
        WindowsWaterDiagnosticSession session(failing, placements, ImageFile::read_image, &image,
            host.registry(), host.sites(), host.paths(), &factory);
        if (session.install()) {
            return false;
        }
        if (host.fail_restore) {
            if (!host.held || host.registered != sites.size() || session.retire() || host.drain_checks) {
                return false;
            }
            host.fail_restore = false;
        }
        if (!session.retire() || !host.exact(false) || host.registered || host.published || host.mixed_release) {
            return false;
        }
    }

    const auto typed_places = [&] {
        std::array<WindowsFieldRelayPlacement, water_transport_slot_relay_count> result{};
        std::ranges::copy_if(placements, result.begin(), [](const auto& placement) {
            return placement.site_rva != water_factory_world_capture && placement.site_rva != water_factory_world_return;
        });
        return result;
    }();
    const auto typed = binding.plan_transport_with_factory_slot(typed_places, factory, ImageFile::read_image, &image);
    const auto typed_mapped = binding.plan_transport_with_factory_slot(
        typed_places, factory, NonExecutingImage::read_image, &mapped);
    if (!typed || !typed_mapped || typed->route != typed_mapped->route
        || binding.plan_transport_with_factory_slot(placements, factory, ImageFile::read_image, &image)
        || binding.plan_transport(typed_places, factory, ImageFile::read_image, &image)) {
        return false;
    }
    std::size_t typed_index = 0;
    for (const auto& relay : *plan) {
        if (relay.code.site == image_base + water_factory_world_capture
            || relay.code.site == image_base + water_factory_world_return) {
            continue;
        }
        const auto& actual = typed->relays[typed_index];
        const auto& memory = typed_mapped->relays[typed_index++];
        if (actual.code.site != relay.code.site || actual.gateway != relay.gateway
            || actual.code.site != memory.code.site || actual.code.original != relay.code.original
            || actual.code.original != memory.code.original || actual.code.redirect != memory.code.redirect
            || actual.code.resume != relay.code.resume || actual.code.resume != memory.code.resume) {
            return false;
        }
    }

    for (const auto changed : {water_factory_world_return, 0x38e9fe8u}) {
        WindowsWaterDiagnosticBindings checking(image_base, 0, Observations::read, nullptr, &observed, &lifetime);
        DetachedHost host(typed->relays);
        host.alter_image = &image;
        host.alter_rva = changed;
        DetachedFactorySlot slot{host, checking, factory, &lifetime};
        WindowsWaterDiagnosticSession session(checking, typed_places, ImageFile::read_image, &image,
            host.registry(), host.sites(), host.paths(), &factory, slot.backend());
        const bool refused = !session.install();
        image.alter(0);
        if (!refused || !session.retire() || host.writes || host.registered || slot.stage_calls) {
            return false;
        }
    }

    {
        WindowsWaterDiagnosticBindings failing(image_base, 0, Observations::read, nullptr, &observed, &lifetime);
        DetachedHost host(typed->relays);
        DetachedFactorySlot slot{host, failing, factory};
        slot.allow_stage = false;
        slot.allow_retire = false;
        WindowsWaterDiagnosticSession session(failing, typed_places, ImageFile::read_image, &image,
            host.registry(), host.sites(), host.paths(), &factory, slot.backend());
        if (session.install() || !slot.valid || slot.stage_calls != 1 || slot.open_calls
            || slot.retire_calls != 1 || !slot.held || host.writes || host.registered != typed_places.size()) {
            return false;
        }
        slot.allow_retire = true;
        if (!session.retire() || slot.held || host.registered || !host.exact(false)) {
            return false;
        }
    }

    {
        WindowsWaterDiagnosticBindings failing(image_base, 0, Observations::read, nullptr, &observed, &lifetime);
        DetachedHost host(typed->relays);
        host.fail_redirect = typed_places.size() - 1;
        DetachedFactorySlot slot{host, failing, factory};
        WindowsWaterDiagnosticSession session(failing, typed_places, ImageFile::read_image, &image,
            host.registry(), host.sites(), host.paths(), &factory, slot.backend());
        if (session.install() || !session.retire() || !slot.valid || slot.stage_calls != 1 || slot.open_calls
            || slot.retire_calls != 1 || slot.held || host.published || host.mixed_release || !host.exact(false)
            || host.registered || host.drain_checks) {
            return false;
        }
    }

    {
        WindowsWaterDiagnosticBindings failing(image_base, 0, Observations::read, nullptr, &observed, &lifetime);
        DetachedHost host(typed->relays);
        DetachedFactorySlot slot{host, failing, factory};
        slot.allow_open = false;
        WindowsWaterDiagnosticSession session(failing, typed_places, ImageFile::read_image, &image,
            host.registry(), host.sites(), host.paths(), &factory, slot.backend());
        if (session.install() || !slot.valid || slot.stage_calls != 1 || slot.open_calls != 1
            || slot.retire_calls != 1 || slot.held || !host.exact(false) || host.drain_checks != 1
            || host.registered != typed_places.size() || failing.request_count_snapshot()) {
            return false;
        }
        host.allow_drain = true;
        if (!session.retire() || host.registered || host.mixed_release) {
            return false;
        }
    }

    {
        WindowsWaterDiagnosticBindings mixed(image_base, 0, Observations::read, nullptr, &observed, &lifetime);
        DetachedHost host(typed->relays);
        DetachedFactorySlot slot{host, mixed, factory, &lifetime};
        WindowsWaterDiagnosticSession session(mixed, typed_places, ImageFile::read_image, &image,
            host.registry(), host.sites(), host.paths(), &factory, slot.backend());
        if (!session.install() || !slot.valid || slot.stage_calls != 1 || slot.open_calls != 1
            || !mixed.request_count_snapshot()) {
            return false;
        }
        slot.allow_retire = false;
        if (session.retire() || !slot.valid || !slot.held || !host.exact(true) || host.drain_checks) {
            return false;
        }
        slot.allow_retire = true;
        if (session.retire() || slot.held || !host.exact(false) || host.drain_checks != 1) {
            return false;
        }
        host.allow_drain = true;
        if (!session.retire() || slot.retire_calls != 2 || host.registered || host.mixed_release) {
            return false;
        }
    }

    DetachedHost host(*plan);
    host.windows_registry = pages.registry();
    host.staged_probe = binding.update_target();
    WindowsWaterDiagnosticSession session(binding, placements, ImageFile::read_image, &image,
        host.registry(), host.sites(), host.paths(), &factory);
    if (!session.install() || !host.exact(true) || host.registered != sites.size() || observed.reads
        || !registered_ranges_match(*plan, true) || session.retire() || !host.exact(false)
        || host.registered != sites.size() || host.drain_checks != 1 || pages.release()) {
        return false;
    }
    host.allow_drain = true;
    host.fail_remove = factory_begin;
    if (session.retire() || host.registered != factory_begin + 1 || host.drain_checks != 2) {
        return false;
    }
    host.fail_remove = no_failure;
    return session.retire() && host.exact(false) && !host.mixed_release && !host.registered
        && registered_ranges_match(*plan, false) && pages.release();
}

}  // namespace

int wmain(int argc, wchar_t** argv)
{
    using namespace pywel;
    if (argc != 2) {
        return 1;
    }
    ImageFile image(argv[1]);
    if (!image.open()) {
        return 2;
    }
    constexpr std::array sites{
        selected_player_guard_call, selected_player_guard_return,
        support_movement_call, support_physics_update_call, support_physics_return_capture,
        support_publisher_capture, support_after_key_store, support_subkey_store,
        support_primary_key_load, support_primary_key_fallback, support_primary_key_dispatch,
        support_movement_guard_return, support_scheduled_call, support_scheduled_return,
        support_contact_call, support_selected_hit,
        support_presence_entry, support_presence_row, support_presence_return,
        active_shape_predicate_entry, active_shape_predicate_row, active_shape_return_positive,
        active_shape_return_negative, guarded_water_body_return
    };
    static_assert(sites.size() == water_diagnostic_relay_count);
    WindowsFieldGatewayPages pages;
    if (pages.reserve(image_base, image.image_bytes(), 0)
        || !pages.reserve(image_base, image.image_bytes(), sites.size())
        || pages.reserve(image_base, image.image_bytes(), 1)
        || pages.placement(sites.size(), sites[0]) || pages.placement(0, image.image_bytes())) {
        return 7;
    }
    Placements placements{};
    for (std::size_t i = 0; i < sites.size(); ++i) {
        const auto placement = pages.placement(i, sites[i]);
        if (!placement) {
            return 7;
        }
        placements[i] = *placement;
    }
    WindowsWaterDiagnosticBindings bindings(image_base, GetCurrentThreadId(), ImageFile::read_image, nullptr, &image);
    const auto plan = bindings.plan(placements, ImageFile::read_image, &image);
    if (!plan) {
        std::puts("Pinned disk image did not admit the combined relay plan.");
        return 3;
    }
    for (std::size_t i = 0; i < sites.size(); ++i) {
        if ((*plan)[i].code.site != image_base + sites[i] || (*plan)[i].gateway != placements[i].gateway
            || !(*plan)[i].image.used) {
            return 4;
        }
    }
    auto malformed = plan->front();
    malformed.image.ranges.back().unwind = static_cast<std::uint32_t>(malformed.image.used);
    const auto registry = pages.registry();
    if (registry.add(registry.context, 0, malformed)) {
        return 8;
    }
    image.alter(0x3cd0008);
    if (bindings.plan(placements, ImageFile::read_image, &image)) {
        return 5;
    }
    image.alter(0);
    NonExecutingImage mapped;
    if (!mapped.open(argv[1], image.image_bytes())) {
        return 9;
    }
    if (!verify_water_lifetime_plan(image, mapped) || !verify_water_lifetime_event()
        || !verify_water_lifetime_source()) {
        std::puts("The detached native water lifetime relay, source, or origin checks failed.");
        return 22;
    }
    if (!verify_water_factory_plan(image, mapped)) {
        std::puts("The detached factory relays, return addresses or store unwind plan failed.");
        return 21;
    }
    if (!verify_water_factory_route(image, mapped)) {
        std::puts("The pinned water attachment factory route did not match.");
        return 20;
    }
    if (!verify_pami_lifecycle_route(image, mapped)) {
        std::puts("The pinned PAMI resource lifetime route did not match.");
        return 19;
    }
    if (!verify_attachment_lifecycle_route(image, mapped)) {
        std::puts("The pinned Mesh selector or attachment cleanup route did not match.");
        return 18;
    }
    if (!verify_scene_lifecycle_route(image, mapped) || !verify_scene_registration_route(image, mapped)) {
        std::puts("The pinned native Scene owner and retirement route did not match.");
        return 17;
    }
    if (!verify_world_lifecycle_route(image, mapped)) {
        std::puts("The pinned native world lifecycle route did not match.");
        return 15;
    }
    if (!verify_world_lifetime()) {
        std::puts("The native world lifetime generation checks failed.");
        return 16;
    }
    if (!verify_membership_route(image, mapped) || !verify_guarded_presence()) {
        std::puts("The native membership table or default-world shared guard did not match.");
        return 11;
    }
    if (!verify_queued_removal_route(image, mapped)) {
        std::puts("The native queued removal table or call chain did not match.");
        return 13;
    }
    if (!verify_actor_retention_route(image, mapped) || !verify_actor_retention_observation()) {
        std::puts("The selected actor virtual retain route or guarded stack observation failed.");
        return 12;
    }
    const auto mapped_plan = bindings.plan(placements, NonExecutingImage::read_image, &mapped);
    if (!mapped_plan || !std::ranges::equal(*mapped_plan, *plan, [](const auto& left, const auto& right) {
            return left.code.site == right.code.site && left.code.original == right.code.original
                && left.code.redirect == right.code.redirect && left.code.resume == right.code.resume;
        })) {
        std::puts("The non-executing mapped image did not match the disk relay plan.");
        return 10;
    }
    if (!verify_transport_session(image, mapped, sites)) {
        std::puts("Combined diagnostic, lifecycle and factory transaction failed.");
        return 23;
    }
    if (!verify_session(image, placements, *plan, pages)
        || !verify_failed_install(image, placements, *plan) || !pages.release() || pages.placement(0, sites[0])) {
        std::puts("Detached water session ownership or rollback failed.");
        return 6;
    }
    std::puts("Verified typed Scene registration and World factory output through both detached attachment stores.");
    std::puts("Verified both native membership tables, body getter and shared guard against disk and mapped bytes.");
    std::puts("Verified the fresh shared guard and detached row replay, including stale lifetimes and contradictory results.");
    std::puts("Verified the native removal slot, opcode and scoped call chain against disk and mapped bytes.");
    std::puts("Verified three actor retain slots, both native returns, and lookup-guard refusal before the actor copy.");
    std::printf("Verified the %zu-relay transaction and the %zu-relay plan with typed World and Scene slots.\n",
                water_transport_relay_count, water_transport_slot_relay_count);
    std::puts("Verified near executable pages, all Windows unwind ranges, and release only after drain.");
    std::puts("Verified owner-thread admission, bounded counter handoff, drain-gated retirement and partial rollback.");
    std::printf("Verified all %zu gateways against disk bytes and a non-executing Windows image mapping. Changed code refused the complete plan.\n", sites.size());
}
