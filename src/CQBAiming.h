#pragma once

#include "MathUtils.h"  // DegToRad (for degree-authored default literals below)

namespace CQBAiming
{
	// Master enable switch. When false, Tick()/Toggle()/OnADSEnter() short-circuit and
	// IsActive()/IsAvailable()/GetFactor()/GetNodeContribution() read back inert.
	inline bool kEnabled = true;

	// Default for the "remember" toggle — see SetRemember/GetRemember below.
	inline bool kRememberDefault = true;

	// Keyboard hotkey, compared against ButtonEvent::idCode for RE::INPUT_DEVICE::kKeyboard.
	inline constexpr std::uint32_t kHotkeyCode = 'X';

	// ---- Degree-authored defaults for Params' radian-backed fields below ----
	inline constexpr float kPoseRollAngleDeg  = -35.0f;
	inline constexpr float kPosePitchAngleDeg = 0.0f;
	inline constexpr float kPoseYawAngleDeg   = 0.0f;

	inline constexpr float kSpringK      = 120.0f;
	inline constexpr float kDampingRatio = 1.2f; // critically damped

	// ---- Spring stiffness scaling (K multiplier) — see CQBAiming.cpp's ComputeEffectiveSpringK ----
	inline constexpr float kWeightPenaltyFrac         = 0.40f; // max penalty at max weapon weight
	inline constexpr float kArmArmorWeightPenaltyFrac = 0.15f; // max penalty at max arm armor weight
	inline constexpr float kFatiguePenaltyFrac        = 0.40f; // max penalty at 0 AP
	inline constexpr float kArmConditionPenaltyFrac   = 0.60f; // max penalty at 0% arm condition
	inline constexpr float kMovePenaltyFrac           = 0.20f; // fraction of K lost at reference speed
	inline constexpr float kStrBonusFrac              = 0.60f; // max stiffness bonus at 10 STR
	inline constexpr float kCrouchBonusFrac           = 0.30f; // stiffness bonus while crouching
	inline constexpr float kCombatPressurePenaltyFrac = 0.60f; // fraction of K lost at 100% combat pressure
	inline constexpr float kPowerArmorBonusFrac       = 0.50f; // stiffness bonus in power armor

	// Runtime-tunable constants, editable live via the debug overlay (SetParams/GetParams).
	struct Params
	{
		// Fixed 6DOF pose offset from the normal ADS pose, reached at factor == 1.
		float rollAngle  = MathUtils::DegToRad(kPoseRollAngleDeg);
		float pitchAngle = MathUtils::DegToRad(kPosePitchAngleDeg);
		float yawAngle   = MathUtils::DegToRad(kPoseYawAngleDeg);
		float translateX = -3.0f; // right
		float translateY = 3.0f;  // forward
		float translateZ = -2.0f; // up

		// springK is a BASE stiffness — ComputeEffectiveSpringK scales it further each frame.
		float springK      = kSpringK;
		float dampingRatio = kDampingRatio;
	};

	inline constexpr Params kDefaults{};

	void Install();
	void Tick(float dt);
	void Reset();      // hard reset — call on weapon sheathe
	void Toggle();     // no-op if not available at call time

	// Call from AnimEventHook's sightedStateEnter — applies the Remember-mode contract.
	void OnADSEnter();

	void SetParams(const Params& params);
	Params GetParams();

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
