#pragma once

namespace InertiaUpdate
{
	// -------------------------------------------------------
	//  Spring type identifiers — one per tunable event category.
	//  Each type maintains its own independent spring state so
	//  MCM can expose separate stiffness/damping/impulse settings
	//  for each without any cross-event interference.
	// -------------------------------------------------------
	enum class SpringType
	{
		kADS,    // ADS enter / exit         (sightedStateEnter, sightedStateExit)
		kADS_Rot,
		kRecoil_Rot,   // per-shot procedural recoil — pitch/yaw rotation (all fire modes)
		kRecoil_Trans, // per-shot procedural recoil — screen-space kick (automatic fire only)
		kStance, // camera stance transition (crouch/stand/lean)
		kStance_Rot,
		kFlinch_Rot,
		kFlinch_Trans,
		kExplosion_Rot,
		kExplosion_Trans
	};

	struct SpringParams
	{
		float stiffness{ 75.0f };      // k: how fast the spring snaps back
		float dampingMult{ 1.1f };     // zeta: >1.0 is over-damped (smooth), <1.0 is bouncy
		float maxOffset{ 50.0f };      // clamping for safety
		float maxSpeed{ 250.0f };      // clamping for safety
	};

	void Install();

	// Configure physics for a specific spring channel.
	void SetSpringParams(SpringType type, const SpringParams& params);

	// Read back the current params for a spring channel.
	SpringParams GetSpringParams(SpringType type);

	// Apply an instant velocity impulse to the specified spring.
	void ApplyImpulse(float x, float y, float z, SpringType type);

	// Feeds the frame's STANCE-ONLY camera delta into the stance follower spring, and returns the
	// cumulative smoothed offset to negate the stance with. The spring absorbs the delta whole
	// (camera holds still), then relaxes to zero (camera eases into the new stance).
	//
	// The delta must already have every non-stance contributor removed — see the STANCE COMPONENT
	// ISOLATION block in CameraHooks.cpp. Feeding it the Camera bone's raw frame-to-frame motion,
	// as an earlier version did, negates reload/jump/draw animation along with the stance.
	void UpdateStanceFollower(const RE::NiPoint3& a_transDelta, const RE::NiPoint3& a_rotDelta, float a_dt, RE::NiPoint3& a_outTrans, RE::NiPoint3& a_outRot);

	// Resets the stance follower spring to zero (call on skeleton rebuild or instant update).
	void ResetStanceFollower();

	// Directly sets the sprint follower offset without spring physics. The easing is entirely
	// provided by the caller's sigmoid (neg factor), so no integration step is needed.
	void SetSprintOffset(const RE::NiPoint3& a_transOffset, const RE::NiPoint3& a_rotOffset);

	// Resets the sprint follower to zero (call on skeleton rebuild or weapon swap).
	void ResetSprintFollower();

	// Returns the sprint hold correction as a rotation matrix in the camera/screen frame
	// (identity when the follower is at rest). The caller must conjugate this into the camera
	// world frame before applying it to the render camera (see CameraHooks).
	void GetSprintRotation(RE::NiMatrix3& a_out);

	// Diagnostics: expose the raw sprint follower spring state (translation + rotation offsets
	// and velocities) for logging.
	void GetSprintFollowerState(RE::NiPoint3& a_transOffset, RE::NiPoint3& a_rotOffset,
		RE::NiPoint3& a_transVel, RE::NiPoint3& a_rotVel);

	// Directly sets the reload-ADS-hold follower offset without spring physics — same
	// direct-assignment contract as SetSprintOffset (see ReloadADSHold, which owns the easing).
	void SetReloadHoldOffset(const RE::NiPoint3& a_transOffset, const RE::NiPoint3& a_rotOffset);

	// Resets the reload-ADS-hold follower to zero (call on skeleton rebuild or weapon swap).
	void ResetReloadHoldFollower();

	// Returns the reload-ADS-hold correction as a rotation matrix in the camera/screen frame
	// (identity when the follower is at rest). Mirrors GetSprintRotation's contract exactly.
	void GetReloadHoldRotation(RE::NiMatrix3& a_out);

	// Diagnostics: expose the raw reload-ADS-hold follower spring state for logging.
	void GetReloadHoldFollowerState(RE::NiPoint3& a_transOffset, RE::NiPoint3& a_rotOffset,
		RE::NiPoint3& a_transVel, RE::NiPoint3& a_rotVel);

