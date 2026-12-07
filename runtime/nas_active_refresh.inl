// Included with CINTERFACE inside the terrain upload implementation.
namespace refresh = terrain_refresh;
using Submit = decltype(ID3D12CommandQueueVtbl::ExecuteCommandLists);
using ResetList = decltype(ID3D12GraphicsCommandListVtbl::Reset);
using CloseList = decltype(ID3D12GraphicsCommandListVtbl::Close);
using EnhancedBarrier = void(STDMETHODCALLTYPE *)(void *, UINT, const refresh::Group *);
struct List7Table
{
    ID3D12GraphicsCommandList6Vtbl prefix;
    EnhancedBarrier barrier;
};
static_assert(offsetof(List7Table, barrier) == 0x280);
constexpr GUID list7_id{0xdd171223, 0x8b61, 0x4769, {0x90, 0xe3, 0x16, 0x0c, 0xcd, 0xe4, 0xe2, 0xc1}};
std::atomic<EnhancedBarrier> forward_enhanced{};
std::atomic<ResetList> forward_reset{};
std::atomic<CloseList> forward_close{};
std::atomic<Submit> forward_execute{};
std::atomic<std::uint64_t> wanted_epoch{}, finished_epoch{};
std::mutex epoch_mutex;
std::uint64_t wanted_calendar_revision{}; // Under epoch_mutex.

