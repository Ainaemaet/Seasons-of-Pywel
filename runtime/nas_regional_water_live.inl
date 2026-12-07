// Included inside the existing native water owner namespace. Native calls stay
// in that owner's observed queue/drain phase; initializer callbacks only retain
// the actual caller-owned Scene through the qualified request copy/destroy pair.
struct RegionalLiveRegistry {
    SRWLOCK lock=SRWLOCK_INIT;
    std::vector<std::shared_ptr<regional_water::Session>> sessions;
    std::size_t cursor=0;
    std::uint64_t frame=0;
    std::atomic<std::uint64_t> overflow{0},capture_refused{0};
    std::atomic<std::uint64_t> topology{0};
    std::array<std::uint64_t,11> last_stats{};
    std::uint64_t stats_tick=0;
    bool enabled=false;
};
RegionalLiveRegistry regional_live;
struct RegionalSelectionStamp {
    std::uint64_t water{},calendar{},basis{};
    bool operator==(const RegionalSelectionStamp&) const=default;
};
std::optional<RegionalSelectionStamp> regional_selection_stamp(const NasWaterResources& catalog) noexcept {
    const auto water=regional_selection_revision.load(std::memory_order_acquire);
    const auto calendar=calendar_profile_saves().revision();
    const auto selected=catalog.regional_selection();if(!selected)return {};
    std::uint64_t basis=0;
    if(const auto* forced=std::get_if<IceCover>(&*selected))basis=static_cast<unsigned>(*forced)+1u;
    else {
        const auto& reading=std::get<SeasonReading>(*selected);
        if(!std::isfinite(reading.temperature_shift_c))return {};
        basis=0x8000000000000000ull|(std::uint64_t{std::bit_cast<std::uint32_t>(reading.temperature_shift_c)}<<8)
            |static_cast<unsigned>(reading.season);
    }
    if(water!=regional_selection_revision.load(std::memory_order_acquire)||calendar!=calendar_profile_saves().revision())return {};
    return RegionalSelectionStamp{water,calendar,basis};
}
struct RegionalPolicyEntry {
    std::uintptr_t scene{},mesh{};
    std::optional<RegionalWaterSite> site;
    NasWaterResources::RegionalDecision decision;
    std::optional<unsigned> target;
    std::size_t group=0;
};
struct RegionalPolicyCache {
    std::vector<RegionalPolicyEntry> rows;
    std::vector<std::pair<std::uintptr_t,std::uintptr_t>> frontier;
    std::optional<RegionalSelectionStamp> selection;
    std::uint64_t generation{},topology{},tick{};
};
// Only the existing main World owner accesses this cache. Initializer callbacks
// publish a topology revision atomically and never read or mutate these rows.
RegionalPolicyCache regional_policy_cache;
inline auto regional_policy_find(const std::vector<RegionalPolicyEntry>& rows,std::uintptr_t scene,std::uintptr_t mesh) {
    return std::lower_bound(rows.begin(),rows.end(),std::pair{scene,mesh},[](const auto& p,const auto& key){
        return std::pair{p.scene,p.mesh}<key;
    });
}
struct RegionalLock {
    RegionalLock(){AcquireSRWLockExclusive(&regional_live.lock);}
    ~RegionalLock(){ReleaseSRWLockExclusive(&regional_live.lock);}
};