	// Retrieves combined procedural offsets (Inertia, Sway, Recoil, ADS, Draw, Lowering) for the
	// viewhands. Excludes every rotation source that orbits the weapon (see GetOrbitedRotation) —
	// this function's own a_rotate only ever carries RelaxedLower's rotation (kept off the orbit
	// path — see GetOrbitedRotation's comment for why).
	void GetProceduralTransform(RE::NiPoint3& a_translate, RE::NiMatrix3& a_rotate);

	// Combined rotation from every system whose rotation orbits the real Weapon node instead of
	// composing camera-local (ADS, recoil, Flinch, Explosion, FatigueOscillator sway, WeaponDrift,
	// SpeedLower, CrouchLower, StrafeRoll, ProximityLower, JumpImpulse, LeanPositioning,
	// LookInertia's Conventional-mode rotation, AdrenalineJitter, and InstabilityLayer's
	// oscillation rotation). CameraHooks applies this on top of
	// GetProceduralTransform's rotate via MathUtils::OrbitAroundPivot, pivoting around the real
	// Weapon node instead of the camera's own eye, so the weapon appears to rotate about itself
	// with genuine pivot displacement rather than arcing across the screen. Every listed system's
	// translation contribution is unaffected and still flows through GetProceduralTransform as
	// before — only rotation orbits.
	//
	// Excluded from this (kept on the legacy camera-local path instead): Sprint (pre-conjugated
	// into the camera world frame separately for heading-independence, see GetSprintRotation),
	// ReloadADSHold (same architecture/reason as Sprint — see GetReloadHoldRotation — fully
	// overrides the ADS follower for the duration of a reload that interrupted ADS, measuring a
	// live pose delta against a fixed reference rather than a continuously-rebaselined one),
	// Stance (drives the stance-proxy skeleton node in CameraHooks.cpp, not the camera, so orbiting
	// doesn't apply), and RelaxedLower (measures a live pose delta and applies a tightly coupled
	// rotation+translation hold-then-release illusion as one unit, same architecture as Sprint —
	// splitting its rotation onto the orbit path while translation stayed on the direct legacy
	// channel broke that coherence in testing).
	void GetOrbitedRotation(RE::NiMatrix3& a_rotate);

	// Inverts and accumulates engine animation deltas into the follower springs.
	void AccumulateAnimationDelta(const RE::NiPoint3& a_transDelta, const RE::NiPoint3& a_rotDelta, SpringType a_type);

	// Reset ALL springs and zero the inertia node.
	void ResetSpring();

	// Targeted reset for weapon-related springs (Draw, ADS, Recoil, Sway, Lowering).
	// Preserves the stance spring.
	void ResetWeaponSprings();

	// Cumulative deviation from all active systems, as a camera-relative (node-frame:
	// X=Fwd, Y=Up, Z=Right) rotation matrix. Compose this with the shot's actual base world
	// aim angles via MathUtils::ComposeWorldAimAngles — do not decompose it into two scalars
	// and add them onto world xAngle/zAngle directly (breaks down near vertical camera pitch).
	void GetTotalDeviationMatrix(RE::NiMatrix3& outRotate);

	// Drive the pipboy fader from animation events. Call with true on pipboyLightOff
	// (weapon hidden, safe to zero) and false on pipboyLightOn (weapon returning).
	void SetPipboyActive(bool active);
	bool IsPipboyActive();

	// Live value of the binary output kill-switch applied in GetProceduralTransform/
	// ComputeOrbitedRotationNoJitter/GetOrbitedRotation: 0.0f zeroes ALL procedural translation
	// AND rotation (including the ADS follower's own output) for the frame, 1.0f passes it
	// through unchanged. Driven not just by SetPipboyActive/IsPipboyActive but also by a
	// third-party "Explosion Reactions" mod integration and AnimEventHook::IsIncapacitated() (see
	// UpdatePipboyFader in InertiaUpdate.cpp) — none of which are visible from IsPipboyActive()
	// alone. Diagnostic accessor: lets callers detect "the follower is engaged and accumulating
	// but its output is being silently zeroed downstream" as distinct from "the follower never
	// engaged at all."
	float GetPipboyFader();

	// Diagnostic: expose ADS spring translation and rotation offsets.
	void GetADSSpringOffset(RE::NiPoint3& outTrans, RE::NiPoint3& outRot);

