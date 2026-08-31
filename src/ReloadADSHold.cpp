#include "pch.h"
#include "ReloadADSHold.h"
#include "InertiaUpdate.h"
#include "MathUtils.h"
#include "InputBlockHooks.h"
#include "CameraHooks.h"

namespace
{
	using namespace ReloadADSHold;

	// ---- Active-hold tracking ----
	static bool          s_active     = false;
	static bool          s_pendingBegin  = false;
	static bool          s_pendingEnd    = false;
	static bool          s_pendingCancel = false;
	static bool          s_suppressedThisReload = false;
	static RE::NiPoint3  s_refRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3 s_refRelRotMatrix;
	static RE::NiPoint3  s_oldRelRot{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiPoint3  s_oldTransDev{ 0.f, 0.f, 0.f };
	static float         s_easeTimer = 0.f;
	static bool          s_wasADSButtonHeld = false;

	// ---- Exit residual tracking (shared by End() and CancelForPlayerRelease()) ----
	static bool          s_exiting   = false;
	static float         s_exitTimer = 0.f;
	static float         s_exitLingerSec   = 0.f; // hold at full negation this long, then hand off to the ADS-follower spring
	static RE::NiPoint3  s_exitCapturedOffset{ 0.f, 0.f, 0.f };
	static RE::NiPoint3  s_exitCapturedRotOffset{ 0.f, 0.f, 0.f };
	static RE::NiPoint3  s_exitStartRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3 s_exitStartRelRotMatrix;
	static RE::NiPoint3  s_oldExitRelRot{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiPoint3  s_oldExitTransDev{ 0.f, 0.f, 0.f };

	// ---- Debug-overlay-only readback (not used for any logic) ----
	static float s_lastNeg     = 0.f; // most recent active-hold negation fraction
	static float s_lastExitNeg = 0.f; // most recent exit-residual negation fraction
	static RE::NiPoint3 s_lastCamComp{ 0.f, 0.f, 0.f };   // most recent camComp (active or exit)
	static RE::NiPoint3 s_lastTransDev{ 0.f, 0.f, 0.f };  // most recent post-camComp transDev

	// One-shot pose capture taken the instant sightedStateExit fires (see CaptureExitPose, called
	// synchronously from AnimEventHook — NOT deferred). Begin()'s reference uses this instead of
	// the live pose at whichever frame the deferred engage-decision finally lands on (one task-
	// frame later, per AnimEventHook, by which point the hip-fire blend has already started moving
	// — using the live pose there would bake that drift in as a permanent offset for the whole hold).
	static bool          s_pendingCaptureExitPose = false;
	static bool          s_hasExitPose = false;
	static RE::NiPoint3  s_exitFiredRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3 s_exitFiredRelRotMatrix;

	// ---- Camera-anchor-swap compensation (viewmodel-slide fix) ----
	// The "Camera" bone's WORLD translate captured at the same instants as the pose references
	// above (s_exitFiredCamPos mirrors s_exitFiredRelPos, s_refCamPos mirrors s_refRelPos,
	// s_exitStartCamPos mirrors s_exitStartRelPos). relPosScreen is weapon-MINUS-this-bone, so when
	// the engine teleports the bone between the sight/scope anchor and the hipfire anchor on ADS
	// toggle, that bone motion contaminates transDev as phantom weapon motion. Subtracting the
	// bone's movement since capture (projected into the screen frame) removes it — see Update() and
	// ProjectCamDispToScreen(). Root cause empirically confirmed from F4SE logs: severity tracks
	// per-sight anchor displacement (scope ~depth, reflex ~lateral/up, iron ~negligible); render-
	// camera basis drift ruled out (max skeleton-vs-render rotation delta ~0.0016 rad).
	//
	// FULL DEPTH CANCELLATION: the depth/forward component of this compensation is deliberately
	// NOT counted (see RemoveDepthComponent) — only the lateral/vertical components are cancelled.
	// This lets the real, physically-correct camera-bone depth swap dolly the camera forward on its
	// own during scoped ADS-reload-holds (arms otherwise intrude on the sight picture), at the true
	// anchor-swap magnitude, with no separate synthetic push needed.
	//
	// This entire mechanism (frozen basis + freeze-after-blend) was experimentally replaced this
	// session with several live-rotation-basis variants (removed entirely; live + fixed-timer fade;
	// live + settle-driven fade) — all confirmed worse in-game (either reopening the original
	// slide, reversing direction mid-hold, or introducing a NEW pitched-crouch jitter regression by
	// no longer freezing). Reverted back to this original, known-good implementation; do not retry
	// a live-basis variant without new information.
	static RE::NiPoint3  s_refCamPos{ 0.f, 0.f, 0.f };       // world; anchor for the active hold
	static RE::NiPoint3  s_exitFiredCamPos{ 0.f, 0.f, 0.f }; // world; staged at CaptureExitPose
	static RE::NiPoint3  s_exitStartCamPos{ 0.f, 0.f, 0.f }; // world; anchor for the exit residual

	// The render-camera rotation captured at the SAME instant as s_refCamPos / s_exitStartCamPos.
	// camComp projects the world anchor displacement into the screen frame; projecting it through the
	// LIVE view rotation makes a large scope offset (~19 units forward, confirmed from logs) sweep
	// across the screen as the player looks around during the hold — the reported "pivoting" with
	// scoped weapons. The anchor offset is fixed relative to the RIG (it rotates WITH the view), so in
	// screen coordinates it is constant; projecting through the ENGAGE-time rotation reproduces that
	// constant screen offset and holds it steady under look rotation, while pure translation (crouch,
	// walk) still updates it. Identical to the old behavior whenever the view hasn't rotated since the
	// anchor was captured, so it only changes the rotate-while-holding case. Irons are ~unaffected
	// (their offset is ~0). See ProjectCamDispToScreen and the OrbitAroundPivot "fixed reference
	// frame" reasoning it mirrors.
	static RE::NiMatrix3 s_refCamRenderRot;
	static RE::NiMatrix3 s_exitCamRenderRot;

	// ---- camComp freeze (pitched-crouch jitter fix) ----
	// The anchor swap is a discrete, one-time event that fully ramps in during the ADS->hip blend
	// (~0.26s, confirmed from logs — inside kReloadHold_BeginTransitionSec). Once it has settled the
	// anchor is fixed, and EVERY other camera-bone motion during the hold (crouch, walk, look) is
	// SHARED by the weapon and already cancels in the smooth rawRelPosScreen. So after the blend we
	// freeze camComp to its settled screen-space value instead of recomputing it: recomputing only let
	// imperfections in the stance-displacement reconstruction leak in — most visibly the pitched
	// crouch's transient FORWARD excursion (world-Y), which the pure-world-Z s_camStanceDispWorld can't
	// cancel, showing as the look-up/down crouch jitter. Frozen, the weapon follows the crouch via
	// rawRelPosScreen alone while the settled scope correction stays put.
	static RE::NiPoint3  s_frozenCamComp{ 0.f, 0.f, 0.f };
	static bool          s_camCompFrozen = false;

	// World-space twin of s_frozenCamComp/exitCamComp — the same Camera-bone displacement, kept in
	// world units instead of only being screen-projected. Exposed via GetCamCompWorldOffset() so
	// CameraHooks can pivot ReloadADSHold's camera-local rotation around a point offset from the
	// camera by just this vector (MathUtils::OrbitAroundPivot), canceling the arc that camComp's
	// lever arm sweeps the weapon through under the small leaked rotation (negRot < 1 by design —
	// see kReloadHold_SustainFrac) without touching the pose-delta translation+rotation coupling.
	// Captured at the SAME instant as s_frozenCamComp (active hold) / computed live each frame from
	// the same inputs as the exit's ProjectCamDispToScreen call (exit residual).
	static RE::NiPoint3  s_frozenCamCompWorldVec{ 0.f, 0.f, 0.f };

	// ---- Movement-speed clamp (ratio-based, not an absolute snapshot — see Install()) ----
	// A frozen absolute movementSpeed snapshot has two problems, both confirmed in-game:
	//  1. "Standing-still cheat": if the player wasn't moving at the instant of capture, the
	//     snapshot is ~0, which reads as "no genuine capture" and the clamp gets skipped
	//     entirely — letting the player move at full hip-fire speed for the rest of the reload
	//     as long as they wait to start moving until after sightedStateExit has fired.
	//  2. Third-party movement-speed mods (e.g. MAIM Speed's scroll-wheel speed adjustment,
	//     which — like SprintSpeedModulation in this project — works via a temporary
	//     ActorValue::speedMult modifier) get frozen out: a hard absolute ceiling doesn't move
	//     when the player's live speedMult changes mid-reload.
	// Fix: capture a RATIO (aimed-speed / live-speedMult-derived-base-speed), persisting across
	// ADS sessions rather than resetting to 0 on a stationary sample. While the hold is active,
	// recompute the ceiling every frame as (live speedMult now) * (last known ratio) — this
	// tracks any external speedMult changes (MAIM's scroll wheel, sprint modulation, etc.)
	// instead of freezing to a stale number.
	//
	// The ratio is NOT sampled continuously/live gated on RaiseSuppression::IsADSActive() — that
	// was tried and confirmed broken in-game (ratio jumped from ~156 to ~284 right as the hold
	// engaged): IsADSActive() is OUR OWN flag, re-armed one deferred task-frame AFTER the real
	// engine has already reverted to hip-fire speed, so a live/rolling sample gated on it grabs
	// the already-reverted (wrong, inflated) value right before the hold engages — the exact same
	// "gap-frame" bug pattern that previously corrupted the pose capture and the original
	// speedMult-based capture. Fixed the same way: an unconditional one-frame-back cache
	// (s_lastFrameStableNaturalMovementSpeed/s_lastFrameBaseFrac below), sampled SYNCHRONOUSLY by
	// CaptureExitPose() at the TRUE sightedStateExit instant — before any of AnimEventHook's own
	// ADS-state re-arming runs — so it only ever sees a strictly pre-exit, genuinely-ADS frame.
	//
	// STABILITY-GATED CAPTURE (fixes: releasing the forward-move key right as sightedStateExit fires
	// means the engine's own movementSpeed is already mid-deceleration at that exact instant — it
	// doesn't cut instantly — so a plain one-frame-back snapshot can capture a real, legitimate
	// transient low reading and bake it in as the ratio for the whole reload). A decay-envelope fix
	// was tried and rejected (it still blends partway toward the falling value before a capture can
	// land, so it reduces but doesn't eliminate the contamination window).
	//
	// s_lastFrameStableNaturalMovementSpeed only updates while the frame-to-frame rate of change of
	// `natural` is below kAimSpeedStableRateThreshold — it freezes (not blends) through any
	// acceleration/deceleration transient, however long it lasts, so a reload triggered mid-transient
	// still reads whatever was last confirmed steady. s_prevRawNaturalMovementSpeed is the plain
	// every-frame raw value used only to compute that rate; it isn't read anywhere else.
	//
	// kAimSpeedStableRateThreshold=40.0f (movementSpeed units/sec) is hardcoded from an in-game DIAG
	// capture (adsdiag16.txt): steady/held-speed frames never exceeded ~15.5, while a genuine
	// forward-key-release deceleration stayed above ~68 all the way down to the frame immediately
	// before a reload capture landed (natural dropped 155 -> 1.859 over ~160ms, rate never dropped
	// below 67.9 during that entire ramp). 40 sits with real margin on both sides of that gap,
	// biased toward rejecting borderline frames rather than risking acceptance of a real transient —
	// a rejected update just falls back to the last known-good ratio (safe, already an existing
	// property of this system), whereas an accepted transient reproduces the exact bug.
	static constexpr float kAimSpeedStableRateThreshold = 40.0f;
	// Starts at a reasonable default (160, mid-range of the in-game observed ~156-284 ratio noted
	// above) rather than 0 — so the clamp below (gated on > 0.001f) is never fully skipped before
	// the first genuine capture, e.g. right after loading a save before any normal ADS cycle has
	// seeded a real ratio. Overwritten by the first genuine CaptureExitPose() sample as before.
	static float s_lastKnownAimSpeedRatio       = 160.f;
	static float s_lastFrameStableNaturalMovementSpeed = 0.f; // unconditional one-frame-back cache (stability-gated)
	static float s_prevRawNaturalMovementSpeed  = 0.f; // raw, every frame — used only to compute the rate
	static float s_lastFrameBaseFrac            = 0.f; // unconditional one-frame-back cache

	// Floor safeguard (belt-and-suspenders on top of the stability gate above): confirmed in-game
	// that timing the forward-key release against the reload-input press precisely enough can still
	// occasionally slip a near-zero ceiling past the stability gate. Rather than chase that exact
	// timing window further, reject applying any ceiling below this floor outright — in-game testing
	// found ~32 to be the lowest ceiling a technically-valid (non-bugged) capture could realistically
	// produce, so 28 gives real margin under that while still being well above the near-zero values
	// the bug produces (observed as low as ~1).
	//
	// A rejected ceiling falls back to s_lastValidAimSpeedCeiling (the most recent ceiling that DID
	// clear the floor) instead of skipping the clamp outright — skipping would let movement run fully
	// unclamped for the rest of the hold, silently disabling the whole feature for that reload rather
	// than just correcting one bad sample. Persists across holds like s_lastKnownAimSpeedRatio (not
	// reset in Reset()), for the same reason.
	static constexpr float kMinValidAimSpeedCeiling = 28.0f;
	static float s_lastValidAimSpeedCeiling = 0.f; // 0 = never had a valid ceiling yet

	// ---- IMovementPlayerControlsFilter::FilterControllerOutput vtable hook ----
	// PlayerCharacter multiply-inherits IMovementPlayerControlsFilter at offset 0x4C0 (confirmed
	// via CommonLibF4 header comment in PlayerCharacter.h). Slot 0 is the inherited
	// IMovementInterface destructor; slot 1 is FilterControllerOutput. This is the actual lever
	// vanilla uses to apply the ADS movement-speed reduction — NOT ActorValue::speedMult (that
	// AV reads identically whether ADS'd or not, confirmed empirically in-game) — speedMult is
	// only the BASE-speed lever (sprint modulation, MAIM's scroll wheel, etc.), independent of
	// the aiming reduction applied here.
	using FilterControllerOutputFn = void(*)(
		const RE::IMovementPlayerControlsFilter*,
		const RE::MovementData&,
		RE::MovementData&,
		float);

	static FilterControllerOutputFn s_origFilterControllerOutput{ nullptr };
	static bool                     s_movementHooked{ false };

	// Live speedMult, normalized to 1.0 = 100% — the "base" speed lever third-party mods
	// (MAIM Speed, SprintSpeedModulation) actually modify. Returns 0.f if unavailable.
	float GetLiveBaseSpeedFrac()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* avs    = RE::ActorValue::GetSingleton();
		if (!player || !avs || !avs->speedMult) {
			return 0.f;
		}
		return player->GetActorValue(*avs->speedMult) / 100.f;
	}

	// Project the "Camera" bone's world-space displacement (camNow - camRef) into the mod's screen
	// frame, using the SAME recipe CameraHooks uses to build relPosScreen (VecMatMul against the
	// transposed render rotation, then the game->screen (.z,.x,.y) permutation — see CameraHooks.cpp
	// ~line 911). Adding this to transDev cancels the camera-anchor-swap term: transDev then reads
	// R^T(weaponNow - weaponRef) (pure weapon motion) instead of R^T((weaponNow-camNow) -
	// (weaponRef-camRef)) (weapon motion contaminated by the bone teleport). camRef MUST be the bone
	// position from the SAME frame the pose reference was taken (the pre-swap frame) or a constant
	// residual equal to the swap itself survives.
	//
	// The cam position passed in is STANCE-FREE: CameraHooks subtracts the Camera bone's raw stance
	// displacement (crouch + lean, from the stance-negation system's negTransFull) before handing it
	// here, so body motion the weapon shares cancels out of (camNow - camRef) and the weapon follows
	// crouch/lean instead of drifting. Only camera-exclusive motion (the anchor swap) remains. (An
	// earlier attempt subtracted a raw COM bone instead, but COM also moves during the reload
	// animation and corrupted the hold — negTransFull is used precisely because reloads cancel out of
	// it by construction. Walk is not in negTransFull and still leaks, but is minor under the reload
	// movement clamp.)
	// Full depth cancellation: strips the camera-forward (depth) component from a world-space
	// camComp displacement, using the SAME local frame ProjectCamDispToScreen builds below (local
	// X = camera-forward, confirmed against CameraHooks.cpp's s_renderCamFwd derivation:
	// VecMatMul({1,0,0}, camRenderRot) == world forward, via this same non-transposed rotation).
	// camComp exists to cancel the anchor-swap's phantom weapon motion; deliberately NOT counting
	// its depth component here means that axis of the real, physically-correct camera-bone swap is
	// left UNcancelled, dollying the camera forward at the true anchor-swap magnitude instead of a
	// synthetic push (see the former kReloadHold_MaxDepthPush, removed — this replaces it). Uses
	// the FROZEN reference rotation passed in (not a live one) — same reason s_refCamRenderRot/
	// s_exitCamRenderRot exist at all: keeps the depth split stable under player look-rotation.
	RE::NiPoint3 RemoveDepthComponent(const RE::NiPoint3& a_worldDisp, const RE::NiMatrix3& a_camRenderRot)
	{
		const RE::NiPoint3 local = MathUtils::VecMatMul(a_worldDisp, MathUtils::MatTranspose(a_camRenderRot));
		const RE::NiPoint3 localNoDepth = { 0.f, local.y, local.z };
		return MathUtils::VecMatMul(localNoDepth, a_camRenderRot);
	}

	RE::NiPoint3 ProjectCamDispToScreen(
		const RE::NiPoint3& a_camNowWorld,
		const RE::NiPoint3& a_camRefWorld,
		const RE::NiMatrix3& a_camRenderRot)
	{
		RE::NiPoint3 worldDisp = {
			a_camNowWorld.x - a_camRefWorld.x,
			a_camNowWorld.y - a_camRefWorld.y,
			a_camNowWorld.z - a_camRefWorld.z
		};
		worldDisp = RemoveDepthComponent(worldDisp, a_camRenderRot); // full depth cancellation — see above
		const RE::NiPoint3 game = MathUtils::VecMatMul(worldDisp, MathUtils::MatTranspose(a_camRenderRot));
		return { game.z, game.x, game.y }; // game -> screen, matches relPosScreen's permutation
	}

	void HookedFilterControllerOutput(
		const RE::IMovementPlayerControlsFilter* a_this,
		const RE::MovementData& a_prev,
		RE::MovementData& a_inOut,
		float a_dt)
	{
		s_origFilterControllerOutput(a_this, a_prev, a_inOut, a_dt);

		const float natural = a_inOut.movementSpeed;
		const float baseFrac = GetLiveBaseSpeedFrac();

		// Ceiling only while actively holding, recomputed every frame from the CURRENT live base
		// speed — tracks external speedMult changes (MAIM's scroll wheel, sprint ramp, etc.)
		// instead of freezing to whatever it was at the moment of capture. Never boosts speed,
		// only prevents it exceeding the last known genuine ADS ratio, so the player can still
		// slow down or stop freely. kMinValidAimSpeedCeiling guards against an implausibly low
		// ceiling still slipping past the stability gate — see its declaration comment.
		if (s_active && s_lastKnownAimSpeedRatio > 0.001f && baseFrac > 0.f) {
			const float ceiling = baseFrac * s_lastKnownAimSpeedRatio;
			if (ceiling >= kMinValidAimSpeedCeiling) {
				s_lastValidAimSpeedCeiling = ceiling;
				a_inOut.movementSpeed = (std::min)(a_inOut.movementSpeed, ceiling);
			} else if (s_lastValidAimSpeedCeiling > 0.f) {
				a_inOut.movementSpeed = (std::min)(a_inOut.movementSpeed, s_lastValidAimSpeedCeiling);
			}
		}

		// Unconditional one-frame-back cache, updated every frame regardless of state — see the
		// comment on s_lastKnownAimSpeedRatio above for why CaptureExitPose() reads from this
		// instead of sampling live at the time it's called. Stability-gated: only updates while the
		// rate of change is below kAimSpeedStableRateThreshold, freezing through any transient.
		const float rate = a_dt > 0.f ? std::abs(natural - s_prevRawNaturalMovementSpeed) / a_dt : 0.f;
		if (rate < kAimSpeedStableRateThreshold) {
			s_lastFrameStableNaturalMovementSpeed = natural;
		}
		s_prevRawNaturalMovementSpeed = natural;
		s_lastFrameBaseFrac           = baseFrac;
	}
}

namespace ReloadADSHold
{
	void Reset()
	{
		s_active        = false;
		s_pendingBegin  = false;
		s_pendingEnd    = false;
		s_pendingCancel = false;
		s_suppressedThisReload = false;
		s_refRelPos     = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_refRelRotMatrix.MakeIdentity();
		s_oldRelRot     = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_oldTransDev   = { 0.f, 0.f, 0.f };
		s_easeTimer     = 0.f;
		s_wasADSButtonHeld = false;

		s_exiting       = false;
		s_exitTimer     = 0.f;
		s_exitLingerSec   = 0.f;
		s_exitCapturedOffset    = { 0.f, 0.f, 0.f };
		s_exitCapturedRotOffset = { 0.f, 0.f, 0.f };
		s_exitStartRelPos       = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_exitStartRelRotMatrix.MakeIdentity();
		s_oldExitRelRot   = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_oldExitTransDev = { 0.f, 0.f, 0.f };

		s_pendingCaptureExitPose = false;
		s_hasExitPose            = false;
		s_exitFiredRelPos        = { FLT_MAX, FLT_MAX, FLT_MAX };
		s_exitFiredRelRotMatrix.MakeIdentity();

		s_refCamPos       = { 0.f, 0.f, 0.f };
		s_exitFiredCamPos = { 0.f, 0.f, 0.f };
		s_exitStartCamPos = { 0.f, 0.f, 0.f };
		s_refCamRenderRot.MakeIdentity();
		s_exitCamRenderRot.MakeIdentity();
		s_frozenCamComp = { 0.f, 0.f, 0.f };
		s_camCompFrozen = false;
		s_frozenCamCompWorldVec = { 0.f, 0.f, 0.f };
		s_lastCamComp   = { 0.f, 0.f, 0.f };
		s_lastTransDev  = { 0.f, 0.f, 0.f };

		// No lingering modifier to release — the movement-speed clamp directly overwrites
		// MovementData::movementSpeed each frame in the vtable hook rather than applying a
		// persistent ActorValue delta, so there's nothing to undo here beyond s_active going
		// false, which the hook already checks. Deliberately does NOT reset
		// s_lastKnownAimSpeedRatio — it's a general "how much does aiming reduce this player's
		// speed" fact that should persist across weapon swaps/resets, not just this one hold;
		// wiping it here would reopen the standing-still exploit window right after any reset.

		InertiaUpdate::ResetReloadHoldFollower();
	}

