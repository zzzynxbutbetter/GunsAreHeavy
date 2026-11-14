#pragma once

#include "TunableRegistry.h"

namespace LeanPositioning
{
	// Forward-declared for the Core simulate toggles' onChanged; keeps Left/Right mutually exclusive.
	void SyncSimLean(bool a_leftValue, bool a_rightValue);

	// One axis of a Left/Right lean-maxima pair — see kLockLeftRight and SyncLeanPair below.
	enum class LeanAxis { kRoll, kPitch, kYaw, kTransX, kTransY, kTransZ };

	// Forward-declared for every Left/Right pair's onChanged. With kLockLeftRight on, it writes the
	// negative into the other side. See ARCHITECTURE.md#LeanPositioning.
	void SyncLeanPair(LeanAxis a_axis, bool a_fromLeft, float a_newValue);

	// Master switch. While off, Tick() does nothing and GetNodeContribution() returns zero/identity;
	// also grays out every other entry on this page, including both Simulate toggles.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Lean Repositioning", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. When off, the lean repositioning below produces no "
			"effect, and every other setting on this page (including both Simulate toggles) is "
			"grayed out.",
		.defaultValue = true,
	}};

	// Forces the pre-fade lean factor to full left/right so the pose can be previewed without lean keys.
	// Mutually exclusive via SyncSimLean. See ARCHITECTURE.md#LeanPositioning.
	inline TunableRegistry::GAHTunable<bool> kSimLeanLeft{{
		.section = "Lean Repositioning", .group = "Core", .key = "SimLeanLeft",
		.label = "Simulate Lean Left",
		.description = "Forces full left lean so the pose below can be previewed without "
			"needing Uneducated Shooter's own lean key.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			SyncSimLean(self.value, false);
		},
	}};
	inline TunableRegistry::GAHTunable<bool> kSimLeanRight{{
		.section = "Lean Repositioning", .group = "Core", .key = "SimLeanRight",
		.label = "Simulate Lean Right",
		.description = "Forces full right lean so the pose below can be previewed without "
			"needing Uneducated Shooter's own lean key.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) {
			SyncSimLean(false, self.value);
		},
	}};

	// ---- Tuning constants ----
	inline TunableRegistry::GAHTunable<float> kDefaultLeanMaxDeg{{
		.section = "Lean Repositioning", .group = "Core", .key = "DefaultLeanMaxDeg",
		.label = "Fallback Lean Max Deg",
		.description = "Fallback value to use for maximum lean value. Best to set this "
			"equivalent to what is set in Uneducated Shooter",
		.defaultValue = 15.0f, .min = 0.0f, .max = 90.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kFidgetSettleSpeedThreshold{{
		.section = "Lean Repositioning", .group = "Core", .key = "FidgetSettleSpeedThreshold",
		.label = "Fidget Threshold",
		.description = "Velocity threshold at which a fidget animation is triggered while the "
			"reposition motion settles",
		.defaultValue = 0.15f, .min = 0.01f, .max = 1.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kAdsFadeSpringK{{
		.section = "Lean Repositioning", .group = "Core", .key = "AdsFadeSpringK",
		.label = "ADS Fade Spring Stiffness",
		.description = "Spring stiffness to use for the ADS transition to prevent sudden snaps "
			"as the repositioning neutralizes for ADS",
		.defaultValue = 50.0f, .min = 1.0f, .max = 100.0f,
		.hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
	}};
	inline TunableRegistry::GAHTunable<float> kAdsFadeDampingRatio{{
		.section = "Lean Repositioning", .group = "Core", .key = "AdsFadeDampingRatio",
		.label = "ADS Fade Spring Damping Zeta",
		.description = "Damping ratio zeta to use for the ADS transition to prevent sudden "
			"snaps as the repositioning neutralizes for ADS",
		.defaultValue = 1.0f, .min = 0.01f, .max = 2.0f,
		.hardMin = 0.0f,
	}};

	// Left/Right lean maxima, drawn as slider pairs. The "Right"-named tunable carries pairedFloatKey;
	// see ARCHITECTURE.md#LeanPositioning's round-2 entry for why the naming looks swapped.

	// When on, editing one side of a Left/Right pair sets the other to its negative (a persisted preference).
	// See SyncLeanPair and ARCHITECTURE.md#LeanPositioning.
	inline TunableRegistry::GAHTunable<bool> kLockLeftRight{{
		.section = "Lean Repositioning", .group = "Core", .key = "LockLeftRight",
		.label = "Lock Left/Right Values",
		.description = "When on, editing either side of a Left/Right pair below mirrors the "
			"change (as the exact negative) onto the other side.",
		.defaultValue = true,
	}};

	inline TunableRegistry::GAHTunable<float> kLeftMaxRollDeg{{
		.section = "Lean Repositioning", .group = "Core", .key = "LeftMaxRollDeg",
		.label = "Maximum Roll", .description = "",
		.defaultValue = 10.0f, .min = -90.0f, .max = 90.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>& self) {
			SyncLeanPair(LeanAxis::kRoll, true, self.value);
		},
	}};
	inline TunableRegistry::GAHTunable<float> kRightMaxRollDeg{{
		.section = "Lean Repositioning", .group = "Core", .key = "RightMaxRollDeg",
		.label = "Maximum Roll",
		.description = "Maximum roll in degrees applied to the weapon when leaning left or right",
		.defaultValue = -10.0f, .min = -90.0f, .max = 90.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>& self) {
			SyncLeanPair(LeanAxis::kRoll, false, self.value);
		},
		.pairedFloatKey = "LeftMaxRollDeg",
	}};

	inline TunableRegistry::GAHTunable<float> kLeftMaxPitchDeg{{
		.section = "Lean Repositioning", .group = "Core", .key = "LeftMaxPitchDeg",
		.label = "Maximum Pitch", .description = "",
		.defaultValue = 0.0f, .min = -90.0f, .max = 90.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>& self) {
			SyncLeanPair(LeanAxis::kPitch, true, self.value);
		},
	}};
	inline TunableRegistry::GAHTunable<float> kRightMaxPitchDeg{{
		.section = "Lean Repositioning", .group = "Core", .key = "RightMaxPitchDeg",
		.label = "Maximum Pitch",
		.description = "Maximum pitch in degrees applied to the weapon when leaning left or right",
		.defaultValue = 0.0f, .min = -90.0f, .max = 90.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>& self) {
			SyncLeanPair(LeanAxis::kPitch, false, self.value);
		},
		.pairedFloatKey = "LeftMaxPitchDeg",
	}};

	inline TunableRegistry::GAHTunable<float> kLeftMaxYawDeg{{
		.section = "Lean Repositioning", .group = "Core", .key = "LeftMaxYawDeg",
		.label = "Maximum Yaw", .description = "",
		.defaultValue = 0.0f, .min = -90.0f, .max = 90.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>& self) {
			SyncLeanPair(LeanAxis::kYaw, true, self.value);
		},
	}};
	inline TunableRegistry::GAHTunable<float> kRightMaxYawDeg{{
		.section = "Lean Repositioning", .group = "Core", .key = "RightMaxYawDeg",
		.label = "Maximum Yaw",
		.description = "Maximum yaw in degrees applied to the weapon when leaning left or right",
		.defaultValue = 0.0f, .min = -90.0f, .max = 90.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>& self) {
			SyncLeanPair(LeanAxis::kYaw, false, self.value);
		},
		.pairedFloatKey = "LeftMaxYawDeg",
	}};

	inline TunableRegistry::GAHTunable<float> kLeftTransX{{
		.section = "Lean Repositioning", .group = "Core", .key = "LeftTransX",
		.label = "Maximum X Translation", .description = "",
		.defaultValue = 2.25f, .min = -10.0f, .max = 10.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>& self) {
			SyncLeanPair(LeanAxis::kTransX, true, self.value);
		},
	}};
	inline TunableRegistry::GAHTunable<float> kRightTransX{{
		.section = "Lean Repositioning", .group = "Core", .key = "RightTransX",
		.label = "Maximum X Translation",
		.description = "Units along the X direction the weapon should translate when leaning "
			"left or right",
		.defaultValue = -2.25f, .min = -10.0f, .max = 10.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>& self) {
			SyncLeanPair(LeanAxis::kTransX, false, self.value);
		},
		.pairedFloatKey = "LeftTransX",
	}};

	inline TunableRegistry::GAHTunable<float> kLeftTransY{{
		.section = "Lean Repositioning", .group = "Core", .key = "LeftTransY",
		.label = "Maximum Y Translation", .description = "",
		.defaultValue = 0.0f, .min = -10.0f, .max = 10.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>& self) {
			SyncLeanPair(LeanAxis::kTransY, true, self.value);
		},
	}};
	inline TunableRegistry::GAHTunable<float> kRightTransY{{
		.section = "Lean Repositioning", .group = "Core", .key = "RightTransY",
		.label = "Maximum Y Translation",
		.description = "Units along the Y direction the weapon should translate when leaning "
			"left or right",
		.defaultValue = 0.0f, .min = -10.0f, .max = 10.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>& self) {
			SyncLeanPair(LeanAxis::kTransY, false, self.value);
		},
		.pairedFloatKey = "LeftTransY",
	}};

	inline TunableRegistry::GAHTunable<float> kLeftTransZ{{
		.section = "Lean Repositioning", .group = "Core", .key = "LeftTransZ",
		.label = "Maximum Z Translation", .description = "",
		.defaultValue = 0.0f, .min = -10.0f, .max = 10.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>& self) {
			SyncLeanPair(LeanAxis::kTransZ, true, self.value);
		},
	}};
	inline TunableRegistry::GAHTunable<float> kRightTransZ{{
		.section = "Lean Repositioning", .group = "Core", .key = "RightTransZ",
		.label = "Maximum Z Translation",
		.description = "Units along the Z direction the weapon should translate when leaning "
			"left or right",
		.defaultValue = 0.0f, .min = -10.0f, .max = 10.0f,
		.onChanged = [](TunableRegistry::GAHTunable<float>& self) {
			SyncLeanPair(LeanAxis::kTransZ, false, self.value);
		},
		.pairedFloatKey = "LeftTransZ",
	}};

	void Install();
	void Tick(float dt);
	void Reset();
	void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float springOffset = 0.f;
		float springVelocity = 0.f; // always 0 — see Tick()'s comment; not an integrated spring
		float factor = 0.f;
		float leanMaxRad = 0.f;
		float currentLeanRoll = 0.f;

		// Dynamic terms
		float target = 0.f;
		float proxFade = 1.f;
		float relaxedFade = 1.f;

		// Active spring physics
		float stiffnessK = 0.f;
		float dampingC = 0.f;

		// Settle fidget
		float leanSpeed = 0.f;
		bool  fidgetWasMoving = false;

		// Live max constants, so the overlay's bars scale against the real values. Right/Left are exact negatives, so the single
		// formula `factor * maxXxx` is correct for both directions (see GetNodeContribution).
		float maxTransX    = 0.f;
		float maxTransY    = 0.f;
		float maxTransZ    = 0.f;
		float maxRollAngle = 0.f;
		float maxPitchAngle = 0.f;
		float maxYawAngle   = 0.f;
	};

	DebugData GetDebugData();
#endif
}
