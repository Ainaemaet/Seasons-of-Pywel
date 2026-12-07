#pragma once

#include "almanac_game_build.hpp"
#include "native_bytes.hpp"

namespace pywel {

// Called once by the water owner, after its reader and the current Steam
// build have been qualified. The two ordinary schedule decisions are paired.
bool install_nas_fishing(AlmanacGameBuild build, std::uint64_t image, NativeRangeReader read) noexcept;

}  // namespace pywel
