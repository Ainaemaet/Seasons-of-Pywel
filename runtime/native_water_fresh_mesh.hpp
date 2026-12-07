#pragma once
#include "native_water_pami_reference.hpp"
#include <cstdint>
#include <initializer_list>

// Native construction flag scope for an owned, unregistered fresh Mesh only.
// The caller qualifies the current image's begin/end leaves and owns the
// full clone transaction before supplying any real native API.
// This does not provide a resident renderer lock or source-removal permission.
namespace pywel::water_fresh_mesh {
using Phase = water_pami::Phase;
struct Api {
    using Change=void (*)(void*);
    using Current=bool (*)(const Phase&);
    using Fresh=bool (*)(uintptr_t,const Phase&);
    Change begin=nullptr,end=nullptr;
    Current current=nullptr;Fresh fresh=nullptr;
    uintptr_t meshVt=0;
    bool Complete()const{return begin&&end&&current&&fresh&&meshVt;}
};
class Scope {
    Api api_{};Phase phase_{};uintptr_t mesh_=0;
    bool active_=false,entered_=false;
    template<class Read> static bool Eligible(const Api& api,const Phase& phase,uintptr_t mesh,Read read){
        if(!api.Complete()||!phase.Same(phase)||!api.current(phase)||mesh<0x10000||!api.fresh(mesh,phase))return false;
        uintptr_t vt=0;
        if(!read(&vt,mesh,sizeof(vt))||vt!=api.meshVt)return false;
        for(unsigned offset:{0x240u,0x248u,0x280u}){
            uintptr_t attachment=0;
            if(!read(&attachment,mesh+offset,sizeof(attachment))||attachment)return false;
        }
        return true;
    }
public:
    Scope()=default;Scope(const Scope&)=delete;Scope& operator=(const Scope&)=delete;
    // No implicit destructor calls into the engine. Enter/Exit belong to one
    // synchronous qualified host operation and must finish before publication.
    bool Active()const{return active_;}
    bool Entered()const{return active_&&entered_;}
    template<class Read> bool Enter(const Api& api,const Phase& phase,uintptr_t mesh,Read read){
        if(active_||!Eligible(api,phase,mesh,read))return false;
        uint8_t flags=0;if(!read(&flags,mesh+0x1A,1))return false;
        api_=api;phase_=phase;mesh_=mesh;entered_=(flags&2)==0;
        // Preserve an outer native construction scope exactly as389B30 does.
        if(entered_)api_.begin(reinterpret_cast<void*>(mesh_));
        active_=true;return true;
    }
    template<class Read> bool Exit(const Phase& phase,Read read){
        if(!active_||!phase_.Same(phase)||!Eligible(api_,phase,mesh_,read))return false;
        if(entered_)api_.end(reinterpret_cast<void*>(mesh_));
        api_={};phase_={};mesh_=0;active_=entered_=false;return true;
    }
};
}
