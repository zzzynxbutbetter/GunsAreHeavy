# ScopeBranchOverride (`src/ScopeBranchOverride.h`, `src/ScopeBranchOverride.cpp`)

Shows a scope's ADS model during `ReloadADSHold`, instead of the black hip-fire lens.

## Why it's needed

Scope NIFs (vanilla DLC and See-Through-Scopes style) carry two branches, `ScopeNormal` (hip, black
lens) and `ScopeAiming` (ADS: `ScopeViewParts`, `ScopeFade`, `ReticleNode`). They are swapped by
`NiControllerSequence`s (`scopeInit`, `scopeStartAiming`, `scopeAiming`, ...) whose `NiVisController`s
flip the two nodes' app-culled flags. The sequences are played by `BGSGamebryoSequenceGenerator` nodes
in the weapon's behavior graph (`ActivateSequenceImpl`, 0x14080aec0), so visibility follows **graph
state**, not `gunState`. The exe has no `ScopeNormal`/`ScopeAiming` strings. During an ADS reload the
graph is in its reload state, so `ScopeNormal` shows.

## Approach

`Tick()` sets `ScopeNormal` culled and `ScopeAiming` not culled each frame (same approach as MagnaScopes'
`SetNodeVisibility`) while either (a) `ReloadADSHold::IsActive() || IsLingering()`, or (b)
`ClipSpeed::IsChamberActive()` with the player aiming (`RaiseSuppression::IsADSActive()` or
`InputBlockHooks::IsADSButtonHeld()`): the chamber clip also drops the aiming sequence. Gated by
`Misc::kUseBlackScopeFix` ("Use Black Scope Fix", default on; looks janky on some weapons).
On release it restores only flags that are still the values it forced, then the engine's sequences own
them again. Weapons without both nodes are skipped.

**Hook placement matters.** The engine rewrites both flags every frame (confirmed by log: the pre-write
state was always normal visible / aiming culled), and the viewmodel is culled in `MainAccum` via
`Add1stPersonGeomToCuller` (REL::ID 414086), which runs *before* `Move1stPersonToOrigin`
(`MainRenderSetup`). The first attempt wrote from the latter and had no visible effect. `Tick()` now runs
from a MinHook on `Add1stPersonGeomToCuller` in `CameraHooks.cpp`, ahead of the original call.

Rejected: forcing `SetInIronSightsImpl(true)`; it also fires ScopeMenu messages, sounds, camera/HUD
mode pushes and fights the hold's camera compensation.

## Open / unverified (hypotheses until retested in-game; the ADS-reload and chambering cases are confirmed working)

- Hand-off: the engine plays `scopeStartAiming` after the reload; a pop at linger end is possible.
- MagnaScopes treats a visible `ScopeAiming` as authoritative and may composite its zoom during the hold.
