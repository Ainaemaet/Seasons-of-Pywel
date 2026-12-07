#include "nas_terrain_route.hpp"
#include "image_dispatch_slots_windows.hpp"
#include "native_clock.hpp"
#include "native_season_sampler.hpp"
#include "nas_diagnostics.hpp"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <limits>
#include <initializer_list>

extern "C" {
void PywelTerrainUpload();
void PywelTerrainPrepare();
void PywelTerrainQueue();
void PywelTerrainFlush();
void* PywelTerrainFlushOriginal=nullptr;
std::uintptr_t PywelTerrainCloseFlushReturn=0;
void* PywelTerrainUploadOriginal = nullptr;
void* PywelTerrainPrepareOriginal = nullptr;
void* PywelTerrainQueueOriginal = nullptr;
alignas(8) std::atomic<std::uintptr_t> PywelTerrainNamedOwner{};
}
static_assert(std::atomic<std::uintptr_t>::is_always_lock_free && sizeof(PywelTerrainNamedOwner)==8);

namespace pywel {
namespace {
using Word = std::uintptr_t;
constexpr Word context_table = 0x62ccde8, graphics_table = 0x6340108, queue_table = 0x62cd5f0;
// The pinned graphics base constructor initializes twelve 16-bit indices
// from +0x80 up to +0x98. Native state selection indexes that same array.
constexpr unsigned texture_state_banks = 12;
std::atomic<Word> game_image{};
std::atomic<unsigned> screened{}, skipped{}, unreadable{}, collisions{};
std::atomic<unsigned> early_reports{};
bool take(std::atomic<unsigned>& counter, unsigned limit) noexcept
{
    auto used = counter.load(std::memory_order_relaxed);
    while (used < limit) {
        if (counter.compare_exchange_weak(used, used + 1, std::memory_order_relaxed)) return true;
    }
    return false;
}

struct PreparationSample {
    std::array<Word,5> key{};
    ULONGLONG last{};
};
thread_local std::array<PreparationSample,16> preparation_samples{};
bool sample_preparation(Word context, Word owner, Word usage, Word subresource, Word caller) noexcept
{
    const std::array<Word,5> key{context,owner,usage,subresource,caller};
    auto& entry=preparation_samples[((context>>5) ^ (owner>>5) ^ usage ^ subresource ^ (caller>>2)) % preparation_samples.size()];
    const auto now=GetTickCount64();
    if (entry.key==key && now-entry.last < 1000) return false;
    entry={key,now};
    return true;
}
std::array<std::atomic<Word>, 64> pending_contexts{};
struct Dispatch {
    Word context{}, owner{}, graphics{}, resource{}, list{}, queue{};
    bool report_join{};
};
thread_local Dispatch copying, executing, closing;

bool read(Word address, void* out, std::size_t size) noexcept
{
    SIZE_T copied{};
    return address && ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),
        out,size,&copied) && copied == size;
}
template<class T> T at(Word object, Word offset) noexcept
{
    T value{};
    if (object && offset <= std::numeric_limits<Word>::max()-object)
        read(object+offset,&value,sizeof(value));
    return value;
}
Word rva(Word address) noexcept
{
    const auto image=game_image.load(std::memory_order_acquire);
    return image && address >= image && address-image <= UINT32_MAX ? address-image : 0;
}
auto& pending(Word context) noexcept
{
    return pending_contexts[((context >> 6) ^ (context >> 14)) % pending_contexts.size()];
}
void remember(Word context) noexcept
{
    const auto prior = pending(context).exchange(context,std::memory_order_relaxed);
    if (prior && prior != context) ++collisions;
}
void report(unsigned code, std::span<const Word> values, std::uint32_t volatile_bits=0) noexcept
{
    nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,static_cast<std::uint16_t>(code),
        values,volatile_bits,GetTickCount64(),GetCurrentThreadId());
}
// At the end of the native close enumeration the per-context entry is
// published into its backing resource. Read the two complete state records
// before the game's normal flush, on that same recording thread.
void terminal_layout(Word context) noexcept
{
    const auto ticket=closing;
    closing={};
    if (!ticket.resource) return;
    enum class CloseCheck : unsigned { current = 0, identity, device, table, entry, unreadable,
                                        subresources, changed_words, unsupported, sdk_confirmation_required };
    unsigned local_count = ~0u, global_count = ~0u, bank = ~0u;
    unsigned char source_kind = 0xff;
    std::uint16_t index = 0xffff;
    std::array<std::uint32_t, 6> local{}, published{};
    const auto inspect = [&]() -> CloseCheck {
        if(ticket.context!=context || at<Word>(context,0)!=game_image+context_table ||
            at<Word>(ticket.owner,0x30)!=ticket.graphics || at<Word>(ticket.graphics,0x10)!=ticket.owner ||
            at<Word>(ticket.graphics,0x100)!=ticket.resource ||
            at<Word>(at<Word>(context,0x8c0),8)!=ticket.list) return CloseCheck::identity;
        if (at<unsigned char>(at<Word>(context,8),0x43)!=1) return CloseCheck::device;
        const auto table=at<Word>(context,0x7f0);
        const auto entries=at<Word>(table,8);
        const auto count=at<unsigned>(table,0x10);
        bank=at<unsigned>(table,0x28);
        if(!entries || !count || count>65535 || bank>=texture_state_banks ||
           !read(ticket.graphics+0x80+2*bank,&index,sizeof(index)) || index>=count) return CloseCheck::table;
        const auto entry=entries+0x60ull*index;
        if(at<Word>(entry,0)!=ticket.owner || at<unsigned char>(entry,0xd)!=1) return CloseCheck::entry;
        if(!read(entry+8,&source_kind,1) || !read(entry+0x58,&local_count,4)
            || !read(ticket.graphics+0x78,&global_count,4)
            || !read(entry+0x38,local.data(),sizeof(local))
            || !read(ticket.graphics+0x58,published.data(),sizeof(published))) return CloseCheck::unreadable;
        if (source_kind || local_count || global_count) return CloseCheck::subresources;
        // Sync, access, layout and flags must agree. The native tracker also
        // carries a context dependency pointer. If that differs, require the
        // actual SDK terminal layout on this same command list.
        if (!std::equal(local.begin(), local.begin() + 4, published.begin())) return CloseCheck::changed_words;
        // Exact-image conversion 42e4f50 maps native 0/1 to COMMON and 2 to GENERIC_READ.
        // These whole-resource terminal records are used only for the close's
        // no-access release or a read-only owner. Other forms need the SDK barrier.
        if(local[0]==0x80000000u || (local[1]!=0x80000000u && local[1]!=0x80u) ||
           local[2]>2 || (local[3]&0x10000u)) return CloseCheck::unsupported;
        return local == published ? CloseCheck::current : CloseCheck::sdk_confirmation_required;
    };
    const auto result = inspect();
    const std::array<Word, 21> values{ticket.resource, ticket.owner, ticket.list,
        static_cast<unsigned>(result), bank, index, source_kind, local_count, global_count,
        local[0], local[1], local[2], local[3], local[4], local[5], published[0], published[1],
        published[2], published[3], published[4], published[5]};
    // Retain semantic changes and periodic raw copies. Recycling a list,
    // entry index or dependency pointer alone should not fill the log.
    constexpr unsigned volatile_close = (1u << 2) | (1u << 5) | (3u << 13) | (3u << 19);
    report(10, values, volatile_close);
    if (result == CloseCheck::current || result == CloseCheck::sdk_confirmation_required)
        record_nas_terminal_layout(ticket.list,
            {ticket.owner, ticket.graphics, ticket.resource, published, {local[4], local[5]},
             result == CloseCheck::sdk_confirmation_required});
}
bool exact(Word address, std::initializer_list<unsigned char> expected) noexcept
{
    std::array<unsigned char,32> bytes{};
    return expected.size()<=bytes.size() && read(address,bytes.data(),expected.size())
        && std::equal(expected.begin(),expected.end(),bytes.begin());
}
}

