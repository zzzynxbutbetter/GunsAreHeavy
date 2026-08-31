#pragma once

namespace ReloadADSHold
{
	// Master enable switch for this feature. When false, Update() clears all state and returns —
	// IsActive()/IsExiting() read back false. Maps 1:1 to a future MCM toggle.
	inline bool kEnabled = true;

	// ---- Active-hold negation curve tuning (ROTATION ONLY — see note below) ----
	// Translation is always negated in FULL (100%) for the entire active hold — any positional
	// drift directly throws off sight/scope alignment, so there's no acceptable tactile fraction
	// on that axis (confirmed by in-game feedback). Only rotation uses the curve below.
	//
	// negRot(t) is a PLATEAU at ~1.0 (full negation) for kReloadHold_BeginTransitionSec, starting
	// the instant Begin() engages the hold — this is the engine's actual ADS->hipfire pose blend
	// (initiateEnd/initiateEndCharge before reloadStateEnter), which must stay fully masked so the
	// sight picture doesn't move at all during that specific transition — then decays linearly
	// over kReloadHold_BlendWindowSec down to the nonzero floor kReloadHold_SustainFrac (letting
	// the reload's own arm motion read as tactile rotation for the remainder). NOT a sigmoid that
	// starts decaying immediately from t=0 — a sigmoid lets several units of the (large, fast)
	// blend motion through during the exact window that most needs full cancellation, hence the
	// flat plateau instead.
	//
	// Named kReloadHold_BeginTransitionSec (not "...Exit...") specifically to avoid colliding with
	// kReloadHoldExit_LingerSec below — that name's "Exit" means exiting the HOLD STATE at the end
	// of the reload (mirrors IsExiting()/s_exiting), a completely different moment from this
	// plateau, which runs at the START of the hold (Begin()) even though it happens to mask the
	// engine's own ADS-exit-to-hipfire blend. Two different "exit"s; only one of them is named that.
	inline constexpr float kReloadHold_SustainFrac        = 0.65f;
	inline constexpr float kReloadHold_BeginTransitionSec = 0.25f; // full-negation plateau masking the engine's ADS->hipfire blend
	inline constexpr float kReloadHold_BlendWindowSec     = 0.40f; // ramp from full negation down to the sustain floor

	// ---- Exit residual tuning ----
	// Normal reload-completion handoff (End()): hold at full negation for kReloadHoldExit_LingerSec
	// (masks the game's own post-reload hip->ready settle motion — jiggleAfterMoveEffectSmall,
	// initiateStart, etc. — which otherwise shows through unnegated right as the reload ends and
	// reads as the viewmodel "snapping" back toward ADS). Once the linger elapses, control hands off
	// directly to the ADS-follower spring (InertiaUpdate::SeedADSFollower) rather than decaying via a
	// second curve owned here — running our own decay in parallel with the ADS-follower spring (which
	// re-engages the instant IsLingering() clears) meant two independently-timed corrections fighting
	// over the same camera output, confirmed in-game as a janky ADS-exit transition whenever the
	// player released ADS soon after the reload finished. CancelForPlayerRelease() uses no linger
	// (see below), so its handoff happens on the very next Update() tick instead.
	inline constexpr float kReloadHoldExit_LingerSec = 0.25f;

	inline constexpr float kTeleportDistSqThreshold = 100.0f; // same guard/units as SprintTransition

	// Reset all state — call on skeleton rebuild, weapon swap, or any weapon-spring reset.
	void Reset();