struct RegionalLiveHost {
    const NasWaterResources& catalog;
    const std::vector<RegionalPolicyEntry>* policy=nullptr;
    std::optional<RegionalSelectionStamp> selection{};
    bool current(const water_pami::Phase& phase) const noexcept {return stage_current(phase);}
    std::optional<regional_water::Surface> surface(unsigned body,unsigned mode) const noexcept {
        const auto value=catalog.regional_surface(body,mode);
        return value?std::optional{regional_water::Surface{value->path,value->geometry,body,mode}}:std::nullopt;
    }
    bool published(regional_water::Surface value) const noexcept {
        const auto expected=catalog.regional_surface(value.body,value.mode);
        return current_nas_water_resources()==&catalog && expected && expected->path==value.path
            && expected->geometry==value.geometry;
    }
    void trace(unsigned code,const regional_water::Session& session,std::uint64_t serial,
               std::initializer_list<std::uint64_t> extra) const noexcept {
        const auto& id=session.identity();
        std::array<std::uint64_t,24> values{id.scene,id.mesh,id.body,serial};
        if(extra.size()>values.size()-4)return;
        std::copy(extra.begin(),extra.end(),values.begin()+4);
        const auto count=4+extra.size();
        const auto mask=code==54 && count ? std::uint32_t{1}<<(count-1):0;
        const auto tick=GetTickCount64();
        if(!session.trace_due(code,std::span(values).first(count),mask,tick))return;
        nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,static_cast<std::uint16_t>(code),
            std::span(values).first(count),mask,tick,GetCurrentThreadId());
    }
    std::optional<regional_water::Session::Snapshot> inspect(const regional_water::Session& session,
        const water_pami::Phase& phase) const noexcept {
        const auto& id=session.identity();
        if(!current(phase)||session.lease().Scene(phase,copy_bytes)!=id.scene)return {};
        const auto observed=inspect_initialized_regional_water(image,id.scene,profile->types,read_bytes,nullptr,
            [&](std::string_view path){return catalog.regional_binding(path);},id.mesh);
        if(!observed||observed->body!=id.body||observed->uuid!=id.uuid)return {};
        regional_water::Session::Snapshot out;
        std::uintptr_t owner_header=0,service=0,type=0;std::uint8_t dead=1,flags=3;
        if(!copy_bytes(&out.parent,id.mesh+0x168,8)||!copy_bytes(&out.dirty,id.scene+0x158,4)
           ||!copy_bytes(&out.pending,id.scene+0x15c,4)||!copy_bytes(&flags,id.mesh+0x1a,1)
           ||!copy_bytes(&service,id.scene+0x270,8))return {};
        if(service && !copy_bytes(&out.service,service+0x28,8))return {};
        // The exact stock filename callback returns before native rebuilding
        // when Scene::service() is unavailable. Retain and wait instead of
        // pretending the setter's copy alone updated a resident renderer.
        const bool owner_ready=observed->owner_cell && copy_bytes(&owner_header,observed->owner_cell+8,8)
            && owner_header>=0x10028 && copy_bytes(&dead,owner_header+0x15,1) && !dead;
        out.can_set=out.service && owner_ready && !(flags&3);
        out.reference_mode=observed->mode_hint;
        if(out.parent>=0x10028 && copy_bytes(&type,out.parent-0x28,8) && type==image+profile->types.parent
           && copy_bytes(&dead,out.parent+0x15,1) && !dead) {
            std::uint8_t ready=0;std::array<std::uint8_t,3> states{};
            if(copy_bytes(&ready,out.parent+0x30,1) && ready>=5
               && copy_bytes(&out.child,out.parent-0x28+0x90,8) && out.child>=0x10028
               && copy_bytes(&type,out.child-0x28,8) && type==image+profile->types.child
               && copy_bytes(&dead,out.child+0x15,1) && !dead
               && copy_bytes(states.data(),out.child-0x28+0x394,states.size()))
                out.resources_ready=states==std::array<std::uint8_t,3>{5,5,5};
        }
        return current(phase)?std::optional{out}:std::nullopt;
    }
    std::optional<unsigned> desired(const regional_water::Session& session,const water_pami::Phase& phase) const noexcept {
        if(!current(phase)||!inspect(session,phase))return {};
        const auto& id=session.identity();
        if(!policy||!selection||regional_selection_stamp(catalog)!=selection)return {};
        const auto at=regional_policy_find(*policy,id.scene,id.mesh);
        return at==policy->end()||at->scene!=id.scene||at->mesh!=id.mesh?std::nullopt:at->target;
    }
};

void capture_regional_live(const water_pami::Phase& phase,std::uintptr_t scene,const NasWaterResources& catalog) noexcept
{
    if(!regional_live.enabled || !phase.Same(phase))return;
    std::uintptr_t list=0;std::uint32_t count=0;std::array<std::uintptr_t,256> members{};
    if(!copy_bytes(&list,scene+profile->types.layout.components,8)
       ||!copy_bytes(&count,scene+profile->types.layout.component_count,4)||!count||count>members.size()
       ||!copy_bytes(members.data(),list,count*8))return;
    try {
        const RegionalLock lock;
        std::erase_if(regional_live.sessions,[](const auto& entry){return !entry->owned() && entry.use_count()==1;});
        for(const auto mesh:std::span(members).first(count)) {
            if(!mesh)continue;
            const auto observed=inspect_initialized_regional_water(image,scene,profile->types,read_bytes,nullptr,
                [&](std::string_view path){return catalog.regional_binding(path);},mesh);
            if(!observed)continue;
            if(std::any_of(regional_live.sessions.begin(),regional_live.sessions.end(),[&](const auto& value){
                return value->owned() && !value->invalidated() && value->identity().scene==scene && value->identity().mesh==mesh;
            }))continue;
            if(regional_live.sessions.size()>=8192){++regional_live.overflow;continue;}
            auto session=std::make_shared<regional_water::Session>();
            if(!session->capture(*observed,phase,GetCurrentThreadId(),scene_api,copy_bytes)) {
                ++regional_live.capture_refused;continue;
            }
            const auto& slot=regional_live.sessions.emplace_back(std::move(session));
            regional_live.topology.fetch_add(1,std::memory_order_release);
            RegionalLiveHost{catalog}.trace(50,*slot,0,{phase.manager,phase.generation,phase.thread,
                observed->owner_cell,observed->uuid[0],observed->uuid[1]});
        }
    } catch(...) {++regional_live.capture_refused;}
}

