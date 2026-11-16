# Pistol pose override (`ProximityLower.cpp`, `SpeedLower.cpp`)

Both systems apply a "lowered weapon" pose (roll/pitch/yaw + translate) driven by their own
`lowerFactor` spring. Originally both always used one rifle-shaped pose regardless of what's
equipped; a one-handed pistol held at the same angles as a two-handed rifle looked wrong, so
each system now picks between two independently-tunable pose constant sets — `kMaxXxx*` (rifle/
default) and `kPistolXxx*` — based on the equipped weapon.

### Pistol detection

CommonLibF4 (as vendored here) has no engine `WEAPON_TYPE`/animation-type enum on
`TESObjectWEAP` — confirmed by searching the vendored headers. Detection instead uses the
`AnimsGripPistol` keyword (FormID `0x0001F948` in `Fallout4.esm`, confirmed via FO4Edit — not a
`WeapType*` crafting/perk keyword, which would tag by category rather than by how the weapon is
actually gripped/lowered) via `TESObjectWEAP::HasKeyword`. Each file resolves the keyword through
its own local `GetPistolKeyword()`/`IsPistolEquipped()` pair, deliberately duplicated rather than
factored into a shared helper (owner preference — keeps each system's weapon-inspection logic
self-contained, matching `WeightScaling.cpp`'s existing per-file keyword-lookup convention rather
than introducing a new shared module for a two-caller helper).

### `kUsePistolPose` toggle

Each system also exposes a `kUsePistolPose` menu tunable (mirrored as a debug-overlay checkbox) so
the end user can disable the pistol-specific posing and fall back to the single rifle-shaped pose
everywhere, without disabling the whole lowering mechanic. The transient `kSimPistolPose` overrides
both: it forces the pistol pose regardless of the equipped weapon or this toggle.

---
