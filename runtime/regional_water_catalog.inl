// Uses the existing immutable loose-resource catalog and publication path.
// Preparation performs file work; lookups allocate nothing and never wait.
bool NasWaterResources::prepare_regional_water(const std::filesystem::path& directory,
    std::span<const std::uint8_t> pack,std::span<const std::uint8_t> bounds,std::span<const std::uint8_t> companions)
{
    const auto reject=[](unsigned gate,unsigned body=0,unsigned mode=0) {
        const std::array<std::uint64_t,3> values{gate,body,mode};
        nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,45,values,0,GetTickCount64(),GetCurrentThreadId());
        return false;
    };
    if(pack.size()<12 || pack.size()>32u*1024u*1024u || std::memcmp(pack.data(),"PWRG0001",8)) return reject(1);
    const auto count=native_bytes::value_at<std::uint32_t>(pack,8);
    if(!count || count>8192) return reject(2);
    if(companions.size()<12||companions.size()>64u*1024u*1024u||std::memcmp(companions.data(),"PWRC0001",8)
       ||native_bytes::value_at<std::uint32_t>(companions,8)!=count)return reject(11);
    if(!bounds.empty() && (bounds.size()!=12+count*28u || std::memcmp(bounds.data(),"PWRB0001",8)
       || native_bytes::value_at<std::uint32_t>(bounds,8)!=count)) return reject(10);
    std::vector<RegionalBody> bodies;
    std::vector<NasWaterResourceEntry> files;
    std::vector<RegionalName> names;
    bodies.reserve(count);files.reserve(count*20);names.reserve(count*28);
    std::size_t cursor=12,companion_cursor=12;
    for(std::uint32_t index=0;index<count;++index) {
        if(cursor>pack.size() || pack.size()-cursor<8) return reject(3,index+1);
        const auto length=native_bytes::value_at<std::uint16_t>(pack,cursor);
        const auto kind_byte=pack[cursor+2];
        const auto bytes=native_bytes::value_at<std::uint32_t>(pack,cursor+4);
        if(!length || length>=240 || !bytes || bytes>65536 || pack[cursor+3] || kind_byte<1 || kind_byte>3) return reject(4,index+1);
        cursor+=8;
        if(pack.size()-cursor<static_cast<std::size_t>(length)+bytes) return reject(3,index+1);
        const std::string logical(reinterpret_cast<const char*>(pack.data()+cursor),length);cursor+=length;
        if(!bodies.empty() && bodies.back().original>=logical) return reject(5,index+1);
        const auto kind=kind_byte==1 ? WaterKind::lake_or_pond : kind_byte==2 ? WaterKind::river : WaterKind::swamp;
        if(companions.size()-companion_cursor<8)return reject(11,index+1);
        const auto cn=native_bytes::value_at<std::uint16_t>(companions,companion_cursor);
        const unsigned flags=companions[companion_cursor+2];
        const auto cb=native_bytes::value_at<std::uint32_t>(companions,companion_cursor+4);
        if(!cn||cn>=240||!(flags&1u)||(flags&~7u)||companions[companion_cursor+3]||!cb||cb>65536)return reject(11,index+1);
        companion_cursor+=8;
        if(cn>companions.size()-companion_cursor||cb>companions.size()-companion_cursor-cn)return reject(11,index+1);
        if(std::string_view(reinterpret_cast<const char*>(companions.data()+companion_cursor),cn)!=logical)return reject(11,index+1);
        companion_cursor+=cn;
        const auto families=prepare_regional_water_families(logical,kind,pack.subspan(cursor,bytes),companions.subspan(companion_cursor,cb),flags);
        cursor+=bytes;companion_cursor+=cb;
        if(!families) return reject(6,index+1);
        RegionalBody body{logical,logical.substr(0,logical.size()-1),kind,
            {~std::size_t{},~std::size_t{},~std::size_t{},~std::size_t{}},{},{}};
        if(!bounds.empty()) {
            const auto offset=12+index*28u;
            const auto present=native_bytes::value_at<std::uint32_t>(bounds,offset);
            if(present>1) return reject(10,index+1);
            body.bounds.qualified=present==1;
            for(unsigned i=0;i<6;++i) body.bounds.box[i]=native_bytes::value_at<float>(bounds,offset+4+i*4);
            if(body.bounds.qualified) {
                for(unsigned i=0;i<6;++i) if(!std::isfinite(body.bounds.box[i])) return reject(10,index+1);
                for(unsigned i=0;i<3;++i) if(body.bounds.box[i]>body.bounds.box[i+3]) return reject(10,index+1);
            }
        }
        for(unsigned mode=0;mode<4;++mode) {
            const auto& family=(*families)[mode];
            body.files[mode]=files.size();body.children[mode]=family.geometry.front().path;
            for(const auto* payload:{&family.pami,&family.meshinfo}) {
                auto resource=materialize(directory,*payload);if(!resource)return reject(7,index+1,mode);
                resource->regional_body=index+1;resource->regional_mode=mode;resource->regional_asset=payload==&family.pami?0u:1u;
                const auto file_index=files.size();
                names.push_back({payload->path,{index+1,mode,kind},file_index});
                auto physical=resource->path;std::transform(physical.begin(),physical.end(),physical.begin(),normalized_resource_char);
                names.push_back({std::move(physical),{index+1,mode,kind},file_index});
                files.push_back({payload->path,std::move(*resource)});
            }
            for(const auto& alias:family.geometry) {
                NasWaterResolvedResource resource{alias.source,0,true};
                resource.regional_body=index+1;resource.regional_mode=mode;resource.regional_asset=alias.kind;
                names.push_back({alias.path,{index+1,mode,kind},files.size()});
                files.push_back({alias.path,std::move(resource)});
            }
        }
        bodies.push_back(std::move(body));
    }
    if(cursor!=pack.size()||companion_cursor!=companions.size()) return reject(9);
    std::sort(names.begin(),names.end(),[](const auto& a,const auto& b){return a.name<b.name;});
    for(std::size_t i=1;i<names.size();++i) if(names[i-1].name==names[i].name) return reject(8);
    regional_bodies_=std::move(bodies);regional_files_=std::move(files);regional_names_=std::move(names);
    return true;
}

