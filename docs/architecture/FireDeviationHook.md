# FireDeviationHook (`src/FireDeviationHook.cpp`)

MinHook on the engine's projectile launch. Per-shot effects run once per frame, because all pellets
of a shotgun blast launch in the same frame; the first pellet's `origin` (camera world position) is
the shared base, so shotguns that spread each pellet's engine origin (e.g. Munitions Ballistics)
don't diverge into a "candy-cane" muzzle. The fire counter increments before the first-person-only
gate, since that gate guards only the deviation work, not whether a shot happened.

---
