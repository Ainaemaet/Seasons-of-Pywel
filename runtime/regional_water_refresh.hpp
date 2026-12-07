#pragma once
#include "native_regional_water_reference.hpp"
#include "native_water_scene_lease.hpp"
#include "regional_water_scene_observation.hpp"
#include <atomic>
#include <initializer_list>
#include <optional>

namespace pywel::regional_water {
// Per-instance state; no process-global "current river" and no callable borrowed
// addresses from logs. Production and focused CPU replays use this same machine.
class Session {
public:
    enum class State : unsigned { captured,loading,native_pending,current,invalid,refused };
    struct Snapshot {
        std::uintptr_t parent{},child{},service{};
        std::uint32_t dirty{},pending{};
        unsigned reference_mode=~0u;
        bool resources_ready=false,can_set=false;
    };
    struct Api {
        water_pami::Api reference;
        void (*bind)(void*,const void*)=nullptr;
    };
    using Phase=water_pami::Phase;
private:
    water_scene_lease::Lease scene_lease_;
    Phase phase_{};
    RegionalWaterSceneObservation identity_{};
    Reference reference_;
    State state_=State::captured;
    std::optional<unsigned> desired_,applied_,request_;
    std::uint64_t serial_=0,submitted_frame_=0,request_tick_=0;
    water_pami::Evidence expected_{};
    std::atomic<unsigned> invalidation_{0};
    std::atomic<bool> owned_{false};
    bool source_failed_=false;
    struct TraceSample {std::array<std::uint64_t,24> values{};std::uint64_t tick{};std::size_t count=0;};
    mutable std::array<TraceSample,4> progress_samples_{};
public:
    Session()=default;Session(const Session&)=delete;Session& operator=(const Session&)=delete;
    const RegionalWaterSceneObservation& identity() const noexcept {return identity_;}
    const Phase& phase() const noexcept {return phase_;}
    State state() const noexcept {return state_;}
    bool owned() const noexcept {return owned_;}
    bool invalidated() const noexcept {return invalidation_.load(std::memory_order_acquire)!=0;}
    const water_scene_lease::Lease& lease() const noexcept {return scene_lease_;}
    bool trace_due(unsigned code,std::span<const std::uint64_t> values,std::uint32_t mask,std::uint64_t tick) const noexcept {
        const unsigned slot=code==52?0:code==54?1:code==64?2:code==59?3:4;
        if(slot==4||values.size()>24)return true;
        if(code==59&&values.size()>5&&(values[4]==5||values[4]==9))mask|=std::uint32_t{1}<<5;
        auto& previous=progress_samples_[slot];bool same=previous.count==values.size()&&previous.count;
        for(std::size_t i=0;same&&i<values.size();++i)if(!(mask&(std::uint32_t{1}<<i))&&previous.values[i]!=values[i])same=false;
        if(same&&tick>=previous.tick&&tick-previous.tick<5000)return false;
        std::copy(values.begin(),values.end(),previous.values.begin());previous.count=values.size();previous.tick=tick;return true;
    }
    void invalidate(unsigned reason) noexcept {invalidation_.store(reason?reason:1,std::memory_order_release);}
    bool capture(const RegionalWaterSceneObservation& identity,const Phase& main,std::uint32_t thread,
                 const water_scene_lease::Native& native,water_pami::Api::Read read) {
        if(owned_||!identity.scene||!identity.mesh||!identity.body||!main.Same(main)||!thread)return false;
        auto capture_phase=main;capture_phase.thread=thread;
        if(!scene_lease_.AcquireBorrowedScene(capture_phase,native,identity.scene,read))return false;
        if(!scene_lease_.Transfer(capture_phase,main,read)) {
            scene_lease_.Release(capture_phase);return false;
        }
        phase_=main;identity_=identity;owned_=true;return true;
    }
    // Host owns the exact main-queue phase and rechecks the actual lineage for
    // every native operation. Its inspect() validates the lease, UUID, membership,
    // backlinks, exact immutable catalog path and service before permitting a bind.
    template<class Host> void step(Host& host,const Api& api,const Phase& phase,
        std::optional<unsigned> desired,std::uint64_t frame,std::uint64_t tick,unsigned& mutation_budget) {
        if(!owned_||!phase_.Same(phase)||!host.current(phase))return;
        const auto emit=[&](unsigned code,std::initializer_list<std::uint64_t> extra) {
            host.trace(code,*this,serial_,extra);
        };
        if(invalidation_.load(std::memory_order_acquire)) {
            state_=State::invalid;emit(57,{invalidation_.load(std::memory_order_relaxed)});
            release(host,phase);return;
        }
        auto before=host.inspect(*this,phase);
        if(!before) {
            state_=State::invalid;emit(57,{2});release(host,phase);return;
        }
        if(desired && *desired>3)desired.reset();
        if(desired_!=desired) {
            desired_=desired;emit(51,{desired.value_or(~0u),before->reference_mode,frame});
        }
        if(state_==State::refused)return;
        if(state_==State::native_pending) {
            // The native typed copy retains the resource in the Mesh. Verify
            // that exact pair again in a later owner iteration before releasing
            // our donor. Scene dirty flags are coalesced native work, not a
            // private per-operation fence; requiring them to become globally
            // idle can starve updates when other components keep changing.
            const bool paired=before->parent==expected_.parent&&before->child==expected_.child;
            if(!paired) {
                state_=State::refused;source_failed_=true;emit(59,{4,before->parent,before->child,expected_.parent,expected_.child});return;
            }
            emit(54,{request_.value_or(~0u),before->dirty,before->pending,before->resources_ready,frame});
            if(frame<=submitted_frame_||!before->resources_ready) {
                if(tick>=request_tick_ && tick-request_tick_>=30000)emit(59,{5,tick-request_tick_,before->dirty,before->pending});
                return;
            }
            const bool current=desired_==request_;
            applied_=request_;state_=State::current;
            emit(55,{applied_.value_or(~0u),current,before->parent,before->child,frame,before->dirty,before->pending});
            if(!reference_.release(phase)) {state_=State::refused;emit(59,{6});return;}
            request_.reset();
        }
        if(state_==State::loading && desired_!=request_) {
            emit(56,{request_.value_or(~0u),desired_.value_or(~0u),1});
            if(!reference_.release(phase)) {state_=State::refused;emit(59,{6});return;}
            request_.reset();state_=State::captured;
        }
        if(!desired_ || (state_==State::current&&applied_==desired_))return;
        if(!request_) {
            if(!mutation_budget)return;
            const auto surface=host.surface(identity_.body,*desired_);
            if(!surface) {state_=State::refused;emit(59,{7,*desired_});return;}
            ++serial_;request_=desired_;request_tick_=tick;
            --mutation_budget;
            if(!host.current(phase)||!reference_.init(api.reference,phase,*surface,host.published(*surface))
               ||!reference_.request(phase)) {
                state_=State::refused;emit(59,{8,*desired_});return;
            }
            state_=State::loading;emit(52,{*request_,0});return;
        }
        if(state_!=State::loading)return;
        water_pami::Evidence evidence;
        const auto* borrowed=reference_.borrow(phase,evidence);
        emit(52,{*request_,static_cast<unsigned>(evidence.gate),evidence.parent,evidence.child,
            evidence.parentState,evidence.childStates[0],evidence.childStates[1],evidence.childStates[2]});
        if(!borrowed) {
            if(tick>=request_tick_ && tick-request_tick_>=30000)emit(59,{9,tick-request_tick_,static_cast<unsigned>(evidence.gate)});
            return;
        }
        if(!mutation_budget)return;
        before=host.inspect(*this,phase);
        const auto latest=host.desired(*this,phase);
        if(!before || !before->can_set || !before->resources_ready) {
            emit(59,{10,before.has_value(),before && before->can_set,before?before->dirty:0,before?before->pending:0});return;
        }
        if(latest!=request_ || !host.current(phase)) {
            desired_=latest;emit(56,{*request_,latest.value_or(~0u),2});return;
        }
        expected_=evidence;submitted_frame_=frame;state_=State::native_pending;--mutation_budget;
        emit(53,{*request_,before->parent,before->child,expected_.parent,expected_.child,before->dirty,before->pending});
        // Ordinary typed setter. Never set the construction-suppression flag:
        // its native property handler and placement update are the repair path.
        api.bind(reinterpret_cast<void*>(identity_.mesh),borrowed);
        const auto after=host.inspect(*this,phase);
        if(!after || after->parent!=expected_.parent || after->child!=expected_.child) {
            source_failed_=true;state_=State::refused;
            emit(59,{11,after?after->parent:0,after?after->child:0,expected_.parent,expected_.child});
        } else emit(54,{*request_,after->dirty,after->pending,after->resources_ready,frame});
    }
    template<class Host> bool release(Host& host,const Phase& phase) {
        if(!owned_)return true;
        if(!phase_.Same(phase)||!host.current(phase)||!reference_.release(phase))return false;
        if(!scene_lease_.Release(phase))return false;
        owned_=false;state_=State::invalid;return true;
    }
    bool source_failed() const noexcept {return source_failed_;}
};
}