	void Begin()  { s_pendingBegin  = true; }
	void End()    { s_pendingEnd    = true; }
	void CancelForPlayerRelease() { s_pendingCancel = true; }
	void CaptureExitPose()
	{
		s_pendingCaptureExitPose = true;

		// Derive the aim-speed ratio from strictly the LAST frame's cached natural/base values —
		// called synchronously here, at the TRUE sightedStateExit instant, before any of
		// AnimEventHook's own ADS-state re-arming can run (see s_lastKnownAimSpeedRatio's
		// comment for why sampling live/gated-on-IsADSActive() instead was broken). Only commit
		// if this particular sample looks genuine (player was actually moving) — otherwise
		// silently keep whatever ratio was already learned earlier this session rather than
		// clobbering it with a degenerate near-zero value from standing still at this exact exit.
		// Reads the stability-gated value, not a raw snapshot — see s_lastKnownAimSpeedRatio's
		// declaration comment for why (protects against a forward-key release right at this exact
		// instant reading as a legitimate-looking but transient low speed).
		if (s_lastFrameStableNaturalMovementSpeed > 1.0f && s_lastFrameBaseFrac > 0.01f) {
			s_lastKnownAimSpeedRatio = s_lastFrameStableNaturalMovementSpeed / s_lastFrameBaseFrac;
		}
	}

