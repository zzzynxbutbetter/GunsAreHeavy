# GunsAreHeavy — Technical Reference

---

## What This Mod Does

Overhauls weapon handling mechanics in Fallout 4 to be in-line with modern day tactical survival shooter games.

---

## Design Rationale — `docs/architecture/`

**Read the relevant file in `docs/architecture/` before making any non-trivial change to a feature
it covers.** This project is published for the wider FO4 modding community to read, so `src/`
comments are kept short and readable (what/how, not why) — the actual design rationale for the
mod's denser systems (non-obvious decisions, sign/unit conventions, invariants, empirically-tuned
constants, and "tried X and reverted it" history, including regressions that were fixed once and
could silently reappear) lives in **one small file per feature**, `docs/architecture/<Feature>.md`,
named to mirror the Source Map below. `ARCHITECTURE.md` at the repo root is only the index.

A short inline comment pointing to a section (`See ARCHITECTURE.md#Feature`) is how the source marks
"there's more context here"; it means `docs/architecture/<Feature>.md`. Always follow that pointer
before touching the code it's attached to, and treat the doc as more authoritative than any
inference from reading the code alone, since it captures history (reverted experiments, confirmed
bugs) that isn't derivable from the current code state at all. **Load only the file you need**, not
the whole directory (the index lists cross-cutting files like `TunableRegistry`, `MathUtils`,
`CameraHooks` worth reading when they apply).

**Files record current state, not a changelog.** Keep invariants, conventions, tuned constants,
rejected approaches (what was tried, why it failed, why the current approach avoids it), real
incidents, and open/unverified items. Don't append "round N fix" or "converted on <date>"
narrative: that's `git log`. When you change a feature, rewrite its file to the new current state.
Mark unconfirmed fixes as hypotheses until the user retests.

