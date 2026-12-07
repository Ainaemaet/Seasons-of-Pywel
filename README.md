# Pywel Climate

Independent climate and seasonal-behavior development for Crimson Desert.

This repository contains the independently implemented runtime, Field Almanac,
offline tools and focused checks. The earlier Seasons fork and its source history
are retained separately as private technical references; they are not this codebase.
See [provenance](PROVENANCE.md) and [current development](CURRENT_DEVELOPMENT.md).

The current source snapshot is the private `8140f52e` candidate qualified against
Steam build **27031466**. It includes live ground-cover integration, the independent
Almanac and regional water resource-family switching. Player-confirmed ground-cover
behavior is retained. The latest regional ice repair's visible result is **unverified**.
Physics, support/swimming and water-height work remain deferred. This is a source
checkpoint, not an accepted public binary release.

## Layout

- `runtime/`: independent native climate, terrain, water and seasonal behavior.
- `menu/`: Field Almanac and input/render integration.
- Root Python modules: offline climate, wardrobe and water authoring/inspection.
- `docs/`: design notes, source identity and exact private build recipe.
- `third_party/minhook/`: licensed MinHook/HDE dependency and original notices.

## Development inputs

Use the locally installed game as read-only input. Game archives, extracted
textures/meshes, generated payloads, player profiles, captures, compiled plugins
and recovery packages are excluded from this repository. Version hashes and native
guards must be requalified after an update; do not shift addresses blindly.

The exact recipe in `docs/builds/private8140-local-recipe.cmd.txt` records the
qualified MSVC14.37/Windows SDK10.0.22000.0 build and feature flags. Its paths refer
to the retained private workspace and prepared resources. It is an archival recipe,
not a portable installer. The private resource preparation and game-derived inputs
must be available before reproducing that ASI; this source repository alone does
not recreate all private embedded assets. No generated game payload is published.

Compilation and mock checks establish their own scope. Visible snow/ice behavior
requires the player's observations in the game. No completion is inferred merely
from native requests, resource counters or missing diagnostic records.

## Research and dependencies

Khione95's [Seasons of Pywel](https://github.com/Khione95/Seasons-of-Pywel)
documented useful native climate behavior. Its public research informed interface
and behavior investigations. Original Seasons source and assets are not included
in this independent repository. Licensed MinHook/HDE notices are retained in full.
