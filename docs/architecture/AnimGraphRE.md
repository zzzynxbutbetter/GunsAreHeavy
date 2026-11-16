# AnimGraphRE (`src/AnimGraphRE.h`)

Minimal Havok Behavior (hkb) type port for FO4 1.10.163 pre-NG. These types aren't in vendored
CommonLibF4 — only their VTABLE/RTTI IDs are.

### Provenance

Havok 2014.1 runtime classes, identical across every 2014-era Havok title, ported from two
published FO4 plugins: Deweh/Native-Animation-Framework (`f4se-plugin/src/RE/hk.h`) and
DCCStudios/F4-OpenAnimationReplacer (`src/HavokTypes.h`, `HavokGraphUtils.cpp`). Nothing here
came from disassembling `FO4.exe` directly.

### Why the `static_assert`s matter

They're the safety net: if a vendored RE primitive (`hkArray`, `hkRefPtr`,
`hkReferencedObject`, `hkEnum`) ever produces a different layout, the build fails loudly
instead of silently corrupting memory. Treat any failure here as a broken layout assumption,
not a bug to route around.

### `localTime` offset (0x140)

The only write lever this file provides is `hkbClipGenerator::playbackSpeed` (offset 0xB0,
asserted). `localTime`'s offset was inconsistently reported as 0x128 vs 0x140 across sources and
can't be `static_assert`ed (no field declared). `ClipSpeed` reads 0x140 for control: tracked-clip
progress (`localTime / duration`) drives the `playbackSpeed` curve and end-of-clip detection, and
`IsFreshClipActivation` gates on it. 0x140 is confirmed by in-game behavior — draw/sheathe speed
curves and chamber dips track the animation correctly, which a wrong offset would break. The unused
0x128 reader was removed.

### `BSAnimationGraphManager`

Treated as an opaque blob with raw-offset accessors, anchored on F4-OpenAnimationReplacer's
confirmed layout (`sizeof == 0xE0`, `graph @ 0x40`, `activeGraph @ 0xD8`) rather than
reproducing Bethesda's internal array layouts, which differ between CommonLibF4 forks. `graph`
is a `BSTSmallArray<BSTSmartPointer<BShkbAnimationGraph>, 1>` — since `BSTSmartPointer<T>` is a
single `T*` at offset 0, its storage is effectively an array of `BShkbAnimationGraph*`, inline
when count ≤ 1. `updateLock`'s offset is unconfirmed for this fork — don't lock on it; the
read-only diagnostics here run lock-free with per-node sanity checks instead.

---
