# GunsAreHeavy — Technical Reference

---

## What This Mod Does

Overhauls weapon handling mechanics in Fallout 4 to be in-line with modern day tactical survival shooter games.
Pure C++ F4SE plugin — theoretically no Papyrus nor ESP required for core function.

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
  AnimEventHook.cpp/.h         — vtable hook: BSAnimationGraphEvent::ProcessEvent; central event
                                  dispatch (draw/sheathe/ADS/reload/drink/camera-override state
                                  flags) + reactive vanilla-lowering recovery
  AnimGraphRE.h                — minimal Havok (hkb) type port; not covered by vendored CommonLibF4
  AttachmentScaling.cpp/.h     — OMOD-aware BGSAimModel scale multipliers, feeds ProcRecoil
  CQBAiming.cpp/.h             — close-quarters aiming adjustment
  CameraHooks.cpp/.h           — camera hook set (ADS-follower gate chain, etc.)
  ClipSpeed.cpp/.h             — frame-by-frame weapon draw speed control via Havok
  CrouchLower.cpp/.h           — crouch-based lowering
  DebugOverlay.cpp/.h          — D3D11 present hook + ImGui debug overlay (GUNSAREHEAVY_OVERLAY builds only)
  FatigueOscillator.cpp/.h     — two-frequency Lissajous sway; normalized velocity getters
  FatigueSystem.cpp/.h         — AP drain while ADS; stationary/crouch regen
  FidgetSound.cpp/.h           — lower/raise settle sound; sends fidgetStart anim event
  FireDeviationHook.cpp/.h     — MinHook on projectile launch; applies pose-based deviation to bullet
  Flinch.cpp/.h                — flinch / explosion rotational kick
  FovSmoothing.cpp/.h          — FOV spring smoothing
  InertiaUpdate.cpp/.h         — per-frame spring-damper core; PlayerInputHandler
  InputBlockHooks.cpp/.h       — input-blocking hooks
  JumpImpulse.cpp/.h           — jump takeoff impulse
  LeanPositioning.cpp/.h       — lean pose positioning for Uneducated Shooter
  LimbPainOverride.cpp/.h      — masks arm/leg condition scaling while on painkillers (MAIM Redux compat)
  LookInertia.cpp/.h           — look/camera inertia
  LoweringBlock.cpp/.h         — blocks vanilla GunDown/WeapLower/GunUp so the mod's own lowering
                                  systems own that state instead
  MathUtils.h                  — math helpers; tuning-constant naming convention
  MovementScaling.cpp/.h       — centralized per-frame speed calculation/storage
  PitchLeveling.cpp/.h         — pitch-leveling engagement spring
  Plugin.h                     — version/name constants
  ProcRecoil.cpp/.h            — per-shot spring impulse (sway velocity + RNG direction)
  ProximityBrace.cpp/.h        — wall/corner/ledge brace detection
  ProximityLower.cpp/.h        — raycast + NPC-proximity contextual lowering
  RaiseSuppression.cpp/.h      — suppresses some additive offset based systems for a short window after firing
  RaycastUtils.h               — raycast helpers
  RelaxedLower.cpp/.h          — idle/relaxed lowering; toggled via input; drives GunDown/GunUp
  ReloadADSHold.cpp/.h         — reload-while-ADS hold handling
  SharedTuning.h               — cross-feature tuning intrinsics owned by no single feature
  SkeletonUtils.h              — bone-creation helper
  SkyShim.h                    — minimal RE::Sky accessor; not wrapped by vendored CommonLibF4
  SpecialScaling.cpp/.h        — SPECIAL-derived scale multipliers
  SpeedLower.cpp/.h            — speed-based contextual lowering; Agility-scaled; fire-raise
  SprintSpeedModulation.cpp/.h — vtable hook: DoGetMovementSpeed; Hill equation sprint speed shaper
  SprintTransition.cpp/.h      — sprint-entry/exit follower curve
  StrafeRoll.cpp/.h            — strafe-based roll tilt
  TransitionTuning.h           — shared transition-curve tuning constants
  ViewmodelDoF.cpp/.h          — depth-of-field IMOD on fire/ADS enter/exit
  VignetteOverlay.cpp/.h       — screen vignette rendering
  WaterRaise.cpp/.h            — weapon raise while in water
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

---

## What Is Not In Scope

- Papyrus scripting
- Next-gen (NG) version of the game