	// Called every frame from HookedRunActorUpdates, right alongside SprintTransition::Update,
	// using the same relPosScreen/relRotMatrix.
	// a_lastFrameRelPos/a_lastFrameRelRotMatrix: the PREVIOUS frame's pose (CameraHooks'
	// s_lastFrameRelPos/RelRotMatrix, still holding last frame's value at this call site — updated
	// to the current frame only later in the same function). a_lastFrameRelPos.x == FLT_MAX means
	// no valid last-frame pose yet. Used only to seed CaptureExitPose's reference — see its comment
	// for why the CURRENT frame's pose is not good enough.
	// Returns true the one frame it detects the player releasing ADS input (via
	// InputBlockHooks::IsADSButtonHeld()) while the hold is active — the caller (CameraHooks.cpp)
	// should forward that to AnimEventHook::OnReloadHoldPlayerReleased().
	//
	// a_camPosWorld / a_lastFrameCamPosWorld / a_camRenderRot: the "Camera" bone's world position this
	// frame and last frame — with its raw stance displacement (crouch/lean) already subtracted by
	// CameraHooks — plus the render-camera rotation used to build relPosScreen. relPosScreen is
	// measured RELATIVE to the Camera bone, and the engine swaps the bone between the sight/scope
	// anchor and the hipfire anchor when ADS toggles. Because the reference pose is captured before
	// the swap but the hold runs after it, that camera-only motion otherwise bakes into transDev as a
	// phantom weapon displacement that full negation "corrects" by moving the render camera — the
	// reported viewmodel slide (worst on scopes/reflex). Update subtracts (camNow - camRef), projected
	// into the screen frame, from transDev so only genuine weapon motion remains. Passing a
	// stance-free position means crouch/lean the weapon SHARES cancels here too, so the weapon follows
	// the stance instead of drifting. See ReloadADSHold.cpp's ProjectCamDispToScreen.
	bool Update(const RE::NiPoint3& relPosScreen, const RE::NiMatrix3& relRotMatrix,
		const RE::NiPoint3& a_lastFrameRelPos, const RE::NiMatrix3& a_lastFrameRelRotMatrix,
		const RE::NiPoint3& a_camPosWorld, const RE::NiPoint3& a_lastFrameCamPosWorld,
		const RE::NiMatrix3& a_camRenderRot, float dt);

	// Call synchronously (NOT deferred) the instant sightedStateExit fires — flags that the pose
	// to potentially hold toward should be captured on Update()'s very next call, before we know
	// whether a reload will actually follow (that decision is separate and deferred — see Begin()).
	// Uses the PREVIOUS frame's pose (a_lastFrameRelPos/RelRotMatrix), not the current live one —
	// confirmed via in-game testing that the engine's ADS/hip camera-anchor swap happens as an
	// atomic side effect of the sightedState flag itself flipping, so even a synchronous capture
	// at the instant sightedStateExit fires already sees the POST-swap pose; only the prior
	// frame's pose is guaranteed to still be the true, un-swapped ADS position. Cheap/harmless to
	// call even when it turns out not to be reload-related; the captured pose is simply unused.
	void CaptureExitPose();

	// A reload was detected to have forced ADS off — consumes the pose captured by the most
	// recent CaptureExitPose() call as the reference to hold toward. No-op if a player release
	// already suppressed this reload cycle.
	void Begin();

	// The reload finished normally (ReloadEnd/reloadStateExit) while the hold was active — lazily
	// captures the live held offset and starts the graceful exit-residual fade.
	void End();

	// The player deliberately released ADS input mid-reload — no linger (unlike End()), so the
	// held offset hands off to the ADS-follower spring on the very next Update() tick, and
	// suppresses re-engagement for the rest of this reload cycle (hipfire->ADS mid-reload is out
	// of scope).
	void CancelForPlayerRelease();

	// World-space equivalent of the camComp screen-space correction (see ReloadADSHold.cpp's
	// s_frozenCamCompWorldVec/exit-phase equivalent) — the raw Camera-bone displacement the anchor
	// swap caused, kept in world units instead of only being screen-projected, with its depth
	// (camera-forward) component excluded (see ReloadADSHold.cpp's RemoveDepthComponent — full
	// depth cancellation, lets the camera dolly forward at the true anchor-swap depth instead of
	// being held back). Zero when neither active nor exiting. CameraHooks uses this to pivot
	// ReloadADSHold's camera-local rotation around a point offset from the camera by just this
	// (now depth-excluded, lateral/vertical-only) vector (via MathUtils::OrbitAroundPivot),
	// canceling the arc that camComp's residual lever arm would otherwise sweep the weapon through
	// — without touching the genuine pose-delta translation+rotation coupling (see
	// GetReloadHoldRotation / GetOrbitedRotation's exclusion comment for why ReloadADSHold can't
	// just orbit the real weapon node like SpeedLower/LookInertia do).
	void GetCamCompWorldOffset(RE::NiPoint3& a_out);

	bool IsActive();
	bool IsExiting();

	// True while IsActive() AND still within the initial kReloadHold_BeginTransitionSec plateau
	// (the full-negation window masking the engine's own ADS->hipfire pose blend right as the
	// hold engages). Distinguishes that plateau from the rest of the active hold (the
	// kReloadHold_BlendWindowSec ramp down to the sustain floor, where the reload's own tactile
	// arm motion is deliberately let through) — InstabilityLayer uses this, alongside
	// IsLingering(), to keep BOTH of ReloadADSHold's masking-only windows from feeding its
	// oscillation, while still letting the genuine post-plateau reload motion do so.
	bool IsInBeginTransition();

