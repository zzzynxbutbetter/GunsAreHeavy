#pragma once

#include "MathUtils.h"  // PI (for kPoseSpring_MaxRotLen)

namespace RelaxedLower
{
    // Master enable switch for this feature. When false, Tick()/Toggle()/Update() all short-
    // circuit and IsActive()/IsFastRaise()/GetLowerFactor() read back false/0, GetNodeContribution()
    // returns zero/identity. IsGatingADS() is hard-gated to false regardless of internal state —
    // CameraHooks reads it to directly block ADS, so it must never get stuck true. Maps 1:1 to a
    // future MCM toggle.
    inline bool kEnabled = true;

    // Keyboard hotkey for toggling relaxed-lower, compared directly against
    // ButtonEvent::idCode (InertiaUpdate.cpp) for RE::INPUT_DEVICE::kKeyboard. FO4's
    // keyboard idCode matches the Win32 virtual-key (VK_*) table: letters/digits are
    // plain char literals ('T', '5' — VK code == ASCII for A-Z/0-9), everything else
    // uses the named VK_* constants from <Windows.h> (e.g. VK_F5, VK_SPACE, VK_OEM_COMMA,
    // VK_TAB). Change this one value to rebind to any keyboard key.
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

    // Fidget / sound settle thresholds. Independent per-feature knobs (CrouchLower/SpeedLower have
    // their own); the default value coincides but each is tunable separately — do NOT re-merge.
    inline constexpr float kLowerFidgetThreshold = 0.75f;
    inline constexpr float kRaiseFidgetThreshold = 0.25f;

    // ---- Transition tracking ----
    inline constexpr float kTransitionDuration      = 0.4f;
    inline constexpr float kTeleportDistSqThreshold = 100.0f; // reject teleport/anim-swap spikes (per-tracker guard)

    // ---- Pose spring clamps (prevent clipping through the camera) ----
    inline constexpr float kPoseSpring_MaxTransLen = 8.0f;
    inline constexpr float kPoseSpring_MaxRotLen   = MathUtils::PI / 2.0f;

    void Install();
    void Tick(float dt);
    void Toggle();
    void Reset();

    bool IsActive() noexcept;
    bool IsFastRaise() noexcept;
    bool IsGatingADS() noexcept;
    // True only during the brief lower/raise spring transition itself (internal s_lowering/
    // s_raising, cleared once kTransitionDuration elapses) — NOT the same as IsActive(), which is
    // the raw hotkey-toggle state and stays true for the whole held-down duration. Exposed for
    // InstabilityLayer, which needs "is a pose transition actively in flight right now" rather
    // than "is relaxed-lower currently toggled on."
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
	};

	DebugData GetDebugData();
#endif
}

