#define CINTERFACE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "nas_snow_upload_windows.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>

// This executable drives the graphics recorder directly with captured rows.
// There is no loaded game or field-clock publisher in the CPU replay.
namespace pywel {
std::uint64_t nas_snow_texture_hint() noexcept { return 0; }
std::optional<NasSnowTextureRows> copy_nas_snow_texture_rows(std::uint64_t) noexcept { return {}; }
std::span<const std::uint32_t> nas_snow_stock_grid() noexcept { return {}; }
}

namespace {
using namespace pywel;
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

ID3D12DeviceVtbl device_methods{};
ID3D12ResourceVtbl texture_methods{}, upload_methods{};
ID3D12GraphicsCommandListVtbl list_methods{};
ID3D12Device device{&device_methods};
ID3D12Resource texture{&texture_methods}, upload{&upload_methods};
ID3D12GraphicsCommandList list{&list_methods};
D3D12_RESOURCE_DESC texture_desc{D3D12_RESOURCE_DIMENSION_TEXTURE2D,0,512,512,1,1,
    DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D12_TEXTURE_LAYOUT_UNKNOWN,D3D12_RESOURCE_FLAG_NONE};
std::vector<std::uint8_t> staging, pixels;
GUID key{};
unsigned references{}, allocations{}, copies{};
bool attached{}, allow_attach{};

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
            && d->Layout == D3D12_TEXTURE_LAYOUT_ROW_MAJOR && d->Width <= 512*1024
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
        ++references; *static_cast<ID3D12Resource**>(out) = &upload; return S_OK;
    };
    texture_methods.SetPrivateDataInterface = [](ID3D12Resource*, REFGUID id, const IUnknown* ref) -> HRESULT {
        check(ref == reinterpret_cast<const IUnknown*>(&upload), "attachment object");
        if (!allow_attach) return E_FAIL;
        attached = true; key = id; ++references; return S_OK;
    };
    list_methods.GetType = [](ID3D12GraphicsCommandList*) { return D3D12_COMMAND_LIST_TYPE_DIRECT; };
    list_methods.CopyTextureRegion = [](ID3D12GraphicsCommandList*, const D3D12_TEXTURE_COPY_LOCATION* dst,
        UINT x, UINT y, UINT z, const D3D12_TEXTURE_COPY_LOCATION* src, const D3D12_BOX* box) {
        const auto& f = src->PlacedFootprint;
        check(dst->pResource == &texture && dst->Type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX
            && dst->SubresourceIndex == 0 && x < 512 && y < 512 && z == 0 && src->pResource == &upload
            && src->Type == D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT && f.Offset == 0
            && f.Footprint.RowPitch % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT == 0
            && f.Footprint.RowPitch >= f.Footprint.Width*4 && f.Footprint.Height*f.Footprint.RowPitch <= staging.size()
            && f.Footprint.Depth == 1 && f.Footprint.Format == DXGI_FORMAT_R8G8B8A8_UNORM
            && box->left < box->right && box->right <= f.Footprint.Width && box->bottom <= f.Footprint.Height
            && box->bottom == box->top+1 && box->right-box->left <= 512-x
            && box->front == 0 && box->back == 1 && attached && references == 2, "copy location or lifetime");
        ++copies;
        std::memcpy(&pixels[(y*512+x)*4], &staging[box->top*f.Footprint.RowPitch+box->left*4], (box->right-box->left)*4);
    };
}