std::optional<NasWaterResources::RegionalSurface> NasWaterResources::regional_surface(unsigned body,unsigned mode) const noexcept
{
    if(!body || body>regional_bodies_.size() || mode>3) return {};
    const auto& value=regional_bodies_[body-1];const auto at=value.files[mode];
    if(at>=regional_files_.size()) return {};
    return RegionalSurface{regional_files_[at].logical,value.children[mode],body,mode,value.kind};
}
const RegionalWaterBounds* NasWaterResources::regional_bounds(unsigned body) const noexcept
{
    return body && body<=regional_bodies_.size() ? &regional_bodies_[body-1].bounds:nullptr;
}
std::optional<IceCover> NasWaterResources::regional_cover(unsigned body,const std::optional<RegionalWaterSite>& site) const noexcept
{
    return regional_decision(body,site).cover;
}
NasWaterResources::RegionalDecision NasWaterResources::regional_decision(unsigned body,const std::optional<RegionalWaterSite>& site) const noexcept
{
    RegionalDecision result;
    if(!body || body>regional_bodies_.size()) return result;
    result.kind=regional_bodies_[body-1].kind;
    const auto selected=regional_selection();if(!selected) return result;
    result.available=true;
    if(const auto* forced=std::get_if<IceCover>(&*selected)) {
        if(valid_ice_cover(*forced))result.cover=*forced;
        return result;
    }
    result.automatic=true;
    const auto& reading=std::get<SeasonReading>(*selected);
    result.season=reading.season;
    if(site) {
        result.authored_high=sample_climate_day_high(climate_grids_[0],site->x,site->z);
        if(result.authored_high) {
            auto high=*result.authored_high;
            if(apply_season_to_day_high(high,reading,std::array{site->x,site->z}))result.effective_high=high;
        }
    }
    result.cover=choose_auto_ice(reading.season,result.kind,result.effective_high,site?std::optional{site->depth}:std::nullopt);
    return result;
}

