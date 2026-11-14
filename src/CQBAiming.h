#pragma once

#include "TunableRegistry.h"

namespace CQBAiming
{
	// Forward-declared for the simulate toggles' onChanged callbacks, like AdrenalineJitter::OnFire().
	void SetSimulatedActive(bool a_active);

	// Tuning: see ARCHITECTURE.md#CQBAiming for the pose/camComp design.

	// ---- Core: hotkey, pose offset, and the spring that blends into it ----

	// Master switch. While off, Tick()/Toggle()/OnADSEnter() do nothing and the getters read inert; also grays out
	// every other entry on this page, including the simulate toggles.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "CQB Aiming", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, the CQB aim pose produces no effect, and every "
			"other setting on this page (including Simulate toggles) is grayed out.",
		.defaultValue = true,
	}};

	// Keyboard or mouse-button hotkey (see kMouseButtonCodeBase) captured as one click-then-press chord with its modifier.
	// Unbound by default so a fresh install never claims a key in use. See ARCHITECTURE.md#CQBAiming.
	inline TunableRegistry::GAHTunable<int> kHotkeyCode{{
		.section = "CQB Aiming", .group = "Core", .key = "HotkeyCode",
		.label = "Toggle CQB Aim Pose",
		.description = "Key or mouse button (optionally with Shift/Ctrl/Alt held) that toggles "
			"the CQB aim pose while aiming down sights. Unbound by default. Left/Right mouse "
			"cannot be bound (fire/ADS).",
		.defaultValue = -1, .min = -1,
		.max = TunableRegistry::kMouseButtonCodeBase + 4, .isKey = true,
		.pairedModifierKey = "HotkeyModifierCode",
	}};

	// Optional modifier captured with the hotkey (e.g. Ctrl+X), folded into kHotkeyCode's button and never drawn on its
	// own (see Entry::pairedModifierKey). -1/None = the hotkey alone triggers.
	inline TunableRegistry::GAHTunable<int> kHotkeyModifierCode{{
		.section = "CQB Aiming", .group = "Core", .key = "HotkeyModifierCode",
		.label = "Toggle CQB Aim Pose Modifier",
		.description = "Optional modifier held together with the toggle key/button above (e.g. "
			"Ctrl+X instead of just X). Either physical side (Left or Right Shift/Ctrl/Alt) counts.",
		.defaultValue = TunableRegistry::kModifierNone,
		.min = TunableRegistry::kModifierNone, .max = TunableRegistry::kModifierAltVk,
		.isModifier = true,
	}};

	// Toggles the pose as if the hotkey were pressed, auto-entering ADS first (one-shot). Unchecking only turns the pose
	// off; it does not exit ADS. See SetSimulatedActive().
	inline TunableRegistry::GAHTunable<bool> kSimTogglePose{{
		.section = "CQB Aiming", .group = "Core", .key = "SimTogglePose",
		.label = "Simulate Toggle CQB Aim Pose",
		.description = "Toggles the CQB aim pose exactly as if pressing the bound key, entering "
			"ADS first if not already aiming. Unchecking only turns the pose off, not ADS.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			SetSimulatedActive(self.value);
		},
	}};

	// Default for the "remember" toggle — see SetRemember/GetRemember below.
	inline TunableRegistry::GAHTunable<bool> kRememberDefault{{
		.section = "CQB Aiming", .group = "Core", .key = "RememberDefault",
		.label = "Remember CQB Aim Pose",
		.description = "If enabled, will remember if the CQB aim pose was active when exiting "
			"ADS, and will immediately reenter CQB aim when reentering ADS.",
		.defaultValue = true,
	}};

	inline TunableRegistry::GAHTunable<float> kSpringK{{
		.section = "CQB Aiming", .group = "Core", .key = "SpringK",
		.label = "Spring Stiffness",
		.description = "Base stiffness for the spring that smooths the transition between poses",
		.defaultValue = 120.0f, .min = 1.0f, .max = 1000.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
	}};
	inline TunableRegistry::GAHTunable<float> kDampingRatio{{
		.section = "CQB Aiming", .group = "Core", .key = "DampingRatio",
		.label = "Spring Damping Zeta",
		.description = "Fixed damping ratio for the spring that smooths the transition between poses",
		.defaultValue = 1.2f, .min = 0.01f, .max = 2.0f, // critically damped
		.hardMin = 0.0f, // negative zeta injects energy every step instead of removing it — runaway divergence
	}};

	// Fixed 6DOF translate offset, reached at factor == 1.
	inline TunableRegistry::GAHTunable<float> kTranslateX{{
		.section = "CQB Aiming", .group = "Core", .key = "TranslateX",
		.label = "X Translation",
		.description = "Units along the X direction (right) the weapon should translate when the "
			"CQB aim pose is toggled on",
		.defaultValue = -3.0f, .min = -10.0f, .max = 10.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kTranslateY{{
		.section = "CQB Aiming", .group = "Core", .key = "TranslateY",
		.label = "Y Translation",
		.description = "Units along the Y direction (forward) the weapon should translate when "
			"the CQB aim pose is toggled on",
		.defaultValue = 3.0f, .min = -10.0f, .max = 10.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kTranslateZ{{
		.section = "CQB Aiming", .group = "Core", .key = "TranslateZ",
		.label = "Z Translation",
		.description = "Units along the Z direction (up) the weapon should translate when the "
			"CQB aim pose is toggled on",
		.defaultValue = -2.0f, .min = -10.0f, .max = 10.0f,
	}};

	// ---- Degree-authored defaults for the rotation angles below ----
	inline TunableRegistry::GAHTunable<float> kPoseRollAngleDeg{{
		.section = "CQB Aiming", .group = "Core", .key = "PoseRollAngleDeg",
		.label = "Roll Angle",
		.description = "Roll angle to be applied to the weapon when the CQB aim pose is toggled on",
		.defaultValue = -35.0f, .min = -180.0f, .max = 180.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kPosePitchAngleDeg{{
		.section = "CQB Aiming", .group = "Core", .key = "PosePitchAngleDeg",
		.label = "Pitch Angle",
		.description = "Pitch angle to be applied to the weapon when the CQB aim pose is toggled on",
		.defaultValue = 0.0f, .min = -180.0f, .max = 180.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kPoseYawAngleDeg{{
		.section = "CQB Aiming", .group = "Core", .key = "PoseYawAngleDeg",
		.label = "Yaw Angle",
		.description = "Yaw angle to be applied to the weapon when the CQB aim pose is toggled on",
		.defaultValue = 0.0f, .min = -180.0f, .max = 180.0f,
	}};

	// Scaling: pose spring stiffness (K multiplier), see ComputeEffectiveSpringK. Each simulate toggle forces one factor
	// to max, the rest to neutral, and engages the pose. See ARCHITECTURE.md#CQBAiming.

	inline TunableRegistry::GAHTunable<bool> kSimWeightPenalty{{
		.section = "CQB Aiming", .group = "Scaling", .key = "SimWeightPenalty",
		.label = "Simulate Weapon Weight Penalty",
		.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { kSimTogglePose.value = true; SetSimulatedActive(true); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kWeightPenaltyFrac{{
		.section = "CQB Aiming", .group = "Scaling", .key = "WeightPenaltyFrac",
		.label = "Weapon Weight Penalty",
		.description = "Percentage of stiffness reduction at maximum equipped weapon weight",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimArmArmorWeightPenalty{{
		.section = "CQB Aiming", .group = "Scaling", .key = "SimArmArmorWeightPenalty",
		.label = "Simulate Arm Armor Weight Penalty",
		.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { kSimTogglePose.value = true; SetSimulatedActive(true); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kArmArmorWeightPenaltyFrac{{
		.section = "CQB Aiming", .group = "Scaling", .key = "ArmArmorWeightPenaltyFrac",
		.label = "Arm Armor Weight Penalty",
		.description = "Percentage of stiffness reduction at maximum equipped arm armor weight",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFatiguePenalty{{
		.section = "CQB Aiming", .group = "Scaling", .key = "SimFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { kSimTogglePose.value = true; SetSimulatedActive(true); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kFatiguePenaltyFrac{{
		.section = "CQB Aiming", .group = "Scaling", .key = "FatiguePenaltyFrac",
		.label = "Fatigue Penalty",
		.description = "Percentage of stiffness reduction at 0 AP",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimStrBonus{{
		.section = "CQB Aiming", .group = "Scaling", .key = "SimStrBonus",
		.label = "Simulate Strength Bonus",
		.description = "Simulates 10 Strength for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { kSimTogglePose.value = true; SetSimulatedActive(true); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kStrBonusFrac{{
		.section = "CQB Aiming", .group = "Scaling", .key = "StrBonusFrac",
		.label = "Strength Bonus",
		.description = "Percentage of stiffness increase at 10 strength",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMovePenalty{{
		.section = "CQB Aiming", .group = "Scaling", .key = "SimMovePenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum move speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { kSimTogglePose.value = true; SetSimulatedActive(true); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kMovePenaltyFrac{{
		.section = "CQB Aiming", .group = "Scaling", .key = "MovePenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Percentage of stiffness reduction at maximum move speed",
		.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimCrouchBonus{{
		.section = "CQB Aiming", .group = "Scaling", .key = "SimCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { kSimTogglePose.value = true; SetSimulatedActive(true); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kCrouchBonusFrac{{
		.section = "CQB Aiming", .group = "Scaling", .key = "CrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of stiffness increase when crouched",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimPowerArmorBonus{{
		.section = "CQB Aiming", .group = "Scaling", .key = "SimPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { kSimTogglePose.value = true; SetSimulatedActive(true); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kPowerArmorBonusFrac{{
		.section = "CQB Aiming", .group = "Scaling", .key = "PowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of stiffness increase while using power armor",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimArmConditionPenalty{{
		.section = "CQB Aiming", .group = "Scaling", .key = "SimArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { kSimTogglePose.value = true; SetSimulatedActive(true); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kArmConditionPenaltyFrac{{
		.section = "CQB Aiming", .group = "Scaling", .key = "ArmConditionPenaltyFrac",
		.label = "Arm Limb Condition Penalty",
		.description = "Percentage of stiffness reduction when both arms are crippled",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
		.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
		.inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimCombatPressurePenalty{{
		.section = "CQB Aiming", .group = "Scaling", .key = "SimCombatPressurePenalty",
		.label = "Simulate Combat Pressure Penalty",
		.description = "Simulates 100% Combat Pressure for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			if (self.value) { kSimTogglePose.value = true; SetSimulatedActive(true); }
		},
	}};
	inline TunableRegistry::GAHTunable<float> kCombatPressurePenaltyFrac{{
		.section = "CQB Aiming", .group = "Scaling", .key = "CombatPressurePenaltyFrac",
		.label = "Combat Pressure Penalty",
		.description = "Percentage of stiffness reduction at 100% Combat Pressure",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
	}};

	void Install();
	void Tick(float dt);
	void Reset();      // hard reset — call on weapon sheathe
	void Toggle();     // no-op if not available at call time

	// Hotkey dispatch helpers for InertiaUpdate.cpp — see kHotkeyCode/kHotkeyModifierCode above
	// and ARCHITECTURE.md#CQBAiming for the unified keyboard/mouse code space and modifier design.
	bool IsMouseHotkey();       // true if kHotkeyCode is a mouse button, not a keyboard VK
	std::int32_t GetMouseHotkeyIndex(); // valid only if IsMouseHotkey() — raw ButtonEvent::idCode
	bool IsModifierHeld();      // true if no modifier configured, or the configured one is down

	// Call from AnimEventHook's sightedStateEnter — applies the Remember-mode contract.
	void OnADSEnter();

	// When enabled, the desired toggle state survives being gated off and reasserts on the next sightedStateEnter.
	void SetRemember(bool enabled);
	bool GetRemember();

	// Player wants CQB on AND it's currently available. Does not wait for the pose spring to settle.
	bool IsActive();

	// True only while ADS is genuinely active, not mid ADS-reload, and not water-raise-suppressed.
	bool IsAvailable();

	float GetFactor(); // live 0..1 pose-blend factor, for overlay/telemetry

	void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

	// Anchor-swap / depth-cancellation compensation (camComp). See ARCHITECTURE.md#CQBAiming.
	void UpdateCamComp(const RE::NiPoint3& a_camStanceFreeWorld, const RE::NiMatrix3& a_camRenderRot, bool a_isADSActive, float a_dt);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool  active     = false;
		bool  available  = false;
		bool  desiredOn  = false;
		bool  remember   = false;
		float factor     = 0.f;
		float velocity   = 0.f;
		float stiffnessK = 0.f;
		float dampingC   = 0.f;
		RE::NiPoint3 camCompScreen{ 0.f, 0.f, 0.f }; // frozen camComp correction, screen-space

		// Spring-K multiplier breakdown (see ComputeEffectiveSpringK)
		float weightMult = 1.f;
		float statMult = 1.f;
		float fatigueMult = 1.f;
		float armCondMult = 1.f;
		float moveMult = 1.f;
		float crouchMult = 1.f;
		float combatPressureMult = 1.f;
		float powerArmorMult = 1.f;
	};

	DebugData GetDebugData();
#endif
}
