// Included inside the upload implementation. Recording is on the game's
// naturally active context; this code creates no command queue or command list.
namespace refresh = terrain_refresh;
using Submit = decltype(ID3D12CommandQueueVtbl::ExecuteCommandLists);
using ResetList = decltype(ID3D12GraphicsCommandListVtbl::Reset);
using CloseList = decltype(ID3D12GraphicsCommandListVtbl::Close);
using EnhancedBarrier = void(STDMETHODCALLTYPE *)(void*, UINT, const refresh::Group*);
struct List7Table { ID3D12GraphicsCommandList6Vtbl prefix; EnhancedBarrier barrier; };
static_assert(offsetof(List7Table, barrier) == 0x280);
constexpr GUID list7_id{0xdd171223,0x8b61,0x4769,{0x90,0xe3,0x16,0x0c,0xcd,0xe4,0xe2,0xc1}};
std::atomic<EnhancedBarrier> forward_enhanced{};
std::atomic<ResetList> forward_reset{};
std::atomic<CloseList> forward_close{};
std::atomic<Submit> forward_execute{};
std::atomic<BarrierMethod> legacy_entry{}, native_legacy{};
std::atomic<const ID3D12GraphicsCommandListVtbl*> tracked_table{};
std::atomic<std::uint64_t> wanted_epoch{}, finished_epoch{};
std::mutex epoch_mutex, native_write_mutex;

template<class T> ComOwner<T> retained(T* value) noexcept {
    if(value) value->lpVtbl->AddRef(value);
    return ComOwner<T>{value};
}

// Every decisive exit is a bounded transition in the existing loss-accounted
// logger. Trace fields: epoch, reason/value, revision, cover, resource, list.
enum class WriteRefusal : unsigned {
    busy=1, rows, identity, capture, device, fence, changed_request,
    native_prepare, copy, close, reset, wrong_submission, signal,
    device_removed, restore, cancelled_before_submit
};
struct NativeWrite {
    ComOwner<ID3D12GraphicsCommandList> list;
    ComOwner<ID3D12Resource> target;
    ComOwner<ID3D12Fence> complete;
    ComOwner<ID3D12CommandQueue> queue;
    NasSnowTextureRows rows;
    std::uint64_t epoch{};
    std::uintptr_t context{}, owner{};
    UINT layout=refresh::unknown;
    bool copied{}, sealed{}, submitted{}, signal_ok{}, quarantined{}, restored{}, copy_ready{};
    unsigned copy_commands{};
};
NativeWrite native_write;
thread_local NativeWrite* recording_native{};
std::atomic<bool> native_recorded{};