template <class T> ComOwner<T> retained(T *object) noexcept
{
    if (object)
        object->lpVtbl->AddRef(object);
    return ComOwner<T>{object};
}
struct TerrainTicket
{
    ID3D12GraphicsCommandList *commands{};
    ID3D12CommandList *base{};
    ComOwner<ID3D12GraphicsCommandList> held_list;
    ComOwner<ID3D12Resource> target;
    std::uint64_t epoch{};
    UINT layout = refresh::unknown;
    bool sealed{}, owned{}, legacy{}, invalidated{};
    bool observed_sdk_layout{};
    std::optional<NasTerminalTextureState> terminal;
};
std::mutex ticket_mutex;
std::array<TerrainTicket, 128> tickets{};
TerrainTicket *ticket_for(const void *commands) noexcept
{
    for (auto &t : tickets)
        if (t.commands == commands)
            return &t;
    return nullptr;
}
TerrainTicket *start_ticket(ID3D12GraphicsCommandList *list, ID3D12Resource *target, std::uint64_t epoch) noexcept
{
    auto *t = ticket_for(list);
    if (t && t->target.get() == target && t->epoch == epoch)
        return t;
    if (!t)
        for (auto &slot : tickets)
            if (!slot.commands || slot.epoch != epoch)
            {
                t = &slot;
                break;
            }
    if (t)
    {
        *t = {};
        t->commands = list;
        t->base = reinterpret_cast<ID3D12CommandList *>(list);
        t->held_list = retained(list);
        t->target = retained(target);
        t->epoch = epoch;
    }
    return t;
}
void refresh_event(unsigned short code, std::uint64_t epoch, std::uint64_t a, std::uint64_t b, std::uint64_t c) noexcept
{
    const std::array<std::uint64_t, 4> values{epoch, a, b, c};
    nas_diagnostics::emit(nas_diagnostics::Kind::terrain_route, code, values);
}
void STDMETHODCALLTYPE capture_enhanced(void *commands, UINT count, const refresh::Group *groups) noexcept
{
    const auto error = GetLastError();
    const auto epoch = wanted_epoch.load();
    if (!inside_snow_copy && epoch && epoch != finished_epoch.load() && groups)
    {
        const auto named = nas_snow_texture_hint();
        for (UINT i = 0; i < count; ++i)
        {
            if (groups[i].type != refresh::texture_group)
                continue;
            auto *steps = static_cast<const refresh::TextureBarrier *>(groups[i].entries);
            for (UINT j = 0; j < groups[i].count; ++j)
            {
                const auto &step = steps[j];
                if (!named || reinterpret_cast<std::uintptr_t>(step.resource) != named)
                    continue;
                const std::lock_guard lock(ticket_mutex);
                auto *t = start_ticket(static_cast<ID3D12GraphicsCommandList *>(commands),
                                       static_cast<ID3D12Resource *>(step.resource), epoch);
                if (t && !t->sealed && refresh::covers_mip_zero(step.range))
                {
                    t->legacy = false;
                    refresh::observe_layout(t->layout, step);
                    t->invalidated = t->layout == refresh::unknown;
                    t->observed_sdk_layout = !t->invalidated;
                }
            }
        }
    }
    SetLastError(error);
    forward_enhanced.load()(commands, count, groups);
}
HRESULT STDMETHODCALLTYPE reset_tracked(ID3D12GraphicsCommandList *list, ID3D12CommandAllocator *allocator,
                                        ID3D12PipelineState *state) noexcept
{
    const auto error = GetLastError();
    {
        std::lock_guard lock(ticket_mutex);
        if (auto *t = ticket_for(list))
            *t = {};
    }
    SetLastError(error);
    return forward_reset.load()(list, allocator, state);
}
HRESULT STDMETHODCALLTYPE close_tracked(ID3D12GraphicsCommandList *list) noexcept
{
    const auto result = forward_close.load()(list);
    const auto error = GetLastError();
    {
        std::lock_guard lock(ticket_mutex);
        if (auto *t = ticket_for(list))
            t->sealed = SUCCEEDED(result);
    }
    SetLastError(error);
    return result;
}
void invalidate_legacy(ID3D12GraphicsCommandList *list, UINT count, const D3D12_RESOURCE_BARRIER *barriers) noexcept
{
    const auto epoch = wanted_epoch.load();
    if (!epoch || inside_snow_copy || epoch == finished_epoch.load() || !barriers)
        return;
    const auto named = nas_snow_texture_hint();
    for (UINT i = 0; i < count; ++i)
    {
        const auto &barrier = barriers[i];
        if (barrier.Type == D3D12_RESOURCE_BARRIER_TYPE_ALIASING)
        {
            const std::lock_guard lock(ticket_mutex);
            if (auto *ticket = ticket_for(list))
            {
                ticket->layout = refresh::unknown;
                ticket->invalidated = true;
                ticket->observed_sdk_layout = false;
            }
            continue;
        }
        if (barrier.Type != D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)
            continue;
        const auto &step = barrier.Transition;
        if (!named || reinterpret_cast<std::uintptr_t>(step.pResource) != named ||
            (step.Subresource != 0 && step.Subresource != D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES))
            continue;
        const std::lock_guard lock(ticket_mutex);
        auto *t = start_ticket(list, step.pResource, epoch);
        if (!t || t->sealed)
            continue;
        constexpr UINT reads = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
                               D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_COPY_SOURCE;
        const auto after = static_cast<UINT>(step.StateAfter);
        t->legacy = true;
        t->observed_sdk_layout = false;
        t->layout = barrier.Flags != D3D12_RESOURCE_BARRIER_FLAG_BEGIN_ONLY &&
                            (!(after & ~reads) || after == D3D12_RESOURCE_STATE_COPY_DEST)
                        ? after
                        : refresh::unknown;
    }
}
std::atomic<const ID3D12GraphicsCommandListVtbl *> tracked_table{};
bool list_capture_matches(ID3D12GraphicsCommandList *list) noexcept
{
    return tracked_table.load(std::memory_order_acquire) == list->lpVtbl;
}
std::atomic<BarrierMethod> legacy_entry{}, native_legacy{};
void STDMETHODCALLTYPE native_legacy_transition(ID3D12GraphicsCommandList *list, UINT count,
                                                const D3D12_RESOURCE_BARRIER *barriers) noexcept
{
    const auto error = GetLastError();
    invalidate_legacy(list, count, barriers);
    SetLastError(error);
    native_legacy.load()(list, count, barriers);
}
bool install_list_capture(ID3D12GraphicsCommandList *list) noexcept
{
    if (tracked_table.load())
        return list_capture_matches(list);
    auto enhanced =
        acquire_com<IUnknown>([&](void **out) { return list->lpVtbl->QueryInterface(list, list7_id, out); });
    if (enhanced && enhanced.get() != reinterpret_cast<IUnknown *>(list))
        return false;
    // A different implementation could hide later transitions on the same list.
    if (list->lpVtbl->ResourceBarrier != legacy_entry.load())
    {
        observe_method<BarrierMethod>(list->lpVtbl->ResourceBarrier, native_legacy_transition, native_legacy);
        if (!native_legacy.load())
            return false;
    }
    else if (!forward_barrier.load())
        return false;
    if (enhanced)
    {
        auto *table = reinterpret_cast<const List7Table *>(enhanced->lpVtbl);
        observe_method<EnhancedBarrier>(table->barrier, capture_enhanced, forward_enhanced);
        if (!forward_enhanced.load())
            return false;
    }
    observe_method<ResetList>(list->lpVtbl->Reset, reset_tracked, forward_reset);
    observe_method<CloseList>(list->lpVtbl->Close, close_tracked, forward_close);
    if (!forward_close.load() || !forward_reset.load())
        return false;
    tracked_table.store(list->lpVtbl, std::memory_order_release);
    return true;
}

