#pragma once

// Adapted from the verified project-authored Build 199 waterretirement.h.
#include "native_water_cold_tokens.hpp"
#include "native_water_scene_walk.hpp"
#include "native_water_scene_lease.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <utility>
#include <vector>

// Observation only: native-source-retirement-abi.{md,json}. No engine function
// is resolved/invoked here. Source native leases/collection ownership remain the
// transaction's responsibility. No journal mutex survives a method return or
// the injected original forwarding call.
namespace pywel::water_retirement {
using Phase=water_scene_lease::Phase;
struct Context {
    Phase phase;
    // world is the EXACT normalized native destruction-callback receiver. The
    // host must consistently account for the qualified World+18 adjustment.
    uintptr_t world=0,physicsOwner=0,physicsQueue=0;
    uint64_t epoch=0;
    // Actual observer thread, independently qualified by Api.current. phase
    // remains the captured mutation origin; native removal can run on a worker.
    uint32_t observerThread=0;
    bool Same(const Context& other)const{
        return phase.Same(other.phase)&&world&&physicsOwner&&epoch&&
            world==other.world&&physicsOwner==other.physicsOwner&&
            physicsQueue==other.physicsQueue&&epoch==other.epoch;
    }
};
struct Lineage {
    Context context;
    uintptr_t sourceRoot=0,collection=0;
    uint64_t graph=0;
};
struct Api {
    using Read=bool (*)(void*,uintptr_t,size_t);
    using Current=bool (*)(const Lineage&,const Context&);
    Read read=nullptr;
    // Pure, nonreentrant, lock-free host check: observerThread must be the actual
    // current thread in its qualified natural-removal scope/current selected
    // world/physics owner/queue/epoch AND retained native collection capability.
    // phase describes the original main-thread mutation lineage, not a worker.
    // It must remain independent of original.sourceRoot+78 after termination.
    Current current=nullptr;
    uintptr_t sceneVt=0,meshVt=0,coldVt=0,summerVt=0;
    // Optional explicit admission for ArmObserved: exact naturally invoked
    // owner-removal entry BEFORE cleanup, its actual observer thread, retained
    // graph/collection and current native world lineage. This grants no mutation.
    Current observed=nullptr;
    // Optional post-terminal authority: actual thread + saved main origin and
    // current world/queue/epoch, independent of the now-expired owner weak cell.
    // Enter/Collect NEVER use it. Complete/Reset additionally require main origin.
    Current retiredCurrent=nullptr;
    // Legacy remains the default until the host admits the entire new native
    // lifecycle contract. A current image must explicitly select its layout.
    water_cold_tokens::Layout coldLayout=water_cold_tokens::Layout::LegacyTwoTokens;
    uintptr_t cleanupCallerRva=0x370AF0E;
    NativeWaterSceneLayout sceneLayout{};
    bool Complete()const{return read&&current&&sceneVt&&meshVt&&coldVt&&summerVt&&
        water_cold_tokens::Supported(coldLayout)&&cleanupCallerRva;}
};
struct Limits {
    size_t tokens=65536,arrayTokens=65536,attachments=8192;
    water_scene_walk::Limits graph;
};
enum class Failure : uint8_t {
    None,Phase,Graph,Owner,Reentry,Attachment,Read,Membership,
    Caller,TokenBudget,MissingCleanup,Terminal,Aborted,Storage
};
struct Snapshot {
    bool armed=false,inOwner=false,terminal=false,failed=false,observationsComplete=false;
    size_t attachments=0,observed=0,tokens=0,destroyed=0;
    Failure failure=Failure::None;
};
class Journal;
class Scope {
    friend class Journal;
    uintptr_t journal_=0;
    uint64_t serial_=0,epoch_=0;
    uint32_t observerThread_=0;
public:
    explicit operator bool()const{return journal_&&serial_&&epoch_&&observerThread_;}
};
// Host wrappers restore entry LastError immediately before their original,
// capture original LastError immediately after, and finally restore this error.
// Keeping full uintptr_t prevents accidental bool/truncated RAX forwarding.
struct NativeResult {uintptr_t value=0;uint32_t error=0;};
class Journal {
    struct Attachment {uintptr_t object=0,type=0;bool observed=false;};
    struct Token {uint64_t value=0;bool gone=false;};
    mutable std::mutex lock_;
    Api api_;
    Lineage lineage_;
    Limits limits_;
    water_scene_walk::Graph graph_;
    std::vector<Attachment> expected_;
    std::vector<Token> tokens_,merge_;
    std::vector<uint64_t> scratch_;
    uintptr_t sourceOwnerCell_=0;
    uint32_t observedArmThread_=0;
    uint64_t serial_=0;
    bool armed_=false,active_=false,terminal_=false,closed_=false,failed_=false;
    Failure failure_=Failure::None;
    static bool Pointer(uintptr_t p){return p>=0x10000&&p<=0x00007FFFFFFEFFFFull;}
    bool Copy(void* out,uintptr_t from,size_t n)const{
        return out&&Pointer(from)&&n&&n<=4096&&from<=0x00007FFFFFFEFFFFull-(n-1)&&api_.read(out,from,n);
    }
    bool Fail(Failure reason){failed_=true;if(failure_==Failure::None)failure_=reason;return false;}
    void ObservationException(){std::lock_guard<std::mutex> guard(lock_);if(armed_)Fail(Failure::Storage);}
    bool Current(const Context& context)const{
        return armed_&&lineage_.context.Same(context)&&api_.current(lineage_,context);
    }
    bool RetiredCurrent(const Context& context)const{
        return armed_&&lineage_.context.Same(context)&&
            (api_.retiredCurrent?api_.retiredCurrent(lineage_,context):api_.current(lineage_,context));
    }
    bool Owns(const Scope& scope)const{
        return armed_&&active_&&scope.journal_==reinterpret_cast<uintptr_t>(this)&&
            scope.serial_==serial_&&scope.epoch_==lineage_.context.epoch;
    }
    bool Origin(const Context& context)const{return context.observerThread&&context.observerThread==lineage_.context.phase.thread;}
    void Clear(){
        armed_=active_=terminal_=closed_=failed_=false;failure_=Failure::None;
        api_={};lineage_={};graph_={};sourceOwnerCell_=0;observedArmThread_=0;
        expected_.clear();tokens_.clear();merge_.clear();scratch_.clear();
    }
    bool Observer(const Scope& scope,const Context& context)const{
        return context.observerThread&&context.observerThread==scope.observerThread_;
    }
    static bool SameGraph(const water_scene_walk::Graph& a,const water_scene_walk::Graph& b){
        if(a.nodes.size()!=b.nodes.size()||a.meshes.size()!=b.meshes.size())return false;
        for(size_t i=0;i<a.nodes.size();++i){const auto& x=a.nodes[i];const auto& y=b.nodes[i];
            if(x.scene!=y.scene||x.type!=y.type||x.parent!=y.parent||x.components.size()!=y.components.size())return false;
            for(size_t j=0;j<x.components.size();++j)
                if(x.components[j].object!=y.components[j].object||x.components[j].type!=y.components[j].type)return false;
        }
        for(size_t i=0;i<a.meshes.size();++i)
            if(a.meshes[i].scene!=b.meshes[i].scene||a.meshes[i].component!=b.meshes[i].component)return false;
        return true;
    }
    bool RootOwner(bool capture){
        uintptr_t cell=0,header=0;uint8_t dead=1;
        if(!Copy(&cell,lineage_.sourceRoot+0x78,8)||!Pointer(cell)||
           !Copy(&header,cell+8,8)||header!=lineage_.collection+0x28||
           !Copy(&dead,header+0x15,1)||dead)return false;
        if(capture)sourceOwnerCell_=cell;
        return cell==sourceOwnerCell_;
    }
    bool AddExpected(uintptr_t attachment,uintptr_t type){
        if(!Pointer(attachment)||(type!=api_.coldVt&&type!=api_.summerVt))return Fail(Failure::Attachment);
        for(const auto& known:expected_)if(known.object==attachment)
            return known.type==type?true:Fail(Failure::Attachment);
        if(expected_.size()>=limits_.attachments)return Fail(Failure::Storage);
        expected_.push_back({attachment,type,false});return true;
    }
    bool CaptureAttachments(){
        for(const auto& mesh:graph_.meshes){
            uintptr_t type=0;
            if(!Copy(&type,mesh.component,8)||type!=api_.meshVt)return Fail(Failure::Membership);
            for(uintptr_t offset:{uintptr_t(0x240),uintptr_t(0x248)}){
                uintptr_t attachment=0;
                if(!Copy(&attachment,mesh.component+offset,8))return Fail(Failure::Read);
                if(!attachment)continue;
                if(!Copy(&type,attachment,8))return Fail(Failure::Read);
                if(!AddExpected(attachment,type))return false;
            }
        }return true;
    }
    bool LateMember(uintptr_t attachment,uintptr_t type){
        for(const auto& mesh:graph_.meshes){
            uintptr_t actualType=0;
            if(!Copy(&actualType,mesh.component,8)||actualType!=api_.meshVt)return Fail(Failure::Membership);
            for(uintptr_t offset:{uintptr_t(0x240),uintptr_t(0x248)}){
                uintptr_t member=0;
                if(!Copy(&member,mesh.component+offset,8))return Fail(Failure::Read);
                if(member==attachment)return AddExpected(attachment,type);
            }
        }return Fail(Failure::Membership);
    }
    bool WeakObject(uintptr_t address,uintptr_t& object){
        uintptr_t cell=0,header=0;uint8_t dead=1;object=0;
        if(!Copy(&cell,address,8))return Fail(Failure::Read);
        if(!cell)return true;
        if(!Pointer(cell)||!Copy(&header,cell+8,8))return Fail(Failure::Read);
        if(!header)return true; // native expired weak slot
        if(header<0x10028||!Pointer(header)||!Copy(&dead,header+0x15,1))return Fail(Failure::Read);
        // A recorded graph identity remains ours even if native marks it dead
        // before the unsupported cleanup. Do not turn that state into unrelated.
        object=header-0x28;return true;
    }
    bool UnsupportedOwned(uintptr_t attachment){
        uintptr_t type=0,scene=0,component=0;
        if(!Copy(&type,attachment,8))return Fail(Failure::Read);
        if(type!=api_.coldVt&&type!=api_.summerVt)return false;
        if(!WeakObject(attachment+0x20,scene)||!WeakObject(attachment+0x28,component))return false;
        for(const auto& node:graph_.nodes){
            if(scene&&node.scene==scene)return Fail(Failure::Membership);
            for(const auto& c:node.components)if(component&&c.object==component)return Fail(Failure::Membership);
        }
        return false;
    }
    bool Publish(){
        std::sort(scratch_.begin(),scratch_.end());
        scratch_.erase(std::unique(scratch_.begin(),scratch_.end()),scratch_.end());
        size_t old=0,next=0;merge_.clear();
        auto append=[&](uint64_t value,bool gone){
            if(merge_.size()>=limits_.tokens)return false;
            merge_.push_back({value,gone});return true;
        };
        while(old<tokens_.size()||next<scratch_.size()){
            if(next==scratch_.size()||(old<tokens_.size()&&tokens_[old].value<scratch_[next])){
                if (!append(tokens_[old].value, tokens_[old].gone)) return Fail(Failure::TokenBudget);
                ++old;
            }else if(old==tokens_.size()||scratch_[next]<tokens_[old].value){
                if(!append(scratch_[next++],false))return Fail(Failure::TokenBudget);
            }else{
                // A token observed again after an earlier callback may be
                // reused. Require destruction after this latest publication.
                if (!append(scratch_[next++], false)) return Fail(Failure::TokenBudget);
                ++old;
            }
        }
        tokens_.swap(merge_);return true;
    }
    bool Observed()const{for(const auto& a:expected_)if(!a.observed)return false;return true;}
    bool Gone()const{for(const auto& t:tokens_)if(!t.gone)return false;return true;}
    bool ArmImpl(const Api& api,const Lineage& lineage,const water_scene_walk::Graph& graph,Limits limits,bool observed){
        std::lock_guard<std::mutex> guard(lock_);
        if(armed_||!api.Complete()||!lineage.context.Same(lineage.context)||
           !lineage.context.observerThread||
           (!observed&&lineage.context.observerThread!=lineage.context.phase.thread)||
           (observed&&(!api.observed||!api.retiredCurrent))||
           !Pointer(lineage.sourceRoot)||!Pointer(lineage.collection)||!lineage.graph||
           !Pointer(lineage.context.world)||!Pointer(lineage.context.physicsOwner)||
           (lineage.context.physicsQueue&&!Pointer(lineage.context.physicsQueue))||
           !limits.tokens||limits.tokens>65536||!limits.arrayTokens||limits.arrayTokens>65536||
           !limits.attachments||limits.attachments>8192||!limits.graph.nodes||limits.graph.nodes>512||
           !limits.graph.components||limits.graph.components>4096||limits.graph.depth>32)return false;
        water_scene_walk::Graph actual;
        auto read=[&](void* out,uintptr_t from,size_t n){return api.read(out,from,n);};
        try{
            if(!api.current(lineage,lineage.context)||(observed&&!api.observed(lineage,lineage.context))||
               !water_scene_walk::Inspect(lineage.sourceRoot,api.sceneVt,api.meshVt,false,read,actual,limits.graph,api.sceneLayout)||!SameGraph(graph,actual))return false;
            expected_.reserve(limits.attachments);tokens_.reserve(limits.tokens);
            merge_.reserve(limits.tokens);scratch_.reserve((std::max)(size_t(2),(std::max)(limits.tokens,limits.arrayTokens)));
            graph_=std::move(actual);
        }catch(...){return false;}
        api_=api;lineage_=lineage;limits_=limits;
        bool owner=false;try{owner=RootOwner(true)&&api.current(lineage,lineage.context)&&
            (!observed||api.observed(lineage,lineage.context));}catch(...){owner=false;}
        if(!owner){api_={};lineage_={};graph_={};return false;}
        expected_.clear();tokens_.clear();merge_.clear();scratch_.clear();
        observedArmThread_=observed?lineage.context.observerThread:0;
        armed_=true;active_=terminal_=closed_=failed_=false;failure_=Failure::None;return true;
    }
public:
    Journal()=default;
    Journal(const Journal&)=delete;Journal& operator=(const Journal&)=delete;
    // No native destruction/cancellation is implicit. Root closes hook admission
    // before discarding this plugin-only journal or releasing native graph leases.
    bool Arm(const Api& api,const Lineage& lineage,const water_scene_walk::Graph& graph,Limits limits={}){
        return ArmImpl(api,lineage,graph,limits,false);
    }
    // Only the host's exact native owner-removal entry may admit this separate
    // observation path. It can bind a worker observer to the saved main origin,
    // but cannot publish, reset, release references or call an engine API there.
    // The same entry/thread must immediately Enter before forwarding native.
    bool ArmObserved(const Api& api,const Lineage& lineage,const water_scene_walk::Graph& graph,Limits limits={}){
        return ArmImpl(api,lineage,graph,limits,true);
    }
    Scope Enter(const Context& context,uintptr_t collection,uintptr_t sourceRoot){
        std::lock_guard<std::mutex> guard(lock_);Scope scope;
        if(!armed_||sourceRoot!=lineage_.sourceRoot)return scope; // unrelated removals are untracked.
        if(failed_||closed_)return scope;
        if(active_){Fail(Failure::Reentry);return scope;}
        if(collection!=lineage_.collection||!context.observerThread||!Current(context)){Fail(Failure::Phase);return scope;}
        if(observedArmThread_&&(context.observerThread!=observedArmThread_||
            !api_.observed(lineage_,context))){Fail(Failure::Phase);return scope;}
        if(!RootOwner(false)){Fail(Failure::Owner);return scope;}
        water_scene_walk::Graph actual;
        auto read=[&](void* out,uintptr_t from,size_t n){return Copy(out,from,n);};
        try{
            if(!water_scene_walk::Inspect(sourceRoot,api_.sceneVt,api_.meshVt,false,read,actual,limits_.graph,api_.sceneLayout)||!SameGraph(graph_,actual)){
                Fail(Failure::Graph);return scope;
            }
            if(!CaptureAttachments())return scope;
        }catch(...){Fail(Failure::Storage);return scope;}
        if(!++serial_){Fail(Failure::Storage);return scope;}
        active_=true;scope.journal_=reinterpret_cast<uintptr_t>(this);scope.serial_=serial_;scope.epoch_=context.epoch;
        scope.observerThread_=context.observerThread;return scope;
    }
    // Host filters nested/unrelated concrete cleanups before Collect. An initial
    // identity survives native unlink; a new identity must occupy an owned Mesh
    // lane now. Reading an owned lane unsuccessfully is unknown/failed, whereas
    // a successfully inspected unrelated identity is simply not ours.
    bool Contains(const Scope& scope,uintptr_t attachment){
        std::lock_guard<std::mutex> guard(lock_);
        if(!Owns(scope)||failed_||closed_||!Pointer(attachment))return false;
        for(const auto& a:expected_)if(a.object==attachment)return true;
        try{
            for(const auto& mesh:graph_.meshes){
                uintptr_t type=0;
                if(!Copy(&type,mesh.component,8)||type!=api_.meshVt)return Fail(Failure::Membership);
                for(uintptr_t offset:{uintptr_t(0x240),uintptr_t(0x248)}){
                    uintptr_t member=0;if(!Copy(&member,mesh.component+offset,8))return Fail(Failure::Read);
                    if(member==attachment)return true;
                }
            }
            return UnsupportedOwned(attachment);
        }catch(...){return Fail(Failure::Storage);}
    }
    bool Collect(const Scope& scope,const Context& context,uintptr_t attachment,uintptr_t returnRva){
        std::lock_guard<std::mutex> guard(lock_);
        if(!Owns(scope)||failed_||closed_)return false;
        if(returnRva!=api_.cleanupCallerRva)return Fail(Failure::Caller);
        if(!Observer(scope,context)||!Current(context))return Fail(Failure::Phase);
        uintptr_t type=0;if(!Copy(&type,attachment,8))return Fail(Failure::Read);
        if(type!=api_.coldVt&&type!=api_.summerVt)return Fail(Failure::Attachment);
        auto found=std::find_if(expected_.begin(),expected_.end(),[&](const Attachment& a){return a.object==attachment&&a.type==type;});
        if(found==expected_.end()){
            // Initial owner-entry membership remains valid even if native
            // Scene398/mesh unlink precedes common cleanup. A newly observed
            // identity must instead prove its current recorded-graph lane.
            try{if(!LateMember(attachment,type))return false;}catch(...){return Fail(Failure::Storage);}
            found=std::find_if(expected_.begin(),expected_.end(),[&](const Attachment& a){return a.object==attachment;});
        }
        scratch_.clear();
        auto push=[&](uint64_t token){if(token!=UINT64_MAX)scratch_.push_back(token);};
        if(type==api_.coldVt){
            water_cold_tokens::Tokens tokens;
            if(!water_cold_tokens::Inspect(api_.coldLayout,attachment,
                [&](void* out,uintptr_t address,size_t n){return Copy(out,address,n);},tokens))return Fail(Failure::Read);
            push(tokens.primary);if(tokens.lanes==2)push(tokens.secondary);
        }else{
            uintptr_t array=0;uint32_t count=0;
            if(!Copy(&array,attachment+0x1B8,8)||!Copy(&count,attachment+0x1C0,4))return Fail(Failure::Read);
            if(count>limits_.arrayTokens)return Fail(Failure::TokenBudget);
            if((array&&!Pointer(array))||(count&&!array)||
               (count&&array>0x00007FFFFFFEFFFFull-(size_t(count)*8-1)))return Fail(Failure::Read);
            uint64_t chunk[512];
            for(uint32_t at=0;at<count;){const auto n=(std::min)(uint32_t(512),count-at);
                if(!Copy(chunk,array+size_t(at)*8,size_t(n)*8))return Fail(Failure::Read);
                for (uint32_t i=0; i<n; ++i) push(chunk[i]);
                at+=n;
            }
        }
        if(!Publish())return false;
        found->observed=true;return true; // fence is visible BEFORE native forward.
    }
    bool Exit(const Scope& scope,const Context& context){
        std::lock_guard<std::mutex> guard(lock_);
        if(!Owns(scope))return false;
        active_=false;closed_=true;
        if(failed_)return false;
        if(!Observer(scope,context)||!RetiredCurrent(context))return Fail(Failure::Phase);
        if(!Observed())return Fail(Failure::MissingCleanup);
        uintptr_t owner=UINTPTR_MAX;uint8_t dead=0;
        if(!Copy(&owner,lineage_.sourceRoot+0x78,8)||owner||
           !Copy(&dead,lineage_.sourceRoot+0x3D,1)||!dead)return Fail(Failure::Terminal);
        terminal_=true;return true;
    }
    void DestroyBatch(uintptr_t world,uint64_t epoch,const uint64_t* tokens,size_t count){
        if(!tokens||!count||count>65536)return;
        std::lock_guard<std::mutex> guard(lock_);
        if(!armed_||world!=lineage_.context.world||epoch!=lineage_.context.epoch)return;
        for(size_t i=0;i<count;++i){const auto token=tokens[i];if(token==UINT64_MAX)continue;
            const auto at=std::lower_bound(tokens_.begin(),tokens_.end(),token,[](const Token& t,uint64_t value){return t.value<value;});
            if(at!=tokens_.end()&&at->value==token)at->gone=true;
        }
    }
    void Destroy(uintptr_t world,uint64_t epoch,uint64_t token){DestroyBatch(world,epoch,&token,1);}
    bool Complete(const Context& context)const{
        std::lock_guard<std::mutex> guard(lock_);
        return !failed_&&terminal_&&closed_&&!active_&&Origin(context)&&RetiredCurrent(context)&&Observed()&&Gone();
    }
    void Abort(uintptr_t world,uint64_t epoch){
        std::lock_guard<std::mutex> guard(lock_);
        if(!armed_||world!=lineage_.context.world||epoch!=lineage_.context.epoch)return;
        closed_=true;active_=false;Fail(Failure::Aborted);
    }
    bool Reset(const Context& context){
        std::lock_guard<std::mutex> guard(lock_);
        if(!armed_||failed_||!terminal_||active_||!closed_||!Origin(context)||!RetiredCurrent(context)||!Observed()||!Gone())return false;
        Clear();return true;
    }
    // The host closes hook admission and releases native references in the
    // pre-World interval. This discards observations, without completing them.
    bool DiscardDrained(const Context& context){
        std::lock_guard<std::mutex> guard(lock_);
        if(!armed_)return true;
        if(active_||!Origin(context)||!lineage_.context.Same(context))return false;
        Clear();return true;
    }
    Snapshot Status()const{
        std::lock_guard<std::mutex> guard(lock_);Snapshot out;
        out.armed=armed_;out.inOwner=active_;out.terminal=terminal_;out.failed=failed_;out.failure=failure_;
        out.attachments=expected_.size();for(const auto& a:expected_)out.observed+=a.observed;
        out.tokens=tokens_.size();for(const auto& t:tokens_)out.destroyed+=t.gone;
        out.observationsComplete=armed_&&!failed_&&terminal_&&closed_&&!active_&&Observed()&&Gone();
        return out; // Scope snapshot only; Complete(context) additionally checks current provenance.
    }
    template<class Original> NativeResult ForwardOwner(const Context& context,uintptr_t collection,uintptr_t sourceRoot,Original original){
        Scope scope;try{scope=Enter(context,collection,sourceRoot);}catch(...){ObservationException();}
        const NativeResult result=original(scope); // host saves/restores LastError; always called once.
        try{if(scope)Exit(scope,context);}catch(...){ObservationException();}return result;
    }
    template<class Original> NativeResult ForwardCleanup(const Scope& scope,const Context& context,uintptr_t attachment,uintptr_t returnRva,Original original){
        try{Collect(scope,context,attachment,returnRva);}catch(...){ObservationException();}
        return original(); // failed/untracked observation NEVER suppresses native cleanup.
    }
};
}
