#pragma once
#include "native_water_scene_lease.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>

// Exact native clone/ownership primitives only. All real API entry guards,
// engine phase/world lineage and graph eligibility belong to the host. There
// is no runtime hook wiring or implicit engine destructor in this module.
namespace pywel::water_scene_graph {
using Phase = water_scene_lease::Phase;

struct TiledTransform {
    float scale[3],rotation[4],position[3];
    int16_t tileX,tileZ;
};
static_assert(sizeof(TiledTransform)==44 && offsetof(TiledTransform,tileX)==40 && offsetof(TiledTransform,position)==28,"Native tiled transform layout");
inline bool Valid(const TiledTransform& value){
    for(auto f:value.scale)if(!std::isfinite(f) || f<=0 || f>10000)return false;
    double norm=0;for(auto f:value.rotation){if(!std::isfinite(f))return false;norm+=double(f)*f;}
    if(norm<0.5 || norm>1.5)return false;
    for(auto f:value.position)if(!std::isfinite(f) || std::fabs(f)>1000000)return false;
    return true;
}
inline bool ToCreateTransform(const TiledTransform& in,float out[10]){
    if(!out || !Valid(in))return false;
    float candidate[10];std::memcpy(candidate,&in,sizeof(candidate));
    const double x=double(in.position[0])+1000.0*in.tileX;
    const double z=double(in.position[2])+1000.0*in.tileZ;
    if(!std::isfinite(x)||!std::isfinite(z)||std::fabs(x)>=32767000.0||std::fabs(z)>=32767000.0)return false;
    candidate[7]=static_cast<float>(x);candidate[9]=static_cast<float>(z);
    // Native40 accepts global float coordinates. Do not silently move an
    // authored tiled surface beyond the .005 native-world-unit tolerance at distant coordinates.
    if(std::fabs(double(candidate[7])-x)>.005||std::fabs(double(candidate[9])-z)>.005)return false;
    std::memcpy(out,candidate,sizeof(candidate));return true;
}

using Current=bool (*)(const Phase&);
inline uintptr_t Word(const void* p){uintptr_t v=0;std::memcpy(&v,p,8);return v;}
struct OwnerApi {
    water_scene_lease::Native native{};Current current=nullptr;
    uintptr_t ownerVt=0;
    bool Complete()const{return native.copy&&native.destroy&&native.requestVt&&native.sceneVt&&current&&ownerVt;}
};
class Owner {
    alignas(16) uint8_t request_[0x98]={};
    OwnerApi api_{};Phase phase_{};uintptr_t cell_=0,header_=0;
    bool owned_=false,quarantined_=false;
    template<class Read> static uintptr_t Resolve(const OwnerApi& api,uintptr_t cell,uintptr_t header,Read read){
        uintptr_t h=0,vt=0;uint8_t atomic=0,dead=1;
        if(cell<0x10000||!read(&atomic,cell+4,1)||atomic!=1||
           !read(&h,cell+8,8)||h!=header||h<0x10028||
           !read(&dead,h+0x15,1)||dead||!read(&vt,h-0x28,8)||vt!=api.ownerVt)return 0;
        return h-0x28;
    }
public:
    // Read-only copy of the retained weak reference. The host must keep the
    // native request alive until all users of the copy have left.
    struct Observation {
        uintptr_t cell=0, header=0, type=0;
        template<class Read> uintptr_t Collection(Read read) const {
            OwnerApi ownerApi{};
            ownerApi.ownerVt=type;
            return Resolve(ownerApi,cell,header,read);
        }
    };

    template<class Read> Observation Observe(const Phase& phase,Read read) const {
        return Collection(phase,read) ? Observation{cell_,header_,api_.ownerVt} : Observation{};
    }