	void GetCamCompWorldOffset(RE::NiPoint3& a_out)
	{
		a_out = (s_active || s_exiting) ? s_frozenCamCompWorldVec : RE::NiPoint3{ 0.f, 0.f, 0.f };
	}

	bool IsActive()               { return s_active; }
	bool IsExiting()               { return s_exiting; }
	bool IsInBeginTransition()     { return s_active && s_easeTimer < kReloadHold_BeginTransitionSec; }
	bool IsLingering()             { return s_exiting && s_exitTimer < s_exitLingerSec; }
	bool IsSuppressedThisReload()  { return s_suppressedThisReload; }

	void ClearSuppressionForNewReload() { s_suppressedThisReload = false; }

	bool Update(const RE::NiPoint3& relPosScreen, const RE::NiMatrix3& relRotMatrix,
		const RE::NiPoint3& a_lastFrameRelPos, const RE::NiMatrix3& a_lastFrameRelRotMatrix,
		const RE::NiPoint3& a_camPosWorld, const RE::NiPoint3& a_lastFrameCamPosWorld,
		const RE::NiMatrix3& a_camRenderRot, float dt)
	{
		if (!kEnabled) {
			if (s_active || s_exiting) {
				Reset();
			}
			return false;
		}

		bool releaseDetected = false;

		// One-shot capture requested by AnimEventHook the instant sightedStateExit fired (see
		// CaptureExitPose's declaration comment) — stored regardless of whether we'll actually end
		// up engaging the hold (that decision comes later, via the deferred pendingBegin below).
		// Uses the PREVIOUS frame's pose, not this frame's live one — the engine's ADS/hip camera-
		// anchor swap happens atomically with the sightedState flag flip, so even this synchronous
		// capture already sees the post-swap pose if it used the live value (confirmed in-game: the
		// visible artifact was a one-frame snap that then held steady, exactly the signature of
		// holding toward an already-wrong reference).
		if (s_pendingCaptureExitPose) {
			s_pendingCaptureExitPose = false;
			s_hasExitPose            = true;
			const bool usedLastFrame = a_lastFrameRelPos.x != FLT_MAX;
			if (usedLastFrame) {
				s_exitFiredRelPos       = a_lastFrameRelPos;
				s_exitFiredRelRotMatrix = a_lastFrameRelRotMatrix;
				s_exitFiredCamPos       = a_lastFrameCamPosWorld;
			} else {
				s_exitFiredRelPos       = relPosScreen;
				s_exitFiredRelRotMatrix = relRotMatrix;
				s_exitFiredCamPos       = a_camPosWorld;
			}
		}

		// Detect a player-initiated release while the hold is active — raw input, decoupled from
		// animation-graph events (which are spent once the reload's forced sightedStateExit fires
		// and won't produce a second signal mid-reload). See InputBlockHooks::IsADSButtonHeld.
		const bool adsHeldNow = InputBlockHooks::IsADSButtonHeld();
		if (s_active && s_wasADSButtonHeld && !adsHeldNow) {
			s_pendingCancel = true;
			releaseDetected = true;
		}
		s_wasADSButtonHeld = adsHeldNow;

		if (s_pendingBegin) {
			s_pendingBegin = false;
			// Refuse to (re-)engage if the player already released once this reload cycle —
			// hipfire->ADS mid-reload is out of scope.
			if (!s_suppressedThisReload) {
				// Use the pose captured the instant sightedStateExit fired, not the live one — by
				// the time Begin() reaches here (one task-frame later, per AnimEventHook), the
				// hip-fire blend has already started moving, so the live pose is already slightly
				// drifted. See CaptureExitPose's declaration comment.
				if (s_hasExitPose) {
					s_refRelPos       = s_exitFiredRelPos;
					s_refRelRotMatrix = s_exitFiredRelRotMatrix;
					s_refCamPos       = s_exitFiredCamPos;
				} else {
					s_refRelPos       = relPosScreen;
					s_refRelRotMatrix = relRotMatrix;
					s_refCamPos       = a_camPosWorld;
				}
				// Freeze the view rotation for camComp's projection (see s_refCamRenderRot). The anchor
				// swap doesn't rotate the bone (only translates it), so the current frame's rotation is
				// the right engage-time reference regardless of which position branch above was taken.
				s_refCamRenderRot = a_camRenderRot;
				s_hasExitPose     = false; // consumed — next hold requires a fresh CaptureExitPose
				s_oldRelRot       = { FLT_MAX, FLT_MAX, FLT_MAX };
				s_oldTransDev     = { 0.f, 0.f, 0.f };
				s_easeTimer       = 0.f;
				s_camCompFrozen   = false; // re-track camComp through this hold's anchor-swap blend
				s_frozenCamComp   = { 0.f, 0.f, 0.f };
				s_active          = true;
			}
		}

		if (s_pendingEnd) {
			s_pendingEnd = false;
			RE::NiPoint3 transVel, rotVel;
			InertiaUpdate::GetReloadHoldFollowerState(
				s_exitCapturedOffset, s_exitCapturedRotOffset, transVel, rotVel);

			// Use the pose from the frame BEFORE this one, not the live current-frame pose — mirrors
			// Begin()'s CaptureExitPose mitigation. Confirmed via instrumentation: the reload-end
			// event carries its own real, atomic-ish engine pose discontinuity (raw relPosScreen
			// jumping up to ~10x the smooth per-frame trend rate on the exact frame End() fires,
			// most visibly on the Fwd axis) — the same class of event as the begin-side ADS/hip
			// camera-anchor swap, just smaller. Using the live pose here bakes that jump directly
			// into the exit residual's start reference while s_exitCapturedOffset (below) is read
			// from the PREVIOUS frame's held offset (pre-jump) — a baseline mismatch between the
			// two halves of the same handoff, independent of and not fixed by the one-frame-stale
			// GetReloadHoldFollowerState issue investigated earlier.
			const bool usedLastFrame = a_lastFrameRelPos.x != FLT_MAX;
			if (usedLastFrame) {
				s_exitStartRelPos       = a_lastFrameRelPos;
				s_exitStartRelRotMatrix = a_lastFrameRelRotMatrix;
				s_exitStartCamPos       = a_lastFrameCamPosWorld;
			} else {
				s_exitStartRelPos       = relPosScreen;
				s_exitStartRelRotMatrix = relRotMatrix;
				s_exitStartCamPos       = a_camPosWorld;
			}
			s_exitCamRenderRot      = a_camRenderRot; // freeze view rotation for exit camComp (see s_refCamRenderRot)
			s_oldExitRelRot         = { FLT_MAX, FLT_MAX, FLT_MAX };
			s_oldExitTransDev       = { 0.f, 0.f, 0.f };
			s_exitTimer             = 0.f;
			s_exitLingerSec         = kReloadHoldExit_LingerSec;
			s_exiting               = true;
			s_active                = false;
		}

		if (s_pendingCancel) {
			s_pendingCancel = false;
			RE::NiPoint3 transVel, rotVel;
			InertiaUpdate::GetReloadHoldFollowerState(
				s_exitCapturedOffset, s_exitCapturedRotOffset, transVel, rotVel);
			s_exitStartRelPos       = relPosScreen;
			s_exitStartRelRotMatrix = relRotMatrix;
			s_exitStartCamPos       = a_camPosWorld;
			s_exitCamRenderRot      = a_camRenderRot; // freeze view rotation for exit camComp (see s_refCamRenderRot)
			s_oldExitRelRot         = { FLT_MAX, FLT_MAX, FLT_MAX };
			s_oldExitTransDev       = { 0.f, 0.f, 0.f };
			s_exitTimer             = 0.f;
			s_exitLingerSec         = 0.f; // no linger — hands off to the ADS-follower spring immediately
			s_exiting               = true;
			s_active                = false;
			s_suppressedThisReload  = true;
		}

		// ---- Exit residual — computed every frame so both the active-hold and pure-exit paths
		//      below can use it (mirrors SprintTransition's exit-residual composition). ----
		RE::NiPoint3 exitResidualTrans{ 0.f, 0.f, 0.f };
		RE::NiPoint3 exitResidualRot{ 0.f, 0.f, 0.f };
		if (s_exiting) {
			RE::NiMatrix3 relRot = MathUtils::MatMul(MathUtils::MatTranspose(s_exitStartRelRotMatrix), relRotMatrix);
			RE::NiPoint3  relRotEuler;
			MathUtils::GetEulerAngles(relRot, relRotEuler.x, relRotEuler.y, relRotEuler.z);

			RE::NiPoint3 initialRelPosGame = { s_exitStartRelPos.y, s_exitStartRelPos.z, s_exitStartRelPos.x };
			RE::NiPoint3 relPosScreenGame2 = { relPosScreen.y, relPosScreen.z, relPosScreen.x };
			RE::NiPoint3 transDevGame = relPosScreenGame2 - MathUtils::VecMatMul(initialRelPosGame, relRot);
			RE::NiPoint3 transDev = { transDevGame.z, transDevGame.x, transDevGame.y };

			// Remove the "Camera" bone's own movement since exit-start from transDev — the reload-end
			// re-ADS (sightedStateEnter) swaps the anchor back the same way the begin side did, so
			// without this the reverse swap contaminates the exit residual identically. See Update()'s
			// active-hold compensation and ProjectCamDispToScreen.
			const RE::NiPoint3 exitCamComp = ProjectCamDispToScreen(a_camPosWorld, s_exitStartCamPos, s_exitCamRenderRot);
			transDev.x += exitCamComp.x;
			transDev.y += exitCamComp.y;
			transDev.z += exitCamComp.z;

			s_lastCamComp  = exitCamComp;
			s_lastTransDev = transDev;

			// World-space twin of exitCamComp, for GetCamCompWorldOffset() — same lever-arm
			// compensation CameraHooks applies to the active-hold rotation, kept live through the
			// exit fade (see s_frozenCamCompWorldVec's comment). Depth-excluded — see
			// RemoveDepthComponent.
			s_frozenCamCompWorldVec = RemoveDepthComponent({
				a_camPosWorld.x - s_exitStartCamPos.x,
				a_camPosWorld.y - s_exitStartCamPos.y,
				a_camPosWorld.z - s_exitStartCamPos.z
			}, s_exitCamRenderRot);

			// The held offset captured at End() is a lever-arm vector rooted at the exit-start
			// pose, not a world-fixed delta — it must be re-rotated by the same relRot (rotation
			// accumulated since s_exitStartRelRotMatrix) applied to initialRelPosGame above, or it
			// falls out of sync with transDev as the raw pose keeps rotating through the post-reload
			// settle motion during the linger (same rotAnchor lever-arm coupling issue as
			// RelaxedLower's translation fix). Without this, the held position visibly drifts to a
			// wrong offset for the whole linger before snapping correct once exitNeg reaches 0.
			RE::NiPoint3 capturedOffsetGame = { s_exitCapturedOffset.y, s_exitCapturedOffset.z, s_exitCapturedOffset.x };
			RE::NiPoint3 rotatedCapturedGame = MathUtils::VecMatMul(capturedOffsetGame, relRot);
			RE::NiPoint3 rotatedCapturedOffset = { rotatedCapturedGame.z, rotatedCapturedGame.x, rotatedCapturedGame.y };

			bool transOk = true;
			bool rotOk   = true;
			if (s_oldExitRelRot.x != FLT_MAX) {
				const RE::NiPoint3 transDelta = {
					transDev.x - s_oldExitTransDev.x,
					transDev.y - s_oldExitTransDev.y,
					transDev.z - s_oldExitTransDev.z
				};
				const RE::NiPoint3 rotDelta = MathUtils::GetAngleDelta(relRotEuler, s_oldExitRelRot);
				transOk = MathUtils::LenSq(transDelta) < kTeleportDistSqThreshold;
				rotOk   = std::abs(rotDelta.x) < 0.5f &&
				          std::abs(rotDelta.y) < 0.5f &&
				          std::abs(rotDelta.z) < 0.5f;
			}

			if (transOk && rotOk) {
				// Hold at FULL negation for the entire linger — masks the game's own post-reload
				// settle motion instead of exposing it right as the reload ends (see
				// kReloadHoldExit_LingerSec). Unlike the old design, there is no decay curve after
				// the linger: this channel used to keep decaying its own held offset for another
				// kReloadHoldExit_DurationSec in parallel with the ADS-follower spring (which
				// re-engages the instant IsLingering() clears — see CameraHooks.cpp's follower
				// gate), and the two independently-timed corrections fought over the same camera
				// output — confirmed in-game as a janky ADS-exit transition when the player
				// released ADS soon after the reload finished. Instead, hand the still-full-strength
				// held offset directly to InertiaUpdate::SeedADSFollower the instant the linger
				// ends, and retire this channel — the ADS-follower's own spring (the same one that
				// smooths every other ADS enter/exit) then owns settling it to zero, tracking a
				// baseline it captures fresh off the raw pose (unaffected by this channel).
				constexpr float exitNeg = 1.0f;
				s_lastExitNeg = exitNeg;

				exitResidualTrans = {
					rotatedCapturedOffset.x - transDev.x,
					rotatedCapturedOffset.y - transDev.y,
					rotatedCapturedOffset.z - transDev.z
				};
				exitResidualRot = {
					s_exitCapturedRotOffset.x + relRotEuler.x,
					s_exitCapturedRotOffset.y + relRotEuler.y,
					s_exitCapturedRotOffset.z + relRotEuler.z
				};

				if (s_exitTimer >= s_exitLingerSec) {
					InertiaUpdate::SeedADSFollower(exitResidualTrans, exitResidualRot);
					s_exiting   = false;
					s_exitTimer = 0.f;
					s_exitStartRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
					s_exitStartRelRotMatrix.MakeIdentity();
					s_oldExitRelRot   = { FLT_MAX, FLT_MAX, FLT_MAX };
					s_oldExitTransDev = { 0.f, 0.f, 0.f };
					InertiaUpdate::ResetReloadHoldFollower();
				} else {
					s_exitTimer += dt;
					s_oldExitRelRot   = relRotEuler;
					s_oldExitTransDev = transDev;
				}
			} else {
				s_exiting   = false;
				s_exitTimer = 0.f;
				s_exitStartRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
				s_exitStartRelRotMatrix.MakeIdentity();
				s_oldExitRelRot   = { FLT_MAX, FLT_MAX, FLT_MAX };
				s_oldExitTransDev = { 0.f, 0.f, 0.f };
				InertiaUpdate::ResetReloadHoldFollower();
			}
		}

		// ---- Active hold ----
		if (s_active) {
			RE::NiMatrix3 relRot = MathUtils::MatMul(MathUtils::MatTranspose(s_refRelRotMatrix), relRotMatrix);
			RE::NiPoint3  relRotEuler;
			MathUtils::GetEulerAngles(relRot, relRotEuler.x, relRotEuler.y, relRotEuler.z);

			RE::NiPoint3 initialRelPosGame = { s_refRelPos.y, s_refRelPos.z, s_refRelPos.x };
			RE::NiPoint3 relPosScreenGame2 = { relPosScreen.y, relPosScreen.z, relPosScreen.x };
			RE::NiPoint3 transDevGame = relPosScreenGame2 - MathUtils::VecMatMul(initialRelPosGame, relRot);
			RE::NiPoint3 transDev = { transDevGame.z, transDevGame.x, transDevGame.y };

			// ---- Camera-anchor-swap compensation (the viewmodel-slide fix) ----
			// s_refRelPos was captured one frame before the ADS->hipfire anchor swap (sight-anchor
			// frame); this hold runs after it (hipfire-anchor frame). Since relPosScreen is measured
			// relative to the "Camera" bone, the bone's single-frame teleport at the swap is baked
			// into transDev as phantom weapon motion, and full negation then dollies the viewmodel-only
			// camera (see CameraHooks.cpp's CAMERA IDENTITY note) to cancel it — the slide. Adding
			// back the bone's own movement since capture leaves
			// transDev reading pure weapon motion, so scopes (large depth swap) and reflex sights
			// (lateral/up swap) stop sliding while iron sights (negligible swap) are unchanged.
			// Track camComp live only until the ADS->hip blend (the anchor swap) has settled, then hold
			// it constant — see s_frozenCamComp. s_easeTimer holds elapsed active-hold time (incremented
			// below, so it reflects frames up to and including the previous one here).
			RE::NiPoint3 camComp;
			if (s_camCompFrozen) {
				camComp = s_frozenCamComp;
			} else {
				camComp = ProjectCamDispToScreen(a_camPosWorld, s_refCamPos, s_refCamRenderRot);
				// Mirror camComp's own live-then-frozen lifecycle for the world-space twin (see
				// GetCamCompWorldOffset) — tracked every frame through the blend/ramp window, not
				// just captured once at the freeze instant, so the rotation-arc compensation in
				// CameraHooks is live during the anchor-swap ramp too, not only once settled. Without
				// this the world vector stayed zero (no compensation) for the whole ~0.4s ramp,
				// showing as a slide at the start of scoped ADS reloads even though the sustain phase
				// (post-freeze) was correctly held. Depth-excluded — see RemoveDepthComponent.
				s_frozenCamCompWorldVec = RemoveDepthComponent({
					a_camPosWorld.x - s_refCamPos.x,
					a_camPosWorld.y - s_refCamPos.y,
					a_camPosWorld.z - s_refCamPos.z
				}, s_refCamRenderRot);
				if (s_easeTimer >= kReloadHold_BeginTransitionSec) {
					s_frozenCamComp = camComp;
					s_camCompFrozen = true;
				}
			}
			transDev.x += camComp.x;
			transDev.y += camComp.y;
			transDev.z += camComp.z;

			s_lastCamComp   = camComp;
			s_lastTransDev  = transDev;

			bool transOk = true;
			bool rotOk   = true;
			// Hoisted out of the guard's inner scope so the spike-skip else branch can log what tripped
			// it (DIAG — crouch-while-ADS-reload jitter investigation).
			RE::NiPoint3 transDelta{ 0.f, 0.f, 0.f };
			RE::NiPoint3 rotDelta{ 0.f, 0.f, 0.f };
			if (s_oldRelRot.x != FLT_MAX) {
				transDelta = {
					transDev.x - s_oldTransDev.x,
					transDev.y - s_oldTransDev.y,
					transDev.z - s_oldTransDev.z
				};
				rotDelta = MathUtils::GetAngleDelta(relRotEuler, s_oldRelRot);
				transOk = MathUtils::LenSq(transDelta) < kTeleportDistSqThreshold;
				rotOk   = std::abs(rotDelta.x) < 0.5f &&
				          std::abs(rotDelta.y) < 0.5f &&
				          std::abs(rotDelta.z) < 0.5f;
			}

			if (transOk && rotOk) {
				// Translation is negated in FULL, always, for the whole active hold — any
				// translational drift directly throws off the sight/scope alignment, so there's no
				// acceptable "tactile" fraction to let through on that axis. Only rotation uses the
				// plateau-then-decay curve: full negation (neg=1.0) held flat for the entire
				// kReloadHold_BeginTransitionSec — this is the engine's actual ADS->hipfire pose blend,
				// which must stay completely masked — then decays linearly over
				// kReloadHold_BlendWindowSec down to the kReloadHold_SustainFrac floor for the
				// remainder of the reload, giving the reload some tactile rotational feel without
				// moving the sight off-target (see ReloadADSHold.h for rationale).
				s_easeTimer += dt;
				const float t = s_easeTimer;
				const float decayElapsed = (std::max)(0.f, t - kReloadHold_BeginTransitionSec);
				// SmootherStep01 (5th-order, zero 1st AND 2nd derivative at both ends), not the
				// cubic SmoothStep01 — the cubic zeroes velocity at the seam but its curvature still
				// jumps from 0 (flat plateau) to a peak right at the seam, which still reads as a
				// rounded-but-sharp corner. Matching curvature too is what actually removes it.
				const float decayLinear = kReloadHold_BlendWindowSec > 0.f ?
					(std::clamp)(decayElapsed / kReloadHold_BlendWindowSec, 0.f, 1.f) : 1.f;
				const float decayBlend = MathUtils::SmootherStep01(decayLinear);

				const float negRot = 1.0f - decayBlend * (1.0f - kReloadHold_SustainFrac);
				constexpr float negTrans = 1.0f;
				s_lastNeg = negRot;

				const RE::NiPoint3 appliedTrans = {
					-transDev.x * negTrans + exitResidualTrans.x,
					-transDev.y * negTrans + exitResidualTrans.y,
					-transDev.z * negTrans + exitResidualTrans.z };
				const RE::NiPoint3 appliedRot = {
					relRotEuler.x * negRot + exitResidualRot.x,
					relRotEuler.y * negRot + exitResidualRot.y,
					relRotEuler.z * negRot + exitResidualRot.z };

				InertiaUpdate::SetReloadHoldOffset(appliedTrans, appliedRot);

				s_oldRelRot   = relRotEuler;
				s_oldTransDev = transDev;
			}
			else {
				// Telemetry spike — skip applying this frame's delta and keep holding the last good
				// offset (do nothing) rather than hard-resetting; a reload is a fixed ~2.5s window, so a
				// mid-hold re-baseline would look worse than one skipped frame.
			}
		} else if (s_exiting) {
			InertiaUpdate::SetReloadHoldOffset(exitResidualTrans, exitResidualRot);
		}

		return releaseDetected;
	}