struct QueueState
{
    ComOwner<ID3D12CommandQueue> queue;
    ComOwner<ID3D12Device> device;
    ComOwner<ID3D12Fence> fence;
    UINT64 next{}, probed_epoch{}, probed_batches{}, waited_epoch{};
    D3D12_COMMAND_LIST_TYPE type{};
    bool native_consumer{};
    std::uint64_t executed_batches{};
};
std::recursive_mutex submission_mutex;
std::array<QueueState, 8> queues{};
bool queue_capacity_exceeded{};
struct SubmittedTerrain {
    TerrainTicket ticket;
    QueueState *direct{};
};
SubmittedTerrain submitted;
QueueState *register_queue(ID3D12CommandQueue *q) noexcept
{
    for (auto &slot : queues)
        if (slot.queue.get() == q)
            return &slot;
    for (auto &slot : queues)
        if (!slot.queue)
        {
            slot.queue = retained(q);
            return &slot;
        }
    queue_capacity_exceeded = true;
    return nullptr;
}

#include "nas_queue_fence_witness.inl"
bool signalled(QueueState &q, ID3D12Device *device) noexcept
{
    if (!q.fence)
        q.fence = acquire_com<ID3D12Fence>([&](void **out) {
            return device->lpVtbl->CreateFence(device, 0, D3D12_FENCE_FLAG_NONE, IID_ID3D12Fence, out);
        });
    if (!q.fence || q.next >= UINT64_MAX - 1 ||
        FAILED(q.queue->lpVtbl->Signal(q.queue.get(), q.fence.get(), q.next + 1)))
        return false;
    ++q.next;
    return true;
}
enum class FrameDrain : unsigned { ready, unknown_device, signal_failed, missing_compute, busy, removed };

struct QueueCutProgress {
    std::uint64_t epoch{}, issued{}, refreshed{};
    ULONGLONG next_report{};
    bool ready{};
};
QueueCutProgress cut_progress;

