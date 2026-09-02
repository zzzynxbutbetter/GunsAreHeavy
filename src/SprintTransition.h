#pragma once

namespace SprintTransition
{
	// Master enable switch for this feature. When false, Update() clears the sprint follower and
	// returns — IsTracking()/IsExiting() read back false, GetCurveTimer() reads back 0. Maps 1:1
	// to a future MCM toggle.
	inline bool kEnabled = true;

	// ---- Sprint entry sigmoid curve tuning ----
	inline constexpr float kSprint_MinBlend       = 0.25f; // initial blend at t=0 (75% procedural resistance)
	inline constexpr float kSprint_BaseWindow     = 0.65f; // baseline transition duration (seconds)
	inline constexpr float kSprint_WeightPenalty_Seconds  = 0.50f;
	inline constexpr float kSprint_ArmPenalty_Seconds     = 0.20f;
	inline constexpr float kSprint_MoveBonus_Seconds      = 0.15f;
	inline constexpr float kSprint_FatiguePenalty_Seconds = 0.40f;
	inline constexpr float kSprint_ArmConditionPenalty_Seconds = 0.30f;
	inline constexpr float kSprint_StrBonus_Seconds       = 0.00f; // disabled by default
	inline constexpr float kSprint_CrouchPenalty_Seconds         = 0.25f;
	inline constexpr float kSprint_CombatPressurePenalty_Seconds = 0.40f;
	inline constexpr float kSprint_PowerArmorBonus_Seconds       = 0.25f;

	// ---- Sprint exit sigmoid curve tuning ----
	// No MinBlend floor for exit (unlike entry) — exit must start at exitNeg=1.0 exactly to match
	// the entry curve's handoff value; see ComputeSprintExitSigmoidBlend in SprintTransition.cpp.
	inline constexpr float kSprintExit_BaseWindow     = 0.15f;
	inline constexpr float kSprintExit_WeightPenalty_Seconds  = 0.35f;
	inline constexpr float kSprintExit_ArmPenalty_Seconds     = 0.20f;
	inline constexpr float kSprintExit_MoveBonus_Seconds      = 0.00f; // inactive by default
	inline constexpr float kSprintExit_FatiguePenalty_Seconds = 0.35f;
	inline constexpr float kSprintExit_ArmConditionPenalty_Seconds = 0.35f;
	inline constexpr float kSprintExit_StrBonus_Seconds       = 0.15f;
	inline constexpr float kSprintExit_CrouchPenalty_Seconds         = 0.00f; // inactive by default
	inline constexpr float kSprintExit_CombatPressureBonus_Seconds   = 0.15f;
	inline constexpr float kSprintExit_PowerArmorBonus_Seconds       = 0.20f;
	inline constexpr float kSprintExit_FastSettleRate = 1.6f; // time-step mult when crouching during exit

	inline constexpr float kTeleportDistSqThreshold = 100.0f; // reject teleport/anim-swap spikes (per-tracker guard)

	// Reset all state — call on skeleton rebuild or weapon swap.
	void Reset();

	// Called every frame from HookedRunActorUpdates while a weapon node is present.
	// relPosScreen : weapon pos relative to camera in screen frame (X=right, Y=up, Z=fwd)
	// relRotMatrix : weapon orientation in the camera local frame
	// sprinting    : weaponReady && player->sprintToggled this frame
	// isAirborne   : hknpCharacterState kJumping or kInAir this frame
	// dt           : engine delta time
	void Update(const RE::NiPoint3& relPosScreen, const RE::NiMatrix3& relRotMatrix,
	            bool sprinting, bool isAirborne, float dt);

	bool  IsTracking();     // true while sprint entry curve is active
	bool  IsExiting();      // true while sprint exit residual is fading
	float GetCurveTimer();  // elapsed sprint entry curve time (seconds)

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool  sprintTracking = false;
		float sprintCurveTimer = 0.f;
		bool  sprintExiting = false;
		float sprintExitCurveTimer = 0.f;
		bool  sprintExitFastSettle = false;
		bool  isAirborne = false;

		// Blend values
		float sigmoidBlend = 0.f;
		float exitBlend = 0.f;

		// Entry Sigmoid Window K components
		float entryBaseWindow = 0.f;
		float entryWeightPenalty = 0.f;
		float entryArmPenalty = 0.f;
		float entrySpeedBonus = 0.f;
		float entryFatiguePenalty = 0.f;
		float entryArmConditionPenalty = 0.f;
		float entryStrBonus = 0.f;
		float entryCrouchPenalty = 0.f;
		float entryCombatPressurePenalty = 0.f;
		float entryPowerArmorBonus = 0.f;
		float entryTotalK = 0.f;

		// Exit Sigmoid Window K components
		float exitBaseWindow = 0.f;
		float exitWeightPenalty = 0.f;
		float exitArmPenalty = 0.f;
		float exitSpeedBonus = 0.f;
		float exitFatiguePenalty = 0.f;
		float exitArmConditionPenalty = 0.f;
		float exitStrBonus = 0.f;
		float exitCrouchPenalty = 0.f;
		float exitCombatPressureBonus = 0.f;
		float exitPowerArmorBonus = 0.f;
		float exitTotalK = 0.f;

		// Captured offsets
		RE::NiPoint3 exitCapturedOffset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 exitCapturedRotOffset{ 0.f, 0.f, 0.f };

		// Raw weapon deviation (camera-relative) the entry sigmoid is negating this frame — see
		// SprintTransition.cpp's Update(), debug-overlay-only readback (not used for any logic).
		RE::NiPoint3 lastTransDev{ 0.f, 0.f, 0.f };
	};

	DebugData GetDebugData();
#endif
}