	void Install()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			F4SE::log::error("ReloadADSHold::Install - PlayerCharacter is null, aborting");
			return;
		}
		if (s_movementHooked) {
			return;
		}

		// PlayerCharacter multiply-inherits IMovementPlayerControlsFilter at offset 0x4C0.
		constexpr std::uintptr_t kFilterOffset = 0x4C0;
		const auto filterAddr = reinterpret_cast<std::uintptr_t>(player) + kFilterOffset;
		void** const vtbl = *reinterpret_cast<void***>(filterAddr);

		s_origFilterControllerOutput = reinterpret_cast<FilterControllerOutputFn>(vtbl[1]);

		const auto hookAddr = F4SE::stl::unrestricted_cast<std::uintptr_t>(&HookedFilterControllerOutput);
		REL::safe_write(reinterpret_cast<std::uintptr_t>(&vtbl[1]), hookAddr);

		s_movementHooked = true;

		F4SE::log::info(
			"ReloadADSHold::Install - hooked IMovementPlayerControlsFilter::FilterControllerOutput "
			"(filterAddr={:016X} orig={:016X} hook={:016X})",
			filterAddr,
			reinterpret_cast<std::uintptr_t>(s_origFilterControllerOutput),
			hookAddr);
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		RE::NiPoint3 heldOffset, heldRotOffset, transVel, rotVel;
		InertiaUpdate::GetReloadHoldFollowerState(heldOffset, heldRotOffset, transVel, rotVel);

		const float baseFrac = GetLiveBaseSpeedFrac();
		const float ceiling = (s_active && s_lastKnownAimSpeedRatio > 0.001f) ?
			baseFrac * s_lastKnownAimSpeedRatio : 0.f;

		return DebugData{
			.active = s_active,
			.exiting = s_exiting,
			.suppressedThisReload = s_suppressedThisReload,
			.easeTimer = s_easeTimer,
			.neg = s_lastNeg,
			.exitTimer = s_exitTimer,
			.exitDurationSec = s_exitLingerSec,
			.exitNeg = s_lastExitNeg,
			.exitCapturedOffset = s_exitCapturedOffset,
			.exitCapturedRotOffset = s_exitCapturedRotOffset,
			.heldOffset = heldOffset,
			.heldRotOffset = heldRotOffset,
			.lastKnownAimSpeedRatio = s_lastKnownAimSpeedRatio,
			.liveBaseSpeedFrac = baseFrac,
			.appliedCeiling = ceiling,
			.camCompFrozen = s_camCompFrozen,
			.camComp = s_lastCamComp,
			.camCompWorldVec = s_frozenCamCompWorldVec,
			.lastTransDev = s_lastTransDev
		};
	}
#endif
}
