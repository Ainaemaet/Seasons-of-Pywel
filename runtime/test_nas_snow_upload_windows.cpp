#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "nas_snow_upload_windows.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <MinHook.h>
#include <stdexcept>
#include <vector>

namespace {
using namespace pywel;
std::vector<std::uint32_t> stock_words;
std::optional<NasSnowTextureRows> selected_rows;
ResidentClimateTexture current_texture{};
RegisteredFieldDay current_field{};
std::uint64_t current_revision = 0;
std::uint64_t terrain_revision = 0;
bool change_terrain_at_atlas_lookup = false;
}
namespace pywel {
std::uint64_t nas_snow_texture_hint() noexcept { return current_texture.resource; }
std::optional<NasSnowTextureRows> copy_nas_snow_texture_rows(std::uint64_t resource) noexcept {
    return resource == current_texture.resource ? selected_rows : std::nullopt;
}
std::span<const std::uint32_t> nas_snow_stock_grid() noexcept { return stock_words; }
bool nas_snow_texture_is_current(const NasSnowTextureStamp& stamp) noexcept {
    return stamp.matches(current_texture,current_field,current_revision) && stamp.terrain_revision == terrain_revision;
}
}

namespace {
using namespace pywel;
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

ID3D12DeviceVtbl device_methods{};
ID3D12ResourceVtbl texture_methods{}, upload_methods{};
ID3D12GraphicsCommandListVtbl list_methods{};
ID3D12Device device{&device_methods};
ID3D12Resource texture{&texture_methods}, upload{&upload_methods};
ID3D12Resource stock_upload{};
ID3D12GraphicsCommandList list{&list_methods};
D3D12_RESOURCE_DESC texture_desc{D3D12_RESOURCE_DIMENSION_TEXTURE2D,0,512,512,1,1,
    DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D12_TEXTURE_LAYOUT_UNKNOWN,D3D12_RESOURCE_FLAG_NONE};
std::vector<std::uint8_t> staging, pixels;
GUID key{};
unsigned references{}, allocations{}, copies{};
bool attached{}, allow_attach{};
constexpr UINT side = NasSnowTextureRows::side;
constexpr UINT width = 257 * side, pitch = (width * 4 + 255) & ~255u;
using Copy = decltype(ID3D12GraphicsCommandListVtbl::CopyTextureRegion);
using Barrier = decltype(ID3D12GraphicsCommandListVtbl::ResourceBarrier);
Copy copy_hook = nullptr;
Barrier barrier_hook = nullptr;
unsigned forwarded_barriers = 0, forwarded_stock_copies = 0;

} // namespace

extern "C" MH_STATUS WINAPI MH_CreateHook(LPVOID entry, LPVOID detour, LPVOID* original) {
    if (entry == reinterpret_cast<LPVOID>(list_methods.CopyTextureRegion))
        copy_hook = reinterpret_cast<Copy>(detour);
    else if (entry == reinterpret_cast<LPVOID>(list_methods.ResourceBarrier))
        barrier_hook = reinterpret_cast<Barrier>(detour);
    else return MH_ERROR_UNSUPPORTED_FUNCTION;
    *original = entry;
    return MH_OK;
}
extern "C" MH_STATUS WINAPI MH_EnableHook(LPVOID) { return MH_OK; }
extern "C" MH_STATUS WINAPI MH_RemoveHook(LPVOID) { return MH_OK; }