FrameDrain drain_frame_queues(ID3D12Device *device, std::uint64_t epoch, std::uintptr_t resource) noexcept
{
    const auto started = GetTickCount64();
    if (cut_progress.epoch != epoch)
        cut_progress = {epoch};
    bool compute = false;
    std::array<QueueState *, 8> participating{};
    unsigned count = 0;
    for (auto &slot : queues)
    {
        if (!slot.queue)
            continue;
        if (!slot.device) {
            slot.device = menu::d3d12::device_of(slot.queue.get());
            if (!slot.device)
                return FrameDrain::unknown_device;
            D3D12_COMMAND_QUEUE_DESC desc{};
            slot.queue->lpVtbl->GetDesc(slot.queue.get(), &desc);
            slot.type = desc.Type;
        }
        if (slot.device.get() != device)
            continue;
        compute |= slot.native_consumer && slot.type == D3D12_COMMAND_LIST_TYPE_COMPUTE;
        participating[count++] = &slot;
    }
    if (!compute)
        return FrameDrain::missing_compute;
    QueueState *blocking = nullptr;
    unsigned pending = 0;
    for (auto *slot : std::span{participating.data(), count}) {
        auto value = slot->fence ? slot->fence->lpVtbl->GetCompletedValue(slot->fence.get()) : 0;
        if (value == UINT64_MAX)
            return FrameDrain::removed;
        // Only one marker can be outstanding on each queue. A completed
        // marker never covers stock batches forwarded after it.
        if (value >= slot->next && (slot->probed_epoch != epoch ||
                                   slot->probed_batches != slot->executed_batches)) {
            const auto batches = slot->executed_batches;
            if (!signalled(*slot, device))
                return FrameDrain::signal_failed;
            ++cut_progress.issued;
            if (slot->probed_epoch == epoch)
                ++cut_progress.refreshed;
            slot->probed_epoch = epoch;
            slot->probed_batches = batches;
            value = slot->fence->lpVtbl->GetCompletedValue(slot->fence.get());
            if (value == UINT64_MAX)
                return FrameDrain::removed;
        }
        if (value < slot->next || slot->probed_batches != slot->executed_batches) {
            ++pending;
            if (!blocking)
                blocking = slot;
        }
    }
    const bool ready = !blocking;
    if (started >= cut_progress.next_report || ready != cut_progress.ready) {
        const std::array<std::uint64_t, 6> values{epoch, ready, count, pending,
            cut_progress.issued, cut_progress.refreshed};
        refresh_witness(17, values);
        cut_progress.next_report = started + 1000;
        cut_progress.ready = ready;
    }
    if (!blocking)
        return FrameDrain::ready;
    record_queue_cut(std::span{participating.data(), count}, blocking, epoch, resource, started);
    return FrameDrain::busy;
}

bool frame_cut_is_current(ID3D12Device *device, std::uint64_t epoch) noexcept
{
    if (queue_capacity_exceeded)
        return false;
    for (auto &slot : queues) {
        if (!slot.queue)
            continue;
        if (!slot.device)
            return false;
        if (slot.device.get() != device)
            continue;
        if (!slot.fence || slot.probed_epoch != epoch || slot.probed_batches != slot.executed_batches)
            return false;
        const auto value = slot.fence->lpVtbl->GetCompletedValue(slot.fence.get());
        if (value == UINT64_MAX || value < slot.next)
            return false;
    }
    return true;
}

