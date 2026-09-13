#pragma once

#include "MathUtils.h"  // PI (for kPoseSpring_MaxRotLen)

namespace RelaxedLower
{
    // Master enable switch. IsGatingADS() stays hard-gated false when disabled — CameraHooks
    // reads it to directly block ADS, so it must never get stuck true.
    inline bool kEnabled = true;

    // ButtonEvent::idCode for kKeyboard (Win32 VK_* table).
    inline constexpr std::uint32_t kHotkeyCode = 'T';

    // ---- Lower (GunDown) spring tuning & scaling ----
    inline constexpr float kLower_BaseK                     = 140.0f;
    inline constexpr float kLower_DampingRatio              = 1.2f;
    inline constexpr float kLower_WeightPenaltyFrac         = 0.20f; // max penalty at max weapon weight
    inline constexpr float kLower_ArmArmorWeightPenaltyFrac = 0.08f; // max penalty at max arm armor weight
    inline constexpr float kLower_FatiguePenaltyFrac        = 0.30f; // max penalty at 0 AP
    inline constexpr float kLower_ArmConditionPenaltyFrac   = 0.50f; // max penalty at 0% arm condition
    inline constexpr float kLower_MovePenaltyFrac           = 0.50f; // fraction of K lost at reference speed
    inline constexpr float kLower_StrBonusFrac              = 0.60f; // max stiffness bonus at 10 STR
    inline constexpr float kLower_CrouchBonusFrac           = 0.25f; // stiffness bonus while crouching
    inline constexpr float kLower_PowerArmorBonusFrac       = 0.40f; // stiffness bonus in power armor
    inline constexpr float kLower_CombatPressurePenaltyFrac = 0.60f; // fraction of K lost at 100% combat pressure — reluctant to relax under fire

    // ---- Raise (GunUp) spring tuning & scaling ----
    inline constexpr float kRaise_BaseK                     = 80.0f;
    inline constexpr float kRaise_DampingRatio              = 1.2f;
    inline constexpr float kRaise_WeightPenaltyFrac         = 0.60f;
    inline constexpr float kRaise_ArmArmorWeightPenaltyFrac = 0.25f;
    inline constexpr float kRaise_FatiguePenaltyFrac        = 0.60f;
    inline constexpr float kRaise_ArmConditionPenaltyFrac   = 0.80f;
    inline constexpr float kRaise_MovePenaltyFrac           = 0.50f;
    inline constexpr float kRaise_StrBonusFrac              = 0.60f;
    inline constexpr float kRaise_CrouchBonusFrac           = 0.25f;
    inline constexpr float kRaise_PowerArmorBonusFrac       = 0.40f;
    inline constexpr float kRaise_CombatPressureBonusFrac   = 0.80f; // stiffness bonus at 100% combat pressure — reflexive snap-up

    // ---- Fast raise spring tuning ----
    inline constexpr float kFastRaise_BaseK        = 400.0f;
    inline constexpr float kFastRaise_DampingRatio = 1.1f;

    // Pose-lock spring's combined trans+rot speed, NOT s_lowerVelocity — do NOT re-merge with
    // CrouchLower/SpeedLower's own knob. See ARCHITECTURE.md#FidgetSound.
    inline constexpr float kFidgetSettleSpeedThreshold = 0.15f;

    // ---- Transition tracking ----
    inline constexpr float kTransitionDuration      = 0.4f;
    inline constexpr float kTeleportDistSqThreshold = 100.0f; // reject teleport/anim-swap spikes (per-tracker guard)

    // ---- Pose spring clamps (avoid clipping through the camera) ----
    inline constexpr float kPoseSpring_MaxTransLen = 8.0f;
    inline constexpr float kPoseSpring_MaxRotLen   = MathUtils::PI / 2.0f;

    void Install();
    void Tick(float dt);
    void Toggle();
    void Reset();

    bool IsActive() noexcept;
    bool IsFastRaise() noexcept;
    bool IsGatingADS() noexcept;
    // True only during the brief spring transition itself, not IsActive()'s raw toggle state.
    bool IsTransitioning() noexcept;
    float GetLowerFactor() noexcept;

    void Update(const RE::NiPoint3& relPosScreen, const RE::NiMatrix3& relRotMatrix, float dt);
    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool  active = false;
		float lowerFactor = 0.f;
		float lowerVelocity = 0.f;
		bool  fastRaiseActive = false;
		float transitionTimer = 0.f;
		bool  lowering = false;
		bool  raising = false;

		// Spring Offsets
		RE::NiPoint3 transOffset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 transVelocity{ 0.f, 0.f, 0.f };
		RE::NiPoint3 rotOffset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 rotVelocity{ 0.f, 0.f, 0.f };

		// Live Spring Coefficients
		float stiffnessK = 0.f;
		float dampingC = 0.f;
		
		// Multipliers breakdown
		float weightMult = 1.f;
		float statMult = 1.f;
		float fatigueMult = 1.f;
		float armCondMult = 1.f;
		float moveMult = 1.f;
		float crouchMult = 1.f;
		float powerArmorMult = 1.f;
		float combatPressureMult = 1.f;

		// Live clamp bounds (ClampLen targets in Tick) — exposed so the overlay's deflection bars
		// scale against the real clamps instead of an arbitrary/hardcoded display range.
		float maxTransLen = 0.f;
		float maxRotLen   = 0.f;

		// Settle fidget (driven by the pose-lock spring's speed — see kFidgetSettleSpeedThreshold)
		float fidgetSpeed = 0.f;
		bool  fidgetWasMoving = false;
	};

	DebugData GetDebugData();
#endif
}

