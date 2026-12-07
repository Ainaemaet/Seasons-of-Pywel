#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>

// Separable exact-image native PAMIRef ownership. The host injects only pinned,
// qualified entry points and supplies the current engine-owned phase. This
// module installs no hooks and performs no Scene/physics reconstruction/binding.
// Project-authored owner from f451767, retained unchanged in Build 199.
namespace pywel::water_pami {

// One native manager generation and owner thread. The live adapter must
// recheck current ownership for each action through Api::admit.
struct Phase {
    std::uintptr_t manager = 0;
    std::uint64_t generation = 0;
    std::uint32_t thread = 0;
    bool qualified = false;

    bool Same(const Phase& other) const noexcept
    {
        return qualified && other.qualified && manager && generation && thread
            && manager == other.manager && generation == other.generation && thread == other.thread;
    }
};
enum class Role : uint8_t { WaterSurface, IceOpening };
enum class Action : uint8_t { Construct, Path, Assign, Load, Inspect, Release };
struct Family {
    const char* parent=nullptr;
    const char* child=nullptr;
    int mode=-1;
    Role role=Role::WaterSurface;
};
struct Api {
    using EmptyCtor=void* (*)(void*);
    using PathCtor=void* (*)(void*,const char*,uint8_t);
    using PathDtor=void (*)(void*);
    using Assign=void (*)(void*,const void*);
    using Load=void (*)(void*,void*,uint8_t);
    using Destroy=uintptr_t (*)(void*,uint32_t);
    using Read=bool (*)(void*,uintptr_t,size_t);
    using Admit=bool (*)(Action,const Phase&);
    using Published=bool (*)(const Family&);
    EmptyCtor emptyCtor=nullptr;
    PathCtor pathCtor=nullptr;
    PathDtor pathDtor=nullptr;
    Assign assign=nullptr;
    Load load=nullptr;
    Destroy destroy=nullptr;
    Read read=nullptr;
    // Pure, nonreentrant host check of actual thread/world/epoch/phase, not
    // merely a stored token. These two policy callbacks make no native calls.
    Admit admit=nullptr;
    // Exact immutable registry role AND all companions published by ArchiveInit.
    Published published=nullptr;
    uintptr_t referenceVt=0,parentVt=0,childVt=0,meshVt=0;
    bool Complete()const{
        return emptyCtor&&pathCtor&&pathDtor&&assign&&load&&destroy&&read&&
            admit&&published&&referenceVt&&parentVt&&childVt&&meshVt;
    }
};
enum class Gate : uint8_t {
    Empty, Phase, Family, Incomplete, Reference, Path, NotRequested,
    Parent, ParentState, Child, ChildState, FreshWitness, Mesh, Guard,
    Attachment, Ready
};
struct Evidence {
    Gate gate=Gate::Empty;
    uintptr_t parent=0,child=0;
    uint8_t parentState=0,childStates[3]={};
};
struct FreshWitness {
    Phase phase;
    uintptr_t scene=0,mesh=0,owner=0;
    uint64_t graph=0;
    bool callerOwned=false,unregistered=false;
    // A host-owned fresh graph/owner/epoch witness. It must refuse stale or
    // already initialized/registered graphs. It is not a native call and does
    // not substitute for the direct typed Mesh/guard/empty-lane checks below.
    bool (*current)(const FreshWitness&,const Phase&)=nullptr;
};
class Owner {
    alignas(16) uint8_t reference_[0x48]={};
    uintptr_t pathTemporary_=0;
    Api api_;
    Phase phase_;
    std::string parent_,child_;
    int mode_=-1;
    Role role_=Role::WaterSurface;
    bool constructed_=false,pathLive_=false,prepared_=false,requested_=false;
    static bool Pointer(uintptr_t value){return value>=0x10000&&value<=0x00007FFFFFFEFFFFull;}
    static bool Text(const char* source,std::string& result){
        if(!source)return false;
        // Native PathCtor has a260-byte temporary. Only the proved short,
        // normalized private-family names are accepted; never unbounded strlen.
        char text[240]={};size_t n=0;
        for(;n<sizeof(text);++n){
            const unsigned char c=static_cast<unsigned char>(source[n]);
            if(!c)break;
            if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'||c=='/'))return false;
            text[n]=static_cast<char>(c);
        }
        if(!n||n==sizeof(text))return false;
        result.assign(text,n);return result.find("//")==std::string::npos&&
            result.find("/../")==std::string::npos&&result.find("/./")==std::string::npos;
    }
    static bool Identity(const Family& family,std::string& parent,std::string& child){
        if(!Text(family.parent,parent)||!Text(family.child,child)||family.mode<0||family.mode>4||
           (family.role!=Role::WaterSurface&&family.role!=Role::IceOpening)||
           (family.role==Role::IceOpening&&family.mode!=2&&family.mode!=3))return false;
        const std::string prefix="pywel/water/v1/";
        if(parent.size()!=44||parent.compare(0,prefix.size(),prefix)||
           parent.compare(31,13,"/surface.pami"))return false;
        for(size_t i=15;i<31;++i)if(!((parent[i]>='0'&&parent[i]<='9')||(parent[i]>='a'&&parent[i]<='f')))return false;
        if(child.size()<=36||child.compare(0,32,parent,0,32)||child.compare(child.size()-4,4,".pam")||
           child.find('/',32)!=std::string::npos)return false;
        return true;
    }
    Family StoredFamily()const{return {parent_.c_str(),child_.c_str(),mode_,role_};}
    bool Matches(const Family& family)const{
        std::string parent,child;
        return Identity(family,parent,child)&&parent==parent_&&child==child_&&
            family.mode==mode_&&family.role==role_&&api_.published(family);
    }
    bool In(const Phase& phase,Action action)const{
        return phase_.Same(phase)&&api_.admit&&api_.admit(action,phase);
    }
    bool Copy(void* out,uintptr_t from,size_t n)const{
        return out&&Pointer(from)&&n&&n<=4096&&from<=0x00007FFFFFFEFFFFull-(n-1)&&api_.read&&api_.read(out,from,n);
    }
    uintptr_t Address()const{return reinterpret_cast<uintptr_t>(reference_);}
    bool PathMatches()const{
        uintptr_t slot=0,chars=0;
        if(!Copy(&slot,Address()+0x28,8)||!Pointer(slot)||!Copy(&chars,slot,8)||!Pointer(chars))return false;
        // Same qualified StringData slot->chars layout as existing Mesh path
        // reader (embedded PAMIRef+28 == Mesh+160). Include the exact final NUL.
        char text[240]={};
        if(parent_.size()+1>sizeof(text))return false;
        for(size_t i=0;i<=parent_.size();++i){
            if(!Copy(text+i,chars+i,1))return false;
            if(i==parent_.size()){if(text[i])return false;}
            else if(text[i]!=parent_[i])return false;
        }
        return true;
    }
    bool Reference()const{
        uintptr_t vt=0;
        return constructed_&&Copy(&vt,Address(),8)&&vt==api_.referenceVt&&PathMatches();
    }
    void Clear(){
        std::memset(reference_,0,sizeof(reference_));pathTemporary_=0;api_={};phase_={};
        parent_.clear();child_.clear();mode_=-1;role_=Role::WaterSurface;
        constructed_=pathLive_=prepared_=requested_=false;
    }
public:
    Owner()=default;
    Owner(const Owner&)=delete;
    Owner& operator=(const Owner&)=delete;
    Owner(Owner&&)=delete;
    Owner& operator=(Owner&&)=delete;
    // Deliberately no implicit native destructor. The transaction must Release
    // in its qualified caller phase or before native world teardown. A failed
    // partial Init also retains ownership until that explicit release.
    bool Owned()const{return constructed_||pathLive_;}
    bool Prepared()const{return prepared_;}
    bool Requested()const{return requested_;}
    bool Init(const Api& api,const Phase& phase,const Family& family){
        if(Owned()||!api.Complete()||!phase.Same(phase))return false;
        std::string parent,child;
        if(!Identity(family,parent,child)||!api.published(family)||!api.admit(Action::Construct,phase))return false;
        api_=api;phase_=phase;parent_=std::move(parent);child_=std::move(child);mode_=family.mode;role_=family.role;
        // Construct an empty native reference, then assign its native path explicitly.
        const auto returned=api_.emptyCtor(reference_);constructed_=true;
        uintptr_t vt=0,loaded=0;
        if(returned!=reference_||!Copy(&vt,Address(),8)||vt!=api_.referenceVt||
           !Copy(&loaded,Address()+0x30,8)||loaded)return false;
        if(!In(phase,Action::Path))return false;
        api_.pathCtor(&pathTemporary_,parent_.c_str(),0);pathLive_=true;
        if(!In(phase,Action::Assign))return false;
        api_.assign(reference_,&pathTemporary_);
        if(!In(phase,Action::Release))return false;
        api_.pathDtor(&pathTemporary_);pathLive_=false;pathTemporary_=0;
        if(!In(phase,Action::Inspect)||!Reference()||!Copy(&loaded,Address()+0x30,8)||loaded)return false;
        prepared_=true;return true;
    }
    bool Request(const Phase& phase,const Family& family){
        if(!prepared_||requested_||!In(phase,Action::Load)||!Matches(family)||!Reference())return false;
        uintptr_t loaded=0;if(!Copy(&loaded,Address()+0x30,8)||loaded)return false;
        alignas(16) uint8_t emptyDelegate[0x20]={};
        requested_=true; // reentrant code cannot request a second load.
        api_.load(reference_,emptyDelegate,0);return true;
    }
    bool Ready(const Phase& phase,const Family& family,Evidence* output=nullptr)const{
        Evidence e;
        auto fail=[&](Gate gate){e.gate=gate;if(output)*output=e;return false;};
        if(!Owned())return fail(Gate::Empty);
        if(!In(phase,Action::Inspect))return fail(Gate::Phase);
        if(!prepared_)return fail(Gate::Incomplete);
        if(!Matches(family))return fail(Gate::Family);
        if(!Reference())return fail(Gate::Reference);
        if(!requested_)return fail(Gate::NotRequested);
        uint8_t dead=1;uintptr_t vt=0;
        if(!Copy(&e.parent,Address()+0x30,8)||e.parent<0x10028||
           !Copy(&vt,e.parent-0x28,8)||vt!=api_.parentVt||
           !Copy(&dead,e.parent+0x15,1)||dead)return fail(Gate::Parent);
        if(!Copy(&e.parentState,e.parent+0x30,1)||e.parentState<5)return fail(Gate::ParentState);
        if(!Copy(&e.child,e.parent-0x28+0x90,8)||e.child<0x10028||
           !Copy(&vt,e.child-0x28,8)||vt!=api_.childVt||
           !Copy(&dead,e.child+0x15,1)||dead)return fail(Gate::Child);
        if(!Copy(e.childStates,e.child-0x28+0x394,3)||
           e.childStates[0]!=5||e.childStates[1]!=5||e.childStates[2]!=5)return fail(Gate::ChildState);
        e.gate=Gate::Ready;if(output)*output=e;return true;
    }
    bool Eligible(const Phase& phase,const Family& family,const FreshWitness& target,Evidence* output=nullptr)const{
        Evidence e;
        auto fail=[&](Gate gate){e.gate=gate;if(output)*output=e;return false;};
        if(!Ready(phase,family,&e)){if(output)*output=e;return false;}
        if(!target.phase.Same(phase)||!target.graph||!target.callerOwned||!target.unregistered||
           !Pointer(target.scene)||!Pointer(target.owner)||!Pointer(target.mesh)||
           !target.current||!target.current(target,phase))return fail(Gate::FreshWitness);
        uintptr_t value=0;uint8_t flags=0;
        if(!Copy(&value,target.mesh,8)||value!=api_.meshVt)return fail(Gate::Mesh);
        if(!Copy(&flags,target.mesh+0x1A,1)||!(flags&2))return fail(Gate::Guard);
        const uintptr_t offsets[]={0x240,0x248,0x280};
        for(uintptr_t offset:offsets)
            if(!Copy(&value,target.mesh+offset,8)||value)return fail(Gate::Attachment);
        // Recheck both caller provenance and reference resources after copying
        // target fields. This result grants no native bind/rebuild permission.
        if(!target.current(target,phase))return fail(Gate::FreshWitness);
        if(!Ready(phase,family,&e)){if(output)*output=e;return false;}
        if (output) {
            *output = e;
        }
        return true;
    }
    const void* BorrowForBind(const Phase& phase,const Family& family,const FreshWitness& target,Evidence* e=nullptr)const{
        return Eligible(phase,family,target,e)?reference_:nullptr;
    }
    bool Release(const Phase& phase){
        if(!Owned()||!In(phase,Action::Release))return false;
        if(pathLive_){api_.pathDtor(&pathTemporary_);pathLive_=false;pathTemporary_=0;}
        // No deleting branch: plugin storage is never passed with flags1.
        if(constructed_){
            if(!In(phase,Action::Release))return false;
            api_.destroy(reference_,0);constructed_=false;
        }
        Clear();return true;
    }
};
static_assert(alignof(Owner)>=16,"Native PAMI reference storage must remain aligned.");
}
