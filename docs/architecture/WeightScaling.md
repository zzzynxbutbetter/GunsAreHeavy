# WeightScaling (`src/WeightScaling.h`, `src/WeightScaling.cpp`)

**Power-armor armor-weight freeze/snapshot.** Entering power armor force-unequips normal armor
with no detectable marker on the item — the engine tracks its own restore-on-exit list
somewhere unreadable by this mod. Rather than detecting "should this armor still count," the
system snapshots the last computed non-PA armor weight while not suited, and substitutes that
frozen snapshot back in while suited.

**The incapacitated-guard race condition.** Normal armor gets unequipped early in the PA
climb-in sequence, before `SpecialScaling::IsInPowerArmor()` actually flips true.
`ForceRefresh()`, called from the sheathe events that fire during that exact window, would
otherwise clobber the cached snapshot with 0 before the real pre-PA weight was captured.
`AnimEventHook::IsIncapacitated()` (already gating the same camera-override transition
elsewhere) is reused to detect "state is in flux, don't trust this reading" and skip updating
the snapshot during that window.

---
