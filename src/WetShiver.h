#pragma once

// -----------------------------------------------------------------------------
//  WetShiver — environmental shivering that reuses the AdrenalineJitter oscillator.
//
//  Two independent sources feed a single [0,1] amplitude that AdrenalineJitter adds
//  into its own ampScale (so the shiver looks identical to, and composes with,
//  adrenaline jitter — and works even when AdrenalineRedone.esp is absent):
//    • Water contact — magnitude and cool-down duration accumulate the longer /
//      deeper the player is in water; scaled by Endurance.
//    • Rain exposure — magnitude accumulates while outdoors in rainy weather, then
//      cools down over a fixed duration; the cool-down persists across saves.
//
//  Both envelopes ALWAYS ramp continuously from 0 (no instantaneous "on"). All
//  accumulation is gated while in power armor, but an already-built envelope keeps
//  cooling down. Envelopes advance every frame regardless of camera (Tick is called
//  from InertiaUpdate's unconditional per-frame section).
// -----------------------------------------------------------------------------

#include <vector>

namespace F4SE { class SerializationInterface; }

namespace WetShiver
{
	// Geometry of one sheltering acoustic-space trigger volume. Used for BOTH the containment test
	// and the debug wireframe, so they always agree. For a box, (rx,ry,rz) are half-extents in the
	// volume's local frame; for a sphere, rx is the radius. World placement = center + rotate + scale.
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
	// Grace before any water build-up begins (brief wading does nothing).
	inline constexpr float kWaterGraceSeconds = 3.0f;
	// Seconds AT FULL SUBMERSION past grace to reach full magnitude. The per-frame rate is
	// scaled by the submersion fraction, so shallow wading builds proportionally slower.
	inline constexpr float kWaterRampToMaxSeconds = 5.0f;
	// Fixed decay-rate constant, mirrors kRainCooldownSeconds: wall-clock time to fully decay is
	// proportional to however high the envelope got (env / kWaterCooldownSeconds), so deeper/longer
	// submersion naturally takes longer to dry out without a separate growing-duration state.
	inline constexpr float kWaterCooldownSeconds = 120.0f;
	// Endurance relief: result = 1.0f - GetEnduranceLerp() * kEnduranceReliefFrac, applied to the
	// water magnitude (higher END => less shivering from being wet). Bonus for the player.
	inline constexpr float kEnduranceReliefFrac = 0.70f;

	// ---- Rain tuning ----
	inline constexpr float kRainGraceSeconds = 5.0f;
	// Seconds of continuous exposure past grace to reach full magnitude.
	inline constexpr float kRainRampToMaxSeconds = 20.0f; // normally 20.0f
	// Fixed ramp-down window once no longer exposed.
	inline constexpr float kRainCooldownSeconds = 60.0f; // normally 60.0f
	// Shelter (cover) is detected by testing whether the player is inside a "fake interior" acoustic
	// space (BGSAcousticSpace reference that is interior / attenuates weather), using its resolved
	// trigger primitive geometry.
	// Only acoustic-space references whose origin is within this distance of the camera are considered
	// (and drawn). Just large enough that any building-sized volume the player could actually be
	// standing inside is included, while excluding everything else. Game units.
	inline constexpr float kShelterScanRadius = 4096.0f;  // ~1 exterior cell

	// ---- Presentation-layer scaling (applied in AdrenalineJitter.cpp alongside the adrenaline
	//      contribution's own, independently-tuned treatment of the same underlying driver reads) ----
	inline constexpr float kShiverWeaponWeightBonusFrac   = 0.40f; // amplitude lost at max weapon weight
	inline constexpr float kShiverArmArmorWeightBonusFrac = 0.12f; // amplitude lost at max arm-armor weight
	// ^ mirrors SharedTuning::kImpulseWeaponPenaltyFrac_Heavy/kImpulseArmorPenaltyFrac_Heavy in magnitude,
	//   applied directly as a bonus-shape multiplier instead of via GetImpulseScale()'s bundled inverse.
	// Brace bonus reads its own ProximityBrace::SystemType::kShiver channel (kLedgeShiver/kCornerShiver/
	// kWallShiver/kWallBackShiver in ProximityBrace.h) — no wrapper frac needed here.
	inline constexpr float kShiverMovementPenaltyFrac = 0.30f; // max amplitude increase at reference speed
	inline constexpr float kShiverCrouchBonusFrac     = 0.50f; // amplitude lost while crouching
	inline constexpr float kShiverArmConditionPenaltyFrac_Max = 0.60f; // max amplitude increase at 0 arm condition
	inline constexpr float kShiverCombatPressureSuppressionFrac_Max = 1.0f; // max amplitude suppression at 100% combat pressure
	inline constexpr float kShiverFatiguePenaltyFrac_Max = 0.50f; // max amplitude increase at 0 stability
	inline constexpr float kShiverPowerArmorBonusFrac    = 0.85f; // amplitude lost while in power armor

	// ---- Output mapping ----
	// Full-saturation amplitude in AdrenalineJitter's oscillator. The saturation envelope maps
	// LINEARLY to magnitude (saturation directly IS the fraction of this ceiling — no curve), so
	// 1.0 here == the same ceiling as peak-rank adrenaline jitter.
	inline constexpr float kMaxShiverAmp = 1.0f;

	// ---- Public API ----
	void  Install();
	void  Tick(float a_dt);
	float GetShiverAmp01();  // final [0,1] amplitude for AdrenalineJitter (0 when disabled)

	// Returns true and sets outHeightGame (game Z units) if the player is in an exterior cell
	// with a nearby water body; false otherwise (interior, or no water here). Shares the same
	// character-controller waterHeight query the shiver's own submersion sampling uses.
	bool TryGetWaterHeightGame(float& outHeightGame);

	// World-ready gate: the acoustic-space shelter scan touches cell references and a
	// reverse-engineered primitive pointer, which are unsafe mid-load. main.cpp drives this from the
	// F4SE load messages so the scan is suppressed during load/cell teardown.
	void SetWorldReady(bool a_ready);

	// Registered from F4SEPlugin_Load so the co-save callbacks exist before any save loads.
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

		// Shared presentation-layer scaling actually applied to the shiver contribution inside
		// AdrenalineJitter.cpp (mirrored here, live, for display — see WetShiver::kShiverMovementPenaltyFrac
		// / kShiverCrouchBonusFrac and the weight/brace factors AdrenalineJitter's adrenAmp also uses).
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