void invalidate_regional_live(std::uintptr_t scene,unsigned reason) noexcept
{
    if(!regional_live.enabled||!scene)return;
    const RegionalLock lock;
    for(const auto& entry:regional_live.sessions)
        if(entry->owned() && entry->identity().scene==scene)entry->invalidate(reason);
    regional_live.topology.fetch_add(1,std::memory_order_release);
}

std::vector<std::shared_ptr<regional_water::Session>> regional_live_snapshot()
{
    const RegionalLock lock;
    return regional_live.sessions;
}

void advance_regional_live(const water_pami::Phase& phase,const NasWaterResources& resources)
{
    if(!regional_live.enabled || !stage_current(phase))return;
    const auto sessions=regional_live_snapshot();
    const auto frame=++regional_live.frame;
    unsigned budget=8;
    RegionalLiveHost host{resources};
    host.selection=regional_selection_stamp(resources);
    const auto tick=GetTickCount64();
    const auto topology=regional_live.topology.load(std::memory_order_acquire);
    // Selection/topology changes are immediate. Periodic re-sampling covers
    // moving native placements without scanning every retained Scene per frame.
    if(regional_policy_cache.generation!=phase.generation || regional_policy_cache.topology!=topology
       || regional_policy_cache.selection!=host.selection || tick-regional_policy_cache.tick>=1000) {
    std::vector<RegionalPolicyEntry> policy;
    std::vector<WaterSite> sites;
    std::vector<std::optional<RegionalWaterSite>> locations;
    std::map<std::pair<std::uintptr_t,unsigned>,std::size_t> groups;
    policy.reserve(sessions.size());sites.reserve(sessions.size());
    for(const auto& value:sessions) if(value->owned() && !value->invalidated() && value->phase().Same(phase) && host.inspect(*value,phase)) {
        const auto& id=value->identity();
        std::optional<RegionalWaterSite> located;
        if(const auto* bounds=resources.regional_bounds(id.body)) {
            water_scene_graph::TiledTransform transform{};
            if(read_scene_world_transform(nullptr,id.scene,transform))located=locate_regional_water(*bounds,transform);
        }
        const auto decision=resources.regional_decision(id.body,located);
        const auto [group,inserted]=groups.try_emplace(std::pair{id.scene,id.body},sites.size());
        if(inserted) {
            sites.push_back({decision.kind,decision.effective_high,located?std::optional{located->depth}:std::nullopt});
            locations.push_back(located);
        }
        policy.push_back({id.scene,id.mesh,located,decision,decision.cover?std::optional{static_cast<unsigned>(*decision.cover)}:std::nullopt,group->second});
    }
    // Restore the old same-kind touching-body climate grouping, using current
    // retained native placements rather than the old water.txt world positions.
    // Circles are the historical visual-climate join, never collision ownership.
    if(!policy.empty() && policy.front().decision.automatic) {
        const auto contacts=regional_water_contact_forest(sites,locations);
        const auto connected=contacts?choose_connected_auto_ice(policy.front().decision.season,sites,*contacts):std::nullopt;
        if(connected)for(std::size_t i=0;i<policy.size();++i)
            policy[i].target=(*connected)[policy[i].group]?std::optional{static_cast<unsigned>(*(*connected)[policy[i].group])}:std::nullopt;
    }
    if(host.selection!=regional_selection_stamp(resources))return;
    std::sort(policy.begin(),policy.end(),[](const auto& a,const auto& b){return std::pair{a.scene,a.mesh}<std::pair{b.scene,b.mesh};});
    // Traverse adjoining patches as a frontier, then every disconnected group.
    // Spatial contact orders already-owned work; it never grants ownership or
    // replaces each body's independently sampled Auto climate decision.
    std::vector<std::vector<std::size_t>> adjacent(sites.size()),members(sites.size());
    std::size_t links=0;
    if(const auto contacts=regional_water_contact_forest(sites,locations,false))for(const auto edge:*contacts) {
        adjacent[edge.first].push_back(edge.second);adjacent[edge.second].push_back(edge.first);++links;
    }
    for(std::size_t i=0;i<policy.size();++i)members[policy[i].group].push_back(i);
    std::vector<bool> visited(sites.size());
    std::vector<std::size_t> queue;queue.reserve(sites.size());
    std::vector<std::pair<std::uintptr_t,std::uintptr_t>> frontier;frontier.reserve(sessions.size());
    for(std::size_t seed=0;seed<sites.size();++seed)if(!visited[seed]) {
        queue.clear();queue.push_back(seed);visited[seed]=true;
        for(std::size_t at=0;at<queue.size();++at) {
            const auto body=queue[at];
            for(const auto row:members[body])frontier.emplace_back(policy[row].scene,policy[row].mesh);
            for(const auto next:adjacent[body])if(!visited[next]){visited[next]=true;queue.push_back(next);}
        }
    }
    // Invalidated/temporarily unreadable sources must still receive their
    // release turn. They cannot disappear behind a failed propagation seed.
    for(const auto& value:sessions) {
        const auto& id=value->identity();const auto key=std::pair{id.scene,id.mesh};
        if(std::find(frontier.begin(),frontier.end(),key)==frontier.end())frontier.push_back(key);
    }
    const std::array<std::uint64_t,6> propagation{host.selection?host.selection->water:0,
        host.selection?host.selection->calendar:0,topology,sites.size(),links,frontier.size()};
    nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,67,propagation,0,tick,GetCurrentThreadId());
    regional_policy_cache={std::move(policy),std::move(frontier),host.selection,phase.generation,topology,tick};
    }
    const auto& policy=regional_policy_cache.rows;
    host.policy=&policy;
    const regional_water::Session::Api native{api,stage_api.bind};
    const auto count=regional_policy_cache.frontier.size();
    const auto work=(std::min)(count,std::size_t{64});
    for(std::size_t i=0;i<work;++i) {
        const auto key=regional_policy_cache.frontier[(regional_live.cursor+i)%count];
        const auto found=std::find_if(sessions.begin(),sessions.end(),[&](const auto& s){return std::pair{s->identity().scene,s->identity().mesh}==key;});
        if(found==sessions.end())continue;
        const auto& value=*found;
        if(!value->owned() || !value->phase().Same(phase))continue;
        const auto& id=value->identity();
        const auto at=regional_policy_find(policy,id.scene,id.mesh);
        if(at!=policy.end() && at->scene==id.scene && at->mesh==id.mesh) {
            const auto bits=[](float x){return static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(x));};
            host.trace(64,*value,0,{at->target.value_or(~0u),at->decision.automatic,at->site.has_value(),
                at->site?bits(at->site->x):0,at->site?bits(at->site->z):0,at->site?bits(at->site->reach):0,
                at->site?bits(at->site->depth):0,at->decision.authored_high.has_value(),
                at->decision.authored_high?bits(*at->decision.authored_high):0,
                at->decision.effective_high?bits(*at->decision.effective_high):0,static_cast<unsigned>(at->decision.season),
                host.selection?host.selection->water:0,host.selection?host.selection->calendar:0});
        }
        value->step(host,native,phase,host.desired(*value,phase),frame,tick,budget);
    }
    if(count) regional_live.cursor=(regional_live.cursor+(std::min)(count,std::size_t{8}))%count;
    std::array<std::uint64_t,11> stats{phase.generation,0,0,0,0,0,0,0,
        regional_live.overflow.load(std::memory_order_relaxed),regional_live.capture_refused.load(std::memory_order_relaxed)};
    for(const auto& value:sessions) if(value->owned()) {
        if(!value->phase().Same(phase)){++stats[10];continue;}
        ++stats[1];const auto state=static_cast<unsigned>(value->state());
        if(state<6)++stats[2+state];
    }
    if(stats!=regional_live.last_stats||tick-regional_live.stats_tick>=5000) {
        nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,58,stats,0,tick,GetCurrentThreadId());
        regional_live.last_stats=stats;regional_live.stats_tick=tick;
    }
}

bool release_regional_live(const water_pami::Phase& phase,const NasWaterResources& resources)
{
    if(!regional_live.enabled)return true;
    RegionalLiveHost host{resources};bool released=true;
    for(const auto& entry:regional_live_snapshot()) if(entry->owned()) {
        entry->invalidate(4);
        if(!entry->phase().Same(phase)||!entry->release(host,phase))released=false;
    }
    return released;
}
