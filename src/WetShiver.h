#pragma once

// WetShiver — environmental shivering (water contact, rain exposure) that reuses the
// AdrenalineJitter oscillator. See ARCHITECTURE.md#WetShiver for the full design.

#include <vector>

#include "AdrenalineJitter.h"  // registers the Shared Oscillator source tunables first
#include "TunableRegistry.h"

namespace F4SE { class SerializationInterface; }

namespace WetShiver
{
	// Box: (rx,ry,rz) are local half-extents. Sphere: rx is the radius.
	struct ShelterVolume
	{
		RE::NiPoint3  center{ 0.f, 0.f, 0.f };
		RE::NiMatrix3 rotate{};   // set to identity in code when the ref has no 3D
		float         scale = 1.f;
		int           type = 1;   // BGSPrimitive::PRIMITIVE_TYPE: 1=box, 2=sphere (others drawn as box)
		float         rx = 0.f, ry = 0.f, rz = 0.f;
		bool          inside = false;   // player currently inside this volume
	};

	// Forward-declared so kDryOff's invoke can call it; defined in WetShiver.cpp.
	void DryOff();

	// Tuning: see ARCHITECTURE.md#WetShiver.

	// Master switch. While off, no build-up is tracked and no shiver is applied; also grays out every
	// other entry on this page.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Wet Shiver", .group = "Core", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. While off, no wet or rain shivering is applied and no build-up is "
			"tracked, and every other setting on this page (including the Simulate toggles) is grayed out.",
		.defaultValue = true,
	}};

	// Full amplitude regardless of wetness, power armor or Aquaboy/Aquagirl. Every Scaling simulate
	// toggle below turns it on too.
	inline TunableRegistry::GAHTunable<bool> kSimMaxShiver{{
		.section = "Wet Shiver", .group = "Core", .key = "SimMaxShiver",
		.label = "Simulate Maximum Shiver",
		.description = "Applies full shiver amplitude regardless of wetness, power armor or "
			"Aquaboy/Aquagirl, so the Scaling below can be seen and tuned. Turning on any Scaling "
			"toggle turns this on too.",
		.defaultValue = false, .transient = true,
	}};

	inline TunableRegistry::GAHTunable<float> kMaxShiverAmp{{
		.section = "Wet Shiver", .group = "Core", .key = "MaxShiverAmp",
		.label = "Maximum Shiver Amplitude",
		.description = "Shiver amplitude at full wetness, before the scaling below, relative to the "
			"Maximum Roll/Pitch/Yaw in Shared Oscillator. 1.0 shivers as hard as peak adrenaline",
		.defaultValue = 1.0f, .min = 0.01f, .max = 2.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kEnduranceReliefFrac{{
		.section = "Wet Shiver", .group = "Core", .key = "EnduranceReliefFrac",
		.label = "Endurance Relief",
		.description = "Percentage of shiver amplitude lost at 10 Endurance, for both rain and water",
		.defaultValue = 0.70f, .min = 0.0f, .max = 1.0f,
		.hardMin = 0.0f, .hardMax = 1.0f, // endScale = 1 - lerp*frac must stay >= 0
	}};
	inline TunableRegistry::GAHActionButton kDryOff{{
		.section = "Wet Shiver", .group = "Core", .key = "DryOff", .label = "Dry Off",
		.description = "Instantly resets rain and water build-up to zero, so the build-up timings below "
			"can be re-tested from dry.",
		.invoke = [] { DryOff(); },
	}};

	// ---- Shared Oscillator: same values as Adrenaline Jitter's Core group (one underlying value each) ----

	inline TunableRegistry::GAHGroupNote kSharedOscillatorNote{{
		.section = "Wet Shiver", .group = "Shared Oscillator",
		.text = "These settings shake both Adrenaline Jitter and Wet Shiver together, and are the "
			"same on both pages.",
	}};

	inline TunableRegistry::GAHTunableMirror kSharedRollFreq{{
		.section = "Wet Shiver", .group = "Shared Oscillator", .key = "SharedRollFreq",
		.sourceSection = "Adrenaline Jitter", .sourceKey = "RollFreq",
	}};
	inline TunableRegistry::GAHTunableMirror kSharedPitchFreq{{
		.section = "Wet Shiver", .group = "Shared Oscillator", .key = "SharedPitchFreq",
		.sourceSection = "Adrenaline Jitter", .sourceKey = "PitchFreq",
	}};
	inline TunableRegistry::GAHTunableMirror kSharedYawFreq{{
		.section = "Wet Shiver", .group = "Shared Oscillator", .key = "SharedYawFreq",
		.sourceSection = "Adrenaline Jitter", .sourceKey = "YawFreq",
	}};
	inline TunableRegistry::GAHTunableMirror kSharedRollModRate{{
		.section = "Wet Shiver", .group = "Shared Oscillator", .key = "SharedRollModRate",
		.sourceSection = "Adrenaline Jitter", .sourceKey = "RollModRate",
	}};
	inline TunableRegistry::GAHTunableMirror kSharedPitchModRate{{
		.section = "Wet Shiver", .group = "Shared Oscillator", .key = "SharedPitchModRate",
		.sourceSection = "Adrenaline Jitter", .sourceKey = "PitchModRate",
	}};
	inline TunableRegistry::GAHTunableMirror kSharedYawModRate{{
		.section = "Wet Shiver", .group = "Shared Oscillator", .key = "SharedYawModRate",
		.sourceSection = "Adrenaline Jitter", .sourceKey = "YawModRate",
	}};
	inline TunableRegistry::GAHTunableMirror kSharedFreqModDepth{{
		.section = "Wet Shiver", .group = "Shared Oscillator", .key = "SharedFreqModDepth",
		.sourceSection = "Adrenaline Jitter", .sourceKey = "FreqModDepth",
	}};
	inline TunableRegistry::GAHTunableMirror kSharedMaxRollDeg{{
		.section = "Wet Shiver", .group = "Shared Oscillator", .key = "SharedMaxRollDeg",
		.sourceSection = "Adrenaline Jitter", .sourceKey = "MaxRollDeg",
	}};
	inline TunableRegistry::GAHTunableMirror kSharedMaxPitchDeg{{
		.section = "Wet Shiver", .group = "Shared Oscillator", .key = "SharedMaxPitchDeg",
		.sourceSection = "Adrenaline Jitter", .sourceKey = "MaxPitchDeg",
	}};
	inline TunableRegistry::GAHTunableMirror kSharedMaxYawDeg{{
		.section = "Wet Shiver", .group = "Shared Oscillator", .key = "SharedMaxYawDeg",
		.sourceSection = "Adrenaline Jitter", .sourceKey = "MaxYawDeg",
	}};
	inline TunableRegistry::GAHTunableMirror kSharedFireSuppressMin{{
		.section = "Wet Shiver", .group = "Shared Oscillator", .key = "SharedFireSuppressMin",
		.sourceSection = "Adrenaline Jitter", .sourceKey = "FireSuppressMin",
	}};
	inline TunableRegistry::GAHTunableMirror kSharedFireSuppressMax{{
		.section = "Wet Shiver", .group = "Shared Oscillator", .key = "SharedFireSuppressMax",
		.sourceSection = "Adrenaline Jitter", .sourceKey = "FireSuppressMax",
	}};

	// ---- Rain ----

	// Treats the player as standing in the open in rainy weather; the real grace/ramp/cooldown play out.
	inline TunableRegistry::GAHTunable<bool> kSimRain{{
		.section = "Wet Shiver", .group = "Rain", .key = "SimRain",
		.label = "Simulate Rain Exposure",
		.description = "Treats the player as standing in the open in rainy weather, regardless of the "
			"real weather or any cover, so the grace period, ramp and cooldown play out for real.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kRainGraceSeconds{{
		.section = "Wet Shiver", .group = "Rain", .key = "RainGraceSeconds",
		.label = "Rain Grace Period",
		.description = "Seconds of continuous rain exposure before any build-up begins. Also the "
			"seconds of cover needed before it starts to fade",
		.defaultValue = 5.0f, .min = 0.0f, .max = 30.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kRainRampToMaxSeconds{{
		.section = "Wet Shiver", .group = "Rain", .key = "RainRampToMaxSeconds",
		.label = "Rain Ramp Time",
		.description = "Seconds of continuous exposure after the grace period to reach full shiver",
		.defaultValue = 25.0f, .min = 1.0f, .max = 120.0f,
		.hardMin = 0.01f, // dt / ramp — zero divides by zero
	}};
	inline TunableRegistry::GAHTunable<float> kRainCooldownSeconds{{
		.section = "Wet Shiver", .group = "Rain", .key = "RainCooldownSeconds",
		.label = "Rain Cooldown",
		.description = "Seconds for the shiver to fade from full to nothing once out of the rain",
		.defaultValue = 120.0f, .min = 1.0f, .max = 600.0f,
		.hardMin = 0.01f, // dt / cooldown — zero divides by zero
	}};
	inline TunableRegistry::GAHTunable<float> kShelterScanRadius{{
		.section = "Wet Shiver", .group = "Rain", .key = "ShelterScanRadius",
		.label = "Shelter Scan Radius",
		.description = "Game units around the player searched for covered areas (acoustic spaces) that "
			"count as shelter from rain. About one exterior cell by default",
		.defaultValue = 4096.0f, .min = 256.0f, .max = 16384.0f,
		.hardMin = 0.0f,
		.step = 256.0f,
	}};

	// ---- Water ----

	// Treats the player as fully submerged; the real grace/ramp/cooldown play out.
	inline TunableRegistry::GAHTunable<bool> kSimWater{{
		.section = "Wet Shiver", .group = "Water", .key = "SimWater",
		.label = "Simulate Water Submersion",
		.description = "Treats the player as fully submerged, regardless of real water, so the grace "
			"period, ramp and cooldown play out for real.",
		.defaultValue = false, .transient = true,
	}};
	inline TunableRegistry::GAHTunable<float> kWaterGraceSeconds{{
		.section = "Wet Shiver", .group = "Water", .key = "WaterGraceSeconds",
		.label = "Water Grace Period",
		.description = "Seconds of contact with water before any build-up begins. Also the seconds out "
			"of the water needed before it starts to fade",
		.defaultValue = 3.0f, .min = 0.0f, .max = 30.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<float> kWaterRampToMaxSeconds{{
		.section = "Wet Shiver", .group = "Water", .key = "WaterRampToMaxSeconds",
		.label = "Water Ramp Time",
		.description = "Seconds at full submersion after the grace period to reach full shiver. "
			"Shallower water takes proportionally longer",
		.defaultValue = 8.0f, .min = 1.0f, .max = 120.0f,
		.hardMin = 0.01f, // dt / ramp — zero divides by zero
	}};
	inline TunableRegistry::GAHTunable<float> kWaterCooldownSeconds{{
		.section = "Wet Shiver", .group = "Water", .key = "WaterCooldownSeconds",
		.label = "Water Cooldown",
		.description = "Seconds for the shiver to fade from full to nothing once out of the water. "
			"Fading starts from however high it got",
		.defaultValue = 300.0f, .min = 1.0f, .max = 600.0f,
		.hardMin = 0.01f, // dt / cooldown — zero divides by zero
	}};

	// Scaling (ComputeShiverScale): each simulate toggle forces one factor to max and turns on Simulate Maximum
	// Shiver; the rest read neutral. Reductions are limited to 0-1, increases to >= 0.

	inline TunableRegistry::GAHTunable<bool> kSimWeaponWeightBonus{{
		.section = "Wet Shiver", .group = "Scaling", .key = "SimWeaponWeightBonus",
		.label = "Simulate Weapon Weight Bonus",
		.description = "Simulates maximum equipped weapon weight for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimMaxShiver.value = true; },
	}};
	inline TunableRegistry::GAHTunable<float> kShiverWeaponWeightBonusFrac{{
		.section = "Wet Shiver", .group = "Scaling", .key = "ShiverWeaponWeightBonusFrac",
		.label = "Weapon Weight Bonus",
		.description = "Percentage of amplitude reduction at maximum equipped weapon weight",
		.defaultValue = 0.40f, .min = 0.01f, .max = 1.0f,
		.hardMin = 0.0f, .hardMax = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimArmArmorWeightBonus{{
		.section = "Wet Shiver", .group = "Scaling", .key = "SimArmArmorWeightBonus",
		.label = "Simulate Arm Armor Weight Bonus",
		.description = "Simulates maximum equipped arm armor weight for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimMaxShiver.value = true; },
	}};
	inline TunableRegistry::GAHTunable<float> kShiverArmArmorWeightBonusFrac{{
		.section = "Wet Shiver", .group = "Scaling", .key = "ShiverArmArmorWeightBonusFrac",
		.label = "Arm Armor Weight Bonus",
		.description = "Percentage of amplitude reduction at maximum equipped arm armor weight",
		.defaultValue = 0.12f, .min = 0.01f, .max = 1.0f,
		.hardMin = 0.0f, .hardMax = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimMovementSpeedPenalty{{
		.section = "Wet Shiver", .group = "Scaling", .key = "SimMovementSpeedPenalty",
		.label = "Simulate Movement Speed Penalty",
		.description = "Simulates maximum move speed for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimMaxShiver.value = true; },
	}};
	inline TunableRegistry::GAHTunable<float> kShiverMovementPenaltyFrac{{
		.section = "Wet Shiver", .group = "Scaling", .key = "ShiverMovementPenaltyFrac",
		.label = "Movement Speed Penalty",
		.description = "Percentage of amplitude increase at maximum move speed",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
		.hardMin = 0.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimCrouchBonus{{
		.section = "Wet Shiver", .group = "Scaling", .key = "SimCrouchBonus",
		.label = "Simulate Crouch Bonus",
		.description = "Simulates fully crouched for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimMaxShiver.value = true; },
	}};
	inline TunableRegistry::GAHTunable<float> kShiverCrouchBonusFrac{{
		.section = "Wet Shiver", .group = "Scaling", .key = "ShiverCrouchBonusFrac",
		.label = "Crouch Bonus",
		.description = "Percentage of amplitude reduction when crouched",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.hardMin = 0.0f, .hardMax = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimArmConditionPenalty{{
		.section = "Wet Shiver", .group = "Scaling", .key = "SimArmConditionPenalty",
		.label = "Simulate Arm Limb Condition Penalty",
		.description = "Simulates both arms fully crippled for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimMaxShiver.value = true; },
	}};
	inline TunableRegistry::GAHTunable<float> kShiverArmConditionPenaltyFrac_Max{{
		.section = "Wet Shiver", .group = "Scaling", .key = "ShiverArmConditionPenaltyFrac_Max",
		.label = "Arm Limb Condition Penalty",
		.description = "Percentage of amplitude increase when both arms are crippled",
		.defaultValue = 0.60f, .min = 0.01f, .max = 1.0f,
		.hardMin = 0.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimCombatPressureBonus{{
		.section = "Wet Shiver", .group = "Scaling", .key = "SimCombatPressureBonus",
		.label = "Simulate Combat Pressure Bonus",
		.description = "Simulates 100% Combat Pressure for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimMaxShiver.value = true; },
	}};
	inline TunableRegistry::GAHTunable<float> kShiverCombatPressureSuppressionFrac_Max{{
		.section = "Wet Shiver", .group = "Scaling", .key = "ShiverCombatPressureSuppressionFrac_Max",
		.label = "Combat Pressure Suppression Bonus",
		.description = "Percentage of amplitude reduction at 100% Combat Pressure",
		.defaultValue = 1.00f, .min = 0.01f, .max = 1.0f,
		.hardMin = 0.0f, .hardMax = 1.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimFatiguePenalty{{
		.section = "Wet Shiver", .group = "Scaling", .key = "SimFatiguePenalty",
		.label = "Simulate Fatigue Penalty",
		.description = "Simulates 0 AP for this penalty's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimMaxShiver.value = true; },
	}};
	inline TunableRegistry::GAHTunable<float> kShiverFatiguePenaltyFrac_Max{{
		.section = "Wet Shiver", .group = "Scaling", .key = "ShiverFatiguePenaltyFrac_Max",
		.label = "Fatigue Penalty",
		.description = "Percentage of amplitude increase at 0 AP",
		.defaultValue = 0.50f, .min = 0.01f, .max = 1.0f,
		.hardMin = 0.0f, .inlineWithPrevious = true,
	}};

	inline TunableRegistry::GAHTunable<bool> kSimPowerArmorBonus{{
		.section = "Wet Shiver", .group = "Scaling", .key = "SimPowerArmorBonus",
		.label = "Simulate Power Armor Bonus",
		.description = "Simulates power armor for this bonus's preview.",
		.defaultValue = false, .transient = true,
		.onChanged = [](TunableRegistry::GAHTunable<bool>& self) { if (self.value) kSimMaxShiver.value = true; },
	}};
	inline TunableRegistry::GAHTunable<float> kShiverPowerArmorBonusFrac{{
		.section = "Wet Shiver", .group = "Scaling", .key = "ShiverPowerArmorBonusFrac",
		.label = "Power Armor Bonus",
		.description = "Percentage of amplitude reduction while using power armor",
		.defaultValue = 0.85f, .min = 0.01f, .max = 1.0f,
		.hardMin = 0.0f, .hardMax = 1.0f, .inlineWithPrevious = true,
	}};

	// Full contextual scaling of GetShiverAmp01()*kMaxShiverAmp, shared by AdrenalineJitter::Tick()
	// and this file's GetDebugData() — see ARCHITECTURE.md#AdrenalineJitter.
	struct ShiverScaleBreakdown
	{
		float weightFactor = 1.f;
		float movementFactor = 1.f;
		float crouchFactor = 1.f;
		float braceFactor = 1.f;
		float armConditionFactor = 1.f;
		float combatPressureFactor = 1.f;
		float fatigueFactor = 1.f;
		float powerArmorFactor = 1.f;
		float scaledAmp = 0.f; // GetShiverAmp01() * kMaxShiverAmp * all factors above
	};
	ShiverScaleBreakdown ComputeShiverScale(float a_weaponLerp, float a_armLerp, float a_armCond, float a_combatPressure);

	// ---- Public API ----
	void  Install();
	void  Tick(float a_dt);
	float GetShiverAmp01();  // final [0,1] amplitude for AdrenalineJitter (0 when disabled)

	bool TryGetWaterHeightGame(float& outHeightGame); // true + game-Z height if exterior + nearby water
	void SetWorldReady(bool a_ready); // suppresses the shelter scan during load/cell teardown
	void InitSerialization(const F4SE::SerializationInterface* a_intfc);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool  enabled = kEnabled.value;
		bool  hasAquaticBreathing = false;  // Aquaboy/Aquagirl — masks shiverAmp01/shiverScaledAmp to 0 when true
		// Detection
		bool  rainExposed = false;      // rainy weather AND not sheltered
		bool  rainWeatherActive = false;// rainy weather flag, ignoring cover
		bool  rainCovered = false;      // inside a sheltering acoustic-space volume
		// Acoustic-space shelter diagnostics
		int   aspcRefsInCell = 0;       // # of kASPC references scanned (both cells)
		float nearestShelterDist = -1.f;// distance to nearest sheltering acoustic space origin (-1 none)
		int   primType = 0;             // resolved primitive type (1=box,2=sphere,...)
		float primRx = 0.f;             // resolved primitive half-extents / radius
		float primRy = 0.f;
		float primRz = 0.f;
		bool  matchedInterior = false;  // nearest sheltering acoustic space had isInterior set
		int   matchedAtten = 0;         // nearest sheltering acoustic space weatherAttenMillibels
		float shelterScanRemain = 0.f;  // seconds until the next volume-list rebuild (5s cadence)
		float shelterContainRemain = 0.f; // seconds until the next cached-volume containment recheck (0.5s cadence)
		bool  inWater = false;
		bool  inPowerArmor = false;
		float submersionFrac = 0.f;
		float waterHeightGame = 0.f;    // water surface Z, converted to game units
		float actorHeightGame = 0.f;    // character height, converted to game units
		float feetZ = 0.f;
		float waterDepthGame = 0.f;     // waterHeightGame - feetZ
		// Envelopes + grace model (phase: 0 idle, 1 accumulating, 2 holding-in-grace, 3 decaying)
		float rainEnv = 0.f;
		bool  rainActive = false;       // exposed to rain AND allowed to accumulate (not in power armor)
		float rainSoak = 0.f;           // signed soak in [-grace,+grace]; >=0 accumulate, <=0 decay
		float rainAccumRemain = 0.f;    // seconds of exposure still needed to start accumulating
		float rainDecayRemain = 0.f;    // seconds of shelter still needed to start decaying
		int   rainPhase = 0;

		float waterEnv = 0.f;
		bool  waterActive = false;
		float waterSoak = 0.f;
		float waterAccumRemain = 0.f;
		float waterDecayRemain = 0.f;
		int   waterPhase = 0;
		// Output
		float enduranceScale = 1.f;
		float rainMag = 0.f;
		float waterMag = 0.f;
		float shiverAmp01 = 0.f;

		// Mirrors the scaling actually applied in AdrenalineJitter.cpp, live, for display.
		float shiverWeightFactor   = 1.f;
		float shiverMovementFactor = 1.f;
		float shiverCrouchFactor   = 1.f;
		float shiverBraceFactor    = 1.f;
		float shiverArmConditionFactor = 1.f;
		float shiverCombatPressureFactor = 0.f;
		float shiverFatigueFactor = 1.f;
		float shiverPowerArmorFactor = 1.f;
		float shiverScaledAmp      = 0.f;  // shiverAmp01 * kMaxShiverAmp * all factors above
	};

	DebugData GetDebugData();

	// Sheltering acoustic-space volumes found in the last scan (for the debug wireframe).
	const std::vector<ShelterVolume>& GetShelterVolumes();
#endif
}