namespace {

void setup()
{
    texture_methods.GetDesc = [](ID3D12Resource*, D3D12_RESOURCE_DESC* out) { *out = texture_desc; return out; };
    texture_methods.GetDevice = [](ID3D12Resource*, REFIID iid, void** out) -> HRESULT {
        check(iid == IID_ID3D12Device, "device IID"); *out = &device; return S_OK;
    };
    device_methods.Release = [](ID3D12Device*) -> ULONG { return 1; };
    texture_methods.GetHeapProperties = [](ID3D12Resource*, D3D12_HEAP_PROPERTIES* h, D3D12_HEAP_FLAGS* f) -> HRESULT {
        *h = {D3D12_HEAP_TYPE_DEFAULT,D3D12_CPU_PAGE_PROPERTY_UNKNOWN,D3D12_MEMORY_POOL_UNKNOWN,1,1};
        *f = D3D12_HEAP_FLAG_NONE; return S_OK;
    };
    device_methods.CreateCommittedResource = [](ID3D12Device*, const D3D12_HEAP_PROPERTIES* h,
        D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC* d, D3D12_RESOURCE_STATES state,
        const D3D12_CLEAR_VALUE*, REFIID iid, void** out) -> HRESULT {
        check(h->Type == D3D12_HEAP_TYPE_UPLOAD && d->Dimension == D3D12_RESOURCE_DIMENSION_BUFFER
            && d->Layout == D3D12_TEXTURE_LAYOUT_ROW_MAJOR && d->Width == pitch * side
            && state == D3D12_RESOURCE_STATE_GENERIC_READ && iid == IID_ID3D12Resource, "upload descriptor");
        check(references == 0, "replaced live upload");
        staging.resize(d->Width); ++allocations; ++references; *out = &upload; return S_OK;
    };
    upload_methods.Map = [](ID3D12Resource*, UINT sub, const D3D12_RANGE* r, void** out) -> HRESULT {
        check(!sub && r->Begin == 0 && r->End == 0, "map range"); *out = staging.data(); return S_OK;
    };
    upload_methods.Unmap = [](ID3D12Resource*, UINT, const D3D12_RANGE* r) {
        check(r->Begin == 0 && r->End == staging.size(), "written range");
    };
    upload_methods.Release = [](ID3D12Resource*) -> ULONG {
        check(references != 0, "unbalanced release"); return --references;
    };
    texture_methods.GetPrivateData = [](ID3D12Resource*, REFGUID id, UINT* size, void* out) -> HRESULT {
        if (!attached) return DXGI_ERROR_NOT_FOUND;
        check(key == id && *size == sizeof(void*), "private resource lookup");
        if (change_terrain_at_atlas_lookup) ++terrain_revision;
        ++references; *static_cast<ID3D12Resource**>(out) = &upload; return S_OK;
    };
    texture_methods.SetPrivateDataInterface = [](ID3D12Resource*, REFGUID id, const IUnknown* ref) -> HRESULT {
        check(ref == reinterpret_cast<const IUnknown*>(&upload), "attachment object");
        if (!allow_attach) return E_FAIL;
        attached = true; key = id; ++references; return S_OK;
    };
    list_methods.GetType = [](ID3D12GraphicsCommandList*) { return D3D12_COMMAND_LIST_TYPE_DIRECT; };
    list_methods.ResourceBarrier = [](ID3D12GraphicsCommandList*, UINT, const D3D12_RESOURCE_BARRIER*) {
        ++forwarded_barriers;
    };
    list_methods.CopyTextureRegion = [](ID3D12GraphicsCommandList*, const D3D12_TEXTURE_COPY_LOCATION* dst,
        UINT x, UINT y, UINT z, const D3D12_TEXTURE_COPY_LOCATION* src, const D3D12_BOX* box) {
        if (src->pResource == &stock_upload) {
            ++forwarded_stock_copies;
            return;
        }
        const auto& f = src->PlacedFootprint;
        check(dst->pResource == &texture && dst->Type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX
            && dst->SubresourceIndex == 0 && x < 512 && y < 512 && z == 0 && src->pResource == &upload
            && src->Type == D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT && f.Offset == 0
            && f.Footprint.RowPitch == pitch && f.Footprint.Width == width && f.Footprint.Height == side
            && f.Footprint.Depth == 1 && f.Footprint.Format == DXGI_FORMAT_R8G8B8A8_UNORM
            && box->left < width && box->top < side && box->right <= width && box->bottom == box->top+1
            && box->right > box->left && box->right - box->left <= side
            && box->front == 0 && box->back == 1 && attached && references == 2, "copy location or lifetime");
        ++copies;
        std::memcpy(&pixels[(y*512+x)*4], &staging[box->top*f.Footprint.RowPitch+box->left*4],
                    (box->right-box->left)*4);
    };
}

void run(const char* dds, const char* season_rows)
{
    setup();
    std::ifstream file(dds, std::ios::binary);
    file.seekg(128);
    pixels.resize(512*512*4);
    check(bool(file.read(reinterpret_cast<char*>(pixels.data()), pixels.size())), "stock DDS pixels");
    const auto stock = pixels;
    auto expected = stock;
    stock_words.resize(climate_texels);
    for (UINT i = 0; i < climate_texels; ++i) {
        const auto* c = &stock[i*4];
        stock_words[(511-i/512)*512+i%512] = (UINT{c[0]}<<24)|(UINT{c[1]}<<16)|(UINT{c[2]}<<8)|c[3];
    }
    D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
    dst.pResource = &texture;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.pResource = &upload;
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    const auto named = reinterpret_cast<std::uintptr_t>(&texture);
    check(nas_snow_write_target(&dst,&src,named) == &texture, "game copy handoff");
    check(!nas_snow_write_target(&dst,&src,named+8), "unrelated texture");
    check(!nas_snow_write_target(&dst,&dst,named), "self copy");
    check(!nas_snow_write_target(&src,&dst,reinterpret_cast<std::uintptr_t>(&upload)), "placed destination");
    dst.SubresourceIndex = 1;
    check(!nas_snow_write_target(&dst,&src,named), "different subresource");

    D3D12_RESOURCE_BARRIER transition{};
    transition.Transition = {&texture, 0, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
    auto other = transition;
    other.Transition.pResource = &upload;
    std::array batch{other,transition,other};
    const auto target = [&]{ return nas_snow_shader_target(static_cast<UINT>(batch.size()),batch.data(),named); };
    check(target()==&texture, "terrain transition in batch");
    auto& step = batch[1];
    step.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    step.Transition.StateAfter |= D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    check(target()==&texture, "whole texture going to both shader stages");
    step.Transition.Subresource = 1;
    check(!target(), "other mip admitted");
    step = transition;
    step.Flags = D3D12_RESOURCE_BARRIER_FLAG_END_ONLY;
    check(!target(), "split transition admitted");
    step = transition;
    step.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
    check(!target(), "assumed writable state");
    step = transition;
    step.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    check(!target(), "non-shader use admitted");
    step = transition;
    batch[2] = transition;
    check(!target(), "multiple transitions for the named target");
    batch[2].Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
    check(!target(), "aliasing batch reordered");
    batch[2].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    check(!target(), "ordering barrier bypassed");
    batch.fill(other);
    check(!target(), "unrelated texture admitted");

    current_texture.resource = named;
    current_field = {{{},2,3,4,5},6,3,1,0};
    current_revision = 1;
    NasSnowTextureRows rows{};
    rows.stamp = {current_texture,current_field.route,current_field.registration,current_field.field_index,current_revision};
    constexpr std::array<UINT,4> cells{0, 2, 40, 80};
    for (const auto i : cells) {
        rows.covered.set(i);
        const auto offset = ((rows.top+i/side)*512+rows.left+i%side)*4;
        std::copy_n(stock.data()+offset,4,rows.rgba[i].begin());
        rows.rgba[i][0] ^= 0xff; expected[offset] ^= 0xff;
    }
    auto clipped = rows;
    const D3D12_SUBRESOURCE_FOOTPRINT full{DXGI_FORMAT_R8G8B8A8_UNORM,512,512,1,2048};
    const D3D12_BOX one{401,302,0,402,303,1};
    limit_nas_snow_to_upload(clipped,rows.left+40%side,rows.top+40/side,0,full,&one);
    check(clipped.covered.count() == 1 && clipped.covered[40], "partial native upload changed neighbors");
    limit_nas_snow_to_upload(clipped,UINT_MAX,311,0,full,&one);
    check(clipped.covered.none(), "out-of-range destination");
    limit_nas_snow_to_upload(rows,0,0,0,full,nullptr);
    const auto record = [&]{ return record_nas_snow_copy(&list,&texture,rows,stock_words); };
    check(!record() && !copies && !references, "failed attachment recorded a copy");
    allow_attach = true;
    texture_desc.MipLevels = 2;
    check(!record(), "wrong resource shape");
    texture_desc.MipLevels = 1;
    rows.rgba[80][3] ^= 1;
    check(!record() && !copies, "partial writes on invalid stock");
    rows.rgba[80][3] ^= 1;
    check(record() && pixels == expected && copies == cells.size() && references == 1, "sparse freeze");
    const auto first_upload = staging;
    for (const auto i : cells) rows.rgba[i][0] ^= 0xff;
    check(record() && pixels == stock && copies == 2*cells.size() && allocations == 2 && references == 1
        && first_upload == staging, "full thaw or in-flight upload changed");

    const auto before_stale_copy = copies;
    change_terrain_at_atlas_lookup = true;
    check(!record() && copies == before_stale_copy && terrain_revision == rows.stamp.terrain_revision + 1,
          "a superseded terrain sample recorded while opening its atlas");
    change_terrain_at_atlas_lookup = false;
    std::puts("Renderer replay refused snow rows superseded during atlas lookup.");
    observe_nas_snow_copies(&list);
    check(copy_hook && barrier_hook, "replay captured both qualified renderer callbacks");
    std::ifstream season(season_rows,std::ios::binary);
    std::vector<std::uint8_t> winter;
    const auto barrier = [&] { barrier_hook(&list,1,&transition); };
    for (std::uint64_t revision = 2; revision <= 4; ++revision) {
        NasSnowTextureRows frame;
        const auto previous = copies;
        ++current_revision;
        barrier();
        check(!current_nas_snow_copy() && copies == previous, "previous season cannot touch the resident texture");
        frame.stamp = {current_texture,current_field.route,current_field.registration,current_field.field_index,revision,
                       0,0,terrain_revision};
        for (std::size_t i = 0; i < frame.rgba.size(); ++i) {
            const auto filled = season.get();
            check((filled==0 || filled==1) && bool(season.read(reinterpret_cast<char*>(frame.rgba[i].data()),4)),
                "same-bank rows from the field replay");
            frame.covered.set(i,filled==1);
        }
        selected_rows = frame;
        ++current_field.registration;
        barrier();
        --current_field.registration;
        check(!current_nas_snow_copy() && copies == previous, "same resource reused in another field cannot admit a copy");
        ++current_texture.owner;
        barrier();
        --current_texture.owner;
        check(!current_nas_snow_copy() && copies == previous, "changed native texture owner refused");
        barrier();
        const auto receipt = current_nas_snow_copy();
        check(receipt && receipt->revision == revision && copies > previous, "current profile reaches the real render callback");
        if (revision == 2) {
            winter = pixels;
            check(winter != stock, "Winter made no terrain changes");
        } else if (revision == 3) {
            check(pixels == stock, "Summer did not restore the original terrain channels");
        } else {
            check(pixels == winter, "refreeze at the current bank did not restore Winter rows");
        }
    }
    check(season.get()==EOF && allocations==2 && references==1 && first_upload==staging
        && forwarded_barriers==12, "immutable atlas is reused and game transitions are forwarded");

    ++current_revision;
    rows.stamp.revision = current_revision;
    rows.stamp.terrain_revision = terrain_revision;
    rows.player_cell = 40;
    selected_rows = rows;
    dst.SubresourceIndex = 0;
    src.pResource = &stock_upload;
    src.PlacedFootprint.Footprint = full;
    const auto copy_cell = [&](UINT cell) {
        copy_hook(&list, &dst, rows.left+cell%side, rows.top+cell/side, 0, &src, &one);
    };
    copy_cell(2);
    const auto distant = current_nas_snow_copy();
    check(distant && distant->revision == current_revision && !current_nas_player_snow_copy(),
        "a clipped stock upload of another terrain cell cannot qualify the player cell");
    copy_cell(40);
    const auto local = current_nas_player_snow_copy();
    check(local && local->revision == current_revision && !current_nas_player_snow_copy(current_revision)
        && forwarded_stock_copies == 2, "the same revision qualifies when the player's cell receives a copy");
    ++current_texture.owner;
    check(!current_nas_player_snow_copy(), "the player-cell result follows the active texture owner");
    std::puts("Nas terrain replay distinguished a clipped distant copy from a copy of the sampled player's cell.");
}
}

int main(int argc, char** argv)
{
    try {
        check(argc == 3,"expected stock DDS and same-bank terrain replay");
        run(argv[1],argv[2]);
        std::puts("Nas renderer callback replay passed Winter, Summer and refreeze on one resident texture. Stale revision and owner were refused.");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
