#include "native_snow_weather.hpp"
#include "climate_grid.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>

namespace {
using namespace pywel;
constexpr std::uint64_t image = 0x140000000;
constexpr auto build = AlmanacGameBuild::steam_26776744;

void check(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
std::vector<std::uint8_t> file(const char* name) {
    std::ifstream input(name, std::ios::binary);
    check(input.good(), "missing fixture");
    return {std::istreambuf_iterator<char>(input), {}};
}

struct Frame {
    std::map<std::uint64_t,std::vector<std::uint8_t>> blocks;
    std::uint64_t change_on_second{};
    int reads{};
    template<class T> void put(std::uint64_t address, const T& value) {
        auto& block=blocks[address];
        block.resize(sizeof(T));
        std::memcpy(block.data(), &value, sizeof(T));
    }
    static std::size_t read(void* ctx, std::uint64_t address, std::span<std::uint8_t> out) noexcept {
        auto& frame=*static_cast<Frame*>(ctx);
        auto item=frame.blocks.find(address);
        if (item==frame.blocks.end() || item->second.size()!=out.size()) return 0;
        std::ranges::copy(item->second, out.begin());
        if (frame.change_on_second==address && ++frame.reads==2) out[0]^=1;
        return out.size();
    }
};

SnowRenderTemperatures verify_settings(Frame& f, const char* defaults_path) {
    const auto bytes=file(defaults_path);
    check(bytes.size()==16,"native default quartet size");
    constexpr auto slot=image+0x7245698;
    std::array<std::uint8_t,0xf4> settings{};
    for (unsigned i=0; i<4; ++i) std::copy_n(bytes.begin()+4*i,4,settings.begin()+0x50*i);
    f.put(slot,settings);
    auto read=[&] {return read_snow_render_temperatures(build,image,Frame::read,&f);};
    const auto t=read().value();
    check(t == SnowRenderTemperatures{-5,-20,-20,-30},"game settings refused or transposed");
    f.change_on_second=slot;
    check(!read(),"changing threshold accepted");
    f.change_on_second=0;
    const float custom=-29;
    std::memcpy(settings.data()+0xa0, &custom, 4);
    f.put(slot,settings);
    check(read()->depth_start==custom,"changed render setting replaced with a default");
    const float invalid=-19;
    std::memcpy(settings.data()+0xa0,&invalid,4);
    f.put(slot,settings);
    check(!read(),"overlapping slopes accepted");
    f.blocks[slot].pop_back();
    check(!read(),"partial threshold read accepted");
    return t;
}

LocalPrecipitation verify_weather(Frame& f) {
    constexpr std::uint64_t root=0x71000000,core=0x72000000,manager=0x73000000,layers=0x74000000;
    constexpr std::uint64_t weather=0x75000000,clock=0x76000000,atmosphere=0x77000000;
    f.put(image+0x61a2a88,image+0x7d8060);
    f.put(image+0x71662e0,root); f.put(root,image+0x61a2a28); f.put(root+0x60,core);
    f.put(core+0xf70,manager); f.put(manager+0x60,layers); f.put(manager+0x31,std::uint8_t{1});
    f.put(layers+0x20,weather); f.put(weather+0x15,std::uint8_t{0});
    f.put(weather+0x16c,std::array<float,2>{1,0.5f});
    auto read=[&] {return read_local_precipitation(build,image,Frame::read,&f);};
    const auto storm=read().value();
    check(storm==LocalPrecipitation{0.5f,1},"direct rain/snow channels incorrect");
    f.put(manager+0x31,std::uint8_t{0});
    check(!read(),"missing altitude was interpreted as clear or wet");
    f.put(manager+0x100,clock); f.put(clock+0xcc,125.0f);
    f.put(layers+0x28,atmosphere); f.put(atmosphere+0x15,std::uint8_t{0}); f.put(atmosphere+0xbc,100.0f);
    check(read()==LocalPrecipitation{0.25f,0.5f},"incorrect cloud-height fade");
    f.put(clock+0xcc,175.0f);
    check(read()==LocalPrecipitation{0,0},"above-cloud weather should be clear");
    f.change_on_second=weather+0x16c; f.reads=0;
    check(!read(),"mixed weather frames accepted");
    f.change_on_second=0;
    f.put(weather+0x15,std::uint8_t{1});
    check(!read(),"retired weather accepted");
    f.put(weather+0x15,std::uint8_t{0});
    f.put(root,image+0x61a2a20);
    check(!read(),"unrelated root accepted");
    check(!read_local_precipitation(AlmanacGameBuild::steam_26636972,image,Frame::read,&f),"wrong build accepted");
    return storm;
}

void replay(const char* const* paths, SnowRenderTemperatures t, LocalPrecipitation storm) {
    const auto stock=file(paths[0]), caps=file(paths[1]), prior=file(paths[2]), reference=file(paths[3]);
    const auto words=decode_climate_grid(stock).value();
    check(caps.size()==climate_texels,"bad cap map");
    const auto time = [](std::uint32_t day, std::uint32_t hour) {
        const NativeFieldState state{{1, 3},0x18};
        const std::array<std::uint32_t,8> parts{day,hour,0,42,256};
        return FieldClockInstant::capture({state,state,state.identity,
            {reinterpret_cast<const std::uint8_t*>(parts.data()),sizeof(parts)}}).value();
    };
    const auto start=time(91,18), after_storm=time(91,23), thaw=time(92,23);
    auto pack=RegionalSnow::restore(prior,start,0.92).value();
    std::vector<float> temp;
    temp.reserve(words.size());
    for (auto w:words) temp.push_back(std::clamp(float(w>>24)*(100.0f/255.0f)-50-22,-50.0f,50.0f));
    // Five hours of the captured intensities is an imposed offline scenario.
    check(pack.advance(start,after_storm,SnowWeatherInterval{temp,storm.snow}),"winter interval refused");
    std::vector<RegionClimate> regions(climate_texels,RegionClimate::unknown);
    for (unsigned y=307;y<316;++y)
        for (unsigned x=125;x<134;++x) regions[(511-y)*512+x]=RegionClimate::temperate;
    auto render=[&] {return regional_snow_texture(stock,pack,regions,caps,temp,true,t).value();};
    check(render()==reference,"Nas display differs from the independent native-default reference");
    ClimateUploadObservation original{"0002/texture/climate_texture_1.dds",ClimateUploadFormat::rgba8,
        512,512,1,0,0,2048,std::span(stock).subspan(128)};
    auto transfer=[&](FieldClockInstant stamp) {
        return pack.prepare_transfer(stamp,stock,original,regions,caps,temp,true,t);
    };
    const auto frozen=transfer(after_storm).value();
    check(frozen.cpu_words==decode_climate_grid(reference).value()
          && std::ranges::equal(frozen.rgba_rows,std::span(reference).subspan(128)),
          "prepared CPU and renderer maps differ");
    check(!transfer(start),"stale snow map prepared");
    original.asset="unrelated.dds";
    check(!transfer(after_storm),"foreign original upload accepted");
    original.asset="0002/texture/climate_texture_1.dds";
    // Set both thresholds between two DDS temperature codes, closer to the colder one.
    // A fully covered, depth-capped settlement must round to the warmer code.
    t.cover_full=t.depth_start=-20.1f;
    const auto covered=render();
    std::size_t checked=0;
    for (std::size_t i=0;i<words.size();++i) {
        if (regions[i]!=RegionClimate::temperate || caps[i]!=0 || pack.layers()[i].ground_cover!=1) continue;
        const auto p=128+4*((511-i/512)*512+i%512);
        if (stock[p]<77) continue;
        check(covered[p]==77,"shallow snow rounded into the deep range");
        ++checked;
    }
    check(checked!=0,"no fully covered settlement was exercised");
    std::fill(temp.begin(),temp.end(),16.0f);
    check(pack.advance(after_storm,thaw,SnowWeatherInterval{temp,0}) && render()==stock,"thaw did not restore stock");
    const auto melted=transfer(thaw).value();
    check(melted.cpu_words==words && std::ranges::equal(melted.rgba_rows,std::span(stock).subspan(128)),
          "stale CPU or graphics snow after thaw");
    std::cout<<"Current native settings matched the Nas DDS reference; checked "<<checked
             <<" fully covered settlement texels at a fractional threshold. Thaw matched stock.\n";
}
} // namespace

int main(int argc,char** argv) {
    check(argc==6,"expected native default quartet, stock DDS, cap map, retained snow and reference DDS");
    Frame f;
    const auto t=verify_settings(f,argv[1]);
    const auto storm=verify_weather(f);
    replay(argv+2,t,storm);
    std::cout<<"Native snow and precipitation checks passed.\n";
}
