#pragma once
#include "native_water_scene_graph.hpp"
#include "seasonal_policy.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

namespace pywel::nas_ice_movement {
// Only the retained/current Nas PAM is admitted. The archive receipt pins SHA256;
// this cheap embedded-data identity check runs once, before hooks are enabled.
class Surface {
    struct Point { double x, y, z; };
    using Triangle = std::array<Point, 3>;
    std::vector<Triangle> triangles_;
    std::array<std::vector<std::uint32_t>, 256> cells_;
    double low_x_ = 0, low_z_ = 0, width_ = 0, depth_ = 0;
    static double cross(double ax, double az, double bx, double bz) noexcept { return ax*bz-az*bx; }
    unsigned cell_x(double x) const noexcept { return static_cast<unsigned>(std::clamp((x-low_x_)*16/width_,0.,15.)); }
    unsigned cell_z(double z) const noexcept { return static_cast<unsigned>(std::clamp((z-low_z_)*16/depth_,0.,15.)); }
public:
    bool initialize(std::span<const std::uint8_t> bytes) {
        triangles_.clear(); for (auto& c : cells_) c.clear();
        std::uint64_t hash = 0xcbf29ce484222325;
        for (const auto b : bytes) hash = (hash ^ b) * 0x100000001b3;
        if (bytes.size()!=456730 || hash!=0x9705e7cb93a5a2e9) return false;
        const auto u32 = [&](std::size_t at) { std::uint32_t v; std::memcpy(&v,bytes.data()+at,4); return v; };
        const auto prefix=u32(0x3c), plain=u32(0x40), n=u32(0x410), indices=u32(0x414), vn=u32(0x628), vi=u32(0x62c);
        if (std::memcmp(bytes.data(),"PAR ",4) || std::memcmp(bytes.data()+0x520,"shader\0",7)
            || std::memcmp(bytes.data()+0x738,"watervolume\0",12) || u32(0x44) || prefix<0x750
            || std::uint64_t(prefix)+plain+12!=bytes.size() || !n || n>65535 || !indices || indices>150000
            || indices%3 || vi%3 || 20ull*(n+std::uint64_t(vn))+2ull*(indices+std::uint64_t(vi))!=plain) return false;
        float bounds[6]; std::memcpy(bounds,bytes.data()+0x14,sizeof(bounds));
        for (unsigned a=0;a<3;++a)
            if (!std::isfinite(bounds[a]) || !std::isfinite(bounds[a+3]) || bounds[a]>bounds[a+3]) return false;
        low_x_=bounds[0]; low_z_=bounds[2]; width_=double(bounds[3])-bounds[0]; depth_=double(bounds[5])-bounds[2];
        if (width_<=0 || depth_<=0) return false;
        std::vector<Point> points; points.reserve(n);
        for (std::uint32_t i=0;i<n;++i) {
            std::uint16_t v[3]; std::memcpy(v,bytes.data()+prefix+20ull*i,6);
            points.push_back({bounds[0]+v[0]*(double(bounds[3])-bounds[0])/65535,
                bounds[1]+v[1]*(double(bounds[4])-bounds[1])/65535,
                bounds[2]+v[2]*(double(bounds[5])-bounds[2])/65535});
        }
        triangles_.reserve(indices/3); std::size_t references=0;
        const auto begin=prefix+20ull*(n+std::uint64_t(vn));
        for (std::uint32_t i=0;i<indices;i+=3) {
            std::uint16_t ix[3]; std::memcpy(ix,bytes.data()+begin+2ull*i,6);
            if (ix[0]>=n || ix[1]>=n || ix[2]>=n) return false;
            const Triangle t{points[ix[0]],points[ix[1]],points[ix[2]]};
            if (std::abs(cross(t[1].x-t[0].x,t[1].z-t[0].z,t[2].x-t[0].x,t[2].z-t[0].z))<1e-8) continue;
            const auto index=static_cast<std::uint32_t>(triangles_.size()); triangles_.push_back(t);
            const auto x0=cell_x(std::min({t[0].x,t[1].x,t[2].x})), x1=cell_x(std::max({t[0].x,t[1].x,t[2].x}));
            const auto z0=cell_z(std::min({t[0].z,t[1].z,t[2].z})), z1=cell_z(std::max({t[0].z,t[1].z,t[2].z}));
            for (auto z=z0;z<=z1;++z) for (auto x=x0;x<=x1;++x) {
                if (++references>200000) return false;
                cells_[z*16+x].push_back(index);
            }
        }
        return !triangles_.empty();
    }
    std::optional<double> height_at(double x,double z) const noexcept {
        if (triangles_.empty() || !std::isfinite(x) || !std::isfinite(z)
            || x<low_x_ || z<low_z_ || x>low_x_+width_ || z>low_z_+depth_) return {};
        std::optional<double> height;
        for (const auto index : cells_[cell_z(z)*16+cell_x(x)]) {
            const auto& t=triangles_[index];
            const double den=cross(t[1].x-t[0].x,t[1].z-t[0].z,t[2].x-t[0].x,t[2].z-t[0].z);
            const double b=cross(x-t[0].x,z-t[0].z,t[2].x-t[0].x,t[2].z-t[0].z)/den;
            const double c=cross(t[1].x-t[0].x,t[1].z-t[0].z,x-t[0].x,z-t[0].z)/den;
            if (b>=-1e-8 && c>=-1e-8 && b+c<=1+1e-8) {
                const double y=t[0].y+b*(t[1].y-t[0].y)+c*(t[2].y-t[0].y);
                if (height && std::abs(*height-y)>.01) return {}; // stacked surfaces are ambiguous
                height=y;
            }
        }
        return height;
    }
    bool standable(const std::array<float,3>& world,const water_scene_graph::TiledTransform& t) const noexcept {
        if (!water_scene_graph::Valid(t)) return false;
        for (unsigned a=0;a<3;++a)
            if (!std::isfinite(world[a]) || std::abs(t.scale[a]-1)>1e-5 || std::abs(t.rotation[a])>1e-5) return false;
        if (std::abs(std::abs(t.rotation[3])-1)>1e-5) return false;
        const auto y=height_at(double(world[0])-t.position[0]-1000.*t.tileX,
                               double(world[2])-t.position[2]-1000.*t.tileZ);
        // Retained IceStandableAt vertical margin, measured against the mesh
        // surface rather than the Scene origin. No change to water height.
        return y && world[1]>=t.position[1]+*y-.5 && world[1]<=t.position[1]+*y+4.;
    }
};

inline bool firm_requested_and_resident(std::optional<IceCover> requested,std::optional<IceCover> resident) noexcept {
    const auto firm=[](std::optional<IceCover> c) { return c && (*c==IceCover::thick || *c==IceCover::solid); };
    return firm(requested) && firm(resident);
}

using Native = std::uint8_t (*)(std::uintptr_t,const float*);
// Always forward the exact natural query once first. The predicate may only
// inspect owned completed ice; it performs no additional native/physics query.
template<class Copy,class Predicate,class GetError,class SetError>
std::uint8_t forward(Native original,std::uintptr_t receiver,const float* position,
    Copy copy,Predicate on_ice,GetError get_error,SetError set_error) noexcept {
    const auto result=original(receiver,position);
    const auto error=get_error();
    std::array<float,3> xyz{};
    const bool dry=result && copy(xyz.data(),reinterpret_cast<std::uintptr_t>(position),sizeof(xyz)) && on_ice(xyz);
    set_error(error);
    return dry ? std::uint8_t{0} : result;
}
} // namespace pywel::nas_ice_movement
