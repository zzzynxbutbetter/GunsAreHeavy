# ClipSpeed (`src/ClipSpeed.h`, `src/ClipSpeed.cpp`, `src/CasingEjectGuard.*`)

Frame-by-frame weapon draw/sheathe/chamber/reload speed control via direct Havok clip
manipulation.

## Havok access

- Player active graph = `manager->GetGraph(activeGraph)` (index 1); `activeNodes[i]` is
  `hkbNodeInfo*`, live node = `m_nodeClone` @ +0x08.
- Draw/sheathe clip: `animationName` contains "Equip"/"Unequip", `mode == 0`. `FindEquipClip`'s
  case-insensitive "Equip" match also matches "Unequip" — intended, sheathe counts too.
- Write lever: `clip->playbackSpeed` (+0xB0). A negative value makes the engine integrate local
  time backward (used by chamber reversal).
- `ReadClipDuration`: `clip+0xD0 → +0x38 → +0x18 → hkaAnimation+0x14`, every hop guarded, -1 on
  anything unexpected.
- `FindChamberClip` only returns non-null while a clip is *already playing*; there is no static
  per-weapon lookup. Any "does this weapon have a chamber clip" answer needs a timeout.

## Tracker architecture

Draw/sheathe/chamber/reload all run through one generic `TickTrackedClip`
(find → duration probe → ramp/apply → terminate), parameterized per call site:

- `a_findGraceSec`: tight for draw/sheathe, 0.5s for chamber/reload.
- `a_applySpeed`: sigmoid ramp for draw/sheathe/chamber, flat ADS-conditional multiplier for reload.
- `a_onEnd`: each tracker's own cleanup; chamber/reload also `AnimEventHook::SetReloading(false)`.

**Ramp vs. reload.** Draw/sheathe/chamber use a Hill-equation sigmoid with an emergent window K
(`ComputeRampWindowFromInputs`: weight/movement/fatigue/condition/combat-pressure penalties minus
Strength/crouch/power-armor bonuses). Magazine reload uses a flat `kADSReloadSpeedPenalty`
(native hip-fire, reduced under aim) plus a *summed* zoom-scaled extra
(`kADSReloadZoomSpeedPenalty`, 0 at 1x to full at `SharedTuning::kMaxZoomMagnification`). Nothing
else scales reload; `localTime` there only drives termination/overlay display.

## Self-start probes (no reliance on events)

`Tick()` probes every frame while all four trackers are idle, detecting a live Equip or chamber
clip directly. Probes only run while fully idle, so neither can re-trigger mid-cycle.

- **Draw:** some equip paths (pipboy-exit quick draw) never fire `BeginWeaponDraw`, only the
  completion event. Without the probe `IsDrawActive()` stayed false and `CameraHooks`' neutral-pose
  capture never knew a draw was underway.
- **Chamber:** there is no event trigger at all; the probe is the only caller of
  `OnBeginChamber()`. `initiateBoltStart` is unusable: it also fires on plain semi-auto ADS shots
  with no bolt clip, giving a false `IsChamberActive()` for ~0.5s that leaked into
  `InstabilityLayer`'s gate and `AnimEventHook`'s reload bookkeeping.

**`IsFreshClipActivation`:** after a clip finishes (`p >= 1.0`) its node can linger in
`activeNodes` at `duration`; without this guard the probe re-detects it and loops
`OnBeginChamber`/`EndChamberActive`. It rejects candidates already at/near their own duration.

**`OnChamberInterrupt` must check for a live clip.** `AnimEventHook` calls it on
`"ReloadEnd"`/`"reloadStateExit"`, which *also* fire partway through a normal bolt-action cycle
(bolt cycling shares the reload state machine). Ending tracking there made self-start re-pick the
still-playing clip as a new cycle, so one bolt throw could roll dips/reversals/ejects twice. It
now ends tracking only if `FindChamberClip` finds no chamber clip (real reload/weapon switch).

**`kEnabled` gating.** `Tick()` restores original playback speed and clears every `active` flag
the moment `kEnabled` goes false mid-cycle, so other systems never read a stale "active".
`ShouldSuppressCasingEject()` is hooked independently of `Tick()`, so it also short-circuits to
"never suppress" and clears its latch while disabled (otherwise it could stick suppressing every
eject).

## Dips — simulating an animation pool FO4 doesn't have

