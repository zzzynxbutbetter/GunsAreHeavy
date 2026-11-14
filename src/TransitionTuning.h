#pragma once

#include "InertiaUpdate.h"
#include "MotionLimits.h"  // SpringParams, SpringType, SetSpringParams
#include "MathUtils.h"      // PI
#include "TunableRegistry.h"

// TransitionTuning: ADS-aim and crouch/lean stance transition smoothing, gathered here to map to a future MCM section.
// Values are kept as in their original sites; nothing is merged across sections.

namespace TransitionTuning
{
	// ---- ADS: entering / exiting sights ----
	namespace ADS
	{
		// Forward-declared (defined in TransitionTuning.cpp) so the onChanged callbacks below can name them.
		// See ARCHITECTURE.md#ADSTransitions.
		InertiaUpdate::SpringParams BuildSpringParams();
		InertiaUpdate::SpringParams BuildSpringRotParams();
		void EngageHoldAim(bool a_engage);

		// ---- Core: spring params + in-game "Hold Aim" test toggle ----

		// Master switch. While off, the ADS springs stop ticking and their offset is pinned at zero (aiming is untouched);
		// also grays out the rest of the page. See ARCHITECTURE.md#ADSTransitions.
		inline TunableRegistry::GAHTunable<bool> kEnabled{{
			.section = "ADS Transitions", .group = "Core", .key = "Enabled", .label = "Enabled",
			.description = "Master switch. When off, the ADS spring motion below produces no effect, "
				"and every other setting on this page (including Hold Aim and every other Simulate "
				"toggle) is grayed out.",
			.defaultValue = true,
		}};

		// Holds a synthetic ADS input via InputBlockHooks to preview the spring motion without aiming. Uncheck to release.
		// Modelled on MagnaScopes' Hold Aim. See ARCHITECTURE.md#ADSTransitions.
		inline TunableRegistry::GAHTunable<bool> kSimHoldAim{{
			.section = "ADS Transitions", .group = "Core", .key = "SimHoldAim",
			.label = "Hold Aim (Test Motion)",
			.description = "Forces a synthetic, sustained ADS input so the spring motion below can "
				"be previewed in-game.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				EngageHoldAim(self.value);
			},
		}};

