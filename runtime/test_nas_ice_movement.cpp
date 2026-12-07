#include "nas_ice_movement.hpp"
#include "native_nas_ice_movement_guard.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
using namespace pywel;
namespace {
void check(bool ok,const char* why) { if (!ok) throw std::runtime_error(why); }
std::vector<std::uint8_t> load(const char* path) {
    std::ifstream f(path,std::ios::binary); check(bool(f),"fixture unavailable");
    return {std::istreambuf_iterator<char>(f),{}};
}
unsigned calls=0; std::uint32_t native_last_error=0; std::uintptr_t seen=0; const float* seen_position=nullptr;
std::uint8_t natural=1;
std::uint8_t original(std::uintptr_t receiver,const float* position) {
    ++calls; seen=receiver; seen_position=position; check(native_last_error==19,"incoming native error changed"); native_last_error=23; return natural;
}
}
int main(int argc,char** argv) try {
    check(argc==3,"expected exact PAM and sparse native fixture");
    auto pam=load(argv[1]); nas_ice_movement::Surface surface;
    check(surface.initialize(pam),"retained/current Nas surface refused");
    constexpr water_scene_graph::TiledTransform transform{{1,1,1},{0,0,0,1},
        {-175.39453125f,512.2406005859375f,-408.37255859375f},-10,-4};
    const auto height=surface.height_at(-10141.-(-10175.39453125),-4437.-(-4408.37255859375));
    check(height && std::abs(*height+transform.position[1]-514.4114739184104)<.001,"bank height must use actual mesh, not Scene origin");
    const std::array<float,3> bank{-10141,514.5f,-4437};
    check(surface.standable(bank,transform),"authored bank inside ice refused");
    auto point=bank; point[1]=513.8f; check(!surface.standable(point,transform),"underwater below mesh admitted");
    point=bank; point[1]=518.5f; check(!surface.standable(point,transform),"airborne above margin admitted");
    point=bank; point[0]+=10000; check(!surface.standable(point,transform),"outside river bounds admitted");
    point=bank; point[2]=std::numeric_limits<float>::quiet_NaN(); check(!surface.standable(point,transform),"NaN admitted");
    auto moved=transform; moved.scale[0]=2; check(!surface.standable(bank,moved),"unsupported transform admitted");
    moved=transform; moved.rotation[3]=-1; check(surface.standable(bank,moved),"equivalent quaternion sign refused");
    // A bounding rectangle must not become coverage across banks/mesh holes.
    unsigned inside=0, outside=0;
    for (int x=-300;x<300;x+=5) for (int z=-300;z<300;z+=5) {
        if (surface.height_at(x,z)) ++inside; else ++outside;
    }
    check(inside>50 && outside>inside,"exact triangle coverage must retain outside/shore gaps");
    pam[0x800]^=1; nas_ice_movement::Surface altered;
    check(!altered.initialize(pam),"changed surface data admitted");
    check(!altered.initialize(std::span{pam}.first(100)),"truncated surface admitted");
    for (const auto requested : {IceCover::open,IceCover::thin,IceCover::thick,IceCover::solid})
        for (const auto resident : {IceCover::open,IceCover::thin,IceCover::thick,IceCover::solid})
            check(nas_ice_movement::firm_requested_and_resident(requested,resident)
                == ((requested==IceCover::thick || requested==IceCover::solid)
                    && (resident==IceCover::thick || resident==IceCover::solid)),
                "open/thin requests and pending freezes must preserve the natural water response");
    check(!nas_ice_movement::firm_requested_and_resident({},IceCover::thick)
        && !nas_ice_movement::firm_requested_and_resident(IceCover::thick,{}),"unknown cover admitted");
    unsigned predicates=0;
    bool completed=true, read_ok=true;
    const auto invoke=[&] {
        native_last_error=19; const auto before=calls;
        const auto value=nas_ice_movement::forward(original,0x12345,bank.data(),
            [&](void* dst,std::uintptr_t src,std::size_t count) { if (!read_ok) return false; std::memcpy(dst,reinterpret_cast<const void*>(src),count); native_last_error=77; return true; },
            [&](const auto& xyz) { ++predicates; native_last_error=99; return completed && surface.standable(xyz,transform); },
            [] { return native_last_error; },[](auto value) { native_last_error=value; });
        check(calls==before+1 && seen==0x12345 && seen_position==bank.data(),"natural receiver/XYZ/once forwarding lost");
        check(native_last_error==23,"forwarded native error state lost"); return value;
    };
    check(invoke()==0,"completed firm ice did not release water movement");
    completed=false; check(invoke()==1,"pending/open/thin/unowned ice must keep natural result");
    read_ok=false; const auto previous=predicates; check(invoke()==1 && predicates==previous,"unreadable coordinates reached predicate");
    read_ok=true; natural=0; check(invoke()==0 && predicates==previous,"native dry result must remain untouched");
    auto image=load(argv[2]);
    const auto read=[](void* data,std::uint64_t at,std::span<std::uint8_t> to) noexcept -> std::size_t {
        const auto& b=*static_cast<std::vector<std::uint8_t>*>(data);
        if (at<0x140000000 || at-0x140000000>b.size() || to.size()>b.size()-(at-0x140000000)) return 0;
        std::memcpy(to.data(),b.data()+at-0x140000000,to.size()); return to.size();
    };
    check(matches_nas_ice_movement(0x140000000,read,&image),"typed current native chain refused");
    check(!matches_nas_ice_movement(0x140000001,read,&image),"wrong image base admitted");
    const std::array<std::pair<std::size_t,std::size_t>,7> ranges{{{0x25987bf,10},{0x5f0ff00,8},{0x5f0ff98,8},
        {0x2567c97,10},{0x259898d,15},{0x21baa90,605},{0x32c5c40,38}}};
    unsigned refused=0;
    for (const auto [at,count] : ranges) for (std::size_t i=0;i<count;++i) {
        image[at+i]^=1; check(!matches_nas_ice_movement(0x140000000,read,&image),"altered native instruction/slot admitted");
        image[at+i]^=1; ++refused;
    }
    std::cout<<"Exact Nas geometry/height/banks, once-forwarding/native error and "<<refused<<" native-byte refusals passed.\n";
} catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
