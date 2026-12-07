#define CINTERFACE
#include "almanac_host_windows.hpp"
#include "almanac_runtime_log_windows.hpp"
#include "nas_diagnostics.hpp"

#include "almanac_window_sink.hpp"
#include "image_dispatch_slots_windows.hpp"
#include "nas_resident_witness.hpp"
#ifdef PYWEL_LIVE_SEASONS
#include "native_season_sampler.hpp"
#endif
#ifdef PYWEL_REGIONAL_SNOW
#include "nas_snow_upload_windows.hpp"
#endif
#ifdef PYWEL_NAS_WATER_LIVE
#include "nas_water_donors_windows.hpp"
#include "nas_water_reader_windows.hpp"
#include "nas_water_resources_windows.hpp"
#include "native_nas_water_collision.hpp"
#endif

#include <Xinput.h>
#include <MinHook.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <intrin.h>
#include <memory>
#include <new>
#include <utility>

namespace pywel::menu {
namespace {

constexpr std::uint32_t controller_slot = 0x5597cd0;
constexpr std::uint32_t resize_return = 0x40f5bb3;
constexpr std::uint32_t resize_call = 0x40f5bb0;
constexpr std::uint32_t resize_entry = 0x40f5ad0;
constexpr std::uint32_t teardown_entry = 0x40f6780;
constexpr std::size_t wrapper_extent = 0xb0;
constexpr std::size_t queue_owner_extent = 0x3f0;
using native_bytes::value_at;

struct Owner;
struct Host {
    HMODULE module;
    std::uintptr_t image;
    AlmanacGeometryBytecode shaders;
    UINT attach_message;
    AlmanacGameBuild build;
    std::uint64_t next_ticket = 1;  // creation lock
    // Only the published owner changes these, while holding its lifetime lock.
    HHOOK input_hook = nullptr;
    DWORD input_hook_thread = 0;
    std::atomic<std::shared_ptr<Owner>> active{};
    std::atomic_flag creating{};
    std::unique_ptr<WindowsImageDispatchSlots> controller_dispatch{};
    std::unique_ptr<WindowsImageDispatchSlots> window_dispatch{};
    std::atomic<std::uint64_t> logged{};
    std::atomic<std::uint32_t> logged_resident_witnesses{};
    std::atomic<const char*> logged_field_status{nullptr}, logged_collision_status{nullptr};
    std::atomic<unsigned> field_status_reports{0}, collision_status_reports{0};
    AlmanacRuntimeLogBudget runtime_log_budget;
    std::atomic<std::uint64_t> logged_diagnostic_drops{0};
    std::atomic_flag draining_diagnostics{};
    std::uint64_t diagnostic_written=0, diagnostic_failed=0, diagnostic_health_tick=0;
    std::uint64_t water_diagnostic_written=0,water_diagnostic_failed=0,water_health_tick=0;
    std::uint64_t logged_water_produced=~std::uint64_t{},logged_water_dropped=~std::uint64_t{};
#ifdef PYWEL_REGIONAL_SNOW
    std::atomic<std::uint64_t> logged_terrain_revision{UINT64_MAX};
    std::atomic<std::uint64_t> logged_player_terrain_revision{UINT64_MAX};
#endif
#ifdef PYWEL_NAS_WATER_LIVE
    std::atomic<int> logged_river{-1}, logged_curtain{-1};
    std::atomic<bool> logged_spray_meshes{false}, logged_west_contact_meshes{false};
    std::atomic<std::uint64_t> logged_ice_shader_opens{0};
#endif
};
using ControllerPoll = DWORD (WINAPI*)(DWORD, XINPUT_STATE*);
std::atomic<ControllerPoll> previous_controller_poll{nullptr};
// A published hook can outlive a DLL detach callback. Native teardown
// retires an active renderer; process exit reclaims the host allocation.
Host* host = nullptr;
#ifdef PYWEL_ALMANAC_HOST_REPLAY
DWORD (*replay_window_thread)(HWND) noexcept = nullptr;
std::uint32_t (*replay_caller_rva)() noexcept = nullptr;
#endif

enum class RuntimeEvent : unsigned {
    controller_slot, controller_refused, creation, binding_refused, renderer_refused,
    renderer_ready, keyboard_attached, controller_sample, controller_captured, keyboard_opened,
    window_observer_refused, window_observed, color_observer_refused, color_observed, output_ready,
    visible_present, frame_submitted, frame_stopped, resize_retired, draw_failure, windows_gamepad_sample, controller_unavailable, window_capture, window_capture_refused, steam_capture, steam_captured,
    river_wait, river_surface, river_mesh, river_collision, river_surface_file, river_stock_collision,
    terrain_snow_copy, terrain_shader_refresh, terrain_window_first, terrain_window_last = terrain_window_first + 7,
    waterfall_effect, waterfall_file, scene_init, curtain_placement, curtain_original, curtain_owned,
    curtain_flowing_ready, curtain_frozen_ready, early_color_observed, early_color_refused,
    seasonal_precipitation_ready, seasonal_snow_effect_sampled, curtain_ripples_owned,
    wardrobe_winter_request, wardrobe_summer_stock, wardrobe_filename,
    curtain_ripples_inactive, curtain_ripple_412_resumed, curtain_ripple_465_resumed,
    angler_bank_veto, angler_route_veto, angler_placement_veto
};
static_assert(static_cast<unsigned>(RuntimeEvent::angler_placement_veto) < 64);

bool write_runtime_log(const char* message,bool terrain_result=false,bool water_transition=false,bool health=false) noexcept
{
#ifndef PYWEL_ALMANAC_HOST_REPLAY
    if (!host) return false;
    std::array<wchar_t, 1024> path{};
    const auto count = GetModuleFileNameW(host->module, path.data(), static_cast<DWORD>(path.size()));
    constexpr wchar_t filename[] = L"PywelClimate.almanac.log";
    const auto slash = count && count < path.size() ? std::wcsrchr(path.data(), L'\\') : nullptr;
    if (!slash || static_cast<std::size_t>(slash + 1 - path.data()) > path.size() - std::size(filename)) {
        return false;
    }
    std::ranges::copy(filename, slash + 1);
    return append_almanac_runtime_log(path.data(), GetCurrentProcessId(), message, host->runtime_log_budget,terrain_result,water_transition,health);
#else
    (void)message;(void)terrain_result;(void)water_transition;(void)health;
    return false;
#endif
}

void log_runtime(RuntimeEvent event, const char* message) noexcept
{
    const auto bit = std::uint64_t{1} << static_cast<unsigned>(event);
    if (host && !(host->logged.load(std::memory_order_relaxed) & bit)
        && !(host->logged.fetch_or(bit, std::memory_order_relaxed) & bit)) {
        write_runtime_log(message);
    }
}

std::uint64_t diagnostic_tick() noexcept { return GetTickCount64(); }
std::uint32_t diagnostic_thread() noexcept { return GetCurrentThreadId(); }
void drain_diagnostics() noexcept
{
    if (!host) return;
    if (host->draining_diagnostics.test_and_set(std::memory_order_acquire)) return;
    struct UnlockDrain {
        std::atomic_flag& flag;
        ~UnlockDrain() { flag.clear(std::memory_order_release); }
    } unlock{host->draining_diagnostics};
    const auto error = GetLastError();
    nas_diagnostics::Record record;
    for (unsigned row = 0; row < 8 && nas_diagnostics::history.pop(record); ++row) {
        std::array<char, 896> line{};
        const bool terrain_result = record.kind == nas_diagnostics::Kind::terrain_route
            && ((record.code >= 7 && record.code <= 9) || (record.code >= 12 && record.code < 40));
        const bool water=nas_diagnostics::is_water_transition(record.kind,record.code);
        if (nas_diagnostics::format(record,line) && write_runtime_log(line.data(), terrain_result,water)) {
            ++host->diagnostic_written;
            if(water)++host->water_diagnostic_written;
        } else {
            ++host->diagnostic_failed;
            if(water)++host->water_diagnostic_failed;
        }
    }
    const auto dropped = nas_diagnostics::history.dropped();
    if (dropped != host->logged_diagnostic_drops) {
        char line[96]{};
        std::snprintf(line, sizeof(line), "Nas trace health dropped=%llu", static_cast<unsigned long long>(dropped));
        write_runtime_log(line,false,false,true); host->logged_diagnostic_drops = dropped;
    }
    const auto now=GetTickCount64();
    if (!host->water_health_tick || now-host->water_health_tick>=5000) {
        nas_diagnostics::History::Stats health;
        if (nas_diagnostics::history.stats(health)) {
            char line[224]{};
            const bool periodic=!host->diagnostic_health_tick || now-host->diagnostic_health_tick>=60000;
            if(periodic) {
                std::snprintf(line,sizeof(line),"Nas trace health produced=%llu pending=%llu dropped=%llu written=%llu failed=%llu",
                    static_cast<unsigned long long>(health.produced),static_cast<unsigned long long>(health.pending),
                    static_cast<unsigned long long>(health.dropped),static_cast<unsigned long long>(host->diagnostic_written),
                    static_cast<unsigned long long>(host->diagnostic_failed));
                write_runtime_log(line,false,false,true);host->diagnostic_health_tick=now;
            }
            if(periodic || health.water_produced!=host->logged_water_produced || health.water_dropped!=host->logged_water_dropped) {
                std::snprintf(line,sizeof(line),"Nas water trace health produced=%llu pending=%llu dropped=%llu written=%llu failed=%llu",
                    static_cast<unsigned long long>(health.water_produced),static_cast<unsigned long long>(health.water_pending),
                    static_cast<unsigned long long>(health.water_dropped),static_cast<unsigned long long>(host->water_diagnostic_written),
                    static_cast<unsigned long long>(host->water_diagnostic_failed));
                write_runtime_log(line,false,false,true);
                // Retry a pending drain's health until the written count catches up.
                if(!health.water_pending){host->logged_water_produced=health.water_produced;host->logged_water_dropped=health.water_dropped;}
            }
            host->water_health_tick=now;
        }
    }
    SetLastError(error);
}

constexpr std::uint32_t window_association_return(AlmanacGameBuild build) noexcept
{
    return build == AlmanacGameBuild::steam_27031466 ? 0x42e6160u : 0x40f6460u;
}

constexpr std::uint32_t qualified_call_rva(AlmanacGameBuild build, std::uint32_t rva) noexcept
{
    if (build == AlmanacGameBuild::steam_26480954) {
        return rva;
    }
    // Build 27031466 places the stock association call in a different function
    // from the shifted render callbacks.
    if (build == AlmanacGameBuild::steam_27031466 && rva == window_association_return(build)) {
        return rva;
    }
    if (const auto publication = almanac_chain_publication_return(build); publication && rva == publication)
        return rva;
    constexpr std::array render_returns{resize_return, 0x40f6460u, 0x40f6b0eu};
    for (const auto known : render_returns) {
        if (rva == known + almanac_render_shift(build)) {
            return known;
        }
    }
    return 0;
}

static_assert(qualified_call_rva(AlmanacGameBuild::steam_27031466, 0x42e6160u) == 0x42e6160u);
static_assert(qualified_call_rva(AlmanacGameBuild::steam_27031466, 0x42e6161u) == 0);
static_assert(qualified_call_rva(AlmanacGameBuild::steam_26776744, 0x42e6160u) == 0);
static_assert(qualified_call_rva(AlmanacGameBuild::steam_26776744, 0x4177dc0u) == 0x40f6460u);
static_assert(qualified_call_rva(AlmanacGameBuild::steam_27031466,
                                0x40f6b0eu + almanac_render_shift(AlmanacGameBuild::steam_27031466)) == 0x40f6b0eu);

std::uint32_t call_return(const void* address) noexcept
{
#ifdef PYWEL_ALMANAC_HOST_REPLAY
    if (replay_caller_rva) {
        return replay_caller_rva();
    }
#endif
    const auto value = reinterpret_cast<std::uintptr_t>(address);
    if (!host || value < host->image || value - host->image > UINT32_MAX) {
        return 0;
    }
    return qualified_call_rva(host->build, static_cast<std::uint32_t>(value - host->image));
}

std::size_t read_current(void*, std::uint64_t address, std::span<std::uint8_t> bytes) noexcept
{
    SIZE_T copied = 0;
    return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                                        bytes.data(), bytes.size(), &copied) ? copied : 0;
}

template<class T>
T read_member(std::uint64_t object, std::size_t offset) noexcept
{
    std::array<std::uint8_t, sizeof(T)> bytes{};
    if (!object || object > UINT64_MAX - offset || read_current(nullptr, object + offset, bytes) != bytes.size()) {
        return {};
    }
    return value_at<T>(bytes, 0);
}

AlmanacNativeInterface game_streamline_native_interface() noexcept
{
    // Use the loaded game-local interposer and its witnessed ABI. A different
    // installation can still use the normal matching COM-identity route.
    std::array<wchar_t, 1024> local_path{};
    const auto length = GetModuleFileNameW(nullptr, local_path.data(), static_cast<DWORD>(local_path.size()));
    constexpr wchar_t filename[] = L"sl.interposer.dll";
    const auto slash = length && length < local_path.size() ? std::wcsrchr(local_path.data(), L'\\') : nullptr;
    if (!slash || static_cast<std::size_t>(slash + 1 - local_path.data()) > local_path.size() - std::size(filename)) {
        return nullptr;
    }
    std::ranges::copy(filename, slash + 1);
    const auto module = GetModuleHandleW(local_path.data());
    if (!module) {
        return nullptr;
    }
    const auto address = reinterpret_cast<std::uintptr_t>(GetProcAddress(module, "slGetNativeInterface"));
    constexpr std::array<std::uint8_t, 17> entry{
        0x48,0x89,0x5c,0x24,0x8,0x48,0x89,0x74,0x24,0x10,0x57,0x48,0x83,0xec,0x70,0x48,0x8b,
    };
    // The device branch takes the inner interface from the proxy and AddRefs
    // it before reporting success. Keep that exact ownership contract pinned.
    constexpr std::array<std::uint8_t, 15> retain{
        0x48,0x8b,0x41,0x10,0x48,0x89,0x7,0x48,0x8b,0x49,0x10,0x48,0x8b,0x1,0xff,
    };
    std::array<std::uint8_t, entry.size()> actual_entry{};
    std::array<std::uint8_t, retain.size()+2> actual_retain{};
    if (address != reinterpret_cast<std::uintptr_t>(module) + 0x7d80
        || read_current(nullptr, address, actual_entry) != actual_entry.size() || actual_entry != entry
        || read_current(nullptr, address + 0x6e, actual_retain) != actual_retain.size()
        || !std::ranges::equal(retain, std::span(actual_retain).first(retain.size()))
        || actual_retain[retain.size()] != 0x50 || actual_retain.back() != 0x8) {
        return nullptr;
    }
    return reinterpret_cast<AlmanacNativeInterface>(address);
}

DWORD qualified_window_thread(HWND window) noexcept
{
#ifdef PYWEL_ALMANAC_HOST_REPLAY
    if (replay_window_thread) {
        return replay_window_thread(window);
    }
#endif
    DWORD process = 0;
    const auto thread = window ? GetWindowThreadProcessId(window, &process) : 0;
    return thread && process == GetCurrentProcessId() && GetAncestor(window, GA_ROOT) == window ? thread : 0;
}

struct FrameCopy {
    std::array<std::uint8_t, wrapper_extent> wrapper{};
    std::array<std::uint8_t, queue_owner_extent> queue{};
    std::uint64_t queue_owner = 0;

