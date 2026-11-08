# Climate transfer on Crimson Desert 2.04.08

Observed on the on-disk executable for Steam build 26480954, SHA-256
`c94ad6c3ea54970a6d2da7a2719753210a7728a91698ed3405dd9125470ed98f`.
Addresses below are relative to the executable image. The exact code-window
hashes and fixture evidence are in the project transition receipt.

- The path at `0x5ef9668` names `texture/climate_texture_1.dds`. The whole-file
  route at `0x2ebecb0` uses that literal and calls `0x28ceb30` to decode the DDS.
  The typed `PAClimateTexture` route from `0x40c3d20` through `0x40c47a0` calls
  the same decoder. The exact native file has a single 512 × 512 RGBA8 level.
- Both CPU paths then call `0x28cf1a0`, which jumps to `0xde277a0`. The callee
  gets dimensions and row scale from its arguments and allocates the typed
  map's own storage. The loop at `0xde27847` reverses rows and reads file bytes
  0, 1, 2 and 3 into bits 24–31, 16–23, 8–15 and 0–7. The resulting word is
  stored at the vertically mirrored position. The CPU grid component implements
  this transform for the admitted square file layout.
- Two distinct callers pass the same path to `0xc12fe0` through a named
  resource-reference route. This establishes a separate resource request from
  the CPU DDS conversion. GPU resource dimensions, upload ownership and when
  those references become resident still require qualification.
- The predecessor described the first file byte as B and mapped the high
  byte of the packed CPU word to the daily high. The actual native header
  names the first byte red. This pass confirms its packing and position in
  the current CPU object. The sampler's current temperature formula and
  visual use are open.

The offline fixture checks every word in both the original and the locally
generated winter DDS. Compile with a C++20 compiler and run the fixture with
two paths outside the game directory. The Windows verification used
MSVC 14.37.32822 and SDK 10.0.22000.0. WSL used GCC 11.4.0.

```text
g++ -std=c++20 -Wall -Wextra -Werror runtime/climate_grid.cpp runtime/test_climate_grid.cpp -o test_climate_grid
./test_climate_grid /path/to/baseline.dds /path/to/winter.dds
```

The decoder returns caller-owned words. A future runtime needs to pair CPU
and rendered changes through verified resource lifetimes and keep the native
map available when either route refuses. This batch performs no calls into
the game and installs no hooks.