	// True while IsExiting() AND still within the initial full-negation linger portion of the
	// exit (kReloadHoldExit_LingerSec for End(); always false for CancelForPlayerRelease(), which
	// has no linger). Distinguishes "still deliberately masking all motion" from "decaying toward
	// letting real motion/tracking through" — CameraHooks uses this (not the broader IsExiting())
	// to gate the ADS follower, since excluding it for the WHOLE exit let the follower back in
	// mid-linger, where its own corrective motion showed through despite the linger's intent to
	// mask everything; excluding it for nothing let it fight the still-decaying residual.
	bool IsLingering();

	bool IsSuppressedThisReload();

	// Unconditionally clears IsSuppressedThisReload() — call on every ReloadEnd/reloadStateExit,
	// regardless of whether the hold was active, so a mid-reload player release only suppresses
	// re-engagement for the REST of that one reload cycle, not every reload from then on (this was
	// a real bug: the flag was previously only cleared by Reset(), so it stuck permanently once set
	// until the next weapon-sheathe/pipboy/camera-override reset).
	void ClearSuppressionForNewReload();

	// Movement-speed clamp: real ADS movement slowdown is entirely engine-driven. It turned out
	// NOT to be implemented via ActorValue::speedMult at all — confirmed empirically in-game that
	// `player->GetActorValue(*avs->speedMult)` reads identically (100.0) whether genuinely ADS'd
	// or not, so clamping that AV was a no-op (an earlier version of this feature tried exactly
	// that and had no effect). The real lever is `RE::MovementData::movementSpeed`, mutated every
	// frame via the `IMovementPlayerControlsFilter::FilterControllerOutput` vtable slot that
	// `PlayerCharacter` itself implements (multiply-inherited at offset 0x4C0) — see Install()
	// and the hook in ReloadADSHold.cpp. This is a CAPTURE-AND-CLAMP, not a scaled formula —
	// movement speed isn't re-derived from weight/agility/etc., it's a ceiling (never boosts,
	// only prevents exceeding the captured ADS speed) so the player can still slow down or stop
	// freely. No per-frame call needed from elsewhere — the vtable hook fires automatically every
	// controller-output frame once Install() has run.
	void Install();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool  active = false;
		bool  exiting = false;
		bool  suppressedThisReload = false;
		float easeTimer = 0.f;
		float neg = 0.f;
		float exitTimer = 0.f;
		float exitDurationSec = 0.f; // == the linger length (kReloadHoldExit_LingerSec or 0); exiting hands
		                             // off to the ADS-follower spring once exitTimer reaches this, so there
		                             // is no separate post-linger decay to report here anymore
		float exitNeg = 0.f;
		RE::NiPoint3 exitCapturedOffset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 exitCapturedRotOffset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 heldOffset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 heldRotOffset{ 0.f, 0.f, 0.f };

		// Movement-speed clamp (ratio-based — see ReloadADSHold.cpp's FilterControllerOutput hook)
		float lastKnownAimSpeedRatio = 160.f; // default ceiling until the first genuine capture
		float liveBaseSpeedFrac = 0.f;      // current live speedMult, normalized (1.0 = 100%)
		float appliedCeiling = 0.f;         // liveBaseSpeedFrac * lastKnownAimSpeedRatio (0 if inactive)

		// Camera-anchor-swap compensation (see ReloadADSHold.cpp's ProjectCamDispToScreen /
		// s_frozenCamComp / s_camCompFrozen) — the mechanism that fixes viewmodel slide on
		// scopes/reflex sights. Zeroed when neither active nor exiting.
		bool camCompFrozen = false;             // true once the anchor-swap blend has settled and
		                                         // camComp is held constant instead of tracked live
		RE::NiPoint3 camComp{ 0.f, 0.f, 0.f };   // screen-space compensation currently being applied
		RE::NiPoint3 camCompWorldVec{ 0.f, 0.f, 0.f }; // world-space twin (see GetCamCompWorldOffset)
		RE::NiPoint3 lastTransDev{ 0.f, 0.f, 0.f };    // post-camComp weapon deviation being negated
	};

	DebugData GetDebugData();
#endif
}
