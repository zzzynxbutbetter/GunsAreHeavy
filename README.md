# GunsAreHeavy

Overhauls weapon handling mechanics in Fallout 4 to be in-line with modern day tactical
survival shooter games.

Targets **Fallout 4 1.10.163 (pre-NG, NG and AE are not planned)**.

## Download

Players: get the mod, its feature list, requirements and install notes on
[Nexus Mods](https://www.nexusmods.com/fallout4/mods/106629). This repository is for
modders and contributors; tagged builds are also on the
[Releases](https://github.com/zzzynxbutbetter/GunsAreHeavy/releases) page.

## Prerequisites

- Fallout 4, version 1.10.163 (pre-NG)
- [F4SE](https://f4se.silverlock.org/) 0.6.23
- Visual Studio (C++ desktop workload, for MSVC)
- CMake 3.21+, Ninja
- [vcpkg](https://github.com/microsoft/vcpkg), with `VCPKG_ROOT` set

## Building

Clone with submodules (`CommonLibF4` is vendored as one):

```
git clone --recurse-submodules <this-repo-url>
```

From a Visual Studio Developer PowerShell (x64), in the repo root:

```
cmake --preset release
cmake --build --preset release
```

The `debug` preset additionally compiles `GUNSAREHEAVY_OVERLAY` — an in-game ImGui debug
overlay normally accessed with the HOME key.

### Auto-deploy to a mod manager (optional)

Set the `XSE_FO4_MODS_PATH` environment variable (e.g. to your Mod Organizer 2 `mods`
folder) before building, and the post-build step copies the DLL to
`$XSE_FO4_MODS_PATH/GunsAreHeavy/F4SE/Plugins/GunsAreHeavy.dll` automatically.