		// Spring params are cached in InertiaUpdate, so each of these 8 re-pushes the whole SpringParams on change.
		// See ARCHITECTURE.md#ADSTransitions.
		inline TunableRegistry::GAHTunable<float> kSpringStiffness{{
			.section = "ADS Transitions", .group = "Core", .key = "SpringStiffness",
			.label = "Translation Spring Stiffness",
			.description = "Stiffness K for the translation spring when ADSing",
			.defaultValue = 400.0f, .min = 1.0f, .max = 1000.0f,
			.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kADS, BuildSpringParams());
			},
		}};
		inline TunableRegistry::GAHTunable<float> kSpringDampingZeta{{
			.section = "ADS Transitions", .group = "Core", .key = "SpringDampingZeta",
			.label = "Translation Spring Damping Zeta",
			.description = "Damping ratio zeta for the translation spring when ADSing",
			.defaultValue = 1.2f, .min = 0.01f, .max = 2.0f,
			.hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kADS, BuildSpringParams());
			},
		}};
		inline TunableRegistry::GAHTunable<float> kSpringMaxOffset{{
			.section = "ADS Transitions", .group = "Core", .key = "SpringMaxOffset",
			.label = "Translation Spring Maximum Offset",
			.description = "Maximum offset before the spring saturates",
			.defaultValue = 30.0f, .min = 1.0f, .max = 100.0f,
			.hardMin = 0.0f, // also this spring's own clamp lo/hi bound — negative would invert it (UB)
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kADS, BuildSpringParams());
			},
		}};
		inline TunableRegistry::GAHTunable<float> kSpringMaxSpeed{{
			.section = "ADS Transitions", .group = "Core", .key = "SpringMaxSpeed",
			.label = "Translation Spring Maximum Speed",
			.description = "Maximum speed that the spring may release at",
			.defaultValue = 40.0f, .min = 1.0f, .max = 100.0f,
			.hardMin = 0.0f, // also this spring's own clamp lo/hi bound — negative would invert it (UB)
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kADS, BuildSpringParams());
			},
		}};

		inline TunableRegistry::GAHTunable<float> kSpringRotStiffness{{
			.section = "ADS Transitions", .group = "Core", .key = "SpringRotStiffness",
			.label = "Rotation Spring Stiffness",
			.description = "Stiffness K for the rotation spring when ADSing",
			.defaultValue = 400.0f, .min = 1.0f, .max = 1000.0f,
			.hardMin = 0.0f,
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kADS_Rot, BuildSpringRotParams());
			},
		}};
		inline TunableRegistry::GAHTunable<float> kSpringRotDampingZeta{{
			.section = "ADS Transitions", .group = "Core", .key = "SpringRotDampingZeta",
			.label = "Rotation Spring Damping Zeta",
			.description = "Damping ratio zeta for the rotation spring when ADSing",
			.defaultValue = 1.2f, .min = 0.01f, .max = 2.0f,
			.hardMin = 0.0f,
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kADS_Rot, BuildSpringRotParams());
			},
		}};
		// The DENOMINATOR (maxOffset = PI / this), not the raw radians — matches the template's
		// "Rotation Spring Maximum Offset Denominator" framing.
		inline TunableRegistry::GAHTunable<float> kSpringRotMaxOffsetDenom{{
			.section = "ADS Transitions", .group = "Core", .key = "SpringRotMaxOffsetDenom",
			.label = "Rotation Spring Maximum Offset Denominator",
			.description = "Maximum offset before the spring saturates, expressed as PI divided by "
				"this value",
			.defaultValue = 8.0f, .min = 1.0f, .max = 100.0f,
			.hardMin = 0.01f, // denominator of PI/this — 0 or negative is a divide-by-zero/Inf, not just a bad tuning choice
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kADS_Rot, BuildSpringRotParams());
			},
		}};
		inline TunableRegistry::GAHTunable<float> kSpringRotMaxSpeed{{
			.section = "ADS Transitions", .group = "Core", .key = "SpringRotMaxSpeed",
			.label = "Rotation Spring Maximum Speed",
			.description = "Maximum speed that the spring may release at",
			.defaultValue = 40.0f, .min = 1.0f, .max = 100.0f,
			.hardMin = 0.0f,
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kADS_Rot, BuildSpringRotParams());
			},
		}};

		// Scaling: K-scale bonuses/penalties in InertiaUpdate::GetEffectiveKScale's kADS/kADS_Rot case. Each simulate toggle
		// forces its input to max and engages Hold Aim. See ARCHITECTURE.md#ADSTransitions.

		inline TunableRegistry::GAHTunable<bool> kSimWeaponWeightPenalty{{
			.section = "ADS Transitions", .group = "Scaling", .key = "SimWeaponWeightPenalty",
			.label = "Simulate Weapon Weight Penalty",
			.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) { kSimHoldAim.value = true; EngageHoldAim(true); }
			},
		}};
		inline TunableRegistry::GAHTunable<float> kWeightPenaltyFrac{{
			.section = "ADS Transitions", .group = "Scaling", .key = "WeightPenaltyFrac",
			.label = "Weapon Weight Penalty",
			.description = "Percentage of stiffness reduction at maximum equipped weapon weight",
			.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
			.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};
		// No simulate toggle of its own — rides along under Weapon Weight Penalty's toggle above,
		// same as AdrenalineJitter's kPercCurveExp (a shape exponent, not a magnitude).
		inline TunableRegistry::GAHTunable<float> kWeaponWeightCurveExp{{
			.section = "ADS Transitions", .group = "Scaling", .key = "WeaponWeightCurveExp",
			.label = "Weapon Weight Curve Exponent",
			.description = "Exponent to apply to the weight penalty. >1 means median weapon weights "
				"affect the stiffness more",
			.defaultValue = 1.50f, .min = 0.01f, .max = 2.0f,
			.hardMin = 0.0f, // pow(0, negative exponent) = Inf when the weight lerp is exactly 0
		}};

		inline TunableRegistry::GAHTunable<bool> kSimArmWeightPenalty{{
			.section = "ADS Transitions", .group = "Scaling", .key = "SimArmWeightPenalty",
			.label = "Simulate Arm Armor Weight Penalty",
			.description = "Simulates maximum equipped arm armor weight for this penalty's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) { kSimHoldAim.value = true; EngageHoldAim(true); }
			},
		}};
		inline TunableRegistry::GAHTunable<float> kArmWeightPenaltyFrac{{
			.section = "ADS Transitions", .group = "Scaling", .key = "ArmWeightPenaltyFrac",
			.label = "Arm Armor Weight Penalty",
			.description = "Percentage of stiffness reduction at maximum equipped arm armor weight",
			.defaultValue = 0.20f, .min = 0.01f, .max = 1.0f,
			.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimFatiguePenalty{{
			.section = "ADS Transitions", .group = "Scaling", .key = "SimFatiguePenalty",
			.label = "Simulate Fatigue Penalty",
			.description = "Simulates 0 AP for this penalty's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) { kSimHoldAim.value = true; EngageHoldAim(true); }
			},
		}};
		inline TunableRegistry::GAHTunable<float> kFatiguePenaltyFrac{{
			.section = "ADS Transitions", .group = "Scaling", .key = "FatiguePenaltyFrac",
			.label = "Fatigue Penalty",
			.description = "Percentage of stiffness reduction at 0 AP",
			.defaultValue = 0.70f, .min = 0.01f, .max = 1.0f,
			.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimStrBonus{{
			.section = "ADS Transitions", .group = "Scaling", .key = "SimStrBonus",
			.label = "Simulate Strength Bonus",
			.description = "Simulates 10 Strength for this bonus's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) { kSimHoldAim.value = true; EngageHoldAim(true); }
			},
		}};
		inline TunableRegistry::GAHTunable<float> kStrBonusFrac{{
			.section = "ADS Transitions", .group = "Scaling", .key = "StrBonusFrac",
			.label = "Strength Bonus",
			.description = "Percentage of stiffness increase at 10 strength",
			.defaultValue = 1.00f, .min = 0.01f, .max = 1.0f,
			.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimMoveSpeedPenalty{{
			.section = "ADS Transitions", .group = "Scaling", .key = "SimMoveSpeedPenalty",
			.label = "Simulate Movement Speed Penalty",
			.description = "Simulates maximum movement speed for this penalty's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) { kSimHoldAim.value = true; EngageHoldAim(true); }
			},
		}};
		inline TunableRegistry::GAHTunable<float> kMoveSpeedPenaltyFrac{{
			.section = "ADS Transitions", .group = "Scaling", .key = "MoveSpeedPenaltyFrac",
			.label = "Movement Speed Penalty",
			.description = "Percentage of stiffness reduction at maximum move speed",
			.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimCrouchBonus{{
			.section = "ADS Transitions", .group = "Scaling", .key = "SimCrouchBonus",
			.label = "Simulate Crouch Bonus",
			.description = "Simulates fully crouched for this bonus's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) { kSimHoldAim.value = true; EngageHoldAim(true); }
			},
		}};
		inline TunableRegistry::GAHTunable<float> kCrouchBonusFrac{{
			.section = "ADS Transitions", .group = "Scaling", .key = "CrouchBonusFrac",
			.label = "Crouch Bonus",
			.description = "Percentage of stiffness increase when crouched",
			.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
			.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimPowerArmorBonus{{
			.section = "ADS Transitions", .group = "Scaling", .key = "SimPowerArmorBonus",
			.label = "Simulate Power Armor Bonus",
			.description = "Simulates power armor for this bonus's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) { kSimHoldAim.value = true; EngageHoldAim(true); }
			},
		}};
		inline TunableRegistry::GAHTunable<float> kPowerArmorBonusFrac{{
			.section = "ADS Transitions", .group = "Scaling", .key = "PowerArmorBonusFrac",
			.label = "Power Armor Bonus",
			.description = "Percentage of stiffness increase while using power armor",
			.defaultValue = 0.80f, .min = 0.01f, .max = 1.0f,
			.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimArmConditionPenalty{{
			.section = "ADS Transitions", .group = "Scaling", .key = "SimArmConditionPenalty",
			.label = "Simulate Arm Limb Condition Penalty",
			.description = "Simulates both arms crippled for this penalty's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) { kSimHoldAim.value = true; EngageHoldAim(true); }
			},
		}};
		inline TunableRegistry::GAHTunable<float> kArmConditionPenaltyFrac{{
			.section = "ADS Transitions", .group = "Scaling", .key = "ArmConditionPenaltyFrac",
			.label = "Arm Limb Condition Penalty",
			.description = "Percentage of stiffness reduction when both arms are crippled",
			.defaultValue = 0.80f, .min = 0.01f, .max = 1.0f,
			.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimCombatPressurePenalty{{
			.section = "ADS Transitions", .group = "Scaling", .key = "SimCombatPressurePenalty",
			.label = "Simulate Combat Pressure Penalty",
			.description = "Simulates 100% Combat Pressure for this penalty's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) { kSimHoldAim.value = true; EngageHoldAim(true); }
			},
		}};
		inline TunableRegistry::GAHTunable<float> kCombatPressurePenaltyFrac{{
			.section = "ADS Transitions", .group = "Scaling", .key = "CombatPressurePenaltyFrac",
			.label = "Combat Pressure Penalty",
			.description = "Percentage of stiffness reduction at 100% Combat Pressure",
			.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
		}};

		// CameraHooks ADS-follower guards — see ARCHITECTURE.md#CameraHooks. Out of scope for the
		// ADS Transitions menu tab; left as plain compile-time constants.
		inline constexpr float kOriginSpringK      = 180.0f; // ~0.35s critically-damped ADS-origin settle
		inline constexpr float kRotSpikeThreshold  = MotionLimits::kAdsRotSpikeRad;   // per-axis radians (base; see MotionLimits.h)
		inline constexpr float kExitTrackWindowSec  = 0.25f;
		inline constexpr float kEnterTrackWindowSec = 0.25f;
		inline constexpr float kTrackTeleportDistSq = MotionLimits::kTeleportDistSq; // reject teleport/anim-swap spikes
	}

	// ---- Stance: crouch / stand / lean transitions ----
	namespace Stance
	{
		// Forward-declared (defined in TransitionTuning.cpp) so the onChanged callbacks below can name them.
		// See ARCHITECTURE.md#StanceTransitions.
		InertiaUpdate::SpringParams BuildSpringParams();
		InertiaUpdate::SpringParams BuildSpringRotParams();
		void EngageHoldCrouch(bool a_engage);

		// ---- Core: spring params + in-game "Hold Crouch" test toggle ----

		// Master switch. While off, the Stance springs are pinned at zero; also grays out the rest of the page, including
		// Hold Crouch. See ARCHITECTURE.md#StanceTransitions.
		inline TunableRegistry::GAHTunable<bool> kEnabled{{
			.section = "Stance Transitions", .group = "Core", .key = "Enabled", .label = "Enabled",
			.description = "Master switch. When off, the crouch/lean spring motion below produces "
				"no effect, and every other setting on this page (including Hold Crouch and every "
				"other Simulate toggle) is grayed out.",
			.defaultValue = true,
		}};

		// Forces a real crouch with one synthetic Sneak event through InputBlockHooks: crouch is a toggle, handled once per
		// release, so this is a one-shot, not a per-frame hold. See ARCHITECTURE.md#StanceTransitions.
		inline TunableRegistry::GAHTunable<bool> kSimHoldCrouch{{
			.section = "Stance Transitions", .group = "Core", .key = "SimHoldCrouch",
			.label = "Hold Crouch (Test Motion)",
			.description = "Forces a real crouch so the spring motion below can be previewed "
				"in-game. Uncheck to stand back up. Does not preview lean (Uneducated Shooter).",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				EngageHoldCrouch(self.value);
			},
		}};

		// maxOffset is a runaway guard only (crouch ~40 + 60deg lean ~52 ≈ 66); rot spring's PI/2
		// clears a 60deg (1.05 rad) lean that the old PI/4 clipped.
		inline TunableRegistry::GAHTunable<float> kSpringStiffness{{
			.section = "Stance Transitions", .group = "Core", .key = "SpringStiffness",
			.label = "Translation Spring Stiffness",
			.description = "Stiffness K for the translation spring when crouching or leaning "
				"(leaning requires Uneducated Shooter)",
			.defaultValue = 150.0f, .min = 1.0f, .max = 1000.0f,
			.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kStance, BuildSpringParams());
			},
		}};
		inline TunableRegistry::GAHTunable<float> kSpringDampingZeta{{
			.section = "Stance Transitions", .group = "Core", .key = "SpringDampingZeta",
			.label = "Translation Spring Damping Zeta",
			.description = "Damping ratio zeta for the translation spring when crouching or "
				"leaning (leaning requires Uneducated Shooter)",
			.defaultValue = 1.2f, .min = 0.01f, .max = 2.0f,
			.hardMin = 0.0f,
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kStance, BuildSpringParams());
			},
		}};
		// Range widened to 1-200 (not the usual 1-100) to fit the existing, already-shipped
		// default of 150 without clamping it down — see ARCHITECTURE.md#StanceTransitions.
		inline TunableRegistry::GAHTunable<float> kSpringMaxOffset{{
			.section = "Stance Transitions", .group = "Core", .key = "SpringMaxOffset",
			.label = "Translation Spring Maximum Offset",
			.description = "Maximum offset before the spring saturates",
			.defaultValue = 150.0f, .min = 1.0f, .max = 200.0f,
			.hardMin = 0.0f, // also this spring's own clamp lo/hi bound — negative would invert it (UB)
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kStance, BuildSpringParams());
			},
		}};
		inline TunableRegistry::GAHTunable<float> kSpringMaxSpeed{{
			.section = "Stance Transitions", .group = "Core", .key = "SpringMaxSpeed",
			.label = "Translation Spring Maximum Speed",
			.description = "Maximum speed that the spring may release at",
			.defaultValue = 100.0f, .min = 1.0f, .max = 100.0f,
			.hardMin = 0.0f,
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kStance, BuildSpringParams());
			},
		}};

		inline TunableRegistry::GAHTunable<float> kSpringRotStiffness{{
			.section = "Stance Transitions", .group = "Core", .key = "SpringRotStiffness",
			.label = "Rotation Spring Stiffness",
			.description = "Stiffness K for the rotation spring when crouching or leaning "
				"(leaning requires Uneducated Shooter)",
			.defaultValue = 150.0f, .min = 1.0f, .max = 1000.0f,
			.hardMin = 0.0f,
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kStance_Rot, BuildSpringRotParams());
			},
		}};
		inline TunableRegistry::GAHTunable<float> kSpringRotDampingZeta{{
			.section = "Stance Transitions", .group = "Core", .key = "SpringRotDampingZeta",
			.label = "Rotation Spring Damping Zeta",
			.description = "Damping ratio zeta for the rotation spring when crouching or leaning "
				"(leaning requires Uneducated Shooter)",
			.defaultValue = 1.2f, .min = 0.01f, .max = 2.0f,
			.hardMin = 0.0f,
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kStance_Rot, BuildSpringRotParams());
			},
		}};
		// The DENOMINATOR (maxOffset = PI / this), not the raw radians — matches the template's
		// "Rotation Spring Maximum Offset Denominator" framing.
		inline TunableRegistry::GAHTunable<float> kSpringRotMaxOffsetDenom{{
			.section = "Stance Transitions", .group = "Core", .key = "SpringRotMaxOffsetDenom",
			.label = "Rotation Spring Maximum Offset Denominator",
			.description = "Maximum offset before the spring saturates, expressed as PI divided by "
				"this value",
			.defaultValue = 2.0f, .min = 1.0f, .max = 100.0f,
			.hardMin = 0.01f, // denominator of PI/this — 0 or negative is a divide-by-zero/Inf
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kStance_Rot, BuildSpringRotParams());
			},
		}};
		inline TunableRegistry::GAHTunable<float> kSpringRotMaxSpeed{{
			.section = "Stance Transitions", .group = "Core", .key = "SpringRotMaxSpeed",
			.label = "Rotation Spring Maximum Speed",
			.description = "Maximum speed that the spring may release at",
			.defaultValue = 100.0f, .min = 1.0f, .max = 100.0f,
			.hardMin = 0.0f,
			.onChanged = [](TunableRegistry::GAHTunable<float>&) {
				InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kStance_Rot, BuildSpringRotParams());
			},
		}};

		// Scaling: K-scale bonuses/penalties in GetEffectiveKScale's kStance/kStance_Rot case. Each simulate toggle forces
		// its input to max and engages Hold Crouch; no arm term. See ARCHITECTURE.md#StanceTransitions.

		inline TunableRegistry::GAHTunable<bool> kSimWeaponWeightPenalty{{
			.section = "Stance Transitions", .group = "Scaling", .key = "SimWeaponWeightPenalty",
			.label = "Simulate Weapon Weight Penalty",
			.description = "Simulates maximum equipped weapon weight for this penalty's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) kSimHoldCrouch.value = true;
			},
		}};
		inline TunableRegistry::GAHTunable<float> kWeightPenaltyFrac{{
			.section = "Stance Transitions", .group = "Scaling", .key = "WeightPenaltyFrac",
			.label = "Weapon Weight Penalty",
			.description = "Percentage of stiffness reduction at maximum equipped weapon weight",
			.defaultValue = 0.25f, .min = 0.01f, .max = 1.0f,
			.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimFullArmorWeightPenalty{{
			.section = "Stance Transitions", .group = "Scaling", .key = "SimFullArmorWeightPenalty",
			.label = "Simulate Full Armor Weight Penalty",
			.description = "Simulates maximum equipped full-body armor weight for this penalty's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) kSimHoldCrouch.value = true;
			},
		}};
		inline TunableRegistry::GAHTunable<float> kFullArmorWeightPenaltyFrac{{
			.section = "Stance Transitions", .group = "Scaling", .key = "FullArmorWeightPenaltyFrac",
			.label = "Full Armor Weight Penalty",
			.description = "Percentage of stiffness reduction at maximum equipped full-body armor weight",
			.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
			.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimFatiguePenalty{{
			.section = "Stance Transitions", .group = "Scaling", .key = "SimFatiguePenalty",
			.label = "Simulate Fatigue Penalty",
			.description = "Simulates 0 AP for this penalty's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) kSimHoldCrouch.value = true;
			},
		}};
		inline TunableRegistry::GAHTunable<float> kFatiguePenaltyFrac{{
			.section = "Stance Transitions", .group = "Scaling", .key = "FatiguePenaltyFrac",
			.label = "Fatigue Penalty",
			.description = "Percentage of stiffness reduction at 0 AP",
			.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
			.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimAgiBonus{{
			.section = "Stance Transitions", .group = "Scaling", .key = "SimAgiBonus",
			.label = "Simulate Agility Bonus",
			.description = "Simulates 10 Agility for this bonus's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) kSimHoldCrouch.value = true;
			},
		}};
		inline TunableRegistry::GAHTunable<float> kAgiBonusFrac{{
			.section = "Stance Transitions", .group = "Scaling", .key = "AgiBonusFrac",
			.label = "Agility Bonus",
			.description = "Percentage of stiffness increase at 10 agility",
			.defaultValue = 1.00f, .min = 0.01f, .max = 1.0f,
			.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimMoveSpeedPenalty{{
			.section = "Stance Transitions", .group = "Scaling", .key = "SimMoveSpeedPenalty",
			.label = "Simulate Movement Speed Penalty",
			.description = "Simulates maximum movement speed for this penalty's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) kSimHoldCrouch.value = true;
			},
		}};
		inline TunableRegistry::GAHTunable<float> kMovePenaltyFrac{{
			.section = "Stance Transitions", .group = "Scaling", .key = "MovePenaltyFrac",
			.label = "Movement Speed Penalty",
			.description = "Percentage of stiffness reduction at maximum move speed",
			.defaultValue = 0.70f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimPowerArmorBonus{{
			.section = "Stance Transitions", .group = "Scaling", .key = "SimPowerArmorBonus",
			.label = "Simulate Power Armor Bonus",
			.description = "Simulates power armor for this bonus's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) kSimHoldCrouch.value = true;
			},
		}};
		inline TunableRegistry::GAHTunable<float> kPowerArmorBonusFrac{{
			.section = "Stance Transitions", .group = "Scaling", .key = "PowerArmorBonusFrac",
			.label = "Power Armor Bonus",
			.description = "Percentage of stiffness increase while using power armor",
			.defaultValue = 1.00f, .min = 0.01f, .max = 1.0f,
			.hardMin = -1.0f, // feeds an unguarded (1 + frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimLegConditionPenalty{{
			.section = "Stance Transitions", .group = "Scaling", .key = "SimLegConditionPenalty",
			.label = "Simulate Leg Limb Condition Penalty",
			.description = "Simulates both legs crippled for this penalty's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) kSimHoldCrouch.value = true;
			},
		}};
		inline TunableRegistry::GAHTunable<float> kLegConditionPenaltyFrac{{
			.section = "Stance Transitions", .group = "Scaling", .key = "LegConditionPenaltyFrac",
			.label = "Leg Limb Condition Penalty",
			.description = "Percentage of stiffness reduction when both legs are crippled",
			.defaultValue = 0.90f, .min = 0.01f, .max = 1.0f,
			.hardMax = 1.0f, // feeds an unguarded (1 - frac*x) K multiplier — see ARCHITECTURE.md#TunableRegistry
			.inlineWithPrevious = true,
		}};

		inline TunableRegistry::GAHTunable<bool> kSimCombatPressurePenalty{{
			.section = "Stance Transitions", .group = "Scaling", .key = "SimCombatPressurePenalty",
			.label = "Simulate Combat Pressure Penalty",
			.description = "Simulates 100% Combat Pressure for this penalty's preview.",
			.defaultValue = false, .transient = true,
			.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
				if (self.value) kSimHoldCrouch.value = true;
			},
		}};
		inline TunableRegistry::GAHTunable<float> kCombatPressurePenaltyFrac{{
			.section = "Stance Transitions", .group = "Scaling", .key = "CombatPressurePenaltyFrac",
			.label = "Combat Pressure Penalty",
			.description = "Percentage of stiffness reduction at 100% Combat Pressure",
			.defaultValue = 0.65f, .min = 0.01f, .max = 1.0f, .inlineWithPrevious = true,
		}};

		// ANIMATION-time seconds (dt * animationMult), not wall-clock — see ARCHITECTURE.md#CameraHooks.
		inline constexpr float kCrouchTransitionSec = 0.25f;
	}
}