namespace {
Word write_entry(Word context,Word owner,Word resource,Word list) noexcept {
    if(at<Word>(context,0)!=game_image+context_table || at<unsigned char>(at<Word>(context,8),0x43)!=1 ||
       at<unsigned char>(at<Word>(context,0x20),0x4e)!=0 || at<Word>(at<Word>(context,0x8c0),8)!=list ||
       PywelTerrainNamedOwner.load()!=owner || at<unsigned char>(owner,0x21)!=1) return 0;
    const auto graphics=at<Word>(owner,0x30);
    if(at<Word>(graphics,0)!=game_image+graphics_table || at<Word>(graphics,0x10)!=owner ||
       at<Word>(graphics,0x100)!=resource || at<unsigned char>(graphics,0xae)!=2) return 0;
    const auto table=at<Word>(context,0x7f0), entries=at<Word>(table,8);
    const auto count=at<unsigned>(table,0x10),bank=at<unsigned>(table,0x28);
    if(!entries || count>65535 || bank>=texture_state_banks) return 0;
    const auto index=at<std::uint16_t>(graphics,0x80+2*bank);
    if(index>=count) return 0;
    const auto entry=entries+0x60ull*index;
    return at<Word>(entry,0)==owner && at<unsigned char>(entry,0xd)==1 &&
        at<unsigned char>(entry,8)==0 && !at<unsigned>(entry,0x58) ? entry:0;
}
}
bool prepare_native_nas_write(Word context,Word owner,Word resource,Word list) noexcept {
    const auto entry=write_entry(context,owner,resource,list);
    if(!entry) return false;
    using Prepare=void(*)(Word,Word,unsigned,unsigned,bool,unsigned,bool);
    using Flush=void(*)(Word,unsigned);
    // Exact seven-argument stock upload ABI, including all stack arguments.
    reinterpret_cast<Prepare>(PywelTerrainPrepareOriginal)(context,owner,0x1000,UINT_MAX,false,0,false);
    reinterpret_cast<Flush>(PywelTerrainFlushOriginal)(context,0x20);
    const std::array<Word,11> raw{context,owner,resource,list,entry,at<unsigned>(entry,0x38),
        at<unsigned>(entry,0x3c),at<unsigned>(entry,0x40),at<unsigned>(entry,0x44),
        at<Word>(entry,0x48),at<Word>(context,0xc8)};
    report(38,raw);
    // The tracker must have updated the same existing whole-resource record.
    // Physical SDK COPY_DEST observation is checked separately by the caller.
    return write_entry(context,owner,resource,list)==entry && at<unsigned>(entry,0x3c)==0x400 &&
        at<unsigned>(entry,0x40)==9;
}
void finish_native_nas_write(Word context,Word owner,Word resource,Word list,unsigned count) noexcept {
    if(!count || !write_entry(context,owner,resource,list)) return;
    // Match the stock per-CopyTextureRegion command counter at 3d5d7f2.
    // This naturally owned context is still on its recording thread.
    auto* counter=reinterpret_cast<unsigned*>(context+0x570);
    *counter+=count;
}