    bool refresh(std::uint64_t address) noexcept
    {
        if (read_current(nullptr, address, wrapper) != wrapper.size()) {
            return false;
        }
        queue_owner = value_at<std::uint64_t>(wrapper, 0x38);
        return read_current(nullptr, queue_owner, queue) == queue.size();
    }

    NativeAlmanacFrameCopy view(std::uint64_t address, std::uint64_t generation) const noexcept
    {
        return {{generation, {address, wrapper}}, {queue_owner, queue}};
    }
};

struct Owner {
    Owner(std::uint64_t address, HWND hwnd, DWORD window_thread, AlmanacNativeInterface unwrap)
        : wrapper(address), window(hwnd),
          attach_request(window, window_thread, host->attach_message, host->next_ticket++),
          menu(std::make_shared<NativeAlmanac>(reinterpret_cast<std::uint64_t>(hwnd), unwrap)),
          frames(*menu, window, read_current, nullptr, unwrap), resize_source(*menu), resize_bridge(resize_source)
    {}

    const std::uint64_t wrapper;
    const HWND window;
    AlmanacWindowAttachRequest attach_request;
    std::shared_ptr<NativeAlmanac> menu;
    AlmanacFrameSource frames;
    AlmanacResizeSource resize_source;
    AlmanacNativeBridge resize_bridge;
    // Reentrant game calls can retire an owner after its buffers have drained.
    std::recursive_mutex lifetime;
    FrameCopy binding;
    IDXGISwapChain4* chain = nullptr;
    std::atomic<std::uint64_t> generation{1};
    std::uint64_t sequence = 0;
    bool retired = false;
#ifdef PYWEL_ALMANAC_DIRECT2D
    IDXGISwapChain4* creating_color_chain = nullptr;
    DXGI_COLOR_SPACE_TYPE creating_color_space = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
#endif
    std::unique_ptr<AlmanacWindowSource> input;
    ULONGLONG retry_input_after = 0;
    ULONGLONG poll_controller_after = 0;
    DWORD controller_user = XUSER_MAX_COUNT;
    ULONGLONG poll_windows_gamepad_after = 0;
    bool windows_gamepad = false;
    bool keyboard_sampler_reported = false;
    bool keyboard_press_reported = false;
    bool cursor_requested = false;
    ULONGLONG steam_retry_after = 0;
};

enum class WrapperCall { present, resize };
struct ScopedCall {
    static thread_local ScopedCall* current;
    ScopedCall(Owner& instance, WrapperCall route) noexcept
        : owner(instance), kind(route), previous(current) { current = this; }
    ~ScopedCall() { current = previous; }
    Owner& owner;
    WrapperCall kind;
    ScopedCall* previous;
};
thread_local ScopedCall* ScopedCall::current = nullptr;

struct UnownedCall {
    ScopedCall* previous = std::exchange(ScopedCall::current, nullptr);
    ~UnownedCall() { ScopedCall::current = previous; }
};

std::shared_ptr<Owner> current_owner(void* wrapper) noexcept
{
    if (almanac_native_hook_state() != AlmanacNativeHookState::installed) {
        return {};
    }
    auto owner = host->active.load();
    return owner && owner->wrapper == reinterpret_cast<std::uint64_t>(wrapper) ? owner : nullptr;
}


bool remove_input_hook() noexcept
{
    if (host->input_hook && !UnhookWindowsHookEx(host->input_hook)) {
        return false;
    }
    host->input_hook = nullptr;
    host->input_hook_thread = 0;
    return true;
}

bool retire(Owner& owner) noexcept
{
    if (owner.retired) {
        return true;
    }
    const auto frame = owner.binding.view(owner.wrapper, owner.generation.load());
    if (!owner.menu->begin_teardown({frame.chain, teardown_entry})) {
        return false;
    }
    while (!owner.menu->try_release_retired()) {
        Sleep(1);
    }
    owner.retired = true;
    owner.attach_request.cancel();
    remove_input_hook();
    owner.input.reset();
    auto published = host->active.load();
    if (published.get() == &owner) {
        host->active.compare_exchange_strong(published, {});
    }
    return true;
}

void attach_input(Owner& owner) noexcept
{
    if (owner.retired || (owner.input && owner.input->attached())
        || qualified_window_thread(owner.window) != GetCurrentThreadId()) {
        return;
    }
    try {
        auto sink = std::make_shared<AlmanacWindowInputSink>(
            owner.window, std::shared_ptr<AlmanacWindowInput>(owner.menu, &owner.menu->input()),
            native_almanac_window_focus_api(), []() noexcept {
                log_runtime(RuntimeEvent::keyboard_opened, "keyboard opened the Almanac");
            }, host->build != AlmanacGameBuild::steam_27031466);
        owner.input = AlmanacWindowSource::attach(owner.window, std::move(sink), native_almanac_window_api());
        if (owner.input && owner.input->attached()) {
            log_runtime(RuntimeEvent::keyboard_attached, "keyboard attached to game window");
        }
    } catch (...) {
        // A later callback on the same HWND thread can retry.
    }
}

LRESULT CALLBACK deliver_input(int code, WPARAM word, LPARAM data) noexcept
{
    if (code == HC_ACTION && word == PM_REMOVE && data) {
        const auto& message = *reinterpret_cast<const MSG*>(data);
        if (message.message == host->attach_message) {
            const AlmanacWindowMessage copied{message.hwnd, message.message, message.wParam, message.lParam};
            if (auto owner = host->active.load(); owner
                && owner->attach_request.consume(copied, GetCurrentThreadId(), true)) {
                // The window thread must remain available while the renderer
                // is resizing. If it is busy, Present can post a new request.
                const std::unique_lock lock{owner->lifetime, std::try_to_lock};
                if (lock.owns_lock() && !owner->retired && owner->menu->input().renderer_ready()) {
                    attach_input(*owner);
                    if (owner->input && owner->input->attached()) {
                        remove_input_hook();
                    }
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, word, data);
}

void request_input(Owner& owner) noexcept
{
    if (owner.retired || (owner.input && owner.input->attached())) {
        return;
    }
    const auto now = GetTickCount64();
    if (now < owner.retry_input_after) {
        return;
    }
    owner.retry_input_after = now + 250;
    const auto thread = qualified_window_thread(owner.window);
    if (!thread || thread != owner.attach_request.thread()) {
        return;
    }
    if (thread == GetCurrentThreadId()) {
        owner.attach_request.cancel();
        attach_input(owner);
        if (owner.input && owner.input->attached()) {
            remove_input_hook();
        }
        return;
    }
    if (host->input_hook && host->input_hook_thread != thread && !remove_input_hook()) {
        return;
    }
    if (!host->input_hook) {
        // A null module confines this hook to threads in the current process.
        host->input_hook = SetWindowsHookExW(WH_GETMESSAGE, deliver_input, nullptr, thread);
        if (!host->input_hook) {
            return;
        }
        host->input_hook_thread = thread;
    }
    if (owner.attach_request.begin()) {
        const auto message = owner.attach_request.message();
        if (!PostMessageW(message.window, message.message, message.word, message.long_word)) {
            owner.attach_request.cancel();
            remove_input_hook();
        }
    }
}

HRESULT STDMETHODCALLTYPE sdk_present(IDXGISwapChain4* receiver, UINT interval, UINT flags);
HRESULT STDMETHODCALLTYPE sdk_resize(IDXGISwapChain4* receiver, UINT count, UINT width, UINT height,
                                      DXGI_FORMAT format, UINT flags);

#ifdef PYWEL_ALMANAC_DIRECT2D
HRESULT STDMETHODCALLTYPE sdk_color_space(IDXGISwapChain4* receiver, DXGI_COLOR_SPACE_TYPE space);
HRESULT STDMETHODCALLTYPE sdk_associate_window(IDXGIFactory2* factory, HWND window, UINT flags);

thread_local Owner* color_creation = nullptr;
constexpr AlmanacDxgiEntries sdk_callbacks{nullptr, nullptr, sdk_present, sdk_resize, sdk_color_space,
                                           sdk_associate_window};

constexpr bool observes_native_chain_publication(AlmanacGameBuild build) noexcept
{
#ifdef PYWEL_ALMANAC_ASSOCIATION_ONLY
    if (build == AlmanacGameBuild::steam_27031466) return false;
#endif
    return almanac_chain_publication_return(build) != 0;
}

static_assert(observes_native_chain_publication(AlmanacGameBuild::steam_26776744));
static_assert(window_association_return(AlmanacGameBuild::steam_27031466) == 0x42e6160u);
#ifdef PYWEL_ALMANAC_ASSOCIATION_ONLY
static_assert(!observes_native_chain_publication(AlmanacGameBuild::steam_27031466));
#endif

bool observe_creating_color_chain(Owner& owner) noexcept
{
    auto* const chain = read_member<IDXGISwapChain4*>(owner.wrapper, 0xa8);
    if (!chain) return false;
    if (owner.creating_color_chain == chain) return true;
    if (!install_almanac_dxgi_hook(AlmanacDxgiMethod::set_color_space, chain, sdk_callbacks)) {
        log_runtime(RuntimeEvent::color_observer_refused, "swap-chain color setter observation refused");
        return false;
    }
    owner.creating_color_chain = chain;
    owner.creating_color_space = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    return true;
}

bool WINAPI native_chain_published(void* wrapper, void* buffers, void* graphics, UINT format, UINT count)
{
    const auto caller = call_return(_ReturnAddress());
    const auto result = almanac_chain_publication_original()(wrapper, buffers, graphics, format, count);
    const auto error = GetLastError();
    const auto address = reinterpret_cast<std::uintptr_t>(wrapper);
    auto* const owner = color_creation;
    const auto publication = almanac_chain_publication_return(host->build);
    if (result && owner && publication && caller == publication
        && address == owner->wrapper && buffers == reinterpret_cast<void*>(address + 0x28)
        && graphics && graphics == read_member<void*>(address, 0x40)
        && owner->window == read_member<HWND>(address, 0x8)
        && observe_creating_color_chain(*owner)) {
        log_runtime(RuntimeEvent::early_color_observed, "published swap chain reached color observation before window association");
    }
    SetLastError(error);
    return result;
}

HRESULT STDMETHODCALLTYPE sdk_associate_window(IDXGIFactory2* factory, HWND window, UINT flags)
{
    const auto caller = call_return(_ReturnAddress());
    const auto result = almanac_dxgi_originals().associate_window(factory, window, flags);
    const auto error = GetLastError();
    if (auto* owner = color_creation; owner && owner->window == window && caller == window_association_return(host->build)
        && flags == DXGI_MWA_NO_WINDOW_CHANGES && SUCCEEDED(result)) {
        const auto graphics = read_member<std::uint64_t>(owner->wrapper, 0x40);
        if (read_member<IDXGIFactory2*>(graphics, 0x950) == factory) {
            // Every creation branch publishes wrapper+0xa8 before associating
            // the window. The game applies its HDR color space after this call.
            log_runtime(RuntimeEvent::window_observed, "published swap chain reached window association");
            observe_creating_color_chain(*owner);
        }
    }
    SetLastError(error);
    return result;
}
#else
constexpr AlmanacDxgiEntries sdk_callbacks{nullptr, nullptr, sdk_present, sdk_resize};
#endif

bool admit_chain(void* context, const NativeAlmanacFrameCreation& creation) noexcept
{
    auto& owner = *static_cast<Owner*>(context);
    auto* chain = reinterpret_cast<IDXGISwapChain4*>(creation.returned_chain4);
    if (!install_almanac_dxgi_hook(AlmanacDxgiMethod::present, chain, sdk_callbacks)
        || !install_almanac_dxgi_hook(AlmanacDxgiMethod::resize_buffers, chain, sdk_callbacks)) {
        return false;
    }
    if (auto prior = host->active.load(); prior && prior.get() != &owner) {
        const std::lock_guard lock{prior->lifetime};
        if (prior->window != owner.window || !retire(*prior)) {
            return false;
        }
    }
    std::ranges::copy(creation.frame.chain.wrapper.bytes, owner.binding.wrapper.begin());
    std::ranges::copy(creation.frame.queue_owner.bytes, owner.binding.queue.begin());
    owner.binding.queue_owner = creation.frame.queue_owner.address;
    owner.chain = chain;
#ifdef PYWEL_ALMANAC_DIRECT2D
    install_almanac_dxgi_hook(AlmanacDxgiMethod::set_color_space, chain, sdk_callbacks);
    if (owner.creating_color_chain == chain) {
        owner.menu->set_color_space(static_cast<std::uint32_t>(owner.creating_color_space));
    }
#endif
    return true;
}

bool WINAPI native_create(void* wrapper)
{
    const auto original = almanac_native_originals().create;
    const auto forward = [&] {
        const UnownedCall unowned;
        return original(wrapper);
    };
    if (almanac_native_hook_state() != AlmanacNativeHookState::installed) {
        return forward();
    }
    if (auto owner = current_owner(wrapper)) {
        const std::lock_guard lock{owner->lifetime};
        if (!retire(*owner)) {
            return false;
        }
    }
    if (host->creating.test_and_set()) {
        return forward();
    }
    struct ClearCreation {
        ~ClearCreation() { host->creating.clear(); }
    } clear;
    const auto address = reinterpret_cast<std::uint64_t>(wrapper);
    const auto window = read_member<HWND>(address, 0x8);
    const auto window_thread = qualified_window_thread(window);
    const auto prior = host->active.load();
    if (!window_thread || !host->next_ticket || (prior && prior->window != window)) {
        return forward();
    }
    log_runtime(RuntimeEvent::creation, "native swap-chain creation observed");
    std::shared_ptr<Owner> owner;
    try {
        owner = std::make_shared<Owner>(address, window, window_thread, game_streamline_native_interface());
    } catch (...) {
        return forward();
    }
    const UnownedCall unowned;
#ifdef PYWEL_ALMANAC_DIRECT2D
    const auto graphics_owner = read_member<std::uint64_t>(address, 0x40);
    auto* const factory = read_member<IDXGIFactory2*>(graphics_owner, 0x950);
    if (!install_almanac_dxgi_hook(AlmanacDxgiMethod::associate_window, factory, sdk_callbacks)) {
        log_runtime(RuntimeEvent::window_observer_refused, "swap-chain window association observation refused");
    }
    auto* previous_color_creation = std::exchange(color_creation, owner.get());
    const auto result = owner->frames.create_from_wrapper(wrapper, owner->generation.load(), original,
        host->module, host->shaders, admit_chain, owner.get());
    color_creation = previous_color_creation;
#else
    const auto result = owner->frames.create_from_wrapper(wrapper, owner->generation.load(), original, host->module,
                                                          host->shaders, admit_chain, owner.get());
#endif
    if (result.bound) {
        const std::lock_guard lock{owner->lifetime};
        host->active.store(owner);
        if (result.renderer_ready) {
            log_runtime(RuntimeEvent::renderer_ready, "renderer ready");
#ifdef PYWEL_ALMANAC_DIRECT2D
            DXGI_SWAP_CHAIN_DESC1 description{};
            if (SUCCEEDED(owner->chain->lpVtbl->GetDesc1(owner->chain, &description))) {
                char line[96]{};
                std::snprintf(line, sizeof(line), "output format=%u initial color space=%u",
                    static_cast<unsigned>(description.Format), owner->creating_color_chain == owner->chain
                        ? static_cast<unsigned>(owner->creating_color_space) : UINT32_MAX);
                log_runtime(RuntimeEvent::output_ready, line);
            }
#endif
            request_input(*owner);
        } else {
            log_runtime(RuntimeEvent::renderer_refused, "renderer setup refused the qualified chain");
        }
    } else if (result.native_result) {
        log_runtime(RuntimeEvent::binding_refused, result.binding_failure
            ? result.binding_failure : "native creation returned success but chain binding was refused");
    }
    return result.native_result;
}

void poll_keyboard_shortcut(Owner& owner) noexcept
{
    if (host->build != AlmanacGameBuild::steam_27031466 || !owner.input || !owner.input->attached()) return;
    const auto error = GetLastError();
    const auto key_down = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    bool foreground = GetForegroundWindow() == owner.window;
    bool letter = false, modifiers = false, alt = false;
    if (foreground) {
        letter = key_down('L');
        modifiers = key_down(VK_CONTROL) && key_down(VK_SHIFT);
        alt = key_down(VK_MENU);
        foreground = GetForegroundWindow() == owner.window;
    }
    const auto event = owner.menu->input().sample_keyboard_shortcut(
        reinterpret_cast<std::uint64_t>(owner.window), foreground, letter, modifiers, alt);
    if (event == AlmanacShortcutEvent::armed && !std::exchange(owner.keyboard_sampler_reported, true)) {
        write_runtime_log("keyboard shortcut sampler armed for the foreground game window");
    } else if (event == AlmanacShortcutEvent::pressed && !std::exchange(owner.keyboard_press_reported, true)) {
        write_runtime_log("keyboard shortcut sampler observed Ctrl+Shift+L press");
    } else if (event == AlmanacShortcutEvent::opened) {
        log_runtime(RuntimeEvent::keyboard_opened, "keyboard opened the Almanac");
    }
    SetLastError(error);
}

void poll_controller(Owner& owner) noexcept
{
    auto& input = owner.menu->input();
    const auto window = reinterpret_cast<std::uint64_t>(owner.window);
    if (GetForegroundWindow() != owner.window) {
        input.game_controller_lost(window);
        owner.controller_user = XUSER_MAX_COUNT;
        owner.poll_controller_after = owner.poll_windows_gamepad_after = 0;
        owner.windows_gamepad = false;
        return;
    }
    const auto now = GetTickCount64();
    const auto error = GetLastError();
    const auto route = [&](DWORD user, std::uint16_t buttons) {
        if (input.game_controller(window, user, buttons) != buttons) {
            log_runtime(RuntimeEvent::controller_captured, "controller input captured by Almanac");
        }
    };

    const auto poll = previous_controller_poll.load(std::memory_order_acquire);
    if (poll && now >= owner.poll_controller_after) {
        const auto sample = [&](DWORD user) {
            XINPUT_STATE state{};
            if (poll(user, &state) != ERROR_SUCCESS) return false;
            if (std::exchange(owner.windows_gamepad, false)) input.game_controller_lost(window);
            owner.controller_user = user;
            log_runtime(RuntimeEvent::controller_sample, "gamepad sample received from XInput");
            route(user, state.Gamepad.wButtons);
            return true;
        };
        const DWORD previous = owner.controller_user;
        if (previous < XUSER_MAX_COUNT && sample(previous)) {
            SetLastError(error);
            return;
        }
        if (previous < XUSER_MAX_COUNT) {
            input.game_controller_lost(window, previous);
            owner.controller_user = XUSER_MAX_COUNT;
        }
        for (DWORD user = 0; user < XUSER_MAX_COUNT; ++user) {
            if (user != previous && sample(user)) {
                SetLastError(error);
                return;
            }
        }
        owner.poll_controller_after = now + 1000;
    }

    if (now >= owner.poll_windows_gamepad_after) {
        if (const auto buttons = read_almanac_windows_gamepad()) {
            owner.windows_gamepad = true;
            log_runtime(RuntimeEvent::windows_gamepad_sample, "gamepad sample received from Windows Gaming Input");
            owner.poll_windows_gamepad_after = now + 16;
            route(AlmanacWindowInput::windows_gamepad_slot, *buttons);
        } else {
            if (std::exchange(owner.windows_gamepad, false)) input.game_controller_lost(window);
            owner.poll_windows_gamepad_after = now + 1000;
            log_runtime(RuntimeEvent::controller_unavailable, "no XInput or single Windows Gaming Input gamepad available");
        }
    }
    SetLastError(error);
}

void try_install_steam_capture() noexcept;

void WINAPI native_present(void* wrapper, const void* fence)
{
    const auto original = almanac_native_originals().present;
    auto owner = current_owner(wrapper);
    if (!owner) {
        const UnownedCall unowned;
        return original(wrapper, fence);
    }
    {
        const ScopedCall scope{*owner, WrapperCall::present};
        original(wrapper, fence);
    }
    const std::unique_lock lock{owner->lifetime, std::try_to_lock};
    if (lock.owns_lock() && !owner->retired) {
        if (owner->menu->input().renderer_ready()) {
            request_input(*owner);
            poll_keyboard_shortcut(*owner);
            poll_controller(*owner);
            const auto now = GetTickCount64();
            if (now >= owner->steam_retry_after) {
                owner->steam_retry_after = now + 1000;
                try_install_steam_capture();
            }
            owner->menu->maintain();
        }
        const bool visible = owner->menu->input().visible();
        if (owner->input && visible != owner->cursor_requested && owner->input->refresh_cursor()) {
            owner->cursor_requested = visible;
        }
    }
}

struct ResizeAttempt {
    Owner& owner;
    FrameCopy copy;
    std::uint64_t next;
};

std::optional<AlmanacResizeCompletion> refresh_resize(void* context) noexcept
{
    auto& attempt = *static_cast<ResizeAttempt*>(context);
    auto& owner = attempt.owner;
    DXGI_SWAP_CHAIN_DESC1 description{};
    if (owner.retired || !attempt.copy.refresh(owner.wrapper)
        || value_at<IDXGISwapChain4*>(attempt.copy.wrapper, 0xa8) != owner.chain
        || FAILED(owner.chain->lpVtbl->GetDesc1(owner.chain, &description))) {
        return std::nullopt;
    }
    return AlmanacResizeCompletion{attempt.copy.view(owner.wrapper, attempt.next), description.BufferCount};
}

bool WINAPI native_resize(void* wrapper, std::uint8_t operation)
{
    const auto original = almanac_native_originals().resize;
    const auto forward = [&] {
        const UnownedCall unowned;
        return original(wrapper, operation);
    };
    auto owner = current_owner(wrapper);
    // Other modes skip ResizeBuffers and only reacquire the existing buffers.
    if (!owner || operation != 1) {
        return forward();
    }
    const std::unique_lock lock{owner->lifetime};
    if (owner->retired) {
        return forward();
    }
    const auto generation = owner->generation.load();
    if (generation == UINT64_MAX || (ScopedCall::current && ScopedCall::current->kind == WrapperCall::resize)) {
        return retire(*owner) && forward();
    }
    ResizeAttempt attempt{*owner, {}, generation + 1};
    const auto current = owner->binding.view(owner->wrapper, generation);
    const NativeAlmanacResizeBegin begin{current, resize_entry, operation, ++owner->sequence};
    const ScopedCall scope{*owner, WrapperCall::resize};
    const auto result = owner->resize_bridge.resize_owned(begin, wrapper, operation, original, refresh_resize,
                                                           &attempt, host->module, host->shaders);
    if (result.replacement_accepted) {
        owner->binding = attempt.copy;
        owner->generation.store(attempt.next);
    }
    if (!result.renderer_resumed) {
        log_runtime(RuntimeEvent::resize_retired, "renderer could not resume after swap-chain resize");
        if (!retire(*owner)) {
            return result.original_called && result.original_result;
        }
    }
    return result.original_called ? result.original_result : forward();
}

void WINAPI native_teardown(void* wrapper)
{
    const auto original = almanac_native_originals().teardown;
    if (auto owner = current_owner(wrapper)) {
        const std::lock_guard lock{owner->lifetime};
        if (!retire(*owner)) {
            return;
        }
    }
    const UnownedCall unowned;
    original(wrapper);
}

HRESULT STDMETHODCALLTYPE sdk_present(IDXGISwapChain4* receiver, UINT interval, UINT flags)
{
    const auto rva = call_return(_ReturnAddress());
    const auto original = almanac_dxgi_originals().present;
    const auto* scope = ScopedCall::current;
    if (scope && scope->kind == WrapperCall::present && receiver == scope->owner.chain) {
        auto& owner = scope->owner;
        const bool visible = owner.menu->input().visible();
        if (host->build == AlmanacGameBuild::steam_27031466) {
            const auto status_error = GetLastError();
            drain_diagnostics();
#ifdef PYWEL_LIVE_SEASONS
            const auto field_status = native_field_clock_status();
            if (host->logged_field_status.exchange(field_status, std::memory_order_relaxed) != field_status
                && host->field_status_reports.fetch_add(1, std::memory_order_relaxed) < 64)
                write_runtime_log(field_status);
#endif
#ifdef PYWEL_NAS_WATER_LIVE
            const auto collision_status = nas_water_collision_status();
            if (host->logged_collision_status.exchange(collision_status, std::memory_order_relaxed) != collision_status
                && host->collision_status_reports.fetch_add(1, std::memory_order_relaxed) < 64)
                write_runtime_log(collision_status);
#endif
            SetLastError(status_error);
            const auto witnessed = nas_resident_witnesses.load(std::memory_order_relaxed);
            const auto logged = host->logged_resident_witnesses.load(std::memory_order_relaxed);
            if (witnessed & ~logged) {
                const auto saved_error = GetLastError();
                auto pending = witnessed & ~host->logged_resident_witnesses.fetch_or(witnessed, std::memory_order_relaxed);
                for (; pending; pending &= pending - 1) {
                    write_runtime_log(nas_resident_witness_messages[static_cast<std::size_t>(std::countr_zero(pending))]);
                }
                SetLastError(saved_error);
            }
        }
#ifdef PYWEL_SEASONAL_PRECIPITATION
        if (seasonal_precipitation_active())
            log_runtime(RuntimeEvent::seasonal_precipitation_ready, "Seasonal rain and snow effect routes active");
        if (seasonal_snow_effect_sampled())
            log_runtime(RuntimeEvent::seasonal_snow_effect_sampled, "Stock snow effect sampled climate-cooled precipitation");
#endif
#ifdef PYWEL_REGIONAL_SNOW
#ifdef PYWEL_TERRAIN_ROUTE
        if (host->build == AlmanacGameBuild::steam_27031466 && rva == 0x40f6b0e
            && !(flags & (DXGI_PRESENT_TEST | DXGI_PRESENT_DO_NOT_WAIT))) {
            const auto error = GetLastError();
            const std::unique_lock lock(owner.lifetime, std::try_to_lock);
            FrameCopy current;
            if (lock.owns_lock() && !owner.retired && current.refresh(owner.wrapper)
                && value_at<IDXGISwapChain4*>(current.wrapper, 0xa8) == receiver
                && value_at<HWND>(current.wrapper, 0x8) == owner.window
                && current.queue_owner == owner.binding.queue_owner) {
                auto* queue = value_at<ID3D12CommandQueue*>(current.queue, 0x3e8);
                if (queue == value_at<ID3D12CommandQueue*>(owner.binding.queue, 0x3e8))
                    advance_nas_refresh_at_present(queue);
            }
            SetLastError(error);
        }
#endif
        if (nas_snow_copy_recorded())
            log_runtime(RuntimeEvent::terrain_snow_copy, "Nas terrain snow copy recorded on game command list");
        if (nas_snow_shader_refresh_recorded())
            log_runtime(RuntimeEvent::terrain_shader_refresh, "Nas terrain snow recorded before transition to shader read");
        const auto reported_revision = host->logged_terrain_revision.load(std::memory_order_relaxed);
        if (const auto copy = current_nas_snow_copy(reported_revision); copy
            && host->logged_terrain_revision.exchange(copy->revision, std::memory_order_relaxed) != copy->revision) {
            char detail[108]{};
            std::snprintf(detail, sizeof(detail), "Nas resident terrain copy recorded for calendar revision %llu",
                static_cast<unsigned long long>(copy->revision));
            write_runtime_log(detail);
        }
        const auto reported_player_revision = host->logged_player_terrain_revision.load(std::memory_order_relaxed);
        if (const auto copy = current_nas_player_snow_copy(reported_player_revision); copy
            && host->logged_player_terrain_revision.exchange(copy->revision, std::memory_order_relaxed) != copy->revision) {
            char detail[108]{};
            std::snprintf(detail, sizeof(detail), "Nas player-cell terrain copy recorded for calendar revision %llu",
                static_cast<unsigned long long>(copy->revision));
            write_runtime_log(detail);
        }
        constexpr auto first = static_cast<unsigned>(RuntimeEvent::terrain_window_first);
        const unsigned logged = host ? static_cast<unsigned>(host->logged.load(std::memory_order_relaxed) >> first) : ~0u;
        const auto pending = nas_snow_cadence_reports() & ~logged;
        for (unsigned i = 0; (pending >> i) != 0; ++i) {
            if (!(pending & (1u << i))) continue;
            char detail[120]{};
            std::snprintf(detail, sizeof(detail),
                "Nas weather position steady 10s: direct upload=%u shader transition=%u snow byte changed=%u",
                unsigned(bool(i & NasSnowCadence::upload)), unsigned(bool(i & NasSnowCadence::shader_transition)),
                unsigned(bool(i & NasSnowCadence::changed)));
            log_runtime(static_cast<RuntimeEvent>(first + i), detail);
        }
#endif
#ifdef PYWEL_NAS_WATER_LIVE
        if (const auto* resources = published_climate_catalog()) {
            const auto river = observed_nas_resident_river();
            if (river) {
                const auto cover = static_cast<int>(*river);
                if (host->logged_river.exchange(cover, std::memory_order_relaxed) != cover) {
                    constexpr std::array names{"Off", "Thin", "Thick", "Solid"};
                    char detail[88]{};
                    std::snprintf(detail, sizeof(detail), "Nas resident river observed %s at authored height", names[static_cast<std::size_t>(cover)]);
                    write_runtime_log(detail);
                }
            }
            const auto curtain = resources->observed_curtain_state();
            if (curtain > 0 && host->logged_curtain.exchange(curtain, std::memory_order_relaxed) != curtain)
                write_runtime_log(curtain == 2 ? "Nas resident waterfall selected the frozen curtain"
                                              : "Nas resident waterfall selected the flowing curtain");
            const auto shader_opens = resources->ice_shader_opens();
            if (shader_opens != host->logged_ice_shader_opens.load(std::memory_order_relaxed)) {
                auto unlogged_shaders = shader_opens & ~host->logged_ice_shader_opens.fetch_or(shader_opens, std::memory_order_relaxed);
                while (unlogged_shaders) {
                    const auto& shader = nas_ice_shader_paths[static_cast<std::size_t>(std::countr_zero(unlogged_shaders))];
                    char detail[144]{};
                    std::snprintf(detail, sizeof(detail), "Ice shader archive request 0763a267_ae02ac2c_%.*s (%s)",
                        static_cast<int>(shader.suffix.size()), shader.suffix.data(),
                        shader.retained ? "retained path" : "other stock permutation");
                    write_runtime_log(detail);
                    unlogged_shaders &= unlogged_shaders - 1;
                }
            }
            const auto requests = resources->startup_requests();
            if (resources->startup_ice_mode()) log_runtime(RuntimeEvent::river_wait, "Nas authored ice route active");
            if (requests & NasWaterResources::authored_surface)
                log_runtime(RuntimeEvent::river_surface, "Nas authored river surface requested");
            if (requests & NasWaterResources::geometry)
                log_runtime(RuntimeEvent::river_mesh, "Nas private ice geometry requested");
            if (requests & NasWaterResources::collision)
                log_runtime(RuntimeEvent::river_collision, "Nas private ice collision metadata requested");
            if (requests & NasWaterResources::surface_file)
                log_runtime(RuntimeEvent::river_surface_file, "Nas ice surface physical filename resolved");
            if (requests & NasWaterResources::stock_collision)
                log_runtime(RuntimeEvent::river_stock_collision, "Nas stock collision metadata requested and forwarded");
            if (requests & NasWaterResources::waterfall_effect)
                log_runtime(RuntimeEvent::waterfall_effect, "Nas stock waterfall effect routed to frozen variant");
            if (requests & NasWaterResources::waterfall_file)
                log_runtime(RuntimeEvent::waterfall_file, "Nas frozen waterfall physical filename resolved");
            if (requests & NasWaterResources::scene_init)
                log_runtime(RuntimeEvent::scene_init, "Native scene initializer observed with the Nas catalog active");
            if (requests & NasWaterResources::curtain_placement)
                log_runtime(RuntimeEvent::curtain_placement, "Nas 20 m waterfall placement observed at its authored height");
            if (requests & NasWaterResources::curtain_original)
                log_runtime(RuntimeEvent::curtain_original, "Nas waterfall scene contained the original typed curtain effect");
            if (requests & NasWaterResources::curtain_owned)
                log_runtime(RuntimeEvent::curtain_owned, "Nas waterfall scene and collection verified on the native update");
            if (requests & NasWaterResources::curtain_flowing_ready)
                log_runtime(RuntimeEvent::curtain_flowing_ready, "Nas flowing waterfall prefab is ready");
            if (requests & NasWaterResources::curtain_frozen_ready)
                log_runtime(RuntimeEvent::curtain_frozen_ready, "Nas frozen waterfall prefab is ready");
            if (requests & NasWaterResources::curtain_ripples_owned)
                log_runtime(RuntimeEvent::curtain_ripples_owned, "Nas waterfall owns both authored lip ripple placements");
            if ((requests & NasWaterResources::curtain_spray_meshes_observed)
                && !host->logged_spray_meshes.exchange(true, std::memory_order_relaxed)) {
                write_runtime_log("Nas waterfall observed its two placed spray trigger meshes below the lip Effects");
            }
            if ((requests & NasWaterResources::curtain_west_contact_observed)
                && !host->logged_west_contact_meshes.exchange(true, std::memory_order_relaxed)) {
                write_runtime_log("Nas west waterfall observed its two placed main contact meshes at UID 411");
            }
            if (requests & NasWaterResources::curtain_ripples_inactive)
                log_runtime(RuntimeEvent::curtain_ripples_inactive, "Both authored Nas waterfall lip Effects are inactive in frozen mode");
            if (requests & NasWaterResources::curtain_ripple_412_resumed)
                log_runtime(RuntimeEvent::curtain_ripple_412_resumed, "Nas waterfall lip Effect UID 412 is ready after an owned thaw Start");
            if (requests & NasWaterResources::curtain_ripple_465_resumed)
                log_runtime(RuntimeEvent::curtain_ripple_465_resumed, "Nas waterfall lip Effect UID 465 is ready after an owned thaw Start");
            if (requests & NasWaterResources::wardrobe_winter_request)
                log_runtime(RuntimeEvent::wardrobe_winter_request, "An NPC appearance request selected a private Winter outfit");
            if (requests & NasWaterResources::wardrobe_summer_stock)
                log_runtime(RuntimeEvent::wardrobe_summer_stock, "A known NPC appearance request forwarded stock clothing in Summer");
            if (requests & NasWaterResources::wardrobe_filename)
                log_runtime(RuntimeEvent::wardrobe_filename, "The reader returned a private seasonal NPC appearance filename");
            if (requests & NasWaterResources::angler_bank_veto)
                log_runtime(RuntimeEvent::angler_bank_veto, "Winter ice blocked a qualified Nas bank fishing assignment");
            if (requests & NasWaterResources::angler_route_veto)
                log_runtime(RuntimeEvent::angler_route_veto, "Winter ice blocked a Nas fishing assignment on the qualified inland route");
            if (requests & NasWaterResources::angler_placement_veto)
                log_runtime(RuntimeEvent::angler_placement_veto, "Winter ice blocked a new Nas fishing placement");
        }
#endif
        if (visible) {
            char line[100]{};
            std::snprintf(line, sizeof(line), "open Almanac reached Present at game+0x%x flags=0x%x", rva, flags);
            log_runtime(RuntimeEvent::visible_present, line);
        }
        AlmanacFrameResult frame = AlmanacFrameResult::skipped;
        const auto result = owner.frames.present(rva, reinterpret_cast<void*>(owner.wrapper),
                                                 owner.generation.load(), receiver, interval, flags, original, &frame);
        const auto error = GetLastError();
        if (frame == AlmanacFrameResult::submitted) {
            log_runtime(RuntimeEvent::frame_submitted, "Almanac frame submitted before Present");
        } else if (visible && !owner.menu->input().visible()) {
            log_runtime(RuntimeEvent::frame_stopped, "Almanac closed before a frame could be submitted");
        }
        SetLastError(error);
        return result;
    }
    return original(receiver, interval, flags);
}

HRESULT STDMETHODCALLTYPE sdk_resize(IDXGISwapChain4* receiver, UINT count, UINT width, UINT height,
                                      DXGI_FORMAT format, UINT flags)
{
    const auto rva = call_return(_ReturnAddress());
    const auto original = almanac_dxgi_originals().resize_buffers;
    const auto* scope = ScopedCall::current;
    if (scope && scope->kind == WrapperCall::resize && rva == resize_return && receiver == scope->owner.chain) {
        const auto result = scope->owner.resize_bridge.resize_buffers(
            {resize_call, reinterpret_cast<std::uint64_t>(receiver), scope->owner.sequence},
            receiver, count, width, height, format, flags, original);
        return result.value_or(E_FAIL);
    }
    if (auto owner = host->active.load(); owner && owner->chain == receiver) {
        const std::lock_guard lock{owner->lifetime};
        if (!retire(*owner)) {
            return E_FAIL;
        }
    }
    return original(receiver, count, width, height, format, flags);
}

#ifdef PYWEL_ALMANAC_DIRECT2D
HRESULT STDMETHODCALLTYPE sdk_color_space(IDXGISwapChain4* receiver, DXGI_COLOR_SPACE_TYPE space)
{
    const auto original = almanac_dxgi_originals().set_color_space;
    const auto result = original(receiver, space);
    const auto error = GetLastError();
    if (SUCCEEDED(result) && receiver) {
        bool observed = false;
        if (auto* creating = color_creation; creating && creating->creating_color_chain == receiver
            && read_member<IDXGISwapChain4*>(creating->wrapper, 0xa8) == receiver) {
            creating->creating_color_space = space;
            observed = true;
        } else if (auto owner = host->active.load(); owner && owner->chain == receiver) {
            owner->menu->set_color_space(static_cast<std::uint32_t>(space));
            observed = true;
        }
        if (observed) {
            char line[84]{};
            std::snprintf(line, sizeof(line), "swap-chain color space set to %u", static_cast<unsigned>(space));
            log_runtime(RuntimeEvent::color_observed, line);
        }
    }
    SetLastError(error);
    return result;
}
#endif

DWORD WINAPI controller_poll_entry(DWORD user, XINPUT_STATE* state)
{
    const auto previous = previous_controller_poll.load(std::memory_order_acquire);
    const auto result = previous(user, state);
    const auto forwarded_error = GetLastError();
    if (user < XUSER_MAX_COUNT) {
        if (const auto owner = host->active.load()) {
            auto& input = owner->menu->input();
            const auto window = reinterpret_cast<std::uint64_t>(owner->window);
            if (result == ERROR_SUCCESS && state) {
                input.filter_game_controller(window, user, *state, GetForegroundWindow() == owner->window);
            } else if (result == ERROR_DEVICE_NOT_CONNECTED) {
                input.game_controller_disconnected(window, user);
            }
        }
    }
    SetLastError(forwarded_error);
    return result;
}

bool captures_game_window() noexcept
{
    const auto owner = host->active.load();
    return owner && GetForegroundWindow() == owner->window && owner->menu->input().visible();
}

SHORT WINAPI game_async_key_state(int key)
{
    return captures_game_window() ? 0 : GetAsyncKeyState(key);
}

BOOL WINAPI game_set_cursor_pos(int x, int y)
{
    return captures_game_window() ? TRUE : SetCursorPos(x, y);
}

BOOL WINAPI game_clip_cursor(const RECT* rect)
{
    return rect && captures_game_window() ? TRUE : ClipCursor(rect);
}

HCURSOR WINAPI game_set_cursor(HCURSOR cursor)
{
    return SetCursor(captures_game_window() ? nullptr : cursor);
}

bool install_window_capture() noexcept
{
    const auto user = GetModuleHandleW(L"user32.dll");
    if (!user) return false;
    // Main-image import slots decoded by name from the pinned executable.
    // The plugin's own Win32 calls still use its separate import table.
    const auto imports = host->image + almanac_input_import_shift(host->build);
    const std::array entries{
        WindowsImageDispatchEntry{imports + 0x5597970, reinterpret_cast<void*>(GetAsyncKeyState),
            reinterpret_cast<void*>(game_async_key_state), reinterpret_cast<std::uint64_t>(user)},
        WindowsImageDispatchEntry{imports + 0x55976e0, reinterpret_cast<void*>(SetCursorPos),
            reinterpret_cast<void*>(game_set_cursor_pos), reinterpret_cast<std::uint64_t>(user)},
        WindowsImageDispatchEntry{imports + 0x55976f0, reinterpret_cast<void*>(ClipCursor),
            reinterpret_cast<void*>(game_clip_cursor), reinterpret_cast<std::uint64_t>(user)},
        WindowsImageDispatchEntry{imports + 0x55976a0, reinterpret_cast<void*>(SetCursor),
            reinterpret_cast<void*>(game_set_cursor), reinterpret_cast<std::uint64_t>(user)},
    };
    auto dispatch = std::unique_ptr<WindowsImageDispatchSlots>{
        new (std::nothrow) WindowsImageDispatchSlots(host->image, entries)};
    if (!dispatch) return false;
    const bool installed = dispatch->install();
    if (installed || dispatch->needs_restore()) host->window_dispatch = std::move(dispatch);
    return installed;
}

#ifndef PYWEL_ALMANAC_HOST_REPLAY
// SteamInput006 digital and analog return ABI from the project's retained
// controller implementation at 837eaeb8fc55463e4ba0e5e7a98dbf4c787f7d06.
#pragma pack(push, 1)
struct SteamDigitalAction { bool state, active; };
struct SteamAnalogAction { int mode; float x, y; bool active; };
#pragma pack(pop)
static_assert(sizeof(SteamDigitalAction) == 2 && sizeof(SteamAnalogAction) == 13);
using SteamDigitalPoll = SteamDigitalAction (*)(void*, std::uint64_t, std::uint64_t);
using SteamAnalogPoll = SteamAnalogAction (*)(void*, std::uint64_t, std::uint64_t);
std::atomic<SteamDigitalPoll> steam_digital_poll{nullptr};
std::atomic<SteamAnalogPoll> steam_analog_poll{nullptr};
std::atomic<bool> steam_capture_active{false};
bool steam_capture_attempted = false; // serialized by the active window owner

SteamDigitalAction steam_digital_action(void* input, std::uint64_t controller, std::uint64_t action)
{
    auto state = steam_digital_poll.load(std::memory_order_acquire)(input, controller, action);
    const auto error = GetLastError();
    if (steam_capture_active.load(std::memory_order_acquire) && captures_game_window()) {
        state.state = false;
        log_runtime(RuntimeEvent::steam_captured, "Steam Input gameplay actions held while the book was open");
    }
    SetLastError(error);
    return state;
}

SteamAnalogAction steam_analog_action(void* input, std::uint64_t controller, std::uint64_t action)
{
    auto state = steam_analog_poll.load(std::memory_order_acquire)(input, controller, action);
    const auto error = GetLastError();
    if (steam_capture_active.load(std::memory_order_acquire) && captures_game_window()) {
        state.x = state.y = 0;
        log_runtime(RuntimeEvent::steam_captured, "Steam Input gameplay actions held while the book was open");
    }
    SetLastError(error);
    return state;
}

HMODULE steam_method_image(const void* location, DWORD protection) noexcept
{
    MEMORY_BASIC_INFORMATION info{};
    if (!location || VirtualQuery(location, &info, sizeof(info)) != sizeof(info)
        || info.State != MEM_COMMIT || info.Type != MEM_IMAGE || info.Protect != protection) return nullptr;
    return static_cast<HMODULE>(info.AllocationBase);
}

void try_install_steam_capture() noexcept
{
    if (steam_capture_attempted) return;
    const auto error = GetLastError();
    struct RestoreError { DWORD value; ~RestoreError() { SetLastError(value); } } restore{error};

    std::array<wchar_t, 1024> path{};
    const auto count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    constexpr wchar_t name[] = L"steam_api64.dll";
    auto* slash = count && count < path.size() ? std::wcsrchr(path.data(), L'\\') : nullptr;
    if (!slash || static_cast<std::size_t>(slash + 1 - path.data()) > path.size() - std::size(name)) return;
    std::ranges::copy(name, slash + 1);
    const auto steam = GetModuleHandleW(path.data());
    if (!steam) return;
    const auto symbol = GetProcAddress(steam, "SteamAPI_SteamInput_v006");
    if (steam_method_image(reinterpret_cast<void*>(symbol), PAGE_EXECUTE_READ) != steam) return;
    using SteamInput = void* (*)();
    auto* const instance = reinterpret_cast<SteamInput>(reinterpret_cast<void*>(symbol))();
    if (!instance) return;

    const auto table = read_member<std::uintptr_t>(reinterpret_cast<std::uintptr_t>(instance), 0);
    const auto client = GetModuleHandleW(L"steamclient64.dll");
    const auto owner = steam_method_image(reinterpret_cast<void*>(table), PAGE_READONLY);
    if (!owner || (owner != steam && owner != client)) return;
    constexpr std::size_t digital_slot = 17 * sizeof(void*);
    constexpr std::size_t analog_slot = 21 * sizeof(void*);
    auto* const digital = read_member<void*>(table, digital_slot);
    auto* const analog = read_member<void*>(table, analog_slot);
    if (digital == analog || steam_method_image(digital, PAGE_EXECUTE_READ) != owner
        || steam_method_image(analog, PAGE_EXECUTE_READ) != owner) return;

    steam_capture_attempted = true;
    void* digital_original = nullptr;
    void* analog_original = nullptr;
    if (MH_CreateHook(digital, reinterpret_cast<void*>(steam_digital_action), &digital_original) != MH_OK) return;
    if (MH_CreateHook(analog, reinterpret_cast<void*>(steam_analog_action), &analog_original) != MH_OK) {
        MH_RemoveHook(digital);
        return;
    }
    steam_digital_poll.store(reinterpret_cast<SteamDigitalPoll>(digital_original), std::memory_order_release);
    steam_analog_poll.store(reinterpret_cast<SteamAnalogPoll>(analog_original), std::memory_order_release);
    if (MH_EnableHook(digital) != MH_OK) return;
    if (MH_EnableHook(analog) != MH_OK) {
        // Keep any published trampoline alive until the game exits.
        MH_DisableHook(digital);
        return;
    }
    steam_capture_active.store(true, std::memory_order_release);
    log_runtime(RuntimeEvent::steam_capture, "Steam Input gameplay action capture attached");
}

#else
void try_install_steam_capture() noexcept {}
#endif

bool install_controller_input() noexcept
{
    const auto call_rva = almanac_controller_call(host->build);
    std::array<std::uint8_t, 6> expected{0xff, 0x15};
    const std::uint32_t displacement = controller_slot + almanac_input_import_shift(host->build)
        - call_rva - static_cast<std::uint32_t>(expected.size());
    std::memcpy(expected.data() + 2, &displacement, sizeof(displacement));
    std::array<std::uint8_t, 6> call{};
    if (read_current(nullptr, host->image + call_rva, call) != call.size() || call != expected) {
        return false;
    }
    const auto system = GetModuleHandleW(L"XInput1_4.dll");
    std::array<wchar_t, MAX_PATH> actual{}, expected_path{};
    const auto length = GetSystemDirectoryW(expected_path.data(), static_cast<UINT>(expected_path.size()));
    constexpr wchar_t suffix[] = L"\\XInput1_4.dll";
    if (!system || !length || length > expected_path.size() - std::size(suffix)
        || GetModuleFileNameW(system, actual.data(), static_cast<DWORD>(actual.size())) != length + std::size(suffix) - 1) {
        return false;
    }
    std::ranges::copy(suffix, expected_path.begin() + length);
    if (CompareStringOrdinal(actual.data(), -1, expected_path.data(), -1, TRUE) != CSTR_EQUAL) {
        return false;
    }

    const auto native = GetProcAddress(system, "XInputGetState");
    const auto slot = host->image + controller_slot + almanac_input_import_shift(host->build);
    if (!native) {
        return false;
    }
    previous_controller_poll.store(reinterpret_cast<ControllerPoll>(reinterpret_cast<void*>(native)),
                                   std::memory_order_release);
    if (read_member<FARPROC>(slot, 0) != native) {
        return false;
    }
    const WindowsImageDispatchEntry entry{slot, reinterpret_cast<void*>(native),
        reinterpret_cast<void*>(controller_poll_entry), reinterpret_cast<std::uint64_t>(system)};
    auto dispatch = std::unique_ptr<WindowsImageDispatchSlots>{
        new (std::nothrow) WindowsImageDispatchSlots(host->image, std::span{&entry, 1})};
    if (!dispatch) {
        return false;
    }
    const bool installed = dispatch->install();
    if (installed || dispatch->needs_restore()) {
        host->controller_dispatch = std::move(dispatch);
    }
    return installed;
}

std::span<const std::byte> shader(HMODULE plugin, WORD id) noexcept
{
    const auto resource = FindResourceW(plugin, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    const auto length = resource ? SizeofResource(plugin, resource) : 0;
    const auto handle = length >= 32 && length <= 64 * 1024 ? LoadResource(plugin, resource) : nullptr;
    const auto* data = handle ? static_cast<const std::byte*>(LockResource(handle)) : nullptr;
    return data ? std::span{data, static_cast<std::size_t>(length)} : std::span<const std::byte>{};
}

}  // namespace

void report_almanac_status(AlmanacStatusArea area, std::wstring_view text) noexcept
{
    constexpr std::array names{"calendar", "waterfall", "river"};
    const auto index = static_cast<std::size_t>(area);
    if (index >= names.size() || text.empty() || text.size() > 256) return;
    const auto saved_error = GetLastError();
    std::array<char, 768> encoded{};
    const auto length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
        static_cast<int>(text.size()), encoded.data(), static_cast<int>(encoded.size()), nullptr, nullptr);
    if (length > 0) {
        char detail[832]{};
        std::snprintf(detail, sizeof(detail), "Almanac status [%s]: %.*s", names[index], length, encoded.data());
        write_runtime_log(detail);
    }
    SetLastError(saved_error);
}

void report_almanac_draw_failure(const char* step, std::int32_t result) noexcept
{
    char line[112]{};
    std::snprintf(line, sizeof(line), "%s failed (HRESULT=0x%08lx)", step, static_cast<unsigned long>(result));
    log_runtime(RuntimeEvent::draw_failure, line);
}

AlmanacNativeHookState start_native_almanac(HMODULE plugin, AlmanacGameBuild build) noexcept
{
    if (!plugin || host) {
        return almanac_native_hook_state();
    }
#ifdef PYWEL_ALMANAC_DIRECT2D
    const AlmanacGeometryBytecode code{shader(plugin, 313), shader(plugin, 311), shader(plugin, 312)};
#else
    const AlmanacGeometryBytecode code{shader(plugin, 301), shader(plugin, 302), shader(plugin, 303)};
#endif
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (!base || code.root_signature.empty() || code.vertex_shader.empty() || code.pixel_shader.empty()) {
        return AlmanacNativeHookState::refused;
    }
    const auto attach_message = RegisterWindowMessageW(L"PywelClimate.Almanac.AttachWindowSource.1");
    if (!attach_message) {
        return AlmanacNativeHookState::refused;
    }
    host = new (std::nothrow) Host{plugin, base, code, attach_message, build};
    if (host) {
        nas_diagnostics::clock(diagnostic_tick, diagnostic_thread);
        char trace_start[160]{};
        std::snprintf(trace_start,sizeof(trace_start),
            "Nas trace schema=1 capacity=512 periodic_ms=5000 image=%llx health=started",
            static_cast<unsigned long long>(base));
        write_runtime_log(trace_start);
    }
    if (!host) {
        return AlmanacNativeHookState::refused;
    }
    const auto state = install_almanac_native_hooks(
        plugin, {native_create, native_present, native_resize, native_teardown}, build);
    if (state == AlmanacNativeHookState::refused) {
        delete host;
        host = nullptr;
    } else if (state == AlmanacNativeHookState::installed) {
#ifdef PYWEL_ALMANAC_DIRECT2D
        if (observes_native_chain_publication(build)
            && !install_almanac_chain_publication_hook(native_chain_published, build)) {
            log_runtime(RuntimeEvent::early_color_refused, "pre-association color observation entry refused");
        }
#ifdef PYWEL_ALMANAC_ASSOCIATION_ONLY
        if (build == AlmanacGameBuild::steam_27031466) {
            write_runtime_log("color observation waits for stock window association");
        }
#endif
#endif
        if (install_window_capture()) {
            log_runtime(RuntimeEvent::window_capture, "game keyboard polling and cursor imports attached");
        } else {
            log_runtime(RuntimeEvent::window_capture_refused, "game keyboard polling and cursor imports refused");
        }
        if (install_controller_input()) {
            log_runtime(RuntimeEvent::controller_slot, "game XInput slot attached");
        } else {
            log_runtime(RuntimeEvent::controller_refused, previous_controller_poll.load(std::memory_order_acquire)
                ? "controller polling active; game button mask unavailable" : "system controller polling unavailable");
        }
    }
    return state;
}

#ifdef PYWEL_ALMANAC_HOST_REPLAY
void set_almanac_host_replay_probes(DWORD (*window_thread)(HWND) noexcept,
                                    std::uint32_t (*caller_rva)() noexcept) noexcept
{
    replay_window_thread = window_thread;
    replay_caller_rva = caller_rva;
}
#endif

}  // namespace pywel::menu
