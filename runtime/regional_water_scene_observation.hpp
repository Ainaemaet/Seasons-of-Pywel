#pragma once
#include "native_nas_water_scene.hpp"
#include <algorithm>
#include <cstring>

namespace pywel {
struct RegionalWaterSceneObservation {
    std::uintptr_t scene{},mesh{},owner_cell{};
    unsigned body{},mode_hint{};
    std::array<std::uint64_t,2> uuid{};
};
// Read-only natural initializer observation. A match never authorizes a bind,
// lease, physics operation or later use of these copied addresses.
template<class Lookup>
std::optional<RegionalWaterSceneObservation> inspect_initialized_regional_water(
    std::uintptr_t image,std::uintptr_t scene,const NativeNasWaterSceneTypes& types,
    NativeRangeReader provider,void* context,Lookup lookup,std::uintptr_t selected_mesh=0) noexcept
{
    const auto read=[&](std::uintptr_t at,void* out,std::size_t size) {
        return at>=0x10000 && size && at<=0x00007fffffff0000ull-size &&
            provider(context,at,{static_cast<std::uint8_t*>(out),size})==size;
    };
    const auto at=[&]<class T>(std::uintptr_t object,std::size_t offset,T& value) {
        return offset<=0x00007fffffff0000ull && object<=0x00007fffffff0000ull-offset && read(object+offset,&value,sizeof(value));
    };
    std::uintptr_t type=0,list=0;std::uint32_t count=0;std::uint8_t dead=1;
    RegionalWaterSceneObservation result;result.scene=scene;
    if(!provider || !at(scene,0,type) || type!=image+types.scene || !at(scene,0x3d,dead) || dead ||
       !at(scene,types.layout.components,list) || !at(scene,types.layout.component_count,count) || !count || count>256 ||
       !at(scene,types.layout.uuid,result.uuid) || !at(scene,0x78,result.owner_cell)) return {};
    std::array<std::uintptr_t,256> components{};
    if(!read(list,components.data(),count*sizeof(std::uintptr_t))) return {};
    for(unsigned slot=0;slot<count;++slot) {
        const auto mesh=components[slot];std::uintptr_t ref_type=0,back=0,holder=0,chars=0,weak=0,header=0;
        if(selected_mesh && mesh!=selected_mesh)continue;
        std::uint8_t flags=0;
        if(!at(mesh,0,type) || type!=image+types.mesh || !at(mesh,0x138,ref_type) || ref_type!=image+types.reference ||
           !at(mesh,0x148,back) || back!=mesh || !at(mesh,0x152,flags) || (flags&8) ||
           !at(mesh,0x60,weak) || !at(weak,8,header) || header!=scene+0x28 ||
           !at(mesh,0x160,holder) || !at(holder,0,chars)) continue;
        std::array<char,240> name{},confirmed{};
        if(!read(chars,name.data(),name.size())) continue;
        const auto end=std::find(name.begin(),name.end(),'\0');
        if(end==name.begin() || end==name.end()) continue;
        const auto binding=lookup(std::string_view(name.data(),static_cast<std::size_t>(end-name.begin())));
        if(!binding) continue;
        std::uintptr_t after_list=0,after_mesh=0,after_holder=0,after_chars=0,after_cell=0;
        std::uint32_t after_count=0;std::array<std::uint64_t,2> after_uuid{};
        if(!at(scene,types.layout.components,after_list) || after_list!=list ||
           !at(scene,types.layout.component_count,after_count) || after_count!=count ||
           !at(list,slot*sizeof(std::uintptr_t),after_mesh) || after_mesh!=mesh ||
           !at(mesh,0x160,after_holder) || after_holder!=holder || !at(holder,0,after_chars) || after_chars!=chars ||
           !read(chars,confirmed.data(),name.size()) || name!=confirmed ||
           !at(scene,types.layout.uuid,after_uuid) || after_uuid!=result.uuid ||
           !at(scene,0x78,after_cell) || after_cell!=result.owner_cell) return {};
        result.mesh=mesh;result.body=binding->body;result.mode_hint=binding->mode;return result;
    }
    return {};
}
}
