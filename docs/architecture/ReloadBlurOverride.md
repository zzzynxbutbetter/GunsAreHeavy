# ReloadBlurOverride (`src/ReloadBlurOverride.h`, `src/ReloadBlurOverride.cpp`)

Keeps the picture clear during ADS reloads when the Cinematic Reloads mod is installed.

## How Cinematic Reloads blurs

Its Papyrus (`CINE:CinematicReloadsMGEF`, in `Scripts/Source`) runs on a reload magic effect: `OnEffectStart`
calls `ImageSpaceModifier.ApplyCrossFade()` on an IMOD picked from `CINE_ImageSpaceModifiersList_1P/_3P`
(depth of field, strength from its MCM); `reloadEnd` or `OnEffectFinish` calls `RemoveCrossFade(0.3)`.
No ADS awareness, so aiming reloads blur the sight picture too.

## Approach

While `ReloadADSHold::IsActive() || IsLingering()` (the ADS-reload cases only; hip reloads keep the blur),
`Tick()` walks the engine's active imagespace instance list (manager REL::ID 1194835, head at +0xA0, same
layout as `CQBAiming.md`'s scope IMAD suppression), picks instances whose IMOD's first source file name
contains "Cinematic Reloads", zeroes strength (+0x10) and, once per hold, removes the instance with
`Stop(TESImageSpaceModifier*)` (REL::ID 217873, same call `CQBAiming` uses). Match is by plugin file, not
editor ID, so it covers every strength variant (log showed `CINE_CinematicReloadsISM_1P_Weak`, form
FE014004, flags=2). The blur is not brought back if the hold ends before the reload does.

Not user-toggleable: `Install()` (after data load) checks the plugin collection for a file named
"Cinematic Reloads*" (same precedent as `AdrenalineJitter`/`LimbPainOverride`), and `Tick()` returns
immediately without it.

**Why not just write strength.** The engine animates the crossfade strength every frame (log: 0.19, 0.43,
0.67, 0.91, then 1.0 and held). Writing 0 each frame, first from `InertiaUpdate`'s tick and then from the
pre-cull `Add1stPersonGeomToCuller` hook (where `Tick()` now runs, alongside `ScopeBranchOverride`), was
retested in-game and the blur stayed. Stopping the instance is the replacement (confirmed in-game: blur gone).

## Unverified (hypotheses until retested in-game)

- Zeroing then stopping may leave a brief blur frame at reload start before the hold engages.
