#pragma once

#include "MathUtils.h"  // DegToRad (for degree-authored default literals below)

namespace CQBAiming
{
	// Master enable switch for this feature. When false, Tick()/Toggle()/OnADSEnter() all
	// short-circuit and IsActive()/IsAvailable()/GetFactor() read back false/0,
	// GetNodeContribution() returns zero/identity. Maps 1:1 to a future MCM toggle.
	inline bool kEnabled = true;

	// Default for the "remember" toggle (survives a gate-loss, e.g. an ADS reload, and reasserts
	// itself the next sightedStateEnter — see OnADSEnter/SetRemember/GetRemember below). Maps 1:1
	// to a future MCM toggle; the debug overlay's "CQB Remember" checkbox can still override this
	// live via SetRemember, same relationship kEnabled has with its own overlay checkbox.
	inline bool kRememberDefault = true;

	// Keyboard hotkey for toggling CQB Aiming, compared directly against ButtonEvent::idCode
	// (InertiaUpdate.cpp) for RE::INPUT_DEVICE::kKeyboard — same convention as
	// RelaxedLower::kHotkeyCode ('T'; the only other bound key in this codebase). 'C' is free and
	// mnemonic (CQB). Change this one value to rebind to any keyboard key.
	inline constexpr std::uint32_t kHotkeyCode = 'X';

	// ---- Degree-authored defaults for Params' radian-backed fields below ----
	// Named constants (not inline literals) so a future MCM/ini layer has a single well-known
	// symbol per default to read — same convention as LookInertia.h/CrouchLower.h.
	inline constexpr float kPoseRollAngleDeg  = -35.0f;
	inline constexpr float kPosePitchAngleDeg = 0.0f;
	inline constexpr float kPoseYawAngleDeg   = 0.0f;

	// Named defaults for the pose-factor spring's base stiffness/damping — same "single well-known
	// symbol for a future MCM/ini layer" convention as kPoseRollAngleDeg/etc above.
	inline constexpr float kSpringK      = 120.0f;
	inline constexpr float kDampingRatio = 1.2f; // critically damped; matches CrouchLower::kDampingRatio convention

	// ---- Spring stiffness scaling (K multiplier) ----
	// Scales the pose-factor spring's effective stiffness (see CQBAiming.cpp's ComputeEffectiveSpringK)
	// by the same contextual signals RelaxedLower::GetStiffnessAndDamping and ClipSpeed::UpdateRampWindow
	// already use for their own springs/ramps. Plain constants (not part of Params) — matches
	// RelaxedLower.h's convention of keeping K-scaling fractions separate from the live-overlay-
	// editable spring base values.
	inline constexpr float kWeightPenaltyFrac         = 0.40f; // max penalty at max weapon weight
	inline constexpr float kArmArmorWeightPenaltyFrac = 0.15f; // max penalty at max arm armor weight
	inline constexpr float kFatiguePenaltyFrac        = 0.40f; // max penalty at 0 AP
	inline constexpr float kArmConditionPenaltyFrac   = 0.60f; // max penalty at 0% arm condition
	inline constexpr float kMovePenaltyFrac           = 0.20f; // fraction of K lost at reference speed
	inline constexpr float kStrBonusFrac              = 0.60f; // max stiffness bonus at 10 STR
	inline constexpr float kCrouchBonusFrac           = 0.30f; // stiffness bonus while crouching
	inline constexpr float kCombatPressurePenaltyFrac = 0.60f; // fraction of K lost at 100% combat pressure
	inline constexpr float kPowerArmorBonusFrac       = 0.50f; // stiffness bonus in power armor

	// Runtime-tunable constants (defaults are a starting point, not final — retuned live via the
	// debug overlay). Mirrors LookInertia::Params' convention: a Params struct + SetParams/
	// GetParams, editable live via the debug overlay so no rebuild is needed to retune feel.
	struct Params
	{
		// Fixed 6DOF pose offset from the normal ADS pose, reached at factor == 1.
		float rollAngle  = MathUtils::DegToRad(kPoseRollAngleDeg);
		float pitchAngle = MathUtils::DegToRad(kPosePitchAngleDeg);
		float yawAngle   = MathUtils::DegToRad(kPoseYawAngleDeg);
		float translateX = -3.0f; // right
		float translateY = 3.0f;  // forward
		float translateZ = -2.0f; // up

