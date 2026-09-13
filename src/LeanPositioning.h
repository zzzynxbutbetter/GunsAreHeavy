#pragma once

namespace LeanPositioning
{
	// Master enable switch for this feature. When false, Tick() short-circuits and
	// GetNodeContribution() returns zero/identity. Maps 1:1 to a future MCM toggle.
	inline bool kEnabled = true;

	// ---- Tuning constants ----
	// Right-lean maxima (applied at full right lean, positive roll).
	inline constexpr float kRightMaxRollDeg  = -5.7f;
	inline constexpr float kRightMaxPitchDeg = 0.0f;
	inline constexpr float kRightMaxYawDeg   = 0.0f;
	inline constexpr float kRightTransX   = -4.0f;
	inline constexpr float kRightTransY   = 0.0f;
	inline constexpr float kRightTransZ   = 0.0f;
	// Left-lean maxima (applied at full left lean, negative roll).
	inline constexpr float kLeftMaxRollDeg  = 5.7f;
	inline constexpr float kLeftMaxPitchDeg = 0.0f;
	inline constexpr float kLeftMaxYawDeg   = 0.0f;
	inline constexpr float kLeftTransX   = 4.0f;
	inline constexpr float kLeftTransY   = 0.0f;
	inline constexpr float kLeftTransZ   = 0.0f;

	inline constexpr float kDefaultLeanMaxDeg = 15.0f; // fallback when no external MCM lean value is found

	// ADS fade spring: fades this feature's contribution out on ADS entry / back in on exit.
	inline constexpr float kAdsFadeSpringK      = 30.0f;
	inline constexpr float kAdsFadeDampingRatio = 1.0f;

	// Settle-fidget threshold, in s_factor units/sec (s_factor is normalized [-1,1] — see
	// ARCHITECTURE.md#FidgetSound). Fires once the player has been actively leaning and then holds.
	inline constexpr float kFidgetSettleSpeedThreshold  = 0.15f;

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

		// Live max constants — exposed so the overlay's deflection bars scale against the real
		// tuning constants instead of a hardcoded duplicate. Right/Left are exact negatives of each
		// other by design, so the single applied formula `factor * maxTransX` (and other maxXxx)
		// is algebraically correct for both lean directions — see GetNodeContribution.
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