    Owner()=default;Owner(const Owner&)=delete;Owner& operator=(const Owner&)=delete;
    bool Owned()const{return owned_;}
    bool Quarantined()const{return quarantined_;}
    template<class Read> bool Acquire(const OwnerApi& api,const Phase& phase,
        const water_scene_lease::Lease& source,Read read){
        if(owned_||quarantined_||!api.Complete()||!phase.Same(phase)||!api.current(phase))return false;
        const uintptr_t scene=source.Scene(phase,read);uintptr_t cell=0,header=0,vt=0;
        if(!scene||!read(&vt,scene,8)||vt!=api.native.sceneVt||
           !read(&cell,scene+0x78,8)||!cell||!read(&header,cell+8,8)||
           !Resolve(api,cell,header,read))return false;
        if(!api.current(phase)||!source.Scene(phase,read))return false;
        // Native default request with no Scene or callback/context ownership.
        // The caller-owned original Scene keeps this source weak slot live
        // through native copy; only2FF8EA0 retains the cell's native counter.
        alignas(16) uint8_t view[0x98]={};
        std::memcpy(view,&api.native.requestVt,8);std::memcpy(view+0x18,&cell,8);
        api_=api;phase_=phase;cell_=cell;header_=header;
        api_.native.copy(request_,view);owned_=true;
        uintptr_t after=0;
        const bool valid=api_.current(phase_)&&Word(request_)==api_.native.requestVt&&
            !Word(request_+0x10)&&Word(request_+0x18)==cell_&&
            read(&after,scene+0x78,8)&&after==cell_&&Resolve(api_,cell_,header_,read);
        if(valid)return true;
        // Never release via replacement globals after a world/epoch change.
        if(api_.current(phase_))Release(phase_);else quarantined_=true;
        return false;
    }
    template<class Read> uintptr_t Collection(const Phase& phase,Read read)const{
        if(!owned_||quarantined_||!phase_.Same(phase)||!api_.current(phase))return 0;
        return Resolve(api_,cell_,header_,read);
    }
    template<class Read> uintptr_t WeakSlot(const Phase& phase,Read read)const{
        return Collection(phase,read)?reinterpret_cast<uintptr_t>(request_+0x18):0;
    }
    bool Release(const Phase& phase){
        if(!owned_||quarantined_||!phase_.Same(phase)||!api_.current(phase))return false;
        api_.native.destroy(request_);std::memset(request_,0,sizeof(request_));
        api_={};phase_={};cell_=header_=0;owned_=false;return true;
    }
};
struct Api {
    using Type=void* (*)(void*);
    using Clone=uintptr_t (*)(void*,const void*,uint8_t);
    using Create=uintptr_t (*)(void*,void*,const void*,const void*,void*,uint8_t,
        const float*,uint8_t,uint8_t,uint8_t);
    using CreateInternal=uintptr_t (*)(void*,void*,const void*,const void*,void*,uint8_t,
        const void*,const float*,uint8_t,uint8_t,uint8_t);
    using Uuid=void* (*)(void*);
    using Check=bool (*)(uintptr_t,const Phase&);
    using RouteBegin=bool (*)(uintptr_t,uintptr_t,const Phase&);
    using RouteEnd=void (*)(uintptr_t,const Phase&);
    Type type=nullptr;Clone clone=nullptr;Create create=nullptr;
    CreateInternal createInternal=nullptr;Uuid uuid=nullptr;
    Current current=nullptr;Check source=nullptr,fresh=nullptr,root=nullptr;
    RouteBegin routeBegin=nullptr;RouteEnd routeEnd=nullptr;
    water_scene_lease::Native native{};uintptr_t descriptorVt=0;
    bool Internal()const{return !create&&createInternal&&uuid;}
    bool CanSubmit()const{return ((create&&!createInternal&&!uuid)||Internal())&&root&&routeBegin&&routeEnd;}
    bool CanClone()const{
        const bool detached=!create&&!createInternal&&!uuid&&!root&&!routeBegin&&!routeEnd;
        return type&&clone&&current&&source&&fresh&&(detached||CanSubmit())&&
            native.copy&&native.destroy&&native.requestVt&&native.sceneVt&&descriptorVt;
    }
};
class Graph {
    water_scene_lease::Lease lease_;Api api_{};Phase phase_{};
    uintptr_t refused_=0;bool quarantined_=false,attempted_=false;
public:
    Graph()=default;Graph(const Graph&)=delete;Graph& operator=(const Graph&)=delete;
    bool Owned()const{return lease_.Owned();}
    bool Quarantined()const{return quarantined_;}
    uintptr_t RefusedRawOutput()const{return refused_;}
    bool Attempted()const{return attempted_;}
    template<class Read> bool Clone(const Api& api,const Phase& phase,
        const water_scene_lease::Lease& source,Read read){
        if(Owned()||quarantined_||refused_||!api.CanClone()||!phase.Same(phase)||!api.current(phase))return false;
        const uintptr_t src=source.Scene(phase,read);uintptr_t vt=0,slot=0;
        if(!src||!read(&vt,src,8)||vt!=api.native.sceneVt||!api.source(src,phase))return false;
        const uintptr_t descriptor=reinterpret_cast<uintptr_t>(api.type(reinterpret_cast<void*>(src)));
        if(!descriptor||!read(&vt,descriptor,8)||vt!=api.descriptorVt||
           !read(&slot,vt+0x10,8)||slot!=reinterpret_cast<uintptr_t>(api.clone)||
           !api.current(phase)||!source.Scene(phase,read)||!api.source(src,phase))return false;
        api_=api;phase_=phase;
        const uintptr_t output=api_.clone(reinterpret_cast<void*>(descriptor),reinterpret_cast<const void*>(src),1);
        if(!output)return false;
        if(!api_.current(phase_)){refused_=output;quarantined_=true;return false;}
        // Explicit qualified fresh-factory provenance. Reuse the exact native
        // default request retain, as3B57AE0 does for this strong-count0 output.
        if(!lease_.AcquireBorrowedScene(phase_,api_.native,output,read)){
            refused_=output;quarantined_=true;return false;
        }
        const bool valid=output!=src&&api_.current(phase_)&&api_.fresh(output,phase_);
        if(valid)return true;
        if(api_.current(phase_))Release(phase_);else quarantined_=true;
        return false;
    }
    template<class Read> bool Clone(const Api& api,const Phase& phase,const Graph& source,Read read){
        // The host source gate must explicitly admit this owned quiescent
        // keeper provenance; a requested UI mode is not that authority.
        return Clone(api,phase,source.lease_,read);
    }
    template<class Read> uintptr_t Scene(const Phase& phase,Read read)const{
        return !quarantined_&&Owned()&&phase_.Same(phase)&&api_.current(phase)?lease_.Scene(phase,read):0;
    }
    template<class Read> const water_scene_lease::Lease* RetainedLease(const Phase& phase,Read read)const{
        return Scene(phase,read)?&lease_:nullptr;
    }
    template<class Read> bool Fresh(const Phase& phase,Read read)const{
        const uintptr_t scene=Scene(phase,read);return scene&&!attempted_&&api_.fresh(scene,phase);
    }
    template<class Read> bool Submit(uintptr_t root,const Owner& owner,
        const TiledTransform& transform,const Phase& phase,Read read){
        if(!api_.CanSubmit())return false;
        const uintptr_t scene=Scene(phase,read);float global[10];
        const uintptr_t weak=owner.WeakSlot(phase,read);
        if(!scene||attempted_||!weak||!Fresh(phase,read)||!api_.root(root,phase)||
           !ToCreateTransform(transform,global))return false;
        uintptr_t manager=0;
        // QueueHook observes the INTERNAL manager. It cannot be passed as
        // public root: public3B45020 dereferences root+F38. Internal3B57AE0
        // instead needs its explicit native UUID lane (generated26AD4C0).
        if(api_.Internal()){if(root!=phase.manager)return false;}
        else if(!read(&manager,root+0xF38,8)||manager!=phase.manager)return false;
        if(!api_.routeBegin(scene,weak,phase))return false;
        if(!api_.current(phase)||!Fresh(phase,read)||!api_.root(root,phase)||owner.WeakSlot(phase,read)!=weak){
            api_.routeEnd(scene,phase);return false;
        }
        // routeBegin/End are plugin-only synchronous routing scopes. Even UI
        // cancellation/epoch changes cannot strand that scope after the call.
        alignas(16) uint8_t callback[0x20]={},descriptor[0x60]={},uuid[0x10]={};
        if(api_.Internal()&&(api_.uuid(uuid)!=uuid||!api_.current(phase)||
            !Fresh(phase,read)||!api_.root(root,phase)||owner.WeakSlot(phase,read)!=weak)){
            api_.routeEnd(scene,phase);return false;
        }
        attempted_=true;
        const uintptr_t result=api_.Internal()?
            api_.createInternal(reinterpret_cast<void*>(root),nullptr,callback,descriptor,
                reinterpret_cast<void*>(scene),0,uuid,global,0,1,0):
            api_.create(reinterpret_cast<void*>(root),nullptr,callback,descriptor,
                reinterpret_cast<void*>(scene),0,global,0,1,0);
        api_.routeEnd(scene,phase);
        // This only records the native call's returned Scene identity. It
        // NEVER declares Add success, physics readiness or old-token retirement.
        return result==scene;
    }
    bool Release(const Phase& phase){
        if(quarantined_||!Owned()||!phase_.Same(phase)||!api_.current(phase))return false;
        if(!lease_.Release(phase))return false;
        api_={};phase_={};attempted_=false;return true;
    }
};
}
