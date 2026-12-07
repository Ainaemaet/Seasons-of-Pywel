#include "native_snow_weather.hpp"
#include "climate_grid.hpp"
#include "native_season_sampler.hpp"
#include "nas_water_assets.hpp"
#ifdef PYWEL_TEST_ARCHIVE_STARTUP
#include "nas_water_startup_windows.hpp"
#include "nas_water_resources_windows.hpp"
#endif

#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <fstream>
#include <iostream>
#include <initializer_list>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>

namespace {
using namespace pywel;
constexpr std::uint64_t image = 0x140000000;
struct WeatherFixtureLayout {
    AlmanacGameBuild build;
    std::uint32_t thresholds, global, root_table, core_getter, manager_slot, climate_table;
    std::uint32_t layers_table, primary_weather_table, weather_table, reference_table, graphics_table, default_ref;
};
constexpr WeatherFixtureLayout retained_weather{
    AlmanacGameBuild::steam_26776744, 0x7245698, 0x71662e0, 0x61a2a28, 0x7d8060, 0xf70, 0x5f19db0,
    0x6139228, 0x61399f8, 0x61378d0, 0x60763e8, 0x61b4bc8, 0x757bcc0
};
constexpr WeatherFixtureLayout current_weather{
    AlmanacGameBuild::steam_27031466, 0x73eaf78, 0x730a228, 0x632e2d8, 0x8105d0, 0xf48, 0x60a6830,
    0x62c6f98, 0x62c4958, 0x62c4950, 0x6202778, 0x6340108, 0x77235c0
};

void check(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
std::vector<std::uint8_t> file(const char* name) {
    std::ifstream input(name, std::ios::binary);
    check(input.good(), "missing fixture");
    return {std::istreambuf_iterator<char>(input), {}};
}

void write_terrain_replay(const std::string& path, std::initializer_list<const NasSnowTextureRows*> frames) {
    std::ofstream replay(path,std::ios::binary);
    for (const auto* rows : frames) {
        for (std::size_t i=0;i<rows->rgba.size();++i) {
            replay.put(rows->covered[i] ? 1 : 0);
            replay.write(reinterpret_cast<const char*>(rows->rgba[i].data()),4);
        }
    }
    replay.close();
    check(replay.good(),"could not save the software-renderer replay");
}

struct Frame {
    std::map<std::uint64_t,std::vector<std::uint8_t>> blocks;
    std::uint64_t change_on_second{};
    int reads{};
    std::size_t change_byte{};
    std::uint8_t change_mask{1};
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
        if (frame.change_on_second==address && ++frame.reads==2) out[frame.change_byte]^=frame.change_mask;
        return out.size();
    }
};

SnowRenderTemperatures verify_settings(Frame& f, const char* defaults_path, const WeatherFixtureLayout& profile) {
    const auto bytes=file(defaults_path);
    check(bytes.size()==16,"native default quartet size");
    const auto slot = image + profile.thresholds;
    std::array<std::uint8_t,0xf4> settings{};
    for (unsigned i=0; i<4; ++i) std::copy_n(bytes.begin()+4*i,4,settings.begin()+0x50*i);
    f.put(slot,settings);
    auto read=[&] {return read_snow_render_temperatures(profile.build,image,Frame::read,&f);};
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
    for (unsigned i=0; i<4; ++i) std::copy_n(bytes.begin()+4*i,4,settings.begin()+0x50*i);
    f.put(slot,settings);
    return t;
}

LocalPrecipitation verify_weather(Frame& f, const WeatherFixtureLayout& profile) {
    constexpr std::uint64_t root=0x71000000,core=0x72000000,manager=0x73000000,layers=0x74000000;
    constexpr std::uint64_t weather=0x75000000,clock=0x76000000,atmosphere=0x77000000;
    f.put(image+profile.root_table+0x60,image+profile.core_getter);
    f.put(image+profile.global,root); f.put(root,image+profile.root_table); f.put(root+0x60,core);
    f.put(core+profile.manager_slot,manager); f.put(manager+0x60,layers); f.put(manager+0x31,std::uint8_t{1});
    f.put(layers+0x20,weather); f.put(weather+0x15,std::uint8_t{0});
    f.put(weather+0x16c,std::array<float,2>{1,0.5f});
    auto read=[&] {return read_local_precipitation(profile.build,image,Frame::read,&f);};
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
    f.put(root,image+profile.root_table-8);
    check(!read(),"unrelated root accepted");
    check(!read_local_precipitation(AlmanacGameBuild::steam_26636972,image,Frame::read,&f),"wrong build accepted");
    return storm;
}

void verify_particle_route(AlmanacGameBuild build)
{
    const bool patch_206 = build == AlmanacGameBuild::steam_27031466;
    Frame f;
    const std::array<std::uint8_t,17> update{0x40,0x53,0x48,0x81,0xec,0xc0,0,0,0,0xc5,0xf2,0x58,0x81,0xc8,0,0,0};
    const std::array<std::uint8_t,8> helper{0x48,0x8b,0xcb,0xe8,0x0f,0x04,0,0};
    const std::array<std::uint8_t,26> getter{0x48,0x8b,0x51,0x60,0x4c,0x8b,0xd1,0x48,0x85,0xd2,
        0xb9,0x48,0,0,0,0x48,0x8d,0x42,0x20,0x48,0x0f,0x44,0xc1,0x41,0x80,0x7a};
    const std::array<std::uint8_t,7> manager{
        0x48,0x8b,0x88,static_cast<std::uint8_t>(patch_206 ? 0x48 : 0x70),0x0f,0,0};
    const auto update_rva = patch_206 ? 0xefdc00u : 0xe9dd50u;
    const auto helper_rva = patch_206 ? 0xefe169u : 0xe9e2b9u;
    const auto rain_rva = patch_206 ? 0x42b5550u : 0x41471b0u;
    const auto snow_rva = patch_206 ? 0x42b5600u : 0x4147260u;
    f.put(image + update_rva, update);
    f.put(image + helper_rva, helper);
    f.put(image + rain_rva, getter);
    f.put(image + snow_rva, getter);
    f.put(image + rain_rva + 0x1f, std::array<std::uint8_t,7>{0x4d,0x8d,0x81,0x70,0x01,0,0});
    f.put(image + snow_rva + 0x1f, std::array<std::uint8_t,7>{0x4d,0x8d,0x81,0x6c,0x01,0,0});
    constexpr std::array retained_calls{
        std::pair{0xe9de21,0x032a938f}, std::pair{0xe9df49,0x032a9267}, std::pair{0xe9df9b,0x032a9215},
        std::pair{0xe9e219,0x032a8f97}, std::pair{0xe9e6ff,0x032a8ab1},
        std::pair{0xe9e0c4,0x032a919c}, std::pair{0xe9e158,0x032a9108}
    };
    constexpr std::array current_calls{
        std::pair{0xefdcd1,0x033b787f}, std::pair{0xefddf9,0x033b7757}, std::pair{0xefde4b,0x033b7705},
        std::pair{0xefe0c9,0x033b7487}, std::pair{0xefe5af,0x033b6fa1},
        std::pair{0xefdf74,0x033b768c}, std::pair{0xefe008,0x033b75f8}
    };
    const auto& calls = patch_206 ? current_calls : retained_calls;
    for (const auto [rva,displacement] : calls) {
        std::array<std::uint8_t,5> call{0xe8};
        std::memcpy(call.data()+1,&displacement,4);
        f.put(image+rva-5,call);
        f.put(image+rva-12,manager);
    }
    const auto matches = [&] { return matches_weather_effects(build, image, Frame::read, &f); };
    check(matches(),"qualified weather presentation route refused");
    const auto other = patch_206 ? AlmanacGameBuild::steam_26776744 : AlmanacGameBuild::steam_27031466;
    check(!matches_weather_effects(other,image,Frame::read,&f),"another build admitted the current weather route");
    const auto* sites = precipitation_effect_sites(build);
    check(sites && sites->rain_getter == rain_rva && sites->snow_getter == snow_rva,
          "the selected getter pair differs from its native calls");
    for (std::size_t index = 0; index < calls.size(); ++index) {
        const auto caller = image + calls[index].first;
        const auto channel = index < 5 ? PrecipitationChannel::rain : PrecipitationChannel::snow;
        const auto wrong = index < 5 ? PrecipitationChannel::snow : PrecipitationChannel::rain;
        check(sites->permits(image,caller,channel) && !sites->permits(image,caller,wrong)
              && !sites->permits(image,caller-1,channel), "a weather query admitted the wrong return or channel");
    }
    if (patch_206) {
        check(!sites->permits(image,image+0xefd93e,PrecipitationChannel::rain)
              && !sites->permits(image,image+0xf030d6,PrecipitationChannel::rain),
              "unrelated consumers of the 2.06 rain getter were admitted");
    }
    for (const auto address : {image + helper_rva, image + calls.back().first - 5, image + snow_rva + 0x1f}) {
        f.blocks[address].back() ^= 1u;
        check(!matches(),"partly matching weather presentation route accepted");
        f.blocks[address].back() ^= 1u;
    }
    f.blocks[image + calls[4].first - 5].pop_back();
    check(!matches(),"partial read qualified the rain helper");
    if (patch_206) {
        std::cout << "2.06 particle route passed all seven effect calls and refused unrelated rain consumers.\n";
    }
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
    auto render=[&] {return regional_snow_texture(stock,pack,regions,caps,temp,t).value();};
    check(render()==reference,"Nas display differs from the independent native-default reference");
    ClimateUploadObservation original{"0002/texture/climate_texture_1.dds",ClimateUploadFormat::rgba8,
        512,512,1,0,0,2048,std::span(stock).subspan(128)};
    auto transfer=[&](FieldClockInstant stamp) {
        return pack.prepare_transfer(stamp,stock,original,regions,caps,temp,t);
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

void local_weather_route(Frame& f, std::span<const std::uint8_t> stock, const char* caps_path,
                         SnowRenderTemperatures thresholds, std::span<const std::uint32_t> stock_words,
                         const WeatherFixtureLayout& profile,
                         std::span<const std::uint16_t> elevations = {}, const char* renderer_replay = nullptr,
                         const char* fixed_replay = nullptr) {
    const auto build = profile.build;
    constexpr std::uint64_t root=0x71000000, manager=0x73000000, weather=0x75000000, clock=0x76000000;
    constexpr std::uint64_t map=0x78000000, name=0x79000000, text=0x7a000000;
    constexpr char climate_name[] = "texture/climate_texture_1.dds";
    std::array<std::uint8_t,64> object{};
    auto put = [&](std::size_t at, auto value) { std::memcpy(object.data()+at,&value,sizeof(value)); };
    put(0,image + profile.climate_table);
    put(0x18,std::uint64_t{0x7b000000});
    put(0x20,static_cast<std::uint32_t>(climate_texels));
    put(0x28,name); put(0x30,80.0f); put(0x34,80.0f);
    put(0x38,512u); put(0x3c,512u);
    f.put(root,image+profile.root_table); f.put(manager+0xd8,map);
    f.put(map,object); f.put(name,text); f.put(text,climate_name);
    constexpr std::uint64_t layer_table=0x74000000, named_reference=weather+0x18;
    constexpr std::uint64_t outer=0x80000000, inner=0x81000000, resource=0x82000000;
    std::array<std::uint8_t,0x38> ref{}, owner{};
    std::array<std::uint8_t,0x108> graphics{};
    const auto pointer = [](auto& bytes, std::size_t offset, std::uint64_t value) {
        std::memcpy(bytes.data()+offset,&value,sizeof(value));
    };
    pointer(ref,0,image+profile.reference_table);
    pointer(ref,0x28,name); pointer(ref,0x30,outer); pointer(owner,0x30,inner);
    pointer(graphics,0,image+profile.graphics_table); pointer(graphics,0x10,outer);
    pointer(graphics,0x100,resource); graphics[0xae]=1;
    const auto put_layer = [&](std::uint64_t node) {
        f.put(node-0x28,image+profile.primary_weather_table);
        f.put(node,image+profile.weather_table);
        f.put(node+0x15,std::uint8_t{0});
        f.put(node+0x18,ref);
    };
    put_layer(weather);
    f.put(layer_table,image+profile.layers_table);
    f.put(outer,owner); f.put(inner,graphics);
    // Even a fully resolved copy of the reflection default cannot qualify an inactive layer.
    f.put(image+profile.default_ref,ref);
    auto named = [&]{ return read_resident_climate_texture(build,image,Frame::read,&f); };
    const ActiveWeatherLayer world{root,0x72000000,manager,layer_table,weather};
    check(named()==ResidentClimateTexture{world,name,text,outer,inner,resource},"active terrain resource route");
    for (const auto [address,offset] : std::array<std::pair<std::uint64_t,std::size_t>,12>{{
        {root,0},{layer_table,0},{weather-0x28,0},{weather,0},{weather+0x15,0},
        {named_reference,0},{named_reference,0x28},{named_reference,0x30},{outer,0x30},{inner,0},{inner,0x10},{inner,0xae}}}) {
        f.blocks[address][offset]^=1;
        check(!named(),"invalid or incomplete terrain texture accepted");
        f.blocks[address][offset]^=1;
    }
    f.change_on_second=inner; f.reads=0; f.change_byte=0x100;
    check(!named(),"terrain resource replaced during capture");
    // A replacement world layer can legally resolve the very same graphics resource.
    put_layer(weather+0x100);
    f.change_on_second=layer_table+0x20; f.change_byte=1; f.reads=0;
    check(!named(),"replacement weather layer accepted because its texture was shared");
    f.change_on_second=0;
    f.put(layer_table+0x20,std::uint64_t{0});
    check(!named(),"reflection default accepted without loaded weather");
    f.put(layer_table+0x20,weather);
    check(named().has_value(),"loaded weather did not recover");
    std::cout<<"Active weather texture passed: reflection default ignored; retiring and replaced layers rejected.\n";
    f.put(weather+0x128,std::uint8_t{1}); f.put(manager+0x31,std::uint8_t{0});
    f.put(weather+0x16c,std::array{1.0f,0.5f});
    auto locate = [&](float x, float z) { f.put(clock+0xc8,std::array{x,125.0f,z}); };
    constexpr std::size_t nas = 200*512+128, hernand = 207*512+123;
    std::vector<float> highs(climate_texels,-8.0f);
    highs[hernand] = 8.0f;
    auto read = [&] { return read_local_snow_weather(build,image,Frame::read,&f,highs); };
    locate(nas_water_authored_xz[0],nas_water_authored_xz[1]);
    if (build == AlmanacGameBuild::steam_27031466) {
        // Only the active route and the terrain owner are supplied. There is
        // no registry or clock record anywhere in this fixture.
        const ActiveClientField field{{0x85100000,0x85200000,0x85300000,0x85400000,0x85500000},0};
        const auto& [frame,controller,producer,wrapper,selection] = field.route;
        f.put(frame+0x1268,wrapper); f.put(frame+0x11c0,controller); f.put(frame+0x11a0,producer);
        f.put(controller+0x1b0,wrapper); f.put(controller+0x24c,steam_27031466_terminal_phase);
        f.put(producer+0x18,controller); f.put(producer+0x20,wrapper);
        f.put(producer+0x28,std::array<std::uint8_t,4>{1,0,0,0});
        f.put(wrapper,selection); f.put(selection,image+0x5b5cca0);
        f.put(selection+0x290,std::uint16_t{0}); f.put(selection+0x292,field.index);
        const auto capture = [&](NasTerrainCover cover, std::uint64_t revision, std::uint64_t target=0) {
            return read_nas_fixed_snow_rows(target ? target : resource,field,revision,stock_words,cover,image,Frame::read,&f);
        };
        const auto winter = capture(NasTerrainCover::fixed_winter,1);
        const auto summer = capture(NasTerrainCover::fixed_stock,2);
        const auto winter_again = capture(NasTerrainCover::fixed_winter,3);
        check(winter && summer && winter_again && winter->covered.count()==81
              && winter->stamp.revision==1 && summer->stamp.revision==2 && winter_again->stamp.revision==3
              && winter->covered==summer->covered && winter->rgba==winter_again->rgba,
              "fixed Winter to Summer to Winter failed on a single unregistered field");
        for (std::size_t i=0; i<winter->rgba.size(); ++i) {
            const auto y=winter->top+i/winter->side, x=winter->left+i%winter->side;
            const bool inside=y>=307 && y<316 && x>=125 && x<134;
            check(winter->covered[i]==inside,"fixed season escaped the accepted rectangle");
            if (!inside) continue;
            const auto original=stock.subspan(128+(y*climate_side+x)*4,4);
            check(std::ranges::equal(summer->rgba[i],original)
                  && winter->rgba[i][0]==std::max(0,int(original[0])-102)
                  && std::ranges::equal(std::span(winter->rgba[i]).subspan(1),original.subspan(1)),
                  "fixed season did not match the accepted cooling and exact stock restoration");
        }
        auto regional = *summer;
        regional.covered.reset();
        const auto kept = (307 - winter->top) * winter->side + 125 - winter->left;
        regional.covered.set(kept);
        regional.rgba[kept] = winter->rgba[kept];
        fill_nas_fixed_snow_rows(regional,stock_words,NasTerrainCover::regional);
        check(regional.covered==summer->covered && regional.rgba[kept]==winter->rgba[kept],
              "leaving fixed cover clobbered regional snow");
        check(!capture(NasTerrainCover::fixed_stock,4,resource+8),"foreign terrain texture accepted");
        f.put(selection+0x292,std::uint16_t{1});
        check(!capture(NasTerrainCover::fixed_stock,4),"a new field inherited old fixed terrain rows");
        f.put(selection+0x292,field.index);
        f.put(manager+0xd8,std::uint64_t{0});
        check(!capture(NasTerrainCover::fixed_stock,4),"an unloaded grid received fixed terrain rows");
        f.put(manager+0xd8,map);
        if (fixed_replay) write_terrain_replay(fixed_replay,{&*winter,&*summer,&*winter_again});
        std::cout << "Fixed Nas cover changed both ways without a registered time and preserved the terrain owner.\n";
    }
    auto river = read().value();
    check(river.cell==nas && river.precipitation==0.5f && river.day_high==-8, "Nas weather or XZ mapping");
    f.change_on_second=clock+0xc8; f.reads=0; f.change_byte=3; f.change_mask=0x80;
    check(!read(),"position crossed climate cells during capture");
    f.change_on_second=0;
    put(0x34,79.0f); f.put(map,object);
    check(!read(),"nonstandard climate grid spacing");
    put(0x34,80.0f); f.put(map,object);
    f.blocks[text][0]='x'; check(!read(),"another named climate grid"); f.put(text,climate_name);
    f.put(weather+0x128,std::uint8_t{0}); check(!read(),"disabled climate map route");
    f.put(weather+0x128,std::uint8_t{1}); f.put(manager+0x31,std::uint8_t{1});
    locate(-10610,-3880); // Inside the current field-name Hernand Castle bounds.
    auto town = read().value();
    check(town.cell==hernand && town.precipitation==1 && town.day_high==8,"Hernand direct weather");
    locate(-20480,0); check(!read(),"off-map position");
    check(climate_cell_at(-80.0f,0)==256*512+254 && climate_cell_at(-79.99f,0)==256*512+255,
          "native negative cell-edge convention");

    {
        CalendarSettings settings;
        settings.fixed_season = Season::winter;
        const auto winter = read_calendar(settings, 91).value();
        settings.fixed_season = Season::summer;
        const auto summer = read_calendar(settings, 91).value();
        std::vector<std::uint32_t> mild(climate_texels, 173u << 24);
        locate(nas_water_authored_xz[0], nas_water_authored_xz[1]);
        const auto project = [&](const SeasonReading& season, AlmanacGameBuild build_id) {
            return read_seasonal_particle_weather(build_id,image,Frame::read,&f,mild,season);
        };
        const auto projection = [&](const SeasonReading& season) { return project(season,build); };
        check(!projection(winter),"height-independent stock weather was converted");
        f.put(manager+0x31,std::uint8_t{0});
        f.put(weather+0x16c,std::array{0.0f,0.8f});
        auto projected=projection(winter);
        check(projected && projected->manager==manager && projected->amounts==LocalPrecipitation{0,0.4f},
              "seasonal cooling lost the altitude-faded rain strength");
        check(!projection(summer) && !project(winter, AlmanacGameBuild::steam_26636972),
              "summer or a foreign build changed stock precipitation");
        f.put(weather+0x16c,std::array{1.0f,0.8f});
        projected=projection(winter);
        check(projected && projected->amounts==LocalPrecipitation{0,0.5f},"snow and converted rain doubled the storm");
        f.put(clock+0xc8,std::array{nas_water_authored_xz[0],175.0f,nas_water_authored_xz[1]});
        check(!projection(winter),"the mod made snow above the game cloud fade");
        locate(nas_water_authored_xz[0],nas_water_authored_xz[1]);
        f.put(weather+0x128,std::uint8_t{0});
        check(!projection(winter),"inactive climate route changed particles");
        f.put(weather+0x128,std::uint8_t{1});
        f.put(weather+0x16c,std::array{0.5f,0.0f});
        check(!projection(winter),"native snow was replaced without rain");
        f.put(weather+0x16c,std::array{1.0f,0.5f});
        std::fill(mild.begin(), mild.end(), 100u<<24);
        check(!projection(winter),"stock freezing terrain was reinterpreted");
        f.put(manager+0x31,std::uint8_t{1});
        std::cout<<"Seasonal precipitation passed below freezing, with native passthrough for warm, dry and height-independent weather.\n";
    }

    auto time = [](unsigned minute, std::uint64_t generation = 1, unsigned ms = 0) {
        const NativeFieldState state{{generation,3},0x18};
        const std::array<std::uint32_t,8> parts{91,minute/60,minute%60,ms/1000,ms%1000};
        return FieldClockInstant::capture({state,state,state.identity,
            {reinterpret_cast<const std::uint8_t*>(parts.data()),sizeof(parts)}}).value();
    };
    // Once the regional high reaches 3 C, the retained warm melt calculation
    // gives the same answer for dry weather and rain. Compare both along a trip.
    for (const auto pace : {SnowPace::slow,SnowPace::normal,SnowPace::fast}) {
        for (const float rain : {0.0f,1.0f}) {
            auto local = RegionalSnow::start(time(0),0).value();
            LocalSnowReading snow{nas,-8,1,clock,map,0x7b000000,weather};
            for (unsigned m=0;m<=60;++m) check(local.observe_local(time(m),m+1,snow,pace),"cold replay");
            auto remote = local;
            snow.day_high=3;
            snow.precipitation=rain;
            auto elsewhere=snow;
            elsewhere.cell=hernand;
            elsewhere.day_high=-12;
            elsewhere.accumulate_here=false;
            auto other_high = [](std::size_t cell){return cell==nas ? 3.0f : -12.0f;};
            local.observe_local(time(60),63,snow,pace);
            remote.observe_local(time(60),63,elsewhere,pace,other_high);
            const auto before=remote.layers()[nas];
            for (unsigned ms=1;ms<=2000;++ms) {
                local.observe_local(time(60,1,ms),63+ms,snow,pace);
                remote.observe_local(time(60,1,ms),63+ms,elsewhere,pace,other_high);
            }
            const auto after=remote.layers()[nas];
            check(after.depth==local.layers()[nas].depth && after.ground_cover==local.layers()[nas].ground_cover
                  && after.depth<before.depth && after.ground_cover<before.ground_cover
                  && remote.layers()[hernand].ground_cover==0,"remote warm melt changed with camera, rain or tick precision");
            remote.observe_local(time(61),2064,elsewhere,pace,[](std::size_t){return 2.999f;});
            remote.observe_local(time(63),2065,elsewhere,pace,other_high); // fast-travel jump
            remote.observe_local(time(64),2067,elsewhere,pace,other_high); // changed profile
            ++elsewhere.words;
            remote.observe_local(time(65),2068,elsewhere,pace,other_high); // replaced climate map storage
            remote.observe_local(time(66),2069,std::nullopt,pace,other_high);
            remote.observe_local(time(67),2070,elsewhere,pace,other_high);
            check(remote.layers()[nas].depth==after.depth && remote.layers()[nas].ground_cover==after.ground_cover,
                  "remote snow aged through uncertain weather, field, calendar or travel");
        }
    }
    std::cout<<"Remote and local warm melt agreed at all three paces in rain and dry weather at millisecond cadence.\n";
    {
        // One 80-unit cell has a cold center and a warm eastern edge. Keep
        // the storm, field and calendar identical on all three approaches.
        const float cx = (128.0f - 255.5f) * 80;
        const float cz = (200.0f - 255.5f) * 80;
        std::vector<std::uint32_t> gradient(climate_texels, 110u << 24);
        gradient[nas+1] = 206u << 24;
        const SeasonReading spring{Season::spring, Season::spring, std::nullopt, 1.0f, 0.0f};
        auto one_hour = [&](float x, float z, const SeasonReading& season, std::span<const std::uint32_t> grid) {
            locate(x,z);
            FieldSnowSession session;
            RegisteredFieldDay field{{1,2,3,4,5},6,3,91,0};
            for (unsigned minute=0; minute<=60; ++minute) {
                field.millisecond_of_day=minute*60000;
                session.update(field,minute*250,1,season,grid,build,image,Frame::read,&f,SnowPace::normal, {});
            }
            return session;
        };
        for (const auto [dx, expected] : std::array{std::pair{0.f,0.2f}, std::pair{16.f,0.1f}, std::pair{32.f,0.f}}) {
            check(climate_cell_at(cx+dx,cz)==nas,"gradient fixture left the target cell");
            const auto session=one_hour(cx+dx,cz,spring,gradient);
            check(session.history() && std::abs(session.history()->layers()[nas].depth-expected)<1e-6f
                  && std::abs(session.history()->layers()[nas].ground_cover-expected*2.5f)<1e-6f,
                  "field snow used one temperature across a sloping climate cell");
            const auto rows=session.texture_rows(resource,1,15000,gradient,build,image,Frame::read,&f);
            constexpr auto pixel=(511-200-NasSnowTextureRows::top)*NasSnowTextureRows::side+128-NasSnowTextureRows::left;
            const float cover=expected*2.5f;
            check(rows && rows->covered[pixel] && rows->rgba[pixel][0]==snow_display_channel(110,{0,cover},thresholds)
                  && session.nearby_ground(1,15000)==SeasonalGroundSnow{static_cast<std::uint8_t>(cover*255+0.5f),0},
                  "gradient snowpack did not reach the terrain and local ground reading");
        }
        std::cout<<"One storm in one climate cell produced full buildup, half buildup and bare ground at three positions.\n";
        CalendarSettings fixed;
        fixed.fixed_season=Season::winter;
        const auto winter=read_calendar(fixed,91).value();
        constexpr auto bank=212*climate_side+117;
        std::array<NasSnowTextureRows,2> terrain;
        for (int i=0;i<2;++i) {
            const float x=-11080.0f-32*i, z=-3480.0f-32*i;
            auto high=sample_climate_day_high(stock_words,x,z).value();
            check(climate_cell_at(x,z)==bank && apply_season_to_day_high(high,winter,std::array{x,z})
                  && std::abs(high-(i ? -2.957f : 0.118f))<0.002f,"current Winter climate gradient");
            const auto session=one_hour(x,z,winter,stock_words);
            const float depth=i ? 0.2f : 0.1f;
            check(session.history() && std::abs(session.history()->layers()[bank].depth-depth)<1e-6f,
                  "current Winter map lost its below-freezing corner");
            terrain[i]=session.texture_rows(resource,1,15000,stock_words,build,image,Frame::read,&f).value();
        }
        constexpr auto bank_pixel=(511-212-NasSnowTextureRows::top)*NasSnowTextureRows::side;
        check(terrain[0].covered[bank_pixel] && terrain[1].covered[bank_pixel]
              && terrain[1].rgba[bank_pixel][0]<terrain[0].rgba[bank_pixel][0],"current Winter terrain lost its gradient");
        if (renderer_replay)
            write_terrain_replay(std::string(renderer_replay)+".winter-gradient",{&terrain[0],&terrain[1]});
        std::cout<<"Current Winter map: 0.118 C center and -2.957 C corner yielded different depth and terrain rows.\n";
    }
    {
        // Compare the same warm, previously snowy cell while standing still,
        // crossing its boundary repeatedly, or experiencing intermittent rain.
        LocalSnowReading here{nas,-8,1,clock,map,0x7b000000,weather};
        auto seed = RegionalSnow::start(time(0),0).value();
        for (unsigned minute=0; minute<=60; ++minute)
            check(seed.observe_local(time(minute),minute+1,here),"walking thaw seed");
        const auto seeded_depth = seed.layers()[nas].depth;
        auto steady = seed, walking = seed, showers = seed, colder = seed;
        here.day_high = 4;
        here.precipitation = 0;
        auto across = here;
        across.cell = nas+1;
        across.day_high = -8;
        auto warm_high = [&](std::size_t cell){return cell==nas ? here.day_high : across.day_high;};
        auto cool_high = [](std::size_t){return 2.99f;};
        auto cool = here;
        cool.day_high = 2.99f;
        for (unsigned minute=60; minute<=120; ++minute) {
            const auto ordinal = minute+3; // first pair after a profile change has no elapsed history
            auto wet = here;
            wet.precipitation = static_cast<float>(minute%2);
            check(steady.observe_local(time(minute),ordinal,here),"standing thaw");
            check(walking.observe_local(time(minute),ordinal,minute%2 ? across : here,SnowPace::normal,warm_high),"walking thaw");
            check(showers.observe_local(time(minute),ordinal,wet),"shower thaw");
            check(colder.observe_local(time(minute),ordinal,minute%2 ? across : cool,SnowPace::normal,cool_high),"cold control");
        }
        const auto expected = steady.layers()[nas];
        check(std::abs(expected.depth-(seeded_depth-0.1f))<1e-6f,"4 C reference lost the retained hourly rate");
        std::cout<<"One-hour Nas thaw depths: standing "<<expected.depth<<", walking "<<walking.layers()[nas].depth
                 <<", passing showers "<<showers.layers()[nas].depth<<"\n";
        for (const auto* run : {&walking,&showers}) {
            const auto actual = run->layers()[nas];
            check(actual.depth == expected.depth && actual.ground_cover == expected.ground_cover,
                  "movement or changing rain lost a warm interval at Nas");
        }
        check(colder.layers()[nas].depth==seeded_depth && walking.layers()[across.cell].ground_cover==0,
              "a crossing inferred cold weather history");
        auto arrival = seed;
        arrival.observe_local(time(60),63,across,SnowPace::normal,warm_high);
        auto cold_arrival=arrival;
        cold_arrival.observe_local(time(61),64,here,SnowPace::normal,cool_high);
        check(cold_arrival.layers()[nas].depth==seeded_depth,"arrival melted without a warm regional high");
        arrival.observe_local(time(61),64,here,SnowPace::normal,[](std::size_t){return 5.0f;});
        check(std::abs(arrival.layers()[nas].depth-(seeded_depth-0.1f/60))<1e-6f,
              "warm arrival did not use the cooler of local and regional temperatures");
    }
    auto pack = RegionalSnow::start(time(0),0).value();
    const auto caps=file(caps_path);
    const ClimateUploadObservation original{"0002/texture/climate_texture_1.dds",ClimateUploadFormat::rgba8,
        512,512,1,0,0,2048,std::span(stock).subspan(128)};
    const std::vector<RegionClimate> regions(climate_texels,RegionClimate::temperate);
    {
        FieldSnowSession session;
        RegisteredFieldDay field{{1,2,3,4,5},6,3,91,0};
        CalendarSettings settings;
        settings.fixed_season = Season::winter;
        auto season = read_calendar(settings, field.day);
        std::uint64_t revision = 0;
        auto frame = [&](std::uint64_t wall, std::uint32_t ms, std::span<const std::uint32_t> words) {
            field.millisecond_of_day = ms;
            session.update(field, wall, revision, season, words, build, image, Frame::read, &f, settings.snow_pace, {});
        };
        locate(nas_water_authored_xz[0],nas_water_authored_xz[1]);
        settings.snow_pace = SnowPace::slow;
        for (unsigned m=0; m<=60; ++m) frame(250*m,60000*m,stock_words);
        const auto slow = session.history()->layers()[nas];
        check(std::abs(slow.depth - 1.0f/7.5f) < 1e-5f, "slow buildup did not reach the field session");
        settings.snow_pace = SnowPace::fast;
        ++revision;
        frame(15010,3600000,stock_words);
        check(session.history()->layers()[nas].depth == slow.depth, "pace change rewrote accumulated snow");
        for (unsigned m=61; m<=120; ++m) frame(10+250*m,60000*m,stock_words);
        const auto fast = session.history()->layers()[nas];
        check(std::abs(fast.depth - slow.depth - 1.0f/3.5f) < 1e-5f, "fast buildup did not reach the field session");
        settings.fixed_season = Season::summer;
        settings.snow_pace = SnowPace::slow;
        season = read_calendar(settings,field.day);
        ++revision;
        frame(30020,7200000,stock_words);
        for (unsigned m=121; m<=126; ++m) frame(20+250*m,60000*m,stock_words);
        const auto slow_thaw = session.history()->layers()[nas];
        settings.snow_pace = SnowPace::fast;
        ++revision;
        frame(31530,7560000,stock_words);
        for (unsigned m=127; m<=132; ++m) frame(30+250*m,60000*m,stock_words);
        const auto fast_thaw = session.history()->layers()[nas];
        check(slow_thaw.depth < fast.depth && slow_thaw.ground_cover < fast.ground_cover
              && std::abs(slow_thaw.depth - fast_thaw.depth - 4*(fast.depth - slow_thaw.depth)) < 1e-5f
              && std::abs(slow_thaw.ground_cover - fast_thaw.ground_cover - 4*(fast.ground_cover - slow_thaw.ground_cover)) < 1e-5f,
              "equal thaw intervals did not respect the saved slow and fast rates");
        for (unsigned m=133; m<=240; ++m) frame(30+250*m,60000*m,stock_words);
        check(session.history()->layers()[nas].depth == 0 && session.history()->layers()[nas].ground_cover < fast.ground_cover,
              "fast melt failed to reduce existing snow");
        std::cout << "Nas snow pace replay passed: preserved depth across saves, Slow/Fast buildup and fourfold melt difference.\n";
        session.clear();
        settings.fixed_season = Season::winter;
        settings.snow_pace = SnowPace::normal;
        season = read_calendar(settings,field.day);
        revision = 0;
        frame(0,0,{});
        check(!session.history(),"missing stock started a snowpack");
        for (unsigned minute=0; minute<=120; ++minute) frame(250+250*minute,minute*60000,stock_words);
        const auto position = session.position_sample().value();
        check(position.world == world && position.map == map && position.cell == nas
              && position.xz == nas_water_authored_xz, "Nas cadence input lost its location or layer");
        {
            const auto resident = named().value();
            NasSnowCadence watch;
            auto feed = [&](unsigned tick, const NasSnowPosition& at, const ResidentClimateTexture& owner,
                            std::uint64_t rev = 0, std::uint64_t gen = 1) {
                return watch.sample(at, owner, time(0, gen, 250*tick), rev, 250*tick);
            };
            auto near = position;
            near.xz[0] += 0.25f;
            near.snow_byte ^= 1;
            for (unsigned tick=0; tick<40; ++tick) {
                check(!feed(tick,tick%2 ? near : position,resident),"early stationary report");
                watch.command(resident.resource+8,NasSnowCadence::upload);
            }
            check(feed(40,position,resident)==NasSnowCadence::changed,"missed change and return, or counted another texture");
            watch.command(resident.resource,NasSnowCadence::upload);
            watch.command(resident.resource,NasSnowCadence::shader_transition);
            for (unsigned tick=41; tick<80; ++tick) check(!feed(tick,position,resident),"early second report");
            check(feed(80,position,resident)==(NasSnowCadence::upload|NasSnowCadence::shader_transition),
                  "same-position observation lost graphics activity");
            for (unsigned which=0; which<8; ++which) {
                watch.clear();
                for (unsigned tick=0; tick<40; ++tick) feed(tick,position,resident);
                auto moved = position;
                auto other = resident;
                if (which==0) moved.xz[0] += 1;
                if (which==1) ++other.owner; // replacement can retain the same GPU address
                if (which==2) ++moved.words;
                if (which==3) watch.clear();
                const auto final_time = time(0,which==4 ? 2 : 1,which==5 ? 9750 : 10000);
                check(!watch.sample(moved,other,final_time,which==6 ? 1 : 0,which==7 ? 11000 : 10000),
                      "movement, owner change, pause, profile change or frame gap produced a stationary report");
            }
            std::cout<<"Nas cadence replay passed: steady position, command isolation, return to baseline and interrupted windows.\n";
        }
        const auto layers = [&] { return session.history()->layers()[nas]; };
        check(session.history() && std::abs(layers().depth - 0.4f) < 1e-5f && layers().ground_cover == 1,
              "original Nas grid and fixed Winter did not accumulate two hours of snow");
        const auto covered = session.history()->prepare_transfer(*session.sample_time(), stock, original, regions,
            caps, highs, thresholds);
        check(covered && covered->cpu_words[nas] != stock_words[nas], "registered time failed paired snow transfer");
        constexpr float cx = -10200.0f, cz = -4440.0f; // Center of Nas cell (128,200).
        constexpr std::uint64_t storage = 0x7b000000;
        const auto query = [&](float x, float z, std::uint64_t wall, std::uint64_t rev,
                               std::uint64_t backing, float seasonal_offset) {
            const auto base = sample_climate_day_high(stock_words,x,z).value();
            return session.snow_sample(map,backing,rev,wall,stock_words,x,z,base+0.75f,base+0.75f+seasonal_offset);
        };
        const auto cooked = sample_climate_day_high(covered->cpu_words,cx,cz).value();
        const auto texture = [&](std::uint64_t wall) {
            return session.texture_rows(resource,revision,wall,stock_words,build,image,Frame::read,&f);
        };
        const auto verify_pixel = [&](const NasSnowTextureRows& patch, unsigned col, unsigned cpu_row,
                                      std::span<const std::uint8_t> rgba) {
            const auto file_row = climate_side-1-cpu_row;
            const auto idx = (file_row-patch.top)*patch.side+col-patch.left;
            check(patch.covered.count()==1 && patch.covered[idx]
                  && std::ranges::equal(patch.rgba[idx],rgba.subspan((file_row*512+col)*4,4)),
                  "render patch touched a neighbor, wrong row or climate channel");
        };
        const auto bank_rows = texture(30250).value();
        verify_pixel(bank_rows,128,200,covered->rgba_rows);
        const auto bank_pixel = (climate_side - 1 - 200 - bank_rows.top) * bank_rows.side + 128 - bank_rows.left;
        check(bank_rows.player_cell == bank_pixel && bank_rows.covers_player_cell(),
              "the same-bank sample must name the actual DDS-order player pixel");
        f.put(layer_table+0x20,weather+0x100);
        f.put(weather+0x100+0x128,std::uint8_t{1});
        f.put(weather+0x100+0x16c,std::array{1.0f,0.5f});
        check(named()->world.weather==weather+0x100 && read().has_value() && !texture(30250),
              "an active replacement weather layer reused snow rows sampled from its predecessor");
        f.put(layer_table+0x20,weather);
        check(!texture(30751) && !session.texture_rows(resource+8,revision,30250,stock_words,build,image,Frame::read,&f),
              "stale or foreign destination received snow rows");
        put(0x18,storage+8); f.put(map,object);
        check(!texture(30250),"reallocated CPU map received old terrain rows"); put(0x18,storage); f.put(map,object);
        struct GridReplacement {
            Frame& frame;
            std::vector<std::uint8_t>& block;
            std::vector<std::uint8_t> next;
            std::uint64_t graphics;
            unsigned reads;

            static std::size_t read(void* ctx, std::uint64_t address, std::span<std::uint8_t> out) noexcept {
                auto& change = *static_cast<GridReplacement*>(ctx);
                // The first two graphics reads capture the destination. A
                // third begins the final check after the weather was sampled.
                if (address == change.graphics && ++change.reads == 3) change.block.swap(change.next);
                return Frame::read(&change.frame,address,out);
            }
        };
        const auto captured_rows = texture(30250).value();
        check(captured_rows.stamp.grid_is_current(build,image,Frame::read,&f), "current snow upload has a qualified grid");
        const auto verify_grid_replacement = [&](std::uint64_t address, const auto& replacement, const char* why) {
            GridReplacement change{f,f.blocks.at(address),std::vector<std::uint8_t>(sizeof(replacement)),inner,0};
            std::memcpy(change.next.data(),&replacement,sizeof(replacement));
            const auto stale = session.texture_rows(resource,revision,30250,stock_words,
                build,image,GridReplacement::read,&change);
            check(change.reads >= 3,"the fixture did not replace the terrain during the final texture check");
            check(!stale,why);
            const auto same_texture = named();
            check(same_texture == captured_rows.stamp.texture
                  && captured_rows.stamp.matches(*same_texture,field,revision)
                  && !captured_rows.stamp.grid_is_current(build,image,Frame::read,&f),
                  "an acquired snow upload cannot reuse the same texture from a replaced grid");
            change.block.swap(change.next);
            check(captured_rows.stamp.grid_is_current(build,image,Frame::read,&f),
                  "the same grid and backing requalify the acquired upload");
            verify_pixel(texture(30250).value(),128,200,covered->rgba_rows);
        };
        constexpr auto replacement_map = map+0x100;
        f.put(replacement_map,object);
        verify_grid_replacement(manager+0xd8,replacement_map,
            "terrain grid change during the final texture check admitted stale snow rows");
        put(0x18,storage+8);
        verify_grid_replacement(map,object,"terrain word storage change admitted stale snow rows");
        put(0x18,storage);
        std::cout<<"Terrain rows and queued upload stamps refuse late grid or backing replacement.\n";
        check(std::abs(query(cx,cz,30250,revision,storage,-10).value()-cooked-0.75f)<1e-4f,
              "cover or depth sample disagreed with the DDS texel at a zero-depth settlement");
        const auto halfway = sample_climate_day_high(covered->cpu_words,cx+40,cz).value();
        check(std::abs(query(cx+40,cz,30250,revision,storage,-10).value()-halfway-0.75f+5)<1e-4f,
              "snow/bare boundary lost the untouched neighbor's seasonal input");
        check(!query(cx,cz,30751,revision,storage,-10) && !query(cx,cz,30250,revision+1,storage,-10)
              && !query(cx,cz,30250,revision,storage+4,-10)
              && !query(cx+200,cz,30250,revision,storage,-10), "stale or unobserved snow sample admitted");
        const auto at_winter = layers().depth;
        settings.fixed_season = Season::summer;
        season = read_calendar(settings, field.day);
        ++revision;
        frame(30251,7260000,stock_words);
        check(layers().depth == at_winter,"profile save aged through the season change");
        for (unsigned minute=122; minute<=210; ++minute) frame(30251+250*(minute-121),minute*60000,stock_words);
        check(layers().depth == 0,"Summer did not melt registered field snow");
        locate(-10610,-3880);
        frame(52751,12660000,stock_words);
        check(session.history()->layers()[hernand].depth == 0,"travel carried Nas accumulation into Hernand");
        const auto old = session.sample_time()->field();
        locate(nas_water_authored_xz[0],nas_water_authored_xz[1]);
        ++field.registration;
        frame(52752,12660000,stock_words);
        check(session.sample_time()->field() != old,"same index, new registration retained old field");
        const auto reselected = session.sample_time()->field();
        frame(52753,12659999,stock_words);
        check(session.sample_time()->field() != reselected,"sub-cadence rewind retained old field");
        const auto rewound = session.sample_time()->field();
        frame(53753,12659999,stock_words);
        check(session.sample_time()->field() != rewound,"unobserved frame gap retained potential old save");
        frame(53754,86400000,stock_words);
        check(!session.history() && !session.sample_time(),"invalid clock retained field history");
        check(!texture(53754),"retired field produced a terrain patch");
        check(!query(cx,cz,53754,revision,storage,-10),"retired field kept its snow presentation");
        // Exercise settlement fringes against the full-map transfer using the authentic caps.
        struct SnowSite { unsigned col, row, cap; };
        for (const auto [col,row,cap] : std::array<SnowSite,9>{{
                 {129,200,25}, {130,200,50}, {123,207,0}, {117,209,75}, {117,210,100},
                 {122,199,0}, {120,199,25}, {131,206,0}, {131,208,25}}}) {
            session = FieldSnowSession{}; // Each single-site survey starts with a fresh terrain texture.
            const float east = (static_cast<float>(col)-255.5f)*80;
            const float north = (static_cast<float>(row)-255.5f)*80;
            const auto cell = row*climate_side+col;
            field.day = 92;
            settings.fixed_season = Season::winter;
            season = read_calendar(settings,field.day);
            locate(east,north);
            for (unsigned m=0; m<=120; ++m) frame(60000+m*250,m*60000,stock_words);
            auto reference = highs;
            reference[cell] = sample_climate_day_high(stock_words,east,north).value();
            check(apply_season_to_day_high(reference[cell],*season,std::array{east,north}),"fringe Winter reference");
            const auto output = session.history()->prepare_transfer(*session.sample_time(),stock,original,regions,
                caps,reference,thresholds);
            const auto red = output->rgba_rows[((511-row)*512+col)*4];
            verify_pixel(texture(90000).value(),col,row,output->rgba_rows);
            check(caps[cell]==cap && red<stock_words[cell]>>24 && red==(output->cpu_words[cell]>>24)
                  && std::abs(query(east,north,90000,revision,storage,-10).value()-0.75f-
                      sample_climate_day_high(output->cpu_words,east,north).value())<1e-4f,"settlement fringe sample");
            const float encoded = red*(100.0f/255)-50;
            if (cap == 0 || cap >= 75)
                check(cap ? encoded < thresholds.depth_start : encoded >= thresholds.depth_start,
                      "settlements must have shallow cover and cold countryside can accumulate depth");
            const auto effective = regional_snow_cover(session.history()->layers()[cell], RegionClimate::temperate,
                reference[cell], static_cast<std::uint8_t>(cap)).value();
            const SeasonalGroundSnow expected{static_cast<std::uint8_t>(effective.ground_cover*255+0.5f),
                                             static_cast<std::uint8_t>(effective.depth*255+0.5f)};
            auto other_world = world;
            other_world.weather += 8;
            check(session.nearby_ground(revision,90000)==expected
                  && session.ground_at(world,map,storage,revision,90000,east,north)==expected,
                  "local reading disagreed with the settlement-capped terrain");
            check(!session.ground_at(other_world,map,storage,revision,90000,east,north)
                  && !session.ground_at(world,map+8,storage,revision,90000,east,north)
                  && !session.ground_at(world,map,storage+8,revision,90000,east,north)
                  && !session.nearby_ground(revision,90501) && !session.nearby_ground(revision+1,90000),
                  "stale or unrelated ground reading admitted");
            if (row >= 205 || col < 125) {
                check(!session.position_sample(),"Hernand produced a Nas diagnostic");
            }
            settings.fixed_season = Season::summer;
            season = read_calendar(settings,field.day);
            ++revision;
            for (unsigned m=121; m<=700; ++m) frame(60000+m*250,m*60000,stock_words);
            const float stock_high = sample_climate_day_high(stock_words,east,north).value();
            verify_pixel(texture(235000).value(),col,row,std::span(stock).subspan(128));
            check(session.history()->layers()[cell].ground_cover==0
                  && session.nearby_ground(revision,235000)==SeasonalGroundSnow{0,0}
                  && std::abs(query(east,north,235000,revision,storage,4).value()-stock_high-0.75f)<1e-4f,
                  "complete Summer thaw retained a display adjustment");
        }
        // Sample country and town in the same field. A nearby actor can stand in a different cell.
        session = FieldSnowSession{};
        settings.fixed_season = Season::winter;
        season = read_calendar(settings,field.day);
        ++revision;
        const auto center = [](unsigned index) { return (static_cast<float>(index)-255.5f)*80; };
        locate(center(117),center(210));
        for (unsigned m=0;m<=360;++m) frame(250*m,m*60000,stock_words);
        check(session.nearby_ground(revision,90000)==SeasonalGroundSnow{255,255},"full country depth missing");
        locate(center(123),center(207));
        for (unsigned m=361;m<=730;++m) frame(250*m,m*60000,stock_words);
        check(session.nearby_ground(revision,182500)==SeasonalGroundSnow{255,0}
              && session.ground_at(world,map,storage,revision,182500,center(117),center(210))==SeasonalGroundSnow{255,255}
              && !session.ground_at(world,map,storage,revision,182500,center(118),center(210)),
              "changing the camera mixed settlement, countryside or unobserved ground");
        // The river district stays loaded while the player waits in town. A warm
        // summer day melts the previous storm at both places, even if it is raining.
        const auto country = 210 * climate_side + 117;
        const auto deep_country = texture(182500).value();
        settings.fixed_season = Season::summer;
        season = read_calendar(settings,field.day);
        ++revision;
        frame(182750,731*60000,stock_words);
        const auto at_changeover = texture(182750).value();
        check(at_changeover.covered==deep_country.covered && at_changeover.rgba==deep_country.rgba
              && session.ground_at(world,map,storage,revision,182750,center(117),center(210))==SeasonalGroundSnow{255,255}
              && session.nearby_ground(revision,182750)==SeasonalGroundSnow{255,0},
              "Summer erased rural depth or changed the town cap before a warm interval");
        auto repeated_sample = session;
        repeated_sample.update(field,183000,revision,season,stock_words,build,image,Frame::read,&f,
                               settings.snow_pace,{});
        check(repeated_sample.owns_texture_rows(at_changeover.stamp),
              "a byte-identical paused terrain sample must preserve the recorded rows");
        auto walking_session = session;
        for (unsigned m=732;m<=791;++m) {
            locate(center(123),center(207));
            frame(250*m,m*60000,stock_words);
            locate(center(117+m%2),center(210));
            walking_session.update(field,250*m,revision,season,stock_words,build,image,Frame::read,&f,settings.snow_pace, {});
        }
        const auto thawing = session.history()->layers()[country];
        const auto partial_country = texture(197750).value();
        check(at_changeover.stamp.revision == partial_country.stamp.revision
              && partial_country.rgba != at_changeover.rgba
              && session.owns_texture_rows(partial_country.stamp)
              && !session.owns_texture_rows(at_changeover.stamp),
              "a newer sample must revoke changed snow rows even at the same calendar revision");
        std::cout<<"New terrain pixels revoke older snow rows within the same calendar revision.\n";
        const auto walking_rows = walking_session.texture_rows(resource,revision,197750,stock_words,build,image,Frame::read,&f).value();
        const auto country_pixel = (511-210-walking_rows.top)*walking_rows.side+117-walking_rows.left;
        const auto walking_thaw = walking_session.history()->layers()[country];
        check(walking_thaw.depth==thawing.depth && walking_thaw.ground_cover==thawing.ground_cover
              && walking_rows.covered[country_pixel] && walking_rows.rgba[country_pixel]==partial_country.rgba[country_pixel]
              && walking_session.ground_at(world,map,storage,revision,197750,center(117),center(210))
                 ==session.ground_at(world,map,storage,revision,197750,center(117),center(210)),
              "walking changed the rural snowpack, Almanac reading or terrain pixel during Summer thaw");
        check(thawing.ground_cover > 0 && thawing.ground_cover < 1 &&
              thawing.depth > 0 && thawing.depth < 1,"snow in the countryside did not melt while waiting in town");
        const auto rural_thaw = session.ground_at(world,map,storage,revision,197750,center(117),center(210));
        const auto town_thaw = session.nearby_ground(revision,197750);
        check(rural_thaw && rural_thaw->depth > 0 && rural_thaw->depth < 255
              && town_thaw && town_thaw->depth==0,
              "partial thaw lost rural depth or introduced depth in town");
        locate(center(140),center(210));  // The field is active, but this area has no seasonal terrain mask.
        for (unsigned m=792;m<=1430;++m) frame(250*m,m*60000,stock_words);
        check(!session.nearby_ground(revision,357500)
              && session.ground_at(world,map,storage,revision,357500,center(117),center(210))==SeasonalGroundSnow{0,0},
              "warm countryside retained the last storm until revisited");
        const auto bare_country = texture(357500).value();
        const auto original_red = stock_words[country]>>24;
        check(deep_country.rgba[country_pixel][0] < partial_country.rgba[country_pixel][0]
              && partial_country.rgba[country_pixel][0] < original_red && bare_country.covered[country_pixel]
              && bare_country.rgba[country_pixel][0]==original_red,"remote ground disagreed with terrain during thaw");
        if (renderer_replay)
            write_terrain_replay(std::string(renderer_replay)+".remote-thaw",
                                 {&deep_country,&at_changeover,&partial_country,&bare_country});
        std::cout<<"Displayed rural depth survived the season save, melted over time and restored stock terrain.\n";
        locate(center(117),center(210));
        frame(357750,1431*60000,stock_words);
        check(session.nearby_ground(revision,357750)==SeasonalGroundSnow{0,0},"returning resurrected melted snow");
        std::cout<<"Warm remote thaw passed: standing in town melted the previous rural storm and returning kept bare ground.\n";
        session.clear();
        check(!session.nearby_ground(revision,182500)
              && !session.ground_at(world,map,storage,revision,182500,center(117),center(210)),
              "retired field retained local ground");
        check(!session.owns_texture_rows(bare_country.stamp), "retired field kept the last terrain publication");
        std::cout<<"Local snow cover and depth passed: capped cells, field identity, camera travel and Summer thaw.\n";
        session = FieldSnowSession{};
        locate((132.0f-255.5f)*80,(210.0f-255.5f)*80);
        frame(245000,0,stock_words);
        check(!session.history() && !texture(245000),"unused corner of terrain rectangle acquired snow");
        session.clear();
        std::cout<<"Hernand Castle, Greymane Camp and Fort Anvil shallow cover, settlement fringes, countryside depth and stock thaw passed.\n";
        // Asymmetric rows detect a transpose or vertical mirror at the Nas boundary.
        locate(cx,(196.0f-255.5f)*80);
        frame(260000,0,stock_words);
        verify_pixel(texture(260000).value(),128,196,std::span(stock).subspan(128));
        locate(cx,(204.0f-255.5f)*80);
        frame(260250,60000,stock_words);
        const auto sparse=texture(260250).value();
        check(sparse.covered.count()==2,"travel filled unobserved cells between banks");
        for (const unsigned row : {196u,204u}) {
            const auto y=511u-row;
            const auto index=(y-sparse.top)*sparse.side+128-sparse.left;
            check(sparse.covered[index] && std::ranges::equal(sparse.rgba[index],
                std::span(stock).subspan(128+(y*512+128)*4,4)), "disconnected snow rows lost their terrain coordinates");
        }
        f.blocks[text][0]='x';
        check(!texture(260250),"another named texture received the terrain patch");
        f.put(text,climate_name);
        session.clear();
        std::cout<<"Named Nas terrain resource and sparse RGBA rows passed: owner replacement, boundaries and thaw.\n";
        std::cout<<"Native snow sample replay passed: settlement 0/25/50, blended bank, stock thaw, stale rejection.\n";
        std::cout<<"Registered field snow replay passed: stock to Winter accumulation, Summer melt, restart and reload.\n";
    }
    if (!elevations.empty()) {
        {
            // A dry Winter can have adjacent cold, marginal and warm texels.
            std::vector temperatures(stock_words.begin(), stock_words.end());
            constexpr unsigned row = 207, first = 123;
            for (const auto [column, red] : std::array<std::pair<unsigned, unsigned>, 3>{{
                     {first, 180}, {first+1, 192}, {first+2, 208}}}) {
                auto& word = temperatures[row * climate_side + column];
                word = (word & 0x00ffffffu) | (red << 24);
            }
            const auto center = [](unsigned cell) { return (static_cast<float>(cell) - 255.5f) * 80; };
            locate(center(first),center(row));
            f.put(weather+0x16c,std::array{0.0f,0.0f});
            CalendarSettings fixed;
            fixed.fixed_season = Season::winter;
            FieldSnowSession patch;
            const RegisteredFieldDay field{{1,2,3,4,5},6,3,1,0};
            patch.update(field,250,1,read_calendar(fixed,field.day),temperatures,build,image,
                         Frame::read,&f,SnowPace::normal,elevations);
            const auto ground = [&](unsigned column) {
                return patch.ground_at(world,map,0x7b000000,1,250,center(column),center(row));
            };
            const auto rows = patch.texture_rows(resource,1,250,temperatures,build,image,Frame::read,&f).value();
            const auto pixel = (511-row-rows.top)*rows.side+first-rows.left;
            check(ground(first)==SeasonalGroundSnow{255,0} && ground(first+1)==SeasonalGroundSnow{145,0}
                  && !ground(first+2) && rows.covered[pixel] && rows.covered[pixel+1] && !rows.covered[pixel+2],
                  "dry Winter did not fade from cold cover to the authored warm bank");
            std::cout<<"Dry Winter temperature gradient passed: cold cover, marginal frost and stock warm ground.\n";
        }
        FieldSnowSession session;
        RegisteredFieldDay field{{1,2,3,4,5},6,3,1,0};
        CalendarSettings calendar;
        calendar.first_season = Season::winter;
        calendar.season_days = {30,30,30,8};
        calendar.changeover_days = 4;
        locate(-10610,-3880);
        f.put(weather+0x16c,std::array{0.0f,0.0f});
        std::uint64_t wall = 0;
        unsigned revision = 1;
        auto day = [&](unsigned number) {
            field.day = number;
            wall += 250;
            session.update(field,wall,revision,read_calendar(calendar,field.day),stock_words,build,image,
                           Frame::read,&f,SnowPace::normal,elevations);
            auto rows = session.texture_rows(resource,revision,wall,stock_words,build,image,Frame::read,&f);
            check(rows.has_value(),"dry Winter terrain rows missing");
            return *rows;
        };
        auto verify = [&](const NasSnowTextureRows& rows,unsigned x,unsigned z,float cover) {
            const auto cell = z*climate_side+x;
            const auto i = (511-z-rows.top)*rows.side+x-rows.left;
            const auto stock_red = static_cast<std::uint8_t>(stock_words[cell]>>24);
            const auto red = snow_display_channel(stock_red,{0,cover},thresholds);
            check((rows.covered[i] ? rows.rgba[i][0] : stock_red)==red,"dry snowline red channel");
        };
        day(1);
        const auto early = day(2);
        verify(early,123,207,0.0f);
        verify(early,117,210,0.0f);
        verify(early,128,200,0.0f);
        const auto peak = day(4);
        check(peak.covered.count()==246,"dry Winter omitted eligible cells or changed excluded cells");
        constexpr float marginal = 145.0f / 255;
        verify(peak,123,207,marginal);
        verify(peak,117,210,1.0f);
        verify(peak,128,200,marginal);
        for (std::size_t i=0;i<peak.rgba.size();++i) {
            const auto x = static_cast<unsigned>(peak.left+i%peak.side);
            const auto z = static_cast<unsigned>(511-peak.top-i/peak.side);
            if (peak.covered[i]) {
                const auto cx=(static_cast<float>(x)-255.5f)*80, cz=(static_cast<float>(z)-255.5f)*80;
                const float base = sample_climate_day_high(stock_words,cx,cz).value();
                const float high = base + winter_temperature_shift_c;
                const float cover = std::clamp((3.0f - high) / 3.0f, 0.0f, 1.0f);
                verify(peak,x,z,cover);
                const auto sampled = session.snow_sample(map,0x7b000000,revision,wall,stock_words,cx,cz,base,high);
                const auto expected = static_cast<std::uint8_t>(cover * 255 + 0.5f);
                check(session.ground_at(world,map,0x7b000000,revision,wall,cx,cz)==SeasonalGroundSnow{expected,0},
                      "dry Winter cover acquired depth");
                check(sampled && std::abs(*sampled-(peak.rgba[i][0]*(100.0f/255)-50))<1e-4f,
                      "dry Winter CPU/GPU snow mismatch");
            }
        }
        const auto late = day(6);
        verify(late,123,207,0.2f * marginal);
        verify(late,117,210,0.85f);
        verify(late,128,200,0);
        const auto spring = day(9);
        check(spring.covered==peak.covered,"thaw lost the Winter restoration footprint");
        for (std::size_t i=0;i<spring.rgba.size();++i) {
            if (!spring.covered[i]) continue;
            const auto offset = ((spring.top+i/spring.side)*512+spring.left+i%spring.side)*4;
            check(std::ranges::equal(spring.rgba[i],stock.subspan(128+offset,4)),"Spring retained Winter cover");
        }
        locate(nas_water_authored_xz[0],nas_water_authored_xz[1]);
        calendar.fixed_season = Season::winter;
        ++revision;
        const auto frozen = day(9);
        check(frozen.covered==peak.covered,"fixed dry Winter lost the qualified area");
        verify(frozen,123,207,marginal);
        verify(frozen,117,210,1.0f);
        verify(frozen,128,200,1.0f);
        calendar.fixed_season = Season::summer;
        ++revision;
        const auto thawed = day(9);
        check(thawed.rgba==spring.rgba,"fixed Summer failed to withdraw blanket");
        calendar.fixed_season = Season::winter;
        ++revision;
        const auto refrozen = day(9);
        const auto target = read_resident_climate_texture(build,image,Frame::read,&f).value();
        check(frozen.stamp.matches(target,field,revision-2) && thawed.stamp.matches(target,field,revision-1)
            && refrozen.stamp.matches(target,field,revision) && !frozen.stamp.matches(target,field,revision),
            "successive fixed-season saves must name their own revision on the same resident texture");
        check(refrozen.rgba==frozen.rgba && refrozen.covered==frozen.covered,
            "refreeze at the same camera and game time did not restore Winter");
        if (renderer_replay) write_terrain_replay(std::string(renderer_replay)+".same-bank",{&frozen,&thawed,&refrozen});
        std::cout<<"Same-bank terrain rows passed Winter to Summer to Winter without changing the field, position or game time.\n";
        calendar.fixed_season = Season::summer;
        ++revision;
        session.clear();
        locate((140.0f-255.5f)*80,(210.0f-255.5f)*80);
        check(day(9).covered==peak.covered && day(9).rgba==spring.rgba,
              "field replacement away from the patch failed to restore stock");
        calendar.fixed_season.reset();
        calendar.season_days[3] = 1;
        ++revision;
        check(day(1).rgba==peak.rgba,"one-day Winter missed the lowlands");
        calendar.season_days = {0,0,0,8};
        ++revision;
        for (const unsigned number : {1u, 4u, 8u, 9u}) {
            const auto continuous = day(number);
            check(continuous.covered==peak.covered && continuous.rgba==peak.rgba,
                  "an uninterrupted Winter moved its snowline at the calendar wrap");
        }
        std::cout << "Winter-only calendar held its dry snowline from the first day through the wrap.\n";
        check(std::ranges::none_of(session.history()->layers(),[](auto v){return v.ground_cover || v.depth;}),
              "dry Winter produced precipitation history");
        if (renderer_replay) write_terrain_replay(renderer_replay,{&peak,&late,&spring});
        std::cout<<"Dry Winter blanket passed at 246 cells: local temperature, elevation changeover, CPU/render agreement and stock thaw.\n";
    }
    if (!elevations.empty()) {
        // Late in this eight-day Winter the retreating snowline is above the Nas lowland.
        // Its locally fallen snow can nevertheless reach the resident terrain texture.
        for (const bool with_heights : {true, false}) {
            FieldSnowSession session;
            RegisteredFieldDay field{{1,2,3,4,5},6,3,6,0};
            CalendarSettings calendar;
            calendar.first_season = Season::winter;
            calendar.season_days = {30,30,30,8};
            calendar.changeover_days = 4;
            unsigned revision = 1;
            auto advance = [&](unsigned minute, std::uint64_t wall) {
                field.millisecond_of_day = minute*60000;
                session.update(field,wall,revision,read_calendar(calendar,field.day),stock_words,build,image,
                               Frame::read,&f,SnowPace::normal,with_heights ? elevations : std::span<const std::uint16_t>{});
            };
            auto rows_at = [&](std::uint64_t wall) {
                return session.texture_rows(resource,revision,wall,stock_words,build,image,Frame::read,&f);
            };
            locate(nas_water_authored_xz[0],nas_water_authored_xz[1]);
            f.put(weather+0x16c,std::array{1.0f,0.5f});
            advance(0,0);
            constexpr unsigned file_row = 511-200;
            constexpr auto pixel = (file_row-NasSnowTextureRows::top)*NasSnowTextureRows::side+128-NasSnowTextureRows::left;
            const auto stock_pixel = stock.subspan(128+4*(file_row*512+128),4);
            const auto dry = rows_at(0).value();
            check(dry.covered[pixel] && std::ranges::equal(dry.rgba[pixel],stock_pixel),"wet replay began with blanket at Nas");
            for (unsigned minute=1; minute<=120; ++minute) advance(minute,250*minute);
            const auto wet = rows_at(30000).value();
            check(wet.covered[pixel] && wet.rgba[pixel][0]<stock_pixel[0]
                  && session.history()->layers()[nas].ground_cover>0,"precipitation did not reach lowland terrain");

            ++field.registration;
            ++revision;
            calendar.fixed_season = Season::summer;
            locate((140.0f-255.5f)*80,(210.0f-255.5f)*80);
            advance(120,30250);
            const auto reset = rows_at(30250);
            if (renderer_replay && with_heights && reset) {
                write_terrain_replay(std::string(renderer_replay)+".wet-reset",{&wet,&*reset});
            }
            check(reset && reset->covered[pixel] && std::ranges::equal(reset->rgba[pixel],stock_pixel),
                  "reused terrain lost the stock restore for precipitation-only Nas snow after field replacement");
            check(session.history()->layers()[nas].ground_cover==0 && !session.position_sample(),
                  "the replacement field inherited old weather or reported a Nas visit");
            check(!session.snow_sample(map,0x7b000000,revision,30250,stock_words,-10200,-4440,25,29),
                  "terrain restoration replaced the new field's seasonal temperature");
        }
        std::cout<<"Precipitation-only Nas cover restored after field replacement away from the river, with and without elevation data.\n";
    }
    auto render = [&](unsigned minute) {
        return pack.prepare_transfer(time(minute),stock,original,regions,caps,highs,thresholds).value();
    };
    std::uint64_t tick=1;
    for (unsigned minute=0;minute<=120;++minute) {
        river.day_high = -8.0f + minute/120.0f;
        check(pack.observe_local(time(minute),tick++,river),"contiguous river storm rejected");
    }
    const auto before = pack.layers()[nas];
    check(std::abs(before.depth-0.2f)<1e-5f && std::abs(before.ground_cover-0.5f)<1e-5f,
          "two hours of half-strength snowfall");
    check(std::ranges::count_if(pack.layers(),[](auto v){return v.ground_cover!=0 || v.depth!=0;})==1,
          "a river storm changed another climate cell");
    const auto covered=render(120);
    const auto nas_byte=4*((511-nas/512)*512+nas%512);
    for (std::size_t i=0;i<climate_texels;++i)
        check((covered.cpu_words[i]!=stock_words[i])==(i==nas),"local CPU footprint");
    for (std::size_t i=0;i<covered.rgba_rows.size();++i)
        check((covered.rgba_rows[i]!=stock[128+i])==(i==nas_byte),"local renderer footprint");
    check(pack.observe_local(time(121),tick++,town) && pack.observe_local(time(122),tick++,town)
          && pack.observe_local(time(360),tick++,river) && pack.layers()[nas].depth==before.depth,
          "travel or long gap applied to the river");
    auto before_gap = pack.layers()[nas].ground_cover;
    ++tick;
    check(pack.observe_local(time(361),tick++,river) && pack.observe_local(time(362),tick++,std::nullopt)
          && pack.observe_local(time(363),tick++,river) && pack.layers()[nas].ground_cover==before_gap,
          "lost or missing observation aged existing cover");
    ++river.words;
    check(pack.observe_local(time(364),tick++,river) && pack.layers()[nas].ground_cover==before_gap,
          "replaced grid inherited previous interval");
    check(!pack.observe_local(time(363),tick,river) && !pack.observe_local(time(365,2),tick,river),
          "rewound or reselected field changed current history");
    check(pack.observe_local(time(364),tick++,river) && pack.layers()[nas].ground_cover==before_gap,
          "paused clock accumulated snow");
    river.day_high=16; river.precipitation=0;
    for (unsigned minute=365;minute<=560;++minute)
        check(pack.observe_local(time(minute),tick++,river),"warm river interval rejected");
    check(pack.layers()[nas].depth==0 && pack.layers()[nas].ground_cover==0 && pack.layers()[hernand].depth==0,
          "local melt failed");
    const auto melted=render(560);
    check(std::ranges::equal(melted.cpu_words, stock_words) && std::ranges::equal(melted.rgba_rows,stock.subspan(128)),
          "local thaw left stale CPU or render data");
    // At full cover a 1-ms thaw is smaller than one float ULP. A thousand
    // such observations must produce the same layers as a one-second update.
    river.day_high=-8; river.precipitation=1;
    for (unsigned minute=561;minute<=862;++minute)
        check(pack.observe_local(time(minute),tick++,river),"full storm rejected");
    check(pack.layers()[nas].depth==1 && pack.layers()[nas].ground_cover==1,"full storm missed saturation");
    river.day_high=4; river.precipitation=0;
    check(pack.observe_local(time(863),tick++,river),"dry baseline rejected");
    auto coarse = pack;
    check(coarse.observe_local(time(863,1,1000),tick,river),"one-second melt rejected");
    for (unsigned ms=1;ms<=1000;++ms)
        check(pack.observe_local(time(863,1,ms),tick++,river),"millisecond melt rejected");
    check(pack.layers()[nas].depth==coarse.layers()[nas].depth
          && pack.layers()[nas].ground_cover==coarse.layers()[nas].ground_cover && pack.layers()[nas].ground_cover<1,
          "short ticks lost snowmelt");
    std::cout<<"Localized weather replay passed: Nas accumulation and thaw, Hernand travel, missing ticks and field reload.\n";
}
} // namespace

int main(int argc,char** argv) try {
    verify_particle_route(retained_weather.build);
    verify_particle_route(current_weather.build);
#ifdef PYWEL_TEST_ARCHIVE_STARTUP
    check(argc>=8 && argc<=10,"expected snow fixtures, game root, scratch cache and optional terrain reference and replay path");
#else
    check(argc==6 || argc==7,"expected native default quartet, stock DDS, cap map, retained snow, reference DDS and optional fixed-season replay");
#endif
    const auto stock=file(argv[2]);
#ifdef PYWEL_TEST_ARCHIVE_STARTUP
    auto inputs = load_nas_water_inputs(argv[6]);
    check(inputs && inputs->climate == stock, "current archive climate differs from fixture");
    const auto catalog = NasWaterResources::prepare(argv[7], inputs->pami, inputs->meshinfo, inputs->prefab,
        inputs->climate, nullptr, IceCover::thick, inputs->waterfall ? &*inputs->waterfall : nullptr,
        inputs->shipyard, inputs->wardrobe,
        {+[]() noexcept { return std::optional{Season::winter}; }, +[]() noexcept -> std::uint64_t { return 0; }},
        {}, std::move(inputs->elevations));
    check(catalog && catalog->stock_climate_grid().size() == climate_texels, "missing clock-build stock grid");
    const auto elevations = catalog->terrain_elevations();
    check(elevations.size()==climate_texels,"missing current archive elevations");
    if (argc>=9) {
        const auto raw = file(argv[8]);
        check(raw.size()==climate_texels*2,"terrain reference size");
        for (std::size_t i=0;i<elevations.size();++i)
            check(elevations[i]==((raw[2*i] | raw[2*i+1]<<8)*5/2),"terrain elevation decode");
    }
#endif
    for (const auto& profile : {retained_weather, current_weather}) {
        Frame f;
        const auto t=verify_settings(f,argv[1],profile);
        const auto storm=verify_weather(f,profile);
        if (profile.build == retained_weather.build) replay(argv+2,t,storm);
#ifdef PYWEL_TEST_ARCHIVE_STARTUP
        const auto* renderer_replay = argc == 10 && profile.build == retained_weather.build ? argv[9] : nullptr;
        local_weather_route(f, stock, argv[3], t, catalog->stock_climate_grid(), profile, elevations, renderer_replay);
#else
        local_weather_route(f,stock,argv[3],t,decode_climate_grid(stock).value(),profile,{},nullptr,
            argc==7 ? argv[6] : nullptr);
#endif
        if (profile.build == current_weather.build)
            std::cout << "2.06 resident terrain weather and stock texture ownership replay passed.\n";
    }
#ifdef PYWEL_TEST_ARCHIVE_STARTUP
    std::cout << "Regional snow replay consumed the clock-build catalog from the private archive.\n";
#endif
    std::cout<<"Native snow and precipitation checks passed.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