void write_event(unsigned code, const NativeWrite& job, unsigned value=0) noexcept {
    const std::array<std::uint64_t,6> fields{job.epoch,value,job.rows.stamp.revision,
        static_cast<unsigned>(job.rows.stamp.cover),reinterpret_cast<std::uintptr_t>(job.target.get()),
        reinterpret_cast<std::uintptr_t>(job.list.get())};
    nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,static_cast<std::uint16_t>(code),
        fields,0,GetTickCount64(),GetCurrentThreadId());
}
void refuse(const NativeWrite& job, WriteRefusal reason) noexcept {
    write_event(31,job,static_cast<unsigned>(reason));
}
void reap_native_write() noexcept { // native_write_mutex held
    auto& job=native_write;
    if(!job.submitted || !job.signal_ok) return;
    const auto value=job.complete->lpVtbl->GetCompletedValue(job.complete.get());
    if(!value) return;
    if(value==UINT64_MAX) refuse(job,WriteRefusal::device_removed);
    else {
        const bool newest=job.epoch==wanted_epoch.load();
        const bool current=newest && nas_snow_texture_is_current(job.rows.stamp);
        // A completed old request is evidence of completion, never acceptance
        // of the newest choice. The next natural context records that choice.
        write_event(35,job,current && job.restored ? 1u : newest ? 2u : 3u);
        if(current && job.restored) {
            finished_epoch.store(job.epoch);
            observe_snow_copy(job.rows);
            recorded.store(true,std::memory_order_relaxed);
        }
    }
    job={};
}
void observe_native_layout(NativeWrite& job, void* commands, UINT count, const refresh::Group* groups) noexcept {
    if(commands!=job.list.get() || !groups) return;
    for(UINT i=0;i<count;++i) if(groups[i].type==refresh::texture_group) {
        const auto* steps=static_cast<const refresh::TextureBarrier*>(groups[i].entries);
        if(!steps) continue;
        for(UINT j=0;j<groups[i].count;++j) if(steps[j].resource==job.target.get() && refresh::covers_mip_zero(steps[j].range)) {
            // Split barriers cannot authorize a copy. A release can establish
            // the terminal layout after our write, but not a write-ready state.
            job.layout=steps[j].sync_after==0x80000000u ? refresh::unknown : steps[j].after;
            if(!job.copied) job.copy_ready=job.layout==refresh::copy_dest &&
                steps[j].sync_after==refresh::sync_copy && steps[j].access_after==refresh::access_copy_dest;
            if(job.copied) job.restored=job.layout==0 || job.layout==1;
        }
    }
}
void STDMETHODCALLTYPE capture_enhanced(void* commands,UINT count,const refresh::Group* groups) noexcept {
    const auto error=GetLastError();
    if(recording_native) observe_native_layout(*recording_native,commands,count,groups);
    else {
        const std::lock_guard lock(native_write_mutex);
        observe_native_layout(native_write,commands,count,groups);
    }
    SetLastError(error);
    forward_enhanced.load()(commands,count,groups);
}
HRESULT STDMETHODCALLTYPE reset_tracked(ID3D12GraphicsCommandList* list,ID3D12CommandAllocator* allocator,
    ID3D12PipelineState* state) noexcept {
    // The driver must accept Reset before a recorded, unsubmitted transaction
    // can be retired. An in-flight job retains its resources until its fence.
    const auto result=forward_reset.load()(list,allocator,state);
    const auto error=GetLastError();
    if(SUCCEEDED(result)) {
        const std::lock_guard lock(native_write_mutex);
        if(native_write.list.get()==list && !native_write.submitted) {
            refuse(native_write,WriteRefusal::reset); native_write={};
        }
    }
    SetLastError(error); return result;
}
HRESULT STDMETHODCALLTYPE close_tracked(ID3D12GraphicsCommandList* list) noexcept {
    const auto result=forward_close.load()(list);
    const auto error=GetLastError();
    const std::lock_guard lock(native_write_mutex);
    if(native_write.list.get()==list && !native_write.submitted) {
        native_write.sealed=SUCCEEDED(result);
        write_event(33,native_write,SUCCEEDED(result) ? (native_write.restored ? 1u:2u):0u);
        if(FAILED(result)) {refuse(native_write,WriteRefusal::close);native_write={};}
        else if(!native_write.restored) refuse(native_write,WriteRefusal::restore);
    }
    SetLastError(error); return result;
}
// Legacy observations remain forwarding-only. This candidate requires the
// pinned enhanced-barrier context; no legacy state is treated as its proof.
void invalidate_legacy(ID3D12GraphicsCommandList*,UINT,const D3D12_RESOURCE_BARRIER*) noexcept {}
void STDMETHODCALLTYPE native_legacy_transition(ID3D12GraphicsCommandList* list,UINT count,
    const D3D12_RESOURCE_BARRIER* barriers) noexcept {
    native_legacy.load()(list,count,barriers);
}
bool list_capture_matches(ID3D12GraphicsCommandList* list) noexcept { return tracked_table.load()==list->lpVtbl; }
bool install_list_capture(ID3D12GraphicsCommandList* list) noexcept {
    if(tracked_table.load()) return list_capture_matches(list);
    auto enhanced=acquire_com<IUnknown>([&](void** out){return list->lpVtbl->QueryInterface(list,list7_id,out);});
    if(!enhanced || enhanced.get()!=reinterpret_cast<IUnknown*>(list)) return false;
    const auto* table=reinterpret_cast<const List7Table*>(enhanced->lpVtbl);
    observe_method<EnhancedBarrier>(table->barrier,capture_enhanced,forward_enhanced);
    observe_method<ResetList>(list->lpVtbl->Reset,reset_tracked,forward_reset);
    observe_method<CloseList>(list->lpVtbl->Close,close_tracked,forward_close);
    if(!forward_enhanced.load() || !forward_reset.load() || !forward_close.load()) return false;
    tracked_table.store(list->lpVtbl); return true;
}
void handle_terrain_submission(ID3D12CommandQueue* queue,UINT count,ID3D12CommandList* const* lists,
    std::uintptr_t caller) noexcept {
    const auto incoming=GetLastError();
    // Keep admission and its fence adjacent to the exact natural batch. No CPU
    // fence wait, no private queue, and no modification of any game fence.
    const std::unique_lock lock(native_write_mutex);
    reap_native_write();
    bool found=false, natural=false;
    if(lists && count<=256) for(UINT i=0;i<count;++i) if(
        reinterpret_cast<void*>(lists[i])==native_write.list.get() && native_write.list) {
        found=true;
        natural=matches_nas_submission(reinterpret_cast<std::uintptr_t>(queue),
            reinterpret_cast<std::uintptr_t>(lists[i]),caller);
    }
    SetLastError(incoming);
    forward_execute.load()(queue,count,lists);
    const auto outgoing=GetLastError();
    if(found && !native_write.submitted) {
        auto& job=native_write;
        // Unexpected execution is still real execution: quarantine or fence
        // its held objects, and never free them because a provenance check failed.
        job.submitted=true; job.queue=retained(queue);
        if(!natural || !job.sealed) refuse(job,WriteRefusal::wrong_submission);
        job.signal_ok=SUCCEEDED(queue->lpVtbl->Signal(queue,job.complete.get(),1));
        job.quarantined=!job.signal_ok;
        if(!job.signal_ok) refuse(job,WriteRefusal::signal);
        write_event(34,job,natural && job.sealed && job.signal_ok ? 1u:0u);
        if(!natural || !job.sealed) job.restored=false;
    }
    trace_native_terrain_execute(reinterpret_cast<std::uintptr_t>(queue),count,
        reinterpret_cast<const void* const*>(lists),caller);
    SetLastError(outgoing);
}
void STDMETHODCALLTYPE trace_execute(ID3D12CommandQueue* q,UINT count,ID3D12CommandList* const* lists) noexcept {
    handle_terrain_submission(q,count,lists,reinterpret_cast<std::uintptr_t>(_ReturnAddress()));
}