	// WeaponDrift's cached contribution from its own Tick() call earlier this frame (DoUpdate calls
	// WeaponDrift::Tick unconditionally; its own Tick has real side effects — advancing its internal
	// oscillator phase — so it must never be called a second time just to read its output). Exposed
	// so InstabilityLayer can add WeaponDrift's own motion into its external-motion signal directly,
	// without going through either camera — see InstabilityLayer.cpp's Tick() comment for why it
	// needs this rather than reading it off a camera the way most other systems are measured.
	void GetWeaponDriftContribution(RE::NiPoint3& outTrans, RE::NiMatrix3& outRot);

	// Flinch's current spring contribution (kFlinch_Trans/kFlinch_Rot only — does NOT touch the
	// separate Explosion channels, kExplosion_Trans/kExplosion_Rot, which share the same composited
	// matrix in ComputeOrbitedRotationNoJitter but remain a distinct spring pair). outTrans is raw
	// game units (same convention already combined directly in GetProceduralTransform's `combined`
	// sum). outRot is converted from the abstract spring "units" via Flinch::kFlinchRotRadiansPerUnit
	// using the same x=Pitch/y=Yaw/z=Roll axis convention ComputeOrbitedRotationNoJitter uses, then
	// re-expressed as a (roll, pitch, yaw) RE::NiPoint3 to match CameraHooks::GetBarrelPoseDeviation's
	// convention — exists specifically so InstabilityLayer can track Flinch's own motion directly,
	// the same way it already does for WeaponDrift (see GetWeaponDriftContribution above).
	void GetFlinchContribution(RE::NiPoint3& outTrans, RE::NiPoint3& outRot);

	// Same shape as GetFlinchContribution, for the separate Explosion channels (kExplosion_Trans/
	// kExplosion_Rot) — the grenade/explosive DETONATION flinch, not the bullet/grenade-whoosh
	// near-miss Flinch channel (see InstabilityLayer.h's Params::weightFlinchExplosion doc comment
	// for the naming rationale). Converts via Flinch::kExplosionRotRadiansPerUnit (not
	// kFlinchRotRadiansPerUnit), same x=Pitch/y=Yaw/z=Roll axis convention.
	void GetFlinchExplosionContribution(RE::NiPoint3& outTrans, RE::NiPoint3& outRot);

	// Seeds the kADS/kADS_Rot follower spring with an existing held offset (same sign convention as
	// GetADSSpringOffset's translation, and the negated convention GetProceduralTransform reads for
	// rotation — see AccumulateAnimationDelta's -= convention) and zeroes its velocity. Used by
	// ReloadADSHold to hand off its own exit-residual hold to the ADS-follower spring once the
	// post-reload settle-motion linger elapses, instead of both independently correcting the same
	// camera output at once (confirmed source of a janky ADS-exit transition when the player
	// released ADS soon after a reload finished). The follower's own K/damping then owns settling
	// the seeded offset back to zero, from a baseline it captures fresh off the raw pose.
	void SeedADSFollower(const RE::NiPoint3& a_transOffset, const RE::NiPoint3& a_rotOffset);

	// The per-frame effective K-scale (weapon weight, fatigue, STR, arm condition) applied to the
	// kADS spring channel. Exposed so other ADS-synchronized effects (e.g. FovSmoothing) can settle
	// on the same timeline as the ADS position/rotation spring without duplicating the formula.
	float GetADSKScale();

#ifdef GUNSAREHEAVY_OVERLAY
	struct SpringDebugState
	{
		RE::NiPoint3 offset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 velocity{ 0.f, 0.f, 0.f };
		float stiffness = 0.f;
		float dampingMult = 0.f;
		float maxOffset = 0.f;
	};

	struct SpringScaleData
	{
		float kScale = 1.0f;
		float weightMult = 1.0f;
		float statMult = 1.0f;
		float fatigueMult = 1.0f;
		float condMult = 1.0f;
		float moveMult = 1.0f;
		float crouchMult = 1.0f;
		float paMult = 1.0f;
		float combatPressureMult = 1.0f;
	};

	struct DebugData
	{
		SpringDebugState adsTrans;
		SpringDebugState adsRot;
		SpringDebugState stanceTrans;
		SpringDebugState stanceRot;
		SpringDebugState recoilRot;
		SpringDebugState recoilTrans;

		SpringScaleData adsScale;
		SpringScaleData stanceScale;
		SpringScaleData recoilScale;
		SpringScaleData flinchScale;
		SpringScaleData explosionScale;
	};

	DebugData GetDebugData();
	void GetSpringState(SpringType type, RE::NiPoint3& outOffset, RE::NiPoint3& outVelocity, SpringParams& outParams);
#endif
}
