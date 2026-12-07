#pragma once
#include "native_water_pami_reference.hpp"
#include <array>
#include <string>
#include <string_view>

namespace pywel::regional_water {
struct Surface {
    std::string_view path,geometry;
    unsigned body{},mode{};
};
// Separate owned-reference adapter for immutable catalog-backed visual variants.
// This does not reuse or relax the fresh-graph BorrowForBind permission. The
// resident transaction supplies its own retained Scene and native update witness.
class Reference {
    alignas(16) std::array<std::uint8_t,0x48> storage_{};
    water_pami::Api api_{};
    water_pami::Phase phase_{};
    std::string path_,geometry_;
    std::uintptr_t temporary_=0;
    bool constructed_=false,path_live_=false,prepared_=false,requested_=false;
    bool in(water_pami::Action action,const water_pami::Phase& phase) const {
        return phase_.Same(phase)&&api_.admit&&api_.admit(action,phase);
    }
    template<class T> bool at(std::uintptr_t address,T& out) const {
        return address>=0x10000 && address<=0x00007fffffff0000ull-sizeof(T) && api_.read(&out,address,sizeof(T));
    }
    bool named() const {
        std::uintptr_t type=0,holder=0,chars=0;
        const auto address=reinterpret_cast<std::uintptr_t>(storage_.data());
        if(!constructed_||!at(address,type)||type!=api_.referenceVt||!at(address+0x28,holder)||!at(holder,chars))return false;
        std::array<char,240> name{};
        return path_.size()<name.size() && chars>=0x10000 && chars<=0x00007fffffff0000ull-name.size()
            && api_.read(name.data(),chars,path_.size()+1) && name[path_.size()]==0
            && std::string_view(name.data(),path_.size())==path_;
    }
public:
    Reference()=default;Reference(const Reference&)=delete;Reference& operator=(const Reference&)=delete;
    bool owned() const noexcept {return constructed_||path_live_;}
    bool requested() const noexcept {return requested_;}
    bool init(const water_pami::Api& api,const water_pami::Phase& phase,Surface surface,bool published) {
        // Exact catalog identity is supplied by the host, not a caller path or
        // a syntactic prefix alone. Native path length and normalization stay bounded.
        if(owned()||!published||!surface.body||surface.mode>3||surface.path.size()>=240||surface.geometry.size()>=240
           ||!surface.path.starts_with("pywel/water-visual/v2/")||!surface.path.ends_with("/surface.pami")
           ||!surface.geometry.starts_with(surface.path.substr(0,surface.path.rfind('/')+1))||!surface.geometry.ends_with(".pam")
           ||!api.Complete()||!api.admit(water_pami::Action::Construct,phase))return false;
        api_=api;phase_=phase;path_=surface.path;geometry_=surface.geometry;
        const auto returned=api_.emptyCtor(storage_.data());constructed_=true;
        std::uintptr_t type=0,loaded=0;const auto address=reinterpret_cast<std::uintptr_t>(storage_.data());
        if(returned!=storage_.data()||!at(address,type)||type!=api_.referenceVt||!at(address+0x30,loaded)||loaded)return false;
        if(!in(water_pami::Action::Path,phase))return false;
        api_.pathCtor(&temporary_,path_.c_str(),0);path_live_=true;
        if(!in(water_pami::Action::Assign,phase))return false;
        api_.assign(storage_.data(),&temporary_);
        if(!in(water_pami::Action::Release,phase))return false;
        api_.pathDtor(&temporary_);path_live_=false;temporary_=0;
        if(!in(water_pami::Action::Inspect,phase)||!named()||!at(address+0x30,loaded)||loaded)return false;
        prepared_=true;return true;
    }
    bool request(const water_pami::Phase& phase) {
        if(!prepared_||requested_||!in(water_pami::Action::Load,phase)||!named())return false;
        alignas(16) std::array<std::uint8_t,0x20> delegate{};
        requested_=true;api_.load(storage_.data(),delegate.data(),0);return true;
    }
    bool ready(const water_pami::Phase& phase,water_pami::Evidence& e) const {
        e={};
        if(!requested_||!in(water_pami::Action::Inspect,phase)||!named()){e.gate=water_pami::Gate::Reference;return false;}
        std::uintptr_t type=0;std::uint8_t dead=1;
        if(!at(reinterpret_cast<std::uintptr_t>(storage_.data())+0x30,e.parent)||e.parent<0x10028
           ||!at(e.parent-0x28,type)||type!=api_.parentVt||!at(e.parent+0x15,dead)||dead){e.gate=water_pami::Gate::Parent;return false;}
        if(!at(e.parent+0x30,e.parentState)||e.parentState<5){e.gate=water_pami::Gate::ParentState;return false;}
        if(!at(e.parent-0x28+0x90,e.child)||e.child<0x10028||!at(e.child-0x28,type)||type!=api_.childVt
           ||!at(e.child+0x15,dead)||dead){e.gate=water_pami::Gate::Child;return false;}
        if(!api_.read(e.childStates,e.child-0x28+0x394,3)||e.childStates[0]!=5||e.childStates[1]!=5||e.childStates[2]!=5)
            {e.gate=water_pami::Gate::ChildState;return false;}
        e.gate=water_pami::Gate::Ready;return true;
    }
    const void* borrow(const water_pami::Phase& phase,water_pami::Evidence& e) const {
        return ready(phase,e)?storage_.data():nullptr;
    }
    bool release(const water_pami::Phase& phase) {
        if(!owned())return true;
        if(!in(water_pami::Action::Release,phase))return false;
        if(path_live_){api_.pathDtor(&temporary_);path_live_=false;temporary_=0;}
        if(constructed_){api_.destroy(storage_.data(),0);constructed_=false;}
        storage_={};api_={};phase_={};path_.clear();geometry_.clear();prepared_=requested_=false;return true;
    }
};
}