Not every feature has a file — many are simple enough that short inline comments are the whole
story (no hidden rationale to extract). When implementing or changing a feature with a genuinely
non-obvious design decision — whether or not it already has a file — add or update its entry
rather than writing a long inline comment in the source; a missing or stale doc for a real "why" is
a bug in the documentation, not just an inconvenience, since future work (by a human or by an AI in
a fresh session with no memory of this codebase's history) depends on it being there. A new
feature gets a new `docs/architecture/<Feature>.md` plus a row in the `ARCHITECTURE.md` index.

---

## Build Order for Testing

`release` and `debug` presets both deploy to the **same**
`XSE_FO4_MODS_PATH/GunsAreHeavy/F4SE/Plugins/` folder, so whichever preset is built last is
what actually ends up loaded in MO2.

**If you build both presets, build `debug` last.** `debug` carries `GUNSAREHEAVY_OVERLAY` —
the in-game ImGui debug overlay — which is how system state (springs, FOV, vignette,
fatigue, etc.) is inspected in-game while testing. If `release` is built after `debug`, the
deployed DLL silently loses the overlay with no obvious signal that testing capability
regressed.

---

## Source Map

```
src/
  AdrenalineJitter.cpp/.h      — adrenaline jitter oscillator contribution
  AmmoUtils.h                  — magazine/reserve ammo helpers for chambering/reload simulations
  AnimEventHook.cpp/.h         — vtable hook: BSAnimationGraphEvent::ProcessEvent; central event
                                  dispatch (draw/sheathe/ADS/reload/drink/camera-override state
                                  flags) + reactive vanilla-lowering recovery
  AnimGraphRE.h                — minimal Havok (hkb) type port; not covered by vendored CommonLibF4
  AttachmentScaling.cpp/.h     — OMOD-aware BGSAimModel scale multipliers, feeds ProcRecoil
  CrosshairHide.cpp/.h         — hides the HUD crosshair during ADS reloads (MinHook on UpdateCrosshairAlpha)
  CQBAiming.cpp/.h             — close-quarters aiming adjustment
  CameraHooks.cpp/.h           — camera hook set (ADS-follower gate chain, etc.)
  CasingEjectGuard.cpp/.h      — MinHook on TESObjectWEAP::EjectShellCasing; suppresses duplicate
                                  casing ejects caused by ClipSpeed chamber reversals
  ClipSpeed.cpp/.h             — frame-by-frame weapon draw speed control via Havok
  CrouchLower.cpp/.h           — crouch-based lowering
  DebugOverlay.cpp/.h          — D3D11 present hook + ImGui debug overlay (GUNSAREHEAVY_OVERLAY builds only)
  F4SEMenuFramework.h          — vendored F4SE Menu Framework client API header
  F4SEMenuFrameworkIntegration.cpp/.h — renders TunableRegistry pages in the F4SE Menu Framework
                                  panel; one shared popout window
  FatigueOscillator.cpp/.h     — three independent per-axis sway oscillators; normalized velocity getters
  FatigueSystem.cpp/.h         — AP drain while ADS; stationary/crouch regen
  FidgetSound.cpp/.h           — lower/raise settle sound; sends fidgetStart anim event
  Fidgets.cpp/.h               — post-firing fidget sequences: hip animation, ADS simulated sway blip
  FireDeviationHook.cpp/.h     — MinHook on projectile launch; applies pose-based deviation to bullet
  Flinch.cpp/.h                — flinch / explosion rotational kick
  FovSmoothing.cpp/.h          — FOV spring smoothing
  HLSL/                        — ViewmodelDoFShader's compute/pixel shaders
  HotkeyBinding.h              — key/modifier matching for Kind::kKey hotkey tunables
  InertiaUpdate.cpp/.h         — per-frame spring-damper core; PlayerInputHandler
  InputBlockHooks.cpp/.h       — input-blocking hooks
  InstabilityLayer.cpp/.h      — reactive three-oscillator wobble gated on other systems' motion; see ARCHITECTURE.md#InstabilityLayer
  JumpImpulse.cpp/.h           — jump takeoff impulse
  LeanPositioning.cpp/.h       — lean pose positioning for Uneducated Shooter
  LimbPainOverride.cpp/.h      — masks arm/leg condition scaling while on painkillers (MAIM Redux compat)
  LookInertia.cpp/.h           — look/camera inertia
  LoweringBlock.cpp/.h         — blocks vanilla GunDown/WeapLower/GunUp so the mod's own lowering
                                  systems own that state instead
  MathUtils.h                  — math helpers; tuning-constant naming convention
  Misc.h                       — "Miscellaneous" menu page (e.g. Disable All Simulation Toggles)
  MotionLimits.h               — hardcoded pose-jump (teleport/spike) rejection limits; never exposed
  MovementScaling.cpp/.h       — centralized per-frame speed calculation/storage
  PitchLeveling.cpp/.h         — pitch-leveling engagement spring
  Plugin.h                     — version/name constants
  PoseGuard.cpp/.h             — catches invalid camera/FOV/pose values; opt-in diagnostic logging
  ProcRecoil.cpp/.h            — per-shot spring impulse (sway velocity + RNG direction)
  ProximityBrace.cpp/.h        — wall/corner/ledge brace detection
  ProximityLower.cpp/.h        — raycast + NPC-proximity contextual lowering
  RaiseSuppression.cpp/.h      — suppresses some additive offset based systems for a short window after firing
  RaycastUtils.cpp/.h          — raycast helpers
  RelaxedLower.cpp/.h          — idle/relaxed lowering; toggled via input; drives GunDown/GunUp
  ReloadADSHold.cpp/.h         — reload-while-ADS hold handling
  ReloadBlurOverride.cpp/.h    — removes the Cinematic Reloads blur imagespace during ADS reloads
  ScopeBranchOverride.cpp/.h   — forces ScopeAiming/hides ScopeNormal during ADS reloads and chambering
  SharedTuning.h               — cross-feature tuning intrinsics owned by no single feature
  SimIsolation.h               — Lerp/Factor/Flag samplers for simulate-toggle ground-truth isolation
  SkeletonUtils.h              — bone-creation helper
  SkyShim.h                    — minimal RE::Sky accessor; not wrapped by vendored CommonLibF4
  SpecialScaling.cpp/.h        — SPECIAL-derived scale multipliers
  SpeedLower.cpp/.h            — speed-based contextual lowering; Agility-scaled; fire-raise
  SprintSpeedModulation.cpp/.h — ramps sprint speed in via a temporary speedMult actor-value modifier
  SprintTransition.cpp/.h      — sprint-entry/exit follower curve
  StrafeRoll.cpp/.h            — strafe-based roll tilt
  TransitionTuning.cpp/.h      — ADS Transitions / Stance Transitions tunables and spring scaling
  TunableRegistry.cpp/.h       — self-registering GAHTunable settings, INI persistence, menu model
  ViewmodelDoFShader.cpp/.h    — near-field viewmodel depth-of-field (HLSL, composited at Present)
  VignetteOverlay.cpp/.h       — screen vignette rendering
  WaterRaise.cpp/.h            — weapon raise while in water
  WeaponUtils.h                — equipped-weapon lookup, pistol check, engine aim state (gunState)
  WeaponDrift.cpp/.h           — idle weapon drift
  WeightScaling.cpp/.h         — weapon/armor weight + SPECIAL cache; feeds InertiaUpdate/FatigueSystem/LookInertia
  WetShiver.cpp/.h             — environmental shivering; reuses the AdrenalineJitter oscillator
  main.cpp                     — F4SEPlugin_Load, message listener, Install() calls
  pch.h                        — RE/Fallout.h, F4SE/F4SE.h, spdlog (precompiled header)
```

---

## CommonLibF4 APIs Used in This Project

### Player and skeleton
```cpp
auto* player   = RE::PlayerCharacter::GetSingleton();
RE::NiNode* fp = player->firstPerson3D.get();

RE::NiAVObject* obj = fp->GetObjectByName(RE::BSFixedString{ "NodeName" });
RE::NiNode* node    = obj->IsNode();   // null if not NiNode

// Children — snapshot before modifying; may have null slots
for (auto& child : node->children) {
    if (auto* c = child.get()) { ... }
}

// NiPointer: ctor from raw ptr is explicit — use .reset(), never =
RE::NiPointer<RE::NiAVObject> ptr;
ptr.reset(rawPtr);

parent->AttachChild(child, false);
parent->DetachChild(child, detached);  // out-param overload keeps child alive
parent->DetachChild(child);            // discard overload
```

### Actor values
```cpp
RE::ActorValueInfo* apAVI       = RE::ActorValue::GetSingleton()->actionPoints;
RE::ActorValueInfo* regenRateAV = RE::ActorValue::GetSingleton()->restoreAPRate;
RE::ActorValueInfo* strAVI      = RE::ActorValue::GetSingleton()->strength;
RE::ActorValueInfo* endAVI      = RE::ActorValue::GetSingleton()->endurance;
RE::ActorValueInfo* agiAVI      = RE::ActorValue::GetSingleton()->agility;

float val   = player->GetActorValue(*apAVI);
float regen = player->GetActorValue(*regenRateAV);  // live rate, includes perks

// kTemporary = 2; positive delta adds, negative removes
constexpr auto kTemporary = static_cast<RE::ACTOR_VALUE_MODIFIER>(2);
player->ModActorValue(kTemporary, *apAVI, -drainAmount);
player->ModActorValue(kTemporary, *apAVI, +regenAmount);
```

### Animation event sink hook
```cpp
// BSTEventSink<BSAnimationGraphEvent> at PlayerCharacter* + 0x038, vtable slot [1]
struct BSAnimationGraphEvent {
    BSFixedString tag;      // always '@' in FO4
    BSFixedString payload;  // the event name to match
};
```

### Per-frame callback
```cpp
class MyHandler : public RE::PlayerInputHandler {
    bool ShouldHandleEvent(const RE::InputEvent*) override { return false; }
    void PerFrameUpdate() override { /* game-thread, every frame */ }
};
auto* controls = RE::PlayerControls::GetSingleton();
controls->RegisterHandler(new MyHandler(controls->data)); // data lives on PlayerControls, not PlayerCharacter
```

### Crouch detection
```cpp
player->stance == 1u   // IsSneaking() absent in this CommonLibF4 build
```

### NiTransform layout
```cpp
// NiTransform (size 0x40):
NiMatrix3  rotate;     // +0x00  3×4 padded floats
NiPoint3   translate;  // +0x30
float      scale;      // +0x3C
```

### Hook mechanism: vtable-write vs. MinHook

The choice is dictated by the target, not style — this project applies the rule consistently:
- Target is a **virtual method** with a vtable slot (e.g. `BSAnimationGraphEvent::ProcessEvent`) → vtable-write (`REL::safe_write`, see top-level CLAUDE.md). No trampoline needed; the original function is untouched.
- Target is a **free/static function** with no vtable slot → MinHook (see `FireDeviationHook.cpp` below). Required specifically because of the pre-NG RIP-relative-prologue gotcha (top-level CLAUDE.md).

### Function hook via MinHook (non-virtual target)

```cpp
// src/FireDeviationHook.cpp — hooks the engine's projectile-launch function directly.
using LaunchFn_t = RE::ObjectRefHandle(*)(RE::ProjectileLaunchData*);
static LaunchFn_t s_origLaunch{ nullptr };

RE::ObjectRefHandle HookedLaunch(RE::ProjectileLaunchData* a_data) {
    // RE::ProjectileLaunchData fields read/written here:
    //   shooter (TESObjectREFR*), xAngle/zAngle (pitch/yaw floats),
    //   origin (NiPoint3), useOrigin (bool), fromWeapon, coneOfFireRadiusMult
    return s_origLaunch(a_data);
}

constexpr REL::ID kLaunchID{ 0x16292E };
REL::Relocation<LaunchFn_t> launchFn{ kLaunchID };
MH_CreateHook(reinterpret_cast<LPVOID>(launchFn.address()),
              reinterpret_cast<LPVOID>(HookedLaunch),
              reinterpret_cast<LPVOID*>(&s_origLaunch));
MH_EnableHook(reinterpret_cast<LPVOID>(launchFn.address()));
```

### Global pointer/value via `REL::Relocation<T*>` / `T**`

Same `REL::Relocation<T>` template used for "Address resolution" above, just pointed at a stored value or pointer instead of code — dereference once to read/use it.

```cpp
// src/CameraHooks.cpp — a global NiAVObject* pointer variable living in the exe
static REL::Relocation<RE::NiAVObject**> s_ptr_1stPersonCamera{ REL::ID(380177) };
if (auto* cam = *s_ptr_1stPersonCamera) { /* use cam */ }

// A global float value (engine delta time)
static REL::Relocation<float*> s_deltaTime{ REL::ID(1013228) };
float dt = *s_deltaTime;
```

### Unwrapped-type shims

CommonLibF4 doesn't wrap every engine type. When it doesn't, shim just the fields you need, with offsets confirmed against another shipping plugin's source or reverse engineering — see `src/SkyShim.h` (`RE::Sky` singleton + `Mode` enum + raw offset reads, confirmed against F4-RainSplashes) and the local `RE::NiCamera`/`NiFrustum` declaration in `CameraHooks.cpp`. Use these as the template for shimming other unwrapped types — don't add speculative offsets without a similar confirmation source.

### Equipped weapon / OMOD instance-data pattern

```cpp
// src/AttachmentScaling.cpp
for (const auto& equip : player->currentProcess->middleHigh->equippedItems) {
    if (equip.item.object && equip.item.object->IsWeapon()) {
        auto* weapon = static_cast<RE::TESObjectWEAP*>(equip.item.object);
        auto* instData = static_cast<RE::TESObjectWEAP::InstanceData*>(equip.item.instanceData.get());
        // OMOD-modified stat if present, else fall back to the weapon's base stat —
        // this instance-data-with-base-fallback shape recurs wherever OMOD stats are read.
        auto* aimModel = instData && instData->aimModel ? instData->aimModel : weapon->weaponData.aimModel;
    }
}
```

### Debug overlay entry per feature (`#ifdef GUNSAREHEAVY_OVERLAY`)

`src/DebugOverlay.cpp` (D3D11 present hook + Dear ImGui, `src/imgui/`) is a single ImGui window built around an `ImGui::Combo("Active System Debug", ...)` picker (`systems[]`, ~line 611) rather than literal ImGui tabs — selecting an entry renders that one feature's debug branch below it. Whole thing only exists in the `debug` preset (`GUNSAREHEAVY_OVERLAY`); see "Build Order for Testing" above for why `debug` must be built *last* if both presets get built, or the overlay silently disappears from the deployed DLL.

Nearly every feature system (`FireDeviationHook`, `SprintSpeedModulation`, `ProcRecoil`, `AttachmentScaling`, etc.) follows the same three-part convention to plug into it:

```cpp
// Feature.h
#ifdef GUNSAREHEAVY_OVERLAY
struct DebugData { /* whatever state is worth inspecting live */ };
static DebugData GetDebugData();
#endif

// Feature.cpp
#ifdef GUNSAREHEAVY_OVERLAY
Feature::DebugData Feature::GetDebugData() {
    DebugData d;
    d.someState = s_someInternalState;
    return d;
}
#endif

// DebugOverlay.cpp — add the feature's name to systems[], then its branch:
if (s_selectedSystemIndex == N) {
    const auto data = Feature::GetDebugData();
    ImGui::Text("someState: %.3f", data.someState);
}
```

This is the project's normal way of making new or changed behavior inspectable in-game instead of relying on spdlog alone (see "Diagnostics & Stability" in the top-level CLAUDE.md). When adding a feature, or materially changing an existing one's internal state, add or update its `GetDebugData()` + combo entry the same way rather than leaving it overlay-blind.

### Tunables and menu pages (`src/TunableRegistry.h`, `src/F4SEMenuFrameworkIntegration.cpp`)

Feature tuning values are self-registering `TunableRegistry::GAHTunable<T>` objects declared in the
feature's header, not plain `constexpr`s. Each is persisted to `GunsAreHeavy.ini` under its `key` and
shown on the menu page named by its `section`, under the header named by its `group`:

```cpp
inline TunableRegistry::GAHTunable<float> kOscFreqRoll{{
    .section = "Instability Layer", .group = "Core", .key = "OscFreqRoll",
    .label = "Roll Frequency",
    .description = "Frequency for the roll oscillator",
    .defaultValue = 1.4f, .min = 0.01f, .max = 10.0f,       // slider range only
    .hardMin = -1000.0f, .hardMax = 1000.0f,                 // real clamp; only where a value breaks math
}};
float f = kOscFreqRoll;          // operator T() — reads like the old constexpr
float g = kOscFreqRoll.value;    // explicit form
```

- **Other fields:** `.isEnabled` (grays the widget out), `.onChanged`, `.transient = true` (simulate toggles: never saved), `.inlineWithPrevious`.
- **Buttons:** `GAHActionButton` (with `.invoke`) adds a menu button.
- **Simulate toggles:** these must drive real logic, usually a "ground-truth isolation" pool where every other term in the group reads neutral while any toggle is on. Sample each input with `SimIsolation::Lerp`/`Factor`/`Flag` (`src/SimIsolation.h`). See `ARCHITECTURE.md#TunableRegistry`.
- **New pages:** a page with a new `section` also needs a `Render<X>Page()` wrapper plus an `AddSectionItem` call in `F4SEMenuFrameworkIntegration.cpp`'s `Install()`, or its tunables never appear in the menu.
- **Shipped defaults:** a tuned value goes in `.defaultValue`, which only affects fresh installs and reset-to-default.

### Raycasting layer masks (`src/RaycastUtils.h`/`.cpp`)

`TESObjectCELL::Pick`-based raycasting (`CastRay3D`, `CastHorizontalRay`, `CastDownRay`, `CastRayFraction`), used by `WaterRaise`/`ProximityLower`/`Flinch` for occlusion and ground/water detection. The `COL_LAYER` bit constants it defines (`kLayerWater = 1ULL<<11`, `kLayerTerrain = 1ULL<<13`) were obtained directly from FO4Edit and have been verified sound in-game.

---

## What Is Not In Scope

- Papyrus scripting
- NG (Next-gen) and AE (Anniversary edition) support