		// Critically-damped scalar spring driving the 0->1 pose factor (CrouchLower::s_crouchFactor
		// shape). springK is a BASE stiffness — CQBAiming.cpp's ComputeEffectiveSpringK further scales
		// it each frame by weapon/arm-armor weight, movement speed, fatigue, arm condition, Strength,
		// crouch, and combat pressure (same contextual scaling CrouchLower/SpeedLower/RelaxedLower's K
		// already gets).
		float springK      = kSpringK;
		float dampingRatio = kDampingRatio;
	};

	inline constexpr Params kDefaults{};

	void Install();
	void Tick(float dt);
	void Reset();      // hard reset — call on weapon sheathe
	void Toggle();     // no-op if not available at call time

	// Call from AnimEventHook's sightedStateEnter (every occurrence, including a reload-ADS-hold
	// continuation) — applies the Remember-mode contract to the desired toggle state.
	void OnADSEnter();

	void SetParams(const Params& params);
	Params GetParams();

	// When enabled, the desired toggle state survives being gated off (e.g. by an ADS reload) and
	// reasserts itself the next time sightedStateEnter fires. When disabled, CQB Aiming always
	// starts inactive on every sightedStateEnter and requires a fresh hotkey press. Defaults off.
	void SetRemember(bool enabled);
	bool GetRemember();

	// True while the player wants CQB Aiming on AND it's currently available — drives both the
	// pose-factor spring's target and FovSmoothing's 1x zoom override. Does not wait for the pose
	// spring to finish settling.
	bool IsActive();

	// True only while ADS is genuinely active (post sightedStateEnter), not mid ADS-reload, and
	// not water-raise-suppressed. See CQBAiming.cpp's Tick() for the exact gate formula.
	bool IsAvailable();

	float GetFactor(); // live 0..1 pose-blend factor, for overlay/telemetry

	// Writes the calculated transform contribution (CrouchLower::GetNodeContribution shape).
	void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

	// Anchor-swap / depth-cancellation compensation (camComp). Call once per frame from CameraHooks,
	// fed the same stance-free camera-bone world position and render rotation ReloadADSHold::Update
	// already receives, plus the ADS-active flag and dt.
	//
	// Mirrors ReloadADSHold.cpp's OWN camComp architecture: the displacement (current camera-bone
	// position vs. a captured hipfire baseline, projected to screen space) is tracked LIVE only for
	// a short blend window right after CQB engages, then FROZEN — exactly like ReloadADSHold.cpp's
	// s_frozenCamComp, including WHAT gets frozen: the SCREEN-space projection, not the raw
	// world-space displacement. Freezing the world vector and re-projecting it through the live
	// rotation every frame afterward was tried and confirmed wrong in-game (viewmodel swinging away
	// while looking around, worst on scoped weapons) — ReloadADSHold.cpp's own comment on
	// ProjectCamDispToScreen explains why: "the anchor offset is fixed relative to the RIG (it
	// rotates WITH the view)... projecting through the ENGAGE-time rotation reproduces that constant
	// screen offset." A world-fixed vector reprojected via an ever-changing rotation instead lets a
	// large, depth-dominant displacement bleed into the lateral/vertical axes as the view turns away
	// from the capture direction. Freezing the screen value and feeding it through
	// GetNodeContribution's translate — the SAME combinedTrans pipeline the authored pose offset
	// above already uses, reprojected via the live rotation every frame same as that offset — gives
	// it the correct camera-local "rotates with the view" behavior instead.
	//
	// Several designs that kept recomputing this indefinitely against the live position (rather than
	// freezing after the blend window) were also tried and each failed differently (lag while
	// looking around, sliding to a wrong position on a stance change, lean never correcting at all)
	// — all for the reason ReloadADSHold.cpp's own comment on s_frozenCamComp documents: the
	// camera-bone position isn't actually stance-invariant, so continuously diffing against it lets
	// crouch/lean/look motion leak in as if it were more anchor-swap. camComp only exists to capture
	// the discrete, one-time ADS-anchor teleport, which fully ramps in during a short window and
	// then simply stays put for as long as ADS remains engaged — freezing after that window is not
	// an approximation of the correct behavior, it IS the correct behavior, same as ReloadADSHold.
	//
	// The baseline (s_hipfireCamPos) is separately (re-)captured after being genuinely not-ADS
	// continuously for kCamCompHipfireSettleSec (mirrors FovSmoothing's s_hipfireFovTarget pattern)
	// — a short frame-count gate isn't enough since the camera-bone position is still visibly
	// transitioning throughout the whole ADS-exit blend.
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
		RE::NiPoint3 camCompScreen{ 0.f, 0.f, 0.f }; // frozen camComp correction, screen-space (folded into GetNodeContribution's translate)

		// Spring-K multiplier breakdown (see CQBAiming.cpp's ComputeEffectiveSpringK)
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