NasTextureCheck check_nas_terminal_texture(const NasTerminalTextureState& state,
    std::array<std::uint32_t, 6>& published, unsigned& subresources) noexcept
{
    if (!state.owner || !state.graphics || !state.resource
        || PywelTerrainNamedOwner.load(std::memory_order_relaxed) != state.owner
        || at<Word>(state.owner, 0x30) != state.graphics
        || at<Word>(state.graphics, 0) != game_image + graphics_table
        || at<Word>(state.graphics, 0x10) != state.owner
        || at<Word>(state.graphics, 0x100) != state.resource) return NasTextureCheck::identity;
    if (!read(state.graphics + 0x58, published.data(), sizeof(published))
        || !read(state.graphics + 0x78, &subresources, sizeof(subresources))) return NasTextureCheck::unreadable;
    if (subresources != 0) return NasTextureCheck::subresources;
    return published == state.words ? NasTextureCheck::current : NasTextureCheck::changed_words;
}

void trace_terrain_field(const ResidentClimateTexture* target, const ActiveClientField* field,
    std::uint64_t revision, unsigned rows, unsigned cover) noexcept
{
    PywelTerrainNamedOwner.store(target ? target->owner : 0, std::memory_order_relaxed);
    const std::array<Word,12> values{field ? field->route.field : 0,field ? field->index : Word(-1),
        revision,cover,rows,target ? target->owner : 0,target ? target->graphics : 0,target ? target->resource : 0,
        screened.load(),skipped.load(),unreadable.load(),collisions.load()};
    // Called under the field mutex. Sample the health counters separately from
    // identity transitions so unchanged frames do not touch the shared history.
    static std::array<Word,8> previous{};
    static ULONGLONG last{};
    std::array<Word,8> key{};
    std::copy_n(values.begin(),key.size(),key.begin());
    const auto now=GetTickCount64();
    if (key!=previous || !last || now-last>=5000) {
        previous=key; last=now;
        report(1,values,0xf00);
    }
}

