# Pywel Climate

Independent Crimson Desert climate replacement, currently an offline prototype.
It reads the local base-game archive and produces a climate candidate for a
selected rectangle. Source and generated game data are kept separate.

## Try the offline tool

Use Python 3.10 or newer with `lz4` (verified with 4.4.5). Choose a new output
on a filesystem that supports hard links. The input archive is opened read-only.

```powershell
python -B pywel_climate.py 'H:\SteamLibrary\steamapps\common\Crimson Desert' .\winter.dds --rect 96 208 160 264 --cooling 22
python -B -m unittest discover -v
```

Rectangle coordinates are zero-based DDS texels, with right and bottom
exclusive. The example is a fixture rectangle. Cooling subtracts from the
native high-temperature signal, preserving authored variation down to the
lower bound. The texture header, other channels and texels outside the
rectangle are preserved. Use cooling 0 for an exact decoded control.

The first supported asset identity comes from game version 2.04.08, Steam
build 26480954. The archive index, stored entry and decoded texture must
match the recorded SHA-256 values before editing. Requalify the asset
identity after a game update. The target DDS header describes byte 0 as red.
Earlier sampler research called that byte B. Offline verification proves
the byte transformation. Weather, ground snow, ice and in-game response
still need integration and player testing.

## Provenance

The replacement source was written in this repository. Khione95's Seasons of
Pywel research documented the original connection between the native climate
map and snow. The predecessor's extractor served as a byte comparison during
verification. It is outside this repository and is unnecessary to run this
tool. The texture is generated from the local game and is excluded from Git.
The installed compatibility build and personal assets have their own verified
recovery set.

- [Earlier Crimson Desert climate research](https://github.com/Khione95/Seasons-of-Pywel)
- [DDS header reference](https://learn.microsoft.com/en-us/windows/win32/direct3ddds/dds-header)
- [Python LZ4 dependency](https://github.com/python-lz4/python-lz4)

The [native CPU climate layout](docs/native-climate.md) has a verified C++20
decoder. Next, qualify the separate graphics route before wiring the CPU
and rendered changes into a runtime.
