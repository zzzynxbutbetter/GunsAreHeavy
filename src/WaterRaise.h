#pragma once

namespace WaterRaise
{
    // Master enable switch for this feature. When false, Tick() short-circuits (skips the water-
    // height query and clearance spring) and IsActive()/GetRaiseFactor()/GetRaiseZ() all read back
    // the spring at rest (0/false), and GetNodeContribution() returns zero/identity. Maps 1:1 to a
    // future MCM toggle.
    inline bool kEnabled = true;

    // ---- Z translate: clearance tracking (not factor-scaled) ----
    // Game units of clearance the muzzle/node are kept at above the water surface (same target for
    // both). Z translates toward whatever offset holds the Weapon NODE clear of this — see the
    // file header for why the Z target is gated on the node (a direct, non-cumulative read) rather
    // than the muzzle: the node never responds to our own correction, so it can't be chased with a
    // "current + deficit" formula (an earlier version tried that and s_raiseZ climbed without
    // bound), but that same property makes it a clean, bounded gate. Uncapped — moves "as much as
    // it needs to." The 5-DOF pose factor below is derived directly from this spring's own
    // (already-smooth) output rather than running a second, independent spring against a
    // different signal, which previously let the pose visibly move before Z had anything to
    // compensate for. Deriving one from the other makes them impossible to desync.
    inline constexpr float kMuzzleClearanceTarget = 15.0f;

    // ---- Remaining 5 DOF: Z-driven pose (roll/pitch/yaw + translate X/Y) ----
    // Scale with a [0,1] factor = clamp(raiseZ / kRaiseZFullPoseRange, 0, 1) — i.e. how far the
    // Z clearance-chase has already climbed, not a separately-measured signal. Tune this range to
    // taste; it no longer needs to track the vanilla swim-transition depth directly (that empirical
    // ~90-game-unit constant, found via the WetShiver debug tab, informed the old submersion-based
    // version of this factor but is no longer used here).
    inline constexpr float kRaiseZFullPoseRange = 10.0f; // game units of raiseZ at which factor reaches 1.0

    inline constexpr float kRaiseRollAngleDeg  = -20.0f;
    inline constexpr float kRaisePitchAngleDeg = 0.0f;
    inline constexpr float kRaiseYawAngleDeg   = 0.0f;
    inline constexpr float kRaiseTranslateX   = 0.0f;
    inline constexpr float kRaiseTranslateY   = 2.0f;

    // Shared by BOTH channels of the one spring below (Z offset and muzzle-leveling rotation) —
    // see the file header comment for why they're combined into a single spring/timing pass.
    inline constexpr float kSpringK        = 80.0f;
    inline constexpr float kDampingRatio   = 1.2f; // over-damped zeta (C = 2*zeta*sqrt(K))

    // ---- Muzzle-leveling rotation: second channel of the spring above, driven by the MUZZLE's own
    // clearance deficit (the Z channel above is gated on the "Weapon" node instead — see the file
    // header for why each channel targets a different measurement) ----
    // s_levelFactor in [0,1] scales how much of the available downward-look counter-rotation
    // (s_downPitch) is applied — 0 = natural pose, 1 = exactly level (never more; this is the hard
    // "never rotate the muzzle past level" cap). Converted from a world-Z deficit into a [0,1]
    // factor increment via this gain rather than being a 1:1 position, since pitch's effect on
    // muzzle Z is a lever-arm relationship, not linear translate like Z is — kept deliberately
    // small so leveling doesn't snap to full level for a small deficit.
    inline constexpr float kLevelFactorGain = 0.05f; // [0,1] factor gained per game-unit of muzzle deficit

    // ---- Dominance threshold (compared against the raise factor) ----
    // Raise factor above which: ADS/Sprint input is blocked AND an already-active ADS/Sprint is
    // force-ended (InputBlockHooks.cpp — see its neutralize-without-disabling comment for why this
    // alone is enough to end an active hold, not just block new input), an active Sprint is also
    // directly cleared here in Tick() (Sprint is a persistent toggle flag, not a per-frame held
    // state, so it needs its own direct clear), RelaxedLower is forced to GunUp, and manual GunDown
    // input (the relaxed-lower toggle key) is refused (RelaxedLower.cpp / InertiaUpdate.cpp). One
    // threshold for all of these — they were already the same value.
    inline constexpr float kInputBlockThreshold = 0.02f;

    void Install();
    void Tick(float dt);
    void Reset();

    // Writes the calculated 6-DOF transform contribution: Z is the exact clearance-tracking
    // offset, the remaining 5 DOF are the submersion-driven raise factor times their constants.
    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

    bool IsActive();

    // True the instant the muzzle's measured clearance drops below kMuzzleClearanceTarget — the
    // raw trigger condition, independent of whether the springs have caught up yet (IsActive()
    // only turns true once s_raiseZ/s_levelFactor have already moved measurably, which lags this
    // by a few frames). Always compiled (not gated behind GUNSAREHEAVY_OVERLAY) — ProximityLower
    // reads this every Tick() to suppress ground/water hits from its own proximity raycast while
    // WaterRaise needs the clearance.
    bool IsMuzzleUnderClearance();

    // [0,1] factor derived from raiseZ (clamp(raiseZ / kRaiseZFullPoseRange, 0, 1)) — drives the
    // 5 non-Z DOF here and gates the dominance thresholds below/other systems' overrides.
    float GetRaiseFactor();

    // Current Z clearance-tracking offset (game units, unbounded, >= 0 in practice). Used by
    // InputBlockHooks to gate ADS specifically on whether a raise is actually being applied,
    // rather than on the submersion-driven raise factor Sprint blocking uses.
    float GetRaiseZ();

    float GetInputBlockThreshold();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float raiseFactor = 0.f;  // derived from raiseZ — see kRaiseZFullPoseRange

		float raiseZ = 0.f;
		float raiseZVelocity = 0.f;
		float zTarget = 0.f;

		bool  haveMuzzle = false;
		bool  haveWater = false;
		float muzzleWorldZ = 0.f;
		float waterHeightGame = 0.f;
		float clearance = 0.f;         // muzzle clearance — drives s_levelFactor only

		// Weapon node — real "Weapon" skeleton bone. Gates s_raiseZ's target (direct, non-cumulative
		// — see file header); never drives s_levelFactor.
		bool  haveNode = false;
		float nodeWorldZ = 0.f;
		float nodeClearance = 0.f;
		float nodeMuzzleHorizDist = 0.f; // horizontal (XY) distance node->muzzle, for the side-view plot

		// Active spring physics — shared by both channels below (raiseFactor is a plain derived
		// value, not a channel of its own).
		float stiffnessK = 0.f;
		float dampingC = 0.f;

		// Muzzle-leveling — second channel of the same spring as raiseZ above (see stiffnessK/dampingC).
		float levelFactor         = 0.f;
		float levelFactorVelocity = 0.f;
		float levelFactorTarget   = 0.f;

		// Live max constants — exposed so the overlay's deflection bars scale against the real
		// tuning constants instead of a hardcoded duplicate.
		float maxRollAngle  = 0.f;
		float maxPitchAngle = 0.f;
		float maxYawAngle   = 0.f;
		float maxTranslateX = 0.f;
		float maxTranslateY = 0.f;

		// Look-down leveling correction — see GetNodeContribution's levelCorrection comment.
		float downPitch  = 0.f;  // player's current downward look pitch (radians, 0 if looking up)
	};

	DebugData GetDebugData();
#endif
}
