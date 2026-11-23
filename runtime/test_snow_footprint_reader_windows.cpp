// Exercise the same embedded data, archive qualification and reader lookup as the private ASI.
#include "nas_water_reader_windows.cpp"
#include "nas_water_startup_windows.hpp"

#include <cctype>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace pywel;

namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
void ordinary() {}
void loose() {}
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) return 2;
    const auto input = load_nas_water_inputs(argv[1]);
    check(input && input->snow_footprints && input->waterfall && !input->wardrobe.empty(),
          "current archives and embedded assets");
    const auto prepare = [&](const SnowFootprintAssets* tracks) {
        return NasWaterResources::prepare(argv[2], input->pami, input->meshinfo, input->prefab,
            input->climate, []() noexcept { return true; }, IceCover::thick, &*input->waterfall,
            input->shipyard, input->wardrobe, []() noexcept -> std::optional<Season> { return Season::winter; },
            nullptr, {}, {}, nullptr, tracks);
    };
    auto incomplete = *input->snow_footprints;
    incomplete.back().bytes.clear();
    const auto partial = prepare(&incomplete);
    check(partial && partial->resolve(nas_water_original_path) && partial->resolve(nas_waterfall_paths[0]),
          "incomplete tracks preserve river and waterfall");
    for (auto path : snow_footprint_paths) check(!partial->resolve(path), "incomplete family must forward");

    const auto complete = prepare(&*input->snow_footprints);
    check(complete && complete->reader_count() == partial->reader_count() + 4
          && complete->reader_count() > complete->entries().size()
          && complete->resolve(nas_water_original_path) && complete->resolve(nas_waterfall_paths[0])
          && complete->resolve("texture/climate_texture_1.dds"), "adjacent climate, ice, waterfall and wardrobe entries");
    check(prepare_readers(*complete), "prepare native track handles");
    previous.fill(reinterpret_cast<void*>(ordinary));
    base_methods.fill(reinterpret_cast<void*>(loose));
    active.store(true, std::memory_order_release);
    for (const auto& track : *input->snow_footprints) {
        for (const char* material : {"snow", "dirt", "mud", "normal", "desert", "burnfield"}) {
            std::string name = track.path;
            name.replace(name.find("_snow_") + 1, 4, material);
            for (auto& c : name) c = c == '/' ? '\\' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            name.insert(name.begin(), '\\');
            NativeText request{name.c_str(), static_cast<std::uint32_t>(name.size())};
            NativeText* ref = &request;
            const auto arg = reinterpret_cast<std::uintptr_t>(&ref);
            std::uintptr_t args[]{1, 2, arg, 4};
            const auto dispatch = PywelNasWaterReaderDispatch(13, args);
            if (std::string_view(material) != "snow") {
                check(dispatch == reinterpret_cast<void*>(ordinary) && args[0] == 1 && !lookup(arg),
                      "ordinary material dispatch");
                continue;
            }
            auto* reader = lookup(arg);
            check(reader && dispatch == reinterpret_cast<void*>(loose)
                  && args[0] == reinterpret_cast<std::uintptr_t>(&reader->worker), "native snow dispatch");
            std::ifstream file(reader->map.asset->path, std::ios::binary);
            const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
            check(file.is_open() && bytes == track.bytes, "complete track bytes from the native file reader");
        }
    }
    std::cout << "Four snow requests served their complete effects. Twenty other material requests forwarded. "
                 "Incomplete family forwarded all four snow requests and preserved Thick and the frozen waterfall.\n";
}