void run(const char* dds, const char* field_replay)
{
    setup();
    std::ifstream file(dds, std::ios::binary);
    file.seekg(128);
    pixels.resize(512*512*4);
    check(bool(file.read(reinterpret_cast<char*>(pixels.data()), pixels.size())), "stock DDS pixels");
    const auto stock = pixels;
    auto expected = stock;
    std::vector<std::uint32_t> words(climate_texels);
    for (UINT i = 0; i < climate_texels; ++i) {
        const auto* c = &stock[i*4];
        words[(511-i/512)*512+i%512] = (UINT{c[0]}<<24)|(UINT{c[1]}<<16)|(UINT{c[2]}<<8)|c[3];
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

    NasSnowTextureRows rows{};
    constexpr auto index = [](UINT x, UINT y) -> UINT {
        return (y-NasSnowTextureRows::top)*NasSnowTextureRows::side+x-NasSnowTextureRows::left;
    };
    constexpr auto clipped_cell = index(129,311);
    constexpr std::array<UINT,4> cells{index(117,299), index(123,304), clipped_cell, index(125,315)};
    for (const auto i : cells) {
        rows.covered.set(i);
        const auto offset = ((rows.top+i/rows.side)*512+rows.left+i%rows.side)*4;
        std::copy_n(stock.data()+offset,4,rows.rgba[i].begin());
        rows.rgba[i][0] ^= 0xff; expected[offset] ^= 0xff;
    }
    auto clipped = rows;
    const D3D12_SUBRESOURCE_FOOTPRINT full{DXGI_FORMAT_R8G8B8A8_UNORM,512,512,1,2048};
    const D3D12_BOX one{401,302,0,402,303,1};
    limit_nas_snow_to_upload(clipped,129,311,0,full,&one);
    check(clipped.covered.count() == 1 && clipped.covered[clipped_cell], "partial native upload changed neighbors");
    limit_nas_snow_to_upload(clipped,UINT_MAX,311,0,full,&one);
    check(clipped.covered.none(), "out-of-range destination");
    limit_nas_snow_to_upload(rows,0,0,0,full,nullptr);
    const auto record = [&]{ return record_nas_snow_copy(&list,&texture,rows,words); };
    check(!record() && !copies && !references, "failed attachment recorded a copy");
    allow_attach = true;
    texture_desc.MipLevels = 2;
    check(!record(), "wrong resource shape");
    texture_desc.MipLevels = 1;
    rows.rgba[cells.back()][3] ^= 1;
    check(!record() && !copies, "partial writes on invalid stock");
    rows.rgba[cells.back()][3] ^= 1;
    check(record() && pixels == expected && copies == cells.size() && references == 1, "sparse freeze");
    const auto first_upload = staging;
    for (const auto i : cells) rows.rgba[i][0] ^= 0xff;
    check(record() && pixels == stock && copies == 2*cells.size() && allocations == 2 && references == 1
        && first_upload == staging, "full thaw or in-flight upload changed");
    // Dirty every byte: accidentally crossing a gap or a clipped edge must
    // be detectable even when the intended operation restores stock red.
    auto verify_area = [&](unsigned expected_copies) {
        std::ranges::fill(pixels,std::uint8_t{0xdb});
        auto result = pixels;
        for (UINT i=0;i<rows.cells;++i) {
            if (!rows.covered[i]) continue;
            const auto offset = ((rows.top+i/rows.side)*512+rows.left+i%rows.side)*4;
            std::ranges::copy(rows.rgba[i],result.data()+offset);
        }
        const auto before = copies;
        check(record() && pixels==result && first_upload==staging && references==1 && allocations==2,
              "terrain extent, bytes or immutable upload lifetime");
        check(copies-before == expected_copies,"terrain copy count");
        return copies-before;
    };
    // Two rows of constant red, with an interior gap in the first row and
    // independent destination/source coordinates on the game upload.
    rows.covered.reset();
    for (UINT y=303;y<=304;++y) {
        for (UINT x=117;x<=133;++x) {
            const auto i=index(x,y);
            rows.covered.set(i,x!=125 || y!=303);
            std::copy_n(stock.data()+4*(512*y+x),4,rows.rgba[i].begin());
            rows.rgba[i][0]=0;
        }
    }
    const D3D12_BOX region{41,70,0,49,72,1};
    limit_nas_snow_to_upload(rows,121,303,0,full,&region);
    check(rows.covered.count()==15,"clipped two-row footprint");
    verify_area(3);
    if (field_replay) {
        std::ifstream field(field_replay,std::ios::binary);
        for (const unsigned commands : {17u,155u,17u}) {
            for (UINT i=0;i<rows.cells;++i) {
                const auto mask=field.get();
                check(mask==0 || mask==1,"field mask");
                rows.covered.set(i,mask!=0);
                check(bool(field.read(reinterpret_cast<char*>(rows.rgba[i].data()),4)),"field pixel");
            }
            check(rows.covered.count()==246,"field region");
            std::printf("246 field cells recorded in %u copies.\n",verify_area(commands));
        }
        check(field.peek()==std::char_traits<char>::eof(),"extra field frames");
    }
}
}

int main(int argc, char** argv)
{
    try {
        check(argc==2 || argc==3,"expected stock DDS path and optional field replay");
        run(argv[1],argc==3 ? argv[2] : nullptr);
        std::puts("Recorded sparse Nas snow and thaw copies. Whole DDS restored; immutable staging retained.");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