struct UploadWork
{
    ComOwner<ID3D12Resource> target;
    ComOwner<ID3D12CommandAllocator> allocator;
    ComOwner<ID3D12GraphicsCommandList> commands;
    ComOwner<ID3D12CommandQueue> queue;
    ComOwner<ID3D12Fence> start, complete;
    NasSnowTextureRows rows;
    UINT64 epoch{};
    bool released{};
};
UploadWork in_flight;
ULONGLONG retry_at{};
std::uint64_t polling_epoch{};
void reap_upload() noexcept
{
    if (!in_flight.released)
        return;
    const auto done = in_flight.complete->lpVtbl->GetCompletedValue(in_flight.complete.get());
    if (done >= 1)
    {
        if (done != UINT64_MAX) {
            finished_epoch.store(in_flight.epoch);
            observe_snow_copy(in_flight.rows);
            recorded.store(true, std::memory_order_relaxed);
            refresh_event(8, in_flight.epoch, in_flight.rows.stamp.revision,
                          static_cast<UINT>(in_flight.rows.stamp.cover), 1);
        } else {
            refresh_event(9, in_flight.epoch, 10, 0, 0);
        }
        in_flight = {};
    }
}
void order_after_upload(ID3D12CommandQueue *queue, QueueState *slot) noexcept
{
    reap_upload();
    if (!in_flight.released)
        return;
    const auto device = menu::d3d12::device_of(in_flight.queue.get());
    if (device && slot && slot->device && slot->device.get() != device.get())
        return;
    if (slot && slot->waited_epoch == in_flight.epoch)
        return;
    // As in the Seasons worker, let the render thread proceed after
    // enqueueing. The private copy depends on no further stock work, so
    // ordering later readers on its already queued signal cannot cycle.
    if (queue && SUCCEEDED(queue->lpVtbl->Wait(queue, in_flight.complete.get(), 1))) {
        if (slot)
            slot->waited_epoch = in_flight.epoch;
        return;
    }
    // A refused queue wait must not admit an unordered reader. The old CPU
    // fallback waits only on our already-released independent GPU copy.
    refresh_event(9, in_flight.epoch, 11, 0, 0);
    while (in_flight.complete->lpVtbl->GetCompletedValue(in_flight.complete.get()) == 0 &&
           (!device || SUCCEEDED(device->lpVtbl->GetDeviceRemovedReason(device.get()))))
        Sleep(1);
    reap_upload();
}
void submit_refresh(TerrainTicket &t, ID3D12Device *device) noexcept
{
    if (in_flight.queue || !t.sealed || t.invalidated || t.epoch != wanted_epoch.load() || t.epoch == finished_epoch.load())
        return;
    auto *target = t.target.get();
    auto rows = copy_requested_nas_rows(reinterpret_cast<std::uintptr_t>(target));
    if (!rows || rows->stamp.cover == NasTerrainCover::regional || !nas_snow_texture_is_current(rows->stamp))
        return;
    D3D12_RESOURCE_DESC desc{};
    target->lpVtbl->GetDesc(target, &desc);
    const bool common = (desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS) != 0;
    if (!common && (t.layout == refresh::unknown || (!t.legacy && !refresh::restorable(t.layout))))
    {
        refresh_event(9, t.epoch, 2, t.layout, desc.Flags);
        return;
    }
    if (menu::d3d12::device_of(target).get() != device)
        return;
    UploadWork work;
    work.target = retained(target);
    work.allocator = acquire_com<ID3D12CommandAllocator>([&](void **out) {
        return device->lpVtbl->CreateCommandAllocator(device, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                      IID_ID3D12CommandAllocator, out);
    });
    if (!work.allocator)
        return;
    work.commands = acquire_com<ID3D12GraphicsCommandList>([&](void **out) {
        return device->lpVtbl->CreateCommandList(device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, work.allocator.get(),
                                                 nullptr, IID_ID3D12GraphicsCommandList, out);
    });
    if (!work.commands)
        return;
    auto enhanced = acquire_com<IUnknown>(
        [&](void **out) { return work.commands->lpVtbl->QueryInterface(work.commands.get(), list7_id, out); });
    if (!common && !t.legacy && !enhanced)
        return;
    refresh::TextureBarrier step{0,        refresh::sync_copy, 0x80000000u, refresh::access_copy_dest,
                                 t.layout, refresh::copy_dest, target,      {0, 0, 0, 0, 0, 0},
                                 0};
    const refresh::Group group{refresh::texture_group, 1, &step};
    D3D12_RESOURCE_BARRIER legacy{};
    legacy.Transition = {target, 0, static_cast<D3D12_RESOURCE_STATES>(t.layout), D3D12_RESOURCE_STATE_COPY_DEST};
    const auto transition = [&](bool restore) {
        if (common)
            return;
        if (t.legacy)
        {
            if (legacy.Transition.StateBefore == legacy.Transition.StateAfter)
                return;
            if (restore)
                std::swap(legacy.Transition.StateBefore, legacy.Transition.StateAfter);
            work.commands->lpVtbl->ResourceBarrier(work.commands.get(), 1, &legacy);
        }
        else if (t.layout != 0 && t.layout != refresh::copy_dest)
        {
            if (restore)
            {
                std::swap(step.sync_before, step.sync_after);
                std::swap(step.access_before, step.access_after);
                std::swap(step.before, step.after);
            }
            reinterpret_cast<const List7Table *>(enhanced->lpVtbl)->barrier(enhanced.get(), 1, &group);
        }
    };
    struct Recording
    {
        bool previous = inside_snow_copy;
        Recording()
        {
            inside_snow_copy = true;
        }
        ~Recording()
        {
            inside_snow_copy = previous;
        }
    } recording;
    transition(false);
    const bool recorded_rows = record_nas_snow_copy(work.commands.get(), target, *rows, nas_snow_stock_grid());
    if (!recorded_rows)
    {
        refresh_event(9, t.epoch, 3, desc.MipLevels, desc.Format);
        return;
    }
    transition(true);
    if (FAILED(work.commands->lpVtbl->Close(work.commands.get())))
        return;
    const D3D12_COMMAND_QUEUE_DESC private_desc{D3D12_COMMAND_LIST_TYPE_DIRECT, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
    work.queue = acquire_com<ID3D12CommandQueue>([&](void **out) {
        return device->lpVtbl->CreateCommandQueue(device, &private_desc, IID_ID3D12CommandQueue, out);
    });
    auto fence = [&](void **out) {
        return device->lpVtbl->CreateFence(device, 0, D3D12_FENCE_FLAG_NONE, IID_ID3D12Fence, out);
    };
    work.start = acquire_com<ID3D12Fence>(fence);
    work.complete = acquire_com<ID3D12Fence>(fence);
    if (!work.queue || !work.start || !work.complete || !nas_snow_texture_is_current(rows->stamp) ||
        t.epoch != wanted_epoch.load())
        return;
    // Serialize the last epoch check and enqueue with field publication. The
    // renderer never acquires the field sampler mutex inside this section.
    const std::unique_lock commit(epoch_mutex);
    std::array<std::uint32_t, 6> current{};
    unsigned subresources = ~0u;
    if (t.epoch != wanted_epoch.load() || !t.terminal)
        return;
    const auto terminal = check_nas_terminal_texture(*t.terminal, current, subresources);
    if (terminal != NasTextureCheck::current) {
        refresh_event(9, t.epoch, 12, static_cast<unsigned>(terminal), subresources);
        return;
    }
    if (!frame_cut_is_current(device, t.epoch)) {
        refresh_event(9, t.epoch, 13, 0, 0);
        return;
    }
    auto *q = work.queue.get();
    if (FAILED(q->lpVtbl->Wait(q, work.start.get(), 1)))
        return;
    ID3D12CommandList *copy = reinterpret_cast<ID3D12CommandList *>(work.commands.get());
    q->lpVtbl->ExecuteCommandLists(q, 1, &copy);
    work.epoch = t.epoch;
    work.rows = *rows;
    in_flight = std::move(work);
    // Qualify the end marker BEFORE releasing the private work. A driver
    // refusing either signal leaves one quarantined, unstarted private batch.
    if (FAILED(q->lpVtbl->Signal(q, in_flight.complete.get(), 1)) ||
        FAILED(in_flight.start->lpVtbl->Signal(in_flight.start.get(), 1)))
    {
        refresh_event(9, t.epoch, 4, t.layout, 0);
        return;
    }
    in_flight.released = true;
    refresh_event(7, t.epoch, rows->stamp.revision, static_cast<UINT>(rows->stamp.cover), rows->covered.count());
}