extern "C" void PywelTerrainObserve(unsigned code, Word receiver, Word argument, Word third,
    Word fourth, Word caller) noexcept
{
    const auto saved=GetLastError();
    struct Restore { DWORD value; ~Restore(){SetLastError(value);} } restore{saved};
    if(code==11) {
        if(rva(caller)==0x3d8456d && argument==0) terminal_layout(receiver);
        return;
    }
    const auto named=PywelTerrainNamedOwner.load(std::memory_order_relaxed);
    const auto queue=code==4 ? receiver : 0;
    const auto context=queue ? argument : receiver;
    bool report_join = false;
    if (code==4) {
        executing={};
        auto expected=context;
        if (!context) return;
        report_join = pending(context).compare_exchange_strong(expected, 0, std::memory_order_relaxed);
        // Natural queue ownership is checked even when the bounded diagnostic
        // table did not see, or collided with, this command context.
        if (!report_join && !pending_nas_refresh()) return;
    } else if (code==2) {
        copying={};
        // Dimension-only early sightings never grant access to the texture. Bound the
        // pre-publication inspection cost and expose exhaustion in the field record.
        if (!named || argument!=named) {
            if (!take(screened,16384)) { ++skipped; return; }
        }
    } else if (code!=3 || !named || named!=argument) return;
    const bool active=code==3 && pending_nas_refresh() && rva(caller)==0x3d8444f &&
        static_cast<unsigned>(third)==0x2b0e && static_cast<unsigned>(fourth)==UINT_MAX;
    if (code==3 && !active && !sample_preparation(context,argument,static_cast<unsigned>(third),
        static_cast<unsigned>(fourth),caller)) return;
    if (at<Word>(context,0)!=game_image+context_table ||
        (queue && at<Word>(queue,0)!=game_image+queue_table)) { ++unreadable; return; }
    const auto owner=queue ? 0 : argument;
    const auto graphics=at<Word>(owner,0x30);
    Word resource{};
    if (owner) {
        if (at<Word>(graphics,0)!=game_image+graphics_table ||
            at<Word>(graphics,0x10)!=owner) return;
        if (at<unsigned>(graphics,0xd0)!=512 || at<unsigned>(graphics,0xd4)!=512) return;
        resource=at<Word>(graphics,0x100);
        if (!resource) { ++unreadable; return; }
    }
    if (code==2 && owner!=named && !take(early_reports,96)) { ++skipped; return; }
    const auto holder=at<Word>(context,0x8c0);
    const auto base_list=at<Word>(holder,0), graphics_list=at<Word>(holder,8);
    const auto lane=at<Word>(context,0x20);
    if (active && lane && base_list && graphics_list && at<unsigned char>(lane,0x4e)==0) {
        closing={context,owner,graphics,resource,graphics_list,0};
        record_native_nas_write(context,owner,resource,graphics_list);
    }
    if (code==2) copying={context,owner,graphics,resource,graphics_list,0};
    if (code==4) executing={context,0,0,0,base_list,at<Word>(queue,0x3e8),report_join};
    else remember(context);
    const std::array<Word,16> values{owner ? owner : context,graphics,resource,context,holder,
        base_list,graphics_list,lane,at<unsigned char>(lane,0x4e),queue,executing.queue,
        rva(caller),third,fourth,named,code==2 ? at<Word>(at<Word>(third,0x30),0xd8) : 0};
    // Queue-entry volatile argument registers are unspecified. Do not record them.
    auto row=values;
    if (code==4) row[12]=row[13]=0;
    if (code==3) { row[12]=static_cast<unsigned>(third); row[13]=static_cast<unsigned>(fourth); }
    if (code==2) row[13]=static_cast<unsigned>(fourth);
    if (code!=4) row[10]=0;
    if(code==2 || (code==3 && take(early_reports,112))) report(code,row);
}

void trace_native_terrain_copy(Word list,Word destination, Word source, Word caller) noexcept
{
    if (rva(caller)!=0x3d5d7f2 || !copying.resource || copying.resource!=destination || copying.list!=list) return;
    const std::array<Word,6> values{copying.owner,copying.graphics,destination,copying.context,list,source};
    report(5,values);
}

bool matches_nas_submission(Word queue,Word list,Word caller) noexcept
{
    return rva(caller)==0x3d5efc7 && queue && queue==executing.queue && list && list==executing.list;
}
void trace_native_terrain_execute(Word queue, unsigned count, const void* const* lists, Word caller) noexcept
{
    if (rva(caller)!=0x3d5efc7 || !executing.list || !lists || !queue || count>256 || !count) return;
    for (unsigned i=0;i<count;++i) {
        if (reinterpret_cast<Word>(lists[i])!=executing.list) continue;
        const std::array<Word,6> values{executing.context,executing.list,executing.queue,queue,i,count};
        if(executing.report_join && take(early_reports,128)) report(6,values);
        break;
    }
    executing={};
}

