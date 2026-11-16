# RaycastUtils (`src/RaycastUtils.h`, `src/RaycastUtils.cpp`)

Thin wrapper around the engine's Havok-backed `TESObjectCELL::Pick` raycasting,
reverse-engineered because CommonLibF4 doesn't wrap it.

### `bhkPickData` sourcing

RE'd from the Commonwealth Ballistics PDB, cross-checked against both Ryan-rsm-McKenzie and
Dear-Modding-FO4 CommonLibF4 forks — all three agree on every offset. `field_0`
(`hknpCollisionFilter*`) must be set by the real constructor (`kPickCtor_ID`, REL::ID 526783)
and not left zeroed; calling only `Reset()` leaves it null and crashes the broadphase.

### Function offset sourcing

- `bhkPickData::ctor` — REL::ID 526783, the real initializer; `Reset()` is not a substitute.
- `bhkPickData::Reset` — REL::ID 0x6b01b, the engine's own per-cast entry point.
- `bhkPickData::SetStartEnd` — REL::ID 0xb67ce.
- `TESObjectCELL::Pick(bhkPickData&)` — REL::ID 434717. Replaces a previously-used raw
  `Pick(bhkWorld*, bhkPickData*)` at 0x859b1, which appears in neither CommonLibF4 fork and had
  no independent corroboration.
- Collision filter root — REL::ID 0x729f7, sourced from the Commonwealth Ballistics PDB;
  dereference once for the filter table base, then index by layer.

All confirmed via Ghidra against the clean 1.10.163 dump, PDB-named and XREF-consistent with
vanilla call sites.

### Why `bhkPickData` is constructed once and reused, never per-cast

The real ctor is only called by vanilla setup/update code, never once per cast — `Reset()` is
the engine's own per-cast entry point. An earlier version called the ctor on every raycast,
running it tens of thousands of times per session; this is suspected to have contributed to
intermittent CTDs in Havok's collision-body table (`ProximityLower`'s per-frame raycast was the
highest-volume caller). All raycasts run on the main thread only, so a single reused instance
is safe.

### Collision-layer blacklist naming caveat

Bits 47+ are "data defined" per-form layers in FO4's `COL_LAYER` enum with no fixed semantic
meaning. The names historically attached to bits 52/54/56
(`LIVING_AND_DEAD_ACTORS`/`TRAP_TRIGGER`/`CHARBUMPER`) don't correspond to what those bits
actually are, and are kept in the blacklist only because removing them is unverified either
way — don't trust those three names if retuning the mask.

### `kLayerWater`/`kLayerTerrain`

Bits 11 and 13, obtained directly from FO4Edit and verified in-game — used by
`ProximityLower`'s ground/water raycast suppression (`WaterRaise` reads water height from
`WetShiver` instead of raycasting).

---