std::optional<NasWaterResources::RegionalBinding> NasWaterResources::regional_binding(std::string_view path) const noexcept
{
    if(path.empty() || path.size()>=240) return {};
    std::array<char,240> buffer{};
    std::transform(path.begin(),path.end(),buffer.begin(),normalized_resource_char);
    const std::string_view name(buffer.data(),path.size());
    const auto original=std::lower_bound(regional_bodies_.begin(),regional_bodies_.end(),name,
        [](const auto& body,auto value){return body.original<value;});
    if(original!=regional_bodies_.end() && original->original==name)
        return RegionalBinding{static_cast<unsigned>(original-regional_bodies_.begin()+1),0,original->kind};
    const auto variant=std::lower_bound(regional_names_.begin(),regional_names_.end(),name,
        [](const auto& entry,auto value){return entry.name<value;});
    return variant!=regional_names_.end() && variant->name==name && regional_files_[variant->file].resource.regional_asset==0
        ? std::optional{variant->binding}:std::nullopt;
}

std::optional<std::size_t> NasWaterResources::resolve_regional_index(std::string_view path,Lookup lookup,
    LookupAdmission admitted) const noexcept
{
    if(regional_bodies_.empty() || path.empty() || path.size()>=240) return {};
    std::array<char,240> buffer{};
    std::transform(path.begin(),path.end(),buffer.begin(),normalized_resource_char);
    const std::string_view name(buffer.data(),path.size());
    const auto variant=std::lower_bound(regional_names_.begin(),regional_names_.end(),name,
        [](const auto& entry,auto value){return entry.name<value;});
    if(variant!=regional_names_.end() && variant->name==name) {
        if(admitted&&!admitted())return {};
        const auto& resource=regional_files_[variant->file].resource;
        if(lookup==Lookup::request && resource.regional_asset) {
            const std::array<std::uint64_t,4> values{resource.regional_body,resource.regional_mode,resource.regional_asset,resource.native_alias};
            nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,66,values,0,GetTickCount64(),GetCurrentThreadId());
        }
        return populated_+wardrobe_.size()+variant->file;
    }
    const auto body=std::lower_bound(regional_bodies_.begin(),regional_bodies_.end(),name,
        [](const auto& entry,auto value){return entry.original<value;});
    if(body==regional_bodies_.end() || body->original!=name) return {};
    const auto selection=river_selection_ ? river_selection_():std::optional{regional_startup_ice_};
    const auto* mode=selection ? std::get_if<IceCover>(&*selection):nullptr;
    const bool allowed=!admitted || admitted();
    // Forced modes operate on every classified freshwater body. Auto remains
    // stock here until that body's own location/climate has qualified; the Nas
    // position is never borrowed as a whole-world temperature.
    const bool valid=mode && valid_ice_cover(*mode);
    const unsigned selected=valid ? static_cast<unsigned>(*mode):~0u;
    const unsigned outcome=!allowed ? 4u : !valid ? 3u : selected ? 1u:2u;
    if(lookup==Lookup::request) {
        const std::array<std::uint64_t,5> values{static_cast<std::uint64_t>(body-regional_bodies_.begin()+1),
            static_cast<unsigned>(body->kind),selected,outcome,GetCurrentThreadId()};
        nas_diagnostics::history.offer(nas_diagnostics::Kind::terrain_route,40,values,0,GetTickCount64(),GetCurrentThreadId());
    }
    if(outcome!=1) return {};
    return populated_+wardrobe_.size()+body->files[selected];
}