#ifdef PYWEL_TERRAIN_ROUTE_REPLAY
void set_replay_image(std::uintptr_t image) noexcept { game_image=image; }
#endif
bool install_terrain_observers(std::uintptr_t image) noexcept
{
    // The parent has already selected the Steam 27031466 image and startup route.
    if (!image || game_image || !exact(image+0x3d84438,{0x41,0xb8,0x0e,0x2b,0,0,0x48,0x8b,0xd5})
        || !exact(image+0x3d84449,{0xff,0x90,0xb0,5,0,0}) || !exact(image+0x3d5d743,{0x49,0x8b,0x82,0xd8,0,0,0})
        || !exact(image+0x3d5d7e8,{0x48,0x8d,0x55,0xcf,0xc5,0xf8,0x77,0x41,0xff,0xd2})
        || !exact(image+0x3d81682,{0x80,0x7a,0x21,1})
        || !exact(image+0x3d5efb3,{0x48,0x8b,0x08,0x4c,0x8b,0x49,0x50,0x4c,0x8b,0x45,0xa8,0x8b,0x55,0xb0,0x48,0x8b,0xc8,0x41,0xff,0xd1})) {
        report(0,std::array<Word,1>{0});
        return false;
    }
    if(!exact(image+0x3d84567,{0xff,0x90,0xc8,1,0,0}) ||
       !exact(image+0x3d84519,{0xc5,0xf8,0x10,0x43,0x38,0xc5,0xf8,0x11,0x46,0x58}) ||
       !exact(image+0x3da6d5c,{0x48,0x8d,0xb9,0x80,0,0,0,0x48,0x8b,0xc7,0x48,0x8d,0x4f,0x18}) ||
       !exact(image+0x3d78415,{0x42,0x0f,0xb7,0x84,0x2e,0x80,0,0,0}) ||
       !exact(image+0x3d579c0,{0x89,0x44,0x33,0x14,0x49,0x8b,0x4a,0x30}) ||
       !exact(image+0x42e5040,{0x75,0x4f,0x2e,4,0x75,0x4f,0x2e,4,0x78,0x4f,0x2e,4})) return false;
    if(!exact(image+0x3d5d632,{0xc6,0x44,0x24,0x30,0,0x44,0x89,0x64,0x24,0x28,0xc6,0x44,0x24,0x20,0}) ||
       !exact(image+0x3d5d7f2,{0xff,0x83,0x70,5,0,0}) ||
       !exact(image+0x3d81ad3,{0xe8,0x38,0x66,0xff,0xff}) ||
       !exact(image+0x3d78534,{0xe8,0x27,0x0d,0,0}) ||
       !exact(image+0x3d78543,{0x48,0x89,0x73,0x10})) return false;
    game_image=image;
    PywelTerrainCloseFlushReturn=image+0x3d8456d;
    PywelTerrainFlushOriginal=reinterpret_cast<void*>(image+0x3d7e410);
    PywelTerrainUploadOriginal=reinterpret_cast<void*>(image+0x3d5d500);
    PywelTerrainPrepareOriginal=reinterpret_cast<void*>(image+0x3d81670);
    PywelTerrainQueueOriginal=reinterpret_cast<void*>(image+0x3d5ed40);
    const std::array entries{
        WindowsImageDispatchEntry{image+context_table+0x1c8,PywelTerrainFlushOriginal,reinterpret_cast<void*>(PywelTerrainFlush)},
        WindowsImageDispatchEntry{image+context_table+0x6d0,PywelTerrainUploadOriginal,reinterpret_cast<void*>(PywelTerrainUpload)},
        WindowsImageDispatchEntry{image+context_table+0x5b0,PywelTerrainPrepareOriginal,reinterpret_cast<void*>(PywelTerrainPrepare)},
        WindowsImageDispatchEntry{image+queue_table+8,PywelTerrainQueueOriginal,reinterpret_cast<void*>(PywelTerrainQueue)}};
    static WindowsImageDispatchSlots slots{image,entries};
    const bool installed=slots.install();
    report(0,std::array<Word,1>{installed});
    return installed;
}
}