FO4 ships one chamber animation per weapon. To fake take-to-take variance, short Gaussian "dip"
valleys are subtracted from the clip's speed curve (hands fumble, slow, recover). Draw/sheathe get
the same mechanic with their own `kDrawDip*` tuning (they share one pool, `s_drawDips`, since
they're mutually exclusive); `kChamberDipEnabled` is the single master gate for both. Reload has
no dips.

- **Roll once per cycle**: `RollChamberDips()` from `OnBeginChamber()` (the single choke point),
  cleared in `EndChamberActive()`. Generic `RollDips`/`ApplyDips` templates back the
  chamber/draw wrappers.
- **Pressure scaling.** Chance, depth and width lerp linearly with `Flinch::GetCombatPressure()`
  between a 0-pressure baseline and a 100%-pressure max constant. Depth/width are shared by all
  dips in a cycle; only chance varies per dip. Base chance is deliberately nonzero at 0 pressure
  (a human is inconsistent even when calm).
- **Count = geometric chain.** First dip rolls the pressure-scaled `chance`; each next rolls half
  the previous chance (up to `kChamberDipMaxCount`), stopping at the first miss. Chosen over
  per-index chance constants because it generalizes to any max count.
- **Placement.** Centers stay `kChamberDipEdgeMargin` from `p=0`/`1` (a dip at the clip edge reads
  as a cut stutter). Minimum spacing is width-derived, `kDipReach * 2 * width` (2σ per side),
  24 retries, then the dip is dropped rather than overlapped. There is no separate MinSpacing
  slider (it was redundant with the width rule).
- **Dips are multiplicative, not subtractive.** `ApplyDips` does `speed * clamp(1 - dipAmount, 0, 1)`.
  The original `clamp(speed - dipAmount, 0, speed)` froze the clip: with a large ramp window K
  (weight/fatigue/pressure) ramped speed is already low near a dip edge (K≈0.4 → ~0.38 at
  p=0.20), subtracting 0.65–0.80 clamped to exactly 0, `p` never advanced, and the freeze lasted
  until pressure decayed.
- **`kDipSpeedFloor` (hardcoded, 5% of ramp speed)** guarantees no dip stack can fully freeze
  playback. Standard dips *sum*, so stacked/overlapping dips otherwise clamp to 0 (confirmed in
  the overlay: mult 0.000x, progress parked). Never exposed (same convention as `MotionLimits.h`).
  No tunable "floor" constant: `kChamberDipMaxDepth` already caps the worst case, and the final
  `0.0f` clamp only prevents negative speed.
- **Debug graph.** The overlay curve bakes the cycle's rolled dips into the drawn curve and
  samples at 400 points (50 aliased narrow dips into jagged spikes). Its canvas is `[0,1]`, not
  `[minSpeed,1]`, since a dip can go below the ramp's `minSpeed`; a reference line marks
  `DebugData::rampMinSpeed` (`kChamberMinSpeed` while chambering, else `kDrawMinSpeed`). A dip
  narrower than ~one frame of clip-local-time can still look like a one-frame hitch in play; that
  is a timestep limit, not a bug.

## Chamber reversal ("fumble-and-redo")

Briefly plays the chamber clip *backward* via a negative `speed` through the same
`playbackSpeed` lever. Confirmed working in-game.

- **Points = interior annotations.** `hkbClipTrigger`/`hkbClipTriggerArray` are in `AnimGraphRE.h`
  (`triggers` at `hkbClipGenerator+0x98`; trigger stride `0x20`: `localTime` @0x00,
  `relativeToEndOfClip`/`acyclic`/`isAnnotation` bools @0x18–0x1A).
  `ReadChamberInteriorAnnotationProgresses()` sorts `isAnnotation` triggers by effective time and
  drops the first and last (clip-authored start/end markers like `Idle`/`throwEnd`), then confines
  the rest to a hardcoded `[0.30, 0.70]` progress window (earlier risks rewinding to the clip
  start; later reverses after the round is already home).
- **Shares `kChamberDipEnabled`**; no separate toggle.
- **Severity per cycle, chance per point.** `EnsureChamberReversalsRolled()` rolls one `duration`
  and one `speedMult` per cycle (`std::lerp` of Min/Max by combat pressure; Min = 0%, Max = 100%),
  but each point independently rolls `armed` against one shared `chance`. No decay chain.
- **Hardcoded settled decisions** (deliberately not tunables): the `[0.30, 0.70]` window and the
  one-reversal-per-cycle cap (`s_chamberReversal.hasFired` disarms the rest). Candidates are
  uncapped, firings capped. Uncapped firings read as excessive.
- **Rolling is deferred**: it needs the clip pointer and duration, which `TickTrackedClip`
  resolves only on the first tick after `OnBeginChamber()`. `s_chamberReversal.rolled` guards it,
  retried from the chamber `ApplySpeedFn` each tick.
- **Edge-triggered state machine, not a progress-range check.** A dip's "is `p` near the center"
  check is safe because dips never reverse `p`. A reversal does: once active `p` falls, leaves the
  "near" range, flips off, `p` rises again, flips on: an endless oscillation. So each point's
  `armed` disarms the instant `p` crosses `triggerProgress`, starting a **real-time** timer (the
  cycle's `duration`) that pins the multiplier to `speedMult` regardless of `p`. `armed` can only
  go true→false once, so a rewind over an already-fired point cannot retrigger it.
- **Approach dip ("stuck" feel).** Each armed point carries a half-Gaussian slowdown leading into
  it (`ApplyReversalApproachDip`; `kChamberReversalDipMin/MaxWidth`/`Depth`), stopping once
  `hasFired`.
- **Standard dips never overlap reversal dips (placement, not blending).** Multiplying crushed
  playback to a few percent; `max()` and crossfade avoided that but merged overlaps into one wide
  trough, which is unwanted. `SeparateDipsFromReversals()` runs after reversal rolling: a standard
  dip within `2 * (dipWidth + reversalDipWidth)` of an armed point is re-placed (24 tries,
  honoring edge margin and spacing) or dropped. 2σ per side leaves ~13% depth at the boundary; 3σ
  was excessive, half-width (0.5σ) leaves ~88% depth. The exclusion zone also covers the rewind
  span (`triggerProgress - |speedMult|*duration/clipDuration`) so a clip can't land in a dip
  after rewinding, and a moved dip is spacing-checked against *all* others. Skipped while the
  edge-placement simulate toggle is on. Because the two never overlap,
  `ApplyChamberDipsWithReversalApproach` combines with `max()`.
- **`GetDebugData()` must never call `ApplyChamberReversal`** (it would double-advance the shared
  timer); it only reads `s_chamberReversal`. The overlay marks interior points on the sigmoid
  graph (amber = armed, gray = not).

### Investigated and reverted: confining dips to before the last audio cue

`hkbClipTriggerArray` was inspected to keep dips off the clip's last sound cue. Logged trigger
names across three bolt-action weapons showed they share one generic clip whose annotations
(`Idle`, `staggerBackLarge`, `throwEnd`) are flow/pose markers, not sound cues. Nothing correlates
with the chamber sound, so placement stays unconditional. The structs were later reused for
reversal points, where only annotation *positions* matter; name lookup was not revived.

## Duplicate casing ejects — `CasingEjectGuard`

A reversal can cross the same in-clip point twice. Bolt-action weapons disable fire-time eject via
a weapon instance-data flag (`ModBoltAction` OMOD, bit `0x400000`) and eject from an
animation-driven `EjectShellCasingHandler::executeHandler` during the bolt clip, the clip
`ClipSpeed` reverses. Both paths converge on `TESObjectWEAP::EjectShellCasing`
(`REL::ID 1578899`, free function so MinHook), which keeps no dedupe state; a second call spawns a
second `BSTempEffectDebris`. Confirmed real in-game, guard confirmed fixed.

- **Per-cycle latch, not a reversal-window check.** `ShouldSuppressCasingEject()` checks
  `s_chamberHasEjected`, reset in `EndChamberActive` and while disabled. Never reset in
  `OnBeginChamber`: the real eject can arrive before self-start sets `s_chamber.active`, so
  resetting there would wipe a legitimate eject. It does not gate on "reversal active": the
  legitimate first eject can itself land inside a reversal window.
- **Live probe, not `s_chamber.active`**: for the same ordering reason it does its own
  `FindChamberClip` probe when called. This also returns "not our concern" for non-bolt-action
  weapons (no chamber clip), so the latch can never suppress an unrelated weapon.

## "Animation Speed Modulation" menu page

The page's simulate buttons trigger **real gameplay actions**, not just forced inputs. See
`TunableRegistry.md` for the generic simulate-toggle rules.

### Chambering simulate (`SimulateChamberFiring`)

- **Fire trigger.** `AttackBlockHandler::OnButtonEvent` handles `"PrimaryAttack"` with the same
  held-button structure as `"SecondaryAttack"`, so
  `InputBlockHooks::RequestSyntheticFirePress()` injects a one-shot press+release (unconditional
  next-frame release). See `InputBlockHooks.md`.
- **Ammo must be left exactly as found.** `Actor::GetCurrentAmmoCount`/`SetCurrentAmmoCount`
  (`0x140e70580`/`0x140e70850`, `REL::ID 184463`/`940905`; now in `AmmoUtils.h`) are **not** raw
  field writes: increasing the count pulls a round from inventory. Sequence:
  1. Capture the magazine count before the press; if 0, top up 0→1 (so a shot can fire).
  2. Snapshot `FireDeviationHook::GetFireCount()` (monotonic counter in the real projectile hook)
     before the press and compare after. The synthetic press can silently fail, so refund must be
     fire-confirmed.
  3. Shot confirmed: give 1 round back to the pool (`AddObjectToContainer`) **then**
     `SetCurrentAmmoCount(original)`. Order matters: the give-back supplies the round the top-up
     pulls. Net: magazine restored, pool and total unchanged. Skipping the magazine restore lets
     repeated presses drain the magazine to 0.
  4. No shot: reverse the pre-fire top-up back to 0 (safe, nothing else touched the count).
     Never refund in this case or a free round appears.
- **Resolution** lives in `Tick()`: done when `IsChamberActive()` confirms a clip, or after a 1s
  timeout (no chamber clip is detectable otherwise → "no chambering animation" notice). The
  "did not fire" notice must not be gated on `kEnabled` (shot detection comes from
  `FireDeviationHook`); only "no chambering animation" depends on it.

### Draw / sheathe simulate

- **Sheathe**: `Actor::NotifyAnimationGraphImpl("Unequip")` guarded on `weaponState != kSheathed`
  (technique from the PutUrGunIn mod).
- **Draw**: synthetic `"ReadyWeapon"` press (`InputBlockHooks::RequestSyntheticReadyWeaponPress`),
  guarded on `weaponState == kSheathed`, confirmed by `Tick()` seeing the state leave
  `kSheathed` within 1s (`s_playDrawPending`/`s_playDrawTimeout`), else "did not draw".
  `ReadyWeaponHandler` is overloaded (also drives activation/grab/pickup), a residual misfire
  risk accepted because the alternatives failed: `ActorEquipManager::EquipObject` with
  `forceEquip=false` silently did nothing; `forceEquip=true` drew but locked the weapon as
  forced-equipped, blocking weapon switches until a save reload. There is no "Equip" graph event
  symmetric to `"Unequip"`.
- **Never touch `"ReadyWeapon"` for the sheathe path**; that's what `NotifyAnimationGraphImpl` is for.

### Simulate-toggle design

- **Per-term effective pressure.** Width, Depth, Reversal Duration and Reversal Speed are each a
  Calm/Stressed pair. A single shared pressure override would make "Stressed Width + Calm Depth"
  contradictory, so `RollDips`/`EnsureChamberReversalsRolled` compute a separate
  `pressureForWidth/Depth/Duration/Speed`; each toggle only affects its own term's lerp input.
  No isolation pool is needed since dips are a discrete once-per-cycle roll.
- **Force counts.** Any Width/Depth toggle forces dip count to 2; Reversal Duration/Speed toggles
  force-arm every point, so a demo never silently produces nothing.
- **Edge-Placement** is deterministic (centers at exactly `margin`/`1-margin`, alternating for 2
  dips), bypassing the RNG: a "demo this constraint" button should be repeatable. While active,
  width/depth are fixed at the midpoint of their `[min,max]` range, not live pressure (outside
  combat that read as near-minimum and was invisible).
- **Capacity vs. tunable.** `kChamberDipCapacity`/`kDrawDipCapacity` (fixed `constexpr int = 10`)
  are the real array bound; the live `kChamber/DrawDipMaxCount` tunable's `.max` equals it.
- **Notices.** `GAHActionButton` carries a `Notice` (like `GAHTunable<T>`) for errors ("already
  drawn/sheathed", "no weapon equipped", "no chambering animation", "did not fire/draw"), which
  auto-expire via a per-button `kNoticeDisplaySec = 5.0f` countdown in `Tick()`. Duplicated
  buttons (`kSimChamberFiringDips`, `kSimPlayDrawDips`, `kSimPlaySheatheDips` in the Dips group)
  are separate instances, so every set/clear call site updates both copies.
- **Duplicate widget IDs** (a general `F4SEMenuFrameworkIntegration` bug first hit here because
  Chamber/Draw groups share labels): see `MenuFrameworkIntegration.md`.

## Known open

- Reversal approach dip, dip/reversal separation: not yet retested in-game after the last changes.
