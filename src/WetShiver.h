#pragma once

// WetShiver — environmental shivering (water contact, rain exposure) that reuses the
// AdrenalineJitter oscillator. See ARCHITECTURE.md#WetShiver for the full design.

#include <vector>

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

	// ---- Master toggle ----
	inline bool kEnabled = true;

	// ---- Water tuning ----
	inline constexpr float kWaterGraceSeconds = 3.0f;      // grace before any build-up begins
	inline constexpr float kWaterRampToMaxSeconds = 5.0f;  // seconds at full submersion, past grace, to reach full magnitude
	inline constexpr float kWaterCooldownSeconds = 120.0f; // wall-clock decay scales with how high the envelope got
	inline constexpr float kEnduranceReliefFrac = 0.70f;   // higher END => less shivering from being wet

	// ---- Rain tuning ----
	inline constexpr float kRainGraceSeconds = 5.0f;
	inline constexpr float kRainRampToMaxSeconds = 20.0f; // seconds of continuous exposure past grace to reach full magnitude
	inline constexpr float kRainCooldownSeconds = 60.0f;  // fixed ramp-down window once no longer exposed
	inline constexpr float kShelterScanRadius = 4096.0f;  // game units, ~1 exterior cell

	// ---- Presentation-layer scaling (applied in AdrenalineJitter.cpp) ----
	inline constexpr float kShiverWeaponWeightBonusFrac   = 0.40f; // amplitude lost at max weapon weight
	inline constexpr float kShiverArmArmorWeightBonusFrac = 0.12f; // amplitude lost at max arm-armor weight
	inline constexpr float kShiverMovementPenaltyFrac = 0.30f; // max amplitude increase at reference speed
	inline constexpr float kShiverCrouchBonusFrac     = 0.50f; // amplitude lost while crouching
	inline constexpr float kShiverArmConditionPenaltyFrac_Max = 0.60f; // max amplitude increase at 0 arm condition
	inline constexpr float kShiverCombatPressureSuppressionFrac_Max = 1.0f; // max amplitude suppression at 100% combat pressure
	inline constexpr float kShiverFatiguePenaltyFrac_Max = 0.50f; // max amplitude increase at 0 stability
	inline constexpr float kShiverPowerArmorBonusFrac    = 0.85f; // amplitude lost while in power armor

	inline constexpr float kMaxShiverAmp = 1.0f; // full-saturation amplitude; maps linearly, no curve

	// The full contextual scaling AdrenalineJitter.cpp applies to GetShiverAmp01()*kMaxShiverAmp to
	// produce the actual shiver contribution — kept here (the constants' owner) so
	// AdrenalineJitter::Tick() and this file's own GetDebugData() display can't drift apart; each
	// system's own header constants stay independently tunable, only this formula shape is shared.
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
		bool  enabled = kEnabled;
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
