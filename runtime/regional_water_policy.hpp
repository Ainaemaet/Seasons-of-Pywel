#pragma once
#include "native_water_scene_graph.hpp"
#include "seasonal_policy.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <numeric>

namespace pywel {
struct RegionalWaterBounds {
    bool qualified=false;
    std::array<float,6> box{};
};
struct RegionalWaterSite {
    float x{},z{},reach{},depth{};
};
// The local asset box is not a world position. Apply the actual retained native
// instance's full TRS, including tiles, nonuniform scale and rotation.
inline std::optional<RegionalWaterSite> locate_regional_water(const RegionalWaterBounds& bounds,
    const water_scene_graph::TiledTransform& t) noexcept
{
    if(!bounds.qualified || !water_scene_graph::Valid(t)) return {};
    for(unsigned i=0;i<6;++i) if(!std::isfinite(bounds.box[i])) return {};
    for(unsigned i=0;i<3;++i) if(bounds.box[i]>bounds.box[i+3]) return {};
    const double norm=std::sqrt(double(t.rotation[0])*t.rotation[0]+double(t.rotation[1])*t.rotation[1]
        +double(t.rotation[2])*t.rotation[2]+double(t.rotation[3])*t.rotation[3]);
    if(norm<.99 || norm>1.01) return {};
    const double qx=t.rotation[0]/norm,qy=t.rotation[1]/norm,qz=t.rotation[2]/norm,qw=t.rotation[3]/norm;
    const auto rotate=[&](std::array<double,3> p) {
        for(unsigned i=0;i<3;++i) p[i]*=t.scale[i];
        const std::array<double,3> cross{2*(qy*p[2]-qz*p[1]),2*(qz*p[0]-qx*p[2]),2*(qx*p[1]-qy*p[0])};
        return std::array<double,3>{p[0]+qw*cross[0]+qy*cross[2]-qz*cross[1],
            p[1]+qw*cross[1]+qz*cross[0]-qx*cross[2],p[2]+qw*cross[2]+qx*cross[1]-qy*cross[0]};
    };
    // The retained HDA water convention puts the surface at local Y=0; the
    // lower bound describes the water volume. Do not sample climate at its bed.
    const auto c=rotate({(double(bounds.box[0])+bounds.box[3])/2,0,
        (double(bounds.box[2])+bounds.box[5])/2});
    double radius=0;
    for(unsigned mask=0;mask<4;++mask) {
        const auto p=rotate({bounds.box[(mask&1)?3:0],0,bounds.box[(mask&2)?5:2]});
        radius=(std::max)(radius,std::hypot(p[0]-c[0],p[2]-c[2]));
    }
    const double x=c[0]+t.position[0]+1000.0*t.tileX,z=c[2]+t.position[2]+1000.0*t.tileZ;
    if(!std::isfinite(x)||!std::isfinite(z)||std::abs(x)>32767000||std::abs(z)>32767000
       || !std::isfinite(radius)||radius<=0||radius>100000) return {};
    return RegionalWaterSite{static_cast<float>(x),static_cast<float>(z),static_cast<float>(radius),
        (bounds.box[4]-bounds.box[1])*t.scale[1]};
}
// A sparse spanning forest has the same visual climate groups as all touching
// pairs. Sweep in X, reject separated Z ranges and already joined components;
// do not allocate a dense all-pairs graph when many meshes overlap.
inline std::optional<std::vector<WaterContact>> regional_water_contact_forest(
    std::span<const WaterSite> sites,std::span<const std::optional<RegionalWaterSite>> locations,bool climate_filter=true)
{
    if(sites.size()!=locations.size())return {};
    std::vector<std::size_t> order,parent(sites.size());std::iota(parent.begin(),parent.end(),0);
    std::array<std::size_t,5> components{};
    for(std::size_t i=0;i<sites.size();++i) {
        const auto kind=static_cast<unsigned>(sites[i].kind);
        if(kind>=components.size())return {};
        if(locations[i] && (!climate_filter || (sites[i].high_c && std::isfinite(*sites[i].high_c)))
           && kind>=static_cast<unsigned>(WaterKind::lake_or_pond) && kind<=static_cast<unsigned>(WaterKind::swamp)) {
            order.push_back(i);++components[kind];
        }
    }
    std::sort(order.begin(),order.end(),[&](auto a,auto b){
        return double(locations[a]->x)-locations[a]->reach<double(locations[b]->x)-locations[b]->reach;
    });
    const auto root=[&](std::size_t i){while(parent[i]!=i){parent[i]=parent[parent[i]];i=parent[i];}return i;};
    std::vector<WaterContact> edges;edges.reserve(order.size());
    for(std::size_t a=0;a<order.size();++a) {
        const auto i=order[a];const auto kind=static_cast<unsigned>(sites[i].kind);
        if(components[kind]<=1)continue;
        const auto& first=*locations[i];const auto right=double(first.x)+first.reach+12;
        for(std::size_t b=a+1;b<order.size();++b) {
            const auto j=order[b];const auto& second=*locations[j];
            if(double(second.x)-second.reach>right)break;
            if(sites[j].kind!=sites[i].kind || root(i)==root(j))continue;
            if(climate_filter && kind!=static_cast<unsigned>(WaterKind::lake_or_pond) && std::abs(*sites[i].high_c-*sites[j].high_c)>8)continue;
            const auto reach=double(first.reach)+second.reach+12;
            if(std::abs(double(first.z)-second.z)>reach||std::hypot(double(first.x)-second.x,double(first.z)-second.z)>reach)continue;
            parent[root(j)]=root(i);--components[kind];edges.push_back({i,j});
            if(components[kind]<=1)break;
        }
    }
    return edges;
}
}
