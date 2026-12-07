#pragma once
#include "native_water_pami_reference.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>

// An owned copy of an actual native Scene-creation request. This is deliberately
// not a synthetic StrongPtr and never edits an engine reference count. The exact
// native request copy/destroy pair is 32AD2D0 / 38E8450 in the pinned 2.04.08 executable.
// The caller must be inside the observed native request/queue phase; this class
// does not manufacture that authority or install a hook.
namespace pywel::water_scene_lease {
static_assert(sizeof(uintptr_t)==8,"Qualified native request ABI is Windows x64 only.");
using Phase = water_pami::Phase;

struct Native {
    using Copy=void* (*)(void*,const void*);
    using Destroy=void (*)(void*);
    Copy copy=nullptr;
    Destroy destroy=nullptr;
    uintptr_t requestVt=0,sceneVt=0;
};
// Construct one native-owned request with a selected, caller-retained level.
// The full request remains borrowed for this synchronous copy. Only this local
// view's weak-level cell changes; callbacks, flags and the caller's request are
// preserved. Native copy/destroy alone retain/release every referenced payload.
// Current32A6DD0 and retained2FF8EA0 both copy the weak cell at+18 themselves.
// No weak-assignment helper or hand-written reference-count mutation is needed.
// False means no output construction occurred. True requires exactly one native
// destroy by the caller, even if its post-copy identity checks refuse forwarding.
// This helper grants no phase/lifetime authority; the host must already hold it.
template<class Read> bool CopyWithOwner(const Native& native,void* output,
    uintptr_t actualRequest,uintptr_t ownerCell,Read read){
    if(!output||!native.copy||!native.destroy||!native.requestVt||!native.sceneVt||
       actualRequest<0x10000||actualRequest>0x00007FFFFFFF0000ull-0x98||
       ownerCell<0x10000||ownerCell>0x00007FFFFFFEFFFFull-8)return false;
    alignas(16) uint8_t view[0x98]={};uintptr_t requestType=0,sceneHeader=0,sceneType=0,ownerHeader=0;
    uint8_t sceneDead=1,ownerDead=1;
    if(!read(view,actualRequest,sizeof(view)))return false;
    std::memcpy(&requestType,view,8);std::memcpy(&sceneHeader,view+0x10,8);
    if(requestType!=native.requestVt||sceneHeader<0x10028||sceneHeader>0x00007FFFFFFEFFFFull-0x15||
       !read(&sceneType,sceneHeader-0x28,8)||sceneType!=native.sceneVt||
       !read(&sceneDead,sceneHeader+0x15,1)||sceneDead||
       !read(&ownerHeader,ownerCell+8,8)||ownerHeader<0x10028||ownerHeader>0x00007FFFFFFEFFFFull-0x15||
       !read(&ownerDead,ownerHeader+0x15,1)||ownerDead)return false;
    std::memcpy(view+0x18,&ownerCell,8);
    native.copy(output,view);
    return true;
}
class Lease {
    alignas(16) uint8_t request_[0x98]={};
    Phase phase_;
    Native native_;
    uintptr_t scene_=0;
    bool owned_=false;
    static uintptr_t Word(const uint8_t* p){uintptr_t v=0;std::memcpy(&v,p,sizeof(v));return v;}
    static bool Empty(const uint8_t* p,size_t n){for(size_t i=0;i<n;++i)if(p[i])return false;return true;}
public:
    Lease()=default;
    Lease(const Lease&)=delete;
    Lease& operator=(const Lease&)=delete;
    // No implicit destruction/native call on an arbitrary C++ teardown thread.
    // Owners must Release in the qualified phase before discarding the slot.
    bool Owned() const{return owned_;}
    template<class Read> bool AcquireBorrowedScene(const Phase& phase,const Native& native,
        uintptr_t sourceScene,Read read){
        // Source is the naturally caller-owned Scene in the exact360FE40 hook.
        // Initialize precisely the native default request, then let its native
        // copy constructor acquire ownership. No native object fields change.
        uintptr_t vt=0;uint8_t atomic=0,dead=1;
        if(sourceScene<0x10000 || !read(&vt,sourceScene,8) || vt!=native.sceneVt ||
           !read(&atomic,sourceScene+0x3C,1) || atomic!=1 ||
           !read(&dead,sourceScene+0x3D,1) || dead)return false;
        alignas(16) uint8_t actual[0x98]={};
        std::memcpy(actual,&native.requestVt,8);const uintptr_t header=sourceScene+0x28;
        std::memcpy(actual+0x10,&header,8);
        const auto address=reinterpret_cast<uintptr_t>(actual);
        auto ownedRead=[&](void* out,uintptr_t from,size_t n){
            if(from==address&&n==sizeof(actual)){std::memcpy(out,actual,n);return true;}
            return read(out,from,n);
        };
        return AcquireSceneOnly(phase,native,address,ownedRead);
    }
    // Isolate the actual request's Scene ownership while the native caller
    // still owns it. Auxiliary defaults are the exact all-zero construction in
    // 3B58180 at 3B5875E..3B5881A, not guessed engine ownership flags. Only this
    // plugin-owned view is cleared; source memory is never changed. The native
    // copy constructor alone retains the Scene and its destructor releases it.
    template<class Read> bool AcquireSceneOnly(const Phase& phase,const Native& native,
        uintptr_t actualRequest,Read read){
        if(owned_ || !phase.Same(phase) || !native.copy || !native.destroy ||
           !native.requestVt || !native.sceneVt || actualRequest<0x10000)return false;
        alignas(16) uint8_t view[0x98]={};
        if(!read(view,actualRequest,sizeof(view)) || Word(view)!=native.requestVt)return false;
        const uintptr_t header=Word(view+0x10);
        if(header<0x10028)return false;
        uint8_t dead=1;uintptr_t vt=0;
        if(!read(&dead,header+0x15,1) || dead ||
           !read(&vt,header-0x28,sizeof(vt)) || vt!=native.sceneVt)return false;
        std::memset(view+0x18,0,8); // native initialized empty weak-level cell
        std::memset(view+0x28,0,0x48); // native empty descriptor/callback/vector
        std::memset(view+0x70,0,0x28); // native empty completion callback
        native.copy(request_,view);
        if(Word(request_+0x10)!=header){native.destroy(request_);std::memset(request_,0,sizeof(request_));return false;}
        phase_=phase;native_=native;scene_=header-0x28;owned_=true;return true;
    }
    template<class Read> bool Acquire(const Phase& phase,const Native& native,
        uintptr_t actualRequest,Read read){
        if(owned_ || !phase.Same(phase) || !native.copy || !native.destroy ||
           !native.requestVt || !native.sceneVt || actualRequest<0x10000)return false;
        uint8_t source[0x98]={};
        if(!read(source,actualRequest,sizeof(source)) || Word(source)!=native.requestVt)return false;
        const uintptr_t header=Word(source+0x10);
        // Only actual requests with no auxiliary control, loading descriptor,
        // or completion callback are admissible. Do not retain callbacks or a
        // level-loading context merely to own its Scene, and do not clear them
        // in the caller's request. Reserved/padding bytes are not interpreted.
        if(header<0x10028 || Word(source+0x18) || !Empty(source+0x28,0x1A) ||
           !Empty(source+0x48,0x28) || !Empty(source+0x70,0x1A))return false;
        uint8_t dead=1;uintptr_t vt=0;
        if(!read(&dead,header+0x15,1) || dead ||
           !read(&vt,header-0x28,sizeof(vt)) || vt!=native.sceneVt)return false;
        // Source remains caller-owned throughout this synchronous native call.
        native.copy(request_,reinterpret_cast<const void*>(actualRequest));
        // The native copy may discard a header marked dead. Always destroy the
        // fully constructed copy, even when it acquired no Scene.
        if(Word(request_+0x10)!=header){native.destroy(request_);std::memset(request_,0,sizeof(request_));return false;}
        phase_=phase;native_=native;scene_=header-0x28;owned_=true;return true;
    }
    template<class Read> uintptr_t Scene(const Phase& phase,Read read) const{
        if(!owned_ || !phase_.Same(phase))return 0;
        uint8_t dead=1;uintptr_t vt=0;
        return read(&dead,scene_+0x3D,1) && !dead &&
            read(&vt,scene_,sizeof(vt)) && vt==native_.sceneVt ? scene_ : 0;
    }
    template<class Read> bool Transfer(const Phase& source,const Phase& destination,Read read){
        // Ownership transfer changes plugin bookkeeping only. Atomic native
        // headers permit native retain/release on another engine-owned thread;
        // this does not grant mutation authority on that destination thread.
        if(!owned_||!phase_.Same(source)||!destination.Same(destination)||
           source.manager!=destination.manager||source.generation!=destination.generation)return false;
        uint8_t atomic=0;
        if(!Scene(source,read)||!read(&atomic,scene_+0x3C,1)||atomic!=1)return false;
        phase_=destination;return true;
    }
    template<class Read> bool CloneTo(const Phase& source,Lease& destination,const Phase& target,Read read)const{
        if(!owned_||!phase_.Same(source)||!target.Same(target)||source.manager!=target.manager||
           source.generation!=target.generation||destination.Owned())return false;
        uint8_t atomic=0;if(!Scene(source,read)||!read(&atomic,scene_+0x3C,1)||atomic!=1)return false;
        const auto address=reinterpret_cast<uintptr_t>(request_);
        auto ownedRead=[&](void* out,uintptr_t from,size_t n){
            if(from==address&&n==sizeof(request_)){std::memcpy(out,request_,n);return true;}
            return read(out,from,n);
        };
        return destination.AcquireSceneOnly(target,native_,address,ownedRead);
    }
    bool Release(const Phase& phase){
        if(!owned_ || !phase_.Same(phase))return false;
        native_.destroy(request_);std::memset(request_,0,sizeof(request_));
        phase_={};native_={};scene_=0;owned_=false;return true;
    }
};
}
