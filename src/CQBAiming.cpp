#include "pch.h"
#include "CQBAiming.h"
#include "RaiseSuppression.h"
#include "ReloadADSHold.h"
#include "WaterRaise.h"
#include "MathUtils.h"
#include "CameraHooks.h"
#include "WeightScaling.h"
#include "SpecialScaling.h"
#include "FatigueSystem.h"
#include "MovementScaling.h"
#include "Flinch.h"

namespace
{
	using namespace CQBAiming;

	static bool  s_desiredOn  = false; // player's toggle intent, independent of the gate
	static bool  s_remember   = kRememberDefault; // survives a gate-loss (e.g. ADS reload) when true
	static float s_factor     = 0.f;   // 0..1 pose-blend factor
	static float s_velocity   = 0.f;

	static Params s_params = kDefaults;

	// ---- Anchor-swap / depth-cancellation compensation (camComp) ----
	// Mirrors ReloadADSHold.cpp's OWN camComp architecture: track camComp LIVE only for a short
	// blend window right after CQB engages, then FREEZE it — do NOT keep recomputing it against
	// a_camStanceFreeWorld indefinitely (see ReloadADSHold.cpp's own comment on s_frozenCamComp for
	// why: camera-bone motion during a hold is shared by the weapon and already cancels elsewhere;
	// recomputing only lets imperfections in the stance-displacement reconstruction leak in).
	//
	// Critically, what gets frozen is the SCREEN-SPACE projection (s_camCompScreen), not the raw
	// world-space displacement — an earlier version froze the world vector and re-projected it
	// through the LIVE render rotation every frame afterward, which is wrong for the same reason
	// ReloadADSHold.cpp's own comment on ProjectCamDispToScreen gives: "the anchor offset is fixed
	// relative to the RIG (it rotates WITH the view)... projecting through the ENGAGE-time rotation
	// reproduces that constant screen offset and holds it steady under look rotation." A world-fixed
	// vector re-projected via an ever-changing rotation instead makes a large, depth-dominant
	// displacement (a scoped weapon's anchor swap is mostly a forward/depth dolly) bleed into the
	// lateral/vertical local axes as the view rotates away from wherever it was captured — confirmed
	// in-game as the viewmodel swinging away from the camera while looking around, worst on scoped
	// weapons and absent on irons (where camComp's magnitude is near zero). Freezing the SCREEN
	// value instead (computed once, at the end of the blend window, using whatever rotation was
	// current at that instant) and then feeding it through the SAME combinedTrans pipeline
	// CQBAiming's own authored pose offset already uses (GetNodeContribution, reprojected via the
	// LIVE rotation every frame same as that offset) gives it the correct "camera-local, rotates
	// WITH the view" behavior instead.
	//
	// The blend window's freeze is additionally gated on CameraHooks::IsStanceTransitionActive():
	// crouching at roughly the same time as engaging CQB left a still-in-flight crouch negation
	// baked permanently into s_camCompScreen (confirmed in-game as a permanent viewmodel slide,
	// only clearing on toggle-off/on — never reproduced standing, since there's no concurrent
	// stance transient there). A spring-velocity settle check was considered but not used: the
	// same idea was already tried for the crouch negation itself and rejected as unreliable (see
	// CameraHooks.cpp:799-803), and the stance spring's params are MCM-tunable, so a velocity
	// epsilon here would silently drift out of correctness whenever the user retunes it. Gating on
	// the fixed, deterministic crouch-transition window instead (see UpdateCamComp) avoids both
	// problems.
	//
	// This ONLY delays the initial freeze within a tracking window — it must NOT be used to re-arm
	// (restart) tracking for a stance flip that happens after camComp has already frozen for the
	// current ADS hold. Nor may the tracking window's (re)arm edge be tied to CQB's own toggle state
	// at all: see UpdateCamComp's comment on why it's keyed to the ADS session instead (a_isADSActive
	// edge), and why keying it to CQB's toggle was tried and reverted (viewmodel sliding to the wrong
	// position after a toggle-off / stance-change / toggle-on sequence within one ADS hold).
	static RE::NiPoint3 s_hipfireCamPos{ 0.f, 0.f, 0.f };
	static bool         s_hipfireCamValid = false;
	static RE::NiPoint3 s_camCompScreen{ 0.f, 0.f, 0.f }; // live during the blend window, then held
	static bool         s_campCompFrozen = false;
	static float        s_campCompBlendTimer = 0.f;
	static constexpr float kCamCompBlendWindowSec = 0.3f; // matches CQBAiming's own pose-factor spring's rough settle time
	// Edge-detects a_isADSActive (NOT CQBAiming::IsActive()) to (re)start the blend window — see
	// UpdateCamComp's own comment on why this must be tied to the ADS session rather than to CQB's
	// own toggle state.
	static bool         s_wasADSActiveForBlend = false;

	// World-space camera-bone displacement, projected into the same "screen" convention
	// combinedTrans/relPosScreen use (x=right/lateral, y=forward/depth, z=up — see
	// CameraHooks.cpp's transTranslateGame permutation), WITHOUT ReloadADSHold's RemoveDepthComponent
	// step (CQB wants the depth axis cancelled too, per the original request this feature was built
	// for). Mirrors ReloadADSHold.cpp's ProjectCamDispToScreen recipe exactly (VecMatMul against the
	// transposed render rotation, then the game->screen (.z,.x,.y) permutation).
	RE::NiPoint3 ProjectDispToScreen(const RE::NiPoint3& a_worldDisp, const RE::NiMatrix3& a_camRenderRot)
	{
		const RE::NiPoint3 game = MathUtils::VecMatMul(a_worldDisp, MathUtils::MatTranspose(a_camRenderRot));
		return { game.z, game.x, game.y };
	}

	// Accumulates while a_isADSActive is false, reset to 0 the instant it's true. The hipfire
	// POSITION capture below only trusts a_camStanceFreeWorld once this has held past
	// kCamCompHipfireSettleSec — a short frame-count gate (which worked for FovSmoothing's discrete
	// target field) isn't enough for a live position: the camera-bone position is still visibly
	// transitioning throughout the whole ADS-exit blend, so a short gate kept re-syncing the
	// baseline to the still-moving pose every frame (confirmed in-game as a jolt on ADS exit before
	// this timer was added).
	static float s_notADSTimer = 0.f;
	static constexpr float kCamCompHipfireSettleSec = 0.3f;

	bool ComputeAvailable()
	{
		return RaiseSuppression::IsADSActive()
			&& !ReloadADSHold::IsActive()
			&& WaterRaise::GetRaiseFactor() <= WaterRaise::kInputBlockThreshold;
	}

	// Scales the pose-factor spring's base stiffness by the same contextual signals
	// RelaxedLower::GetStiffnessAndDamping / ClipSpeed::UpdateRampWindow already use for their own
	// springs/ramps. Single implementation shared by Tick() and GetDebugData() — CQB only has one
	// spring state (unlike RelaxedLower's lower/raise/fast-raise branches), so there's no need to
	// duplicate the calculation the way RelaxedLower.cpp does.
	struct SpringKBreakdown
	{
		float effectiveK = 0.f;
		float weightMult = 1.f, statMult = 1.f, fatigueMult = 1.f, armCondMult = 1.f,
		      moveMult = 1.f, crouchMult = 1.f, combatPressureMult = 1.f, powerArmorMult = 1.f;
	};

	SpringKBreakdown ComputeEffectiveSpringK(float a_baseK)
	{
		const float weaponLerp     = WeightScaling::GetWeaponWeightLerp();
		const float armLerp        = WeightScaling::GetArmArmorWeightLerp();
		const float strLerp        = SpecialScaling::GetStrengthLerp();
		const float fKSpring       = FatigueSystem::GetSpringControlFactor();
		const float armCond        = FatigueSystem::GetArmConditionFactor();
		const float speedFactor    = MovementScaling::GetSpeedFactor();
		const float crouchBlend    = MovementScaling::GetCrouchBlend();
		const float combatPressure = Flinch::GetCombatPressure();

		SpringKBreakdown b{};
		b.weightMult        = (1.0f - kWeightPenaltyFrac * weaponLerp) * (1.0f - kArmArmorWeightPenaltyFrac * armLerp);
		b.statMult          = 1.0f + kStrBonusFrac * strLerp;
		b.fatigueMult       = 1.0f - kFatiguePenaltyFrac * (1.0f - fKSpring);
		b.armCondMult       = 1.0f - kArmConditionPenaltyFrac * (1.0f - armCond);
		b.moveMult          = MathUtils::LinearPenaltyKMult(speedFactor, kMovePenaltyFrac);
		b.crouchMult        = 1.0f + kCrouchBonusFrac * crouchBlend;
		b.combatPressureMult = MathUtils::LinearPenaltyKMult(combatPressure, kCombatPressurePenaltyFrac);
		b.powerArmorMult    = SpecialScaling::IsInPowerArmor() ? (1.0f + kPowerArmorBonusFrac) : 1.0f;
		b.effectiveK = a_baseK * b.weightMult * b.statMult * b.fatigueMult * b.armCondMult
		             * b.moveMult * b.crouchMult * b.combatPressureMult * b.powerArmorMult;
		return b;
	}
}

namespace CQBAiming
{
	void Install()
	{
		Reset();
	}

	void Tick(float dt)
	{
		if (!kEnabled) {
			return;
		}

		const bool available = ComputeAvailable();
		const float target = (s_desiredOn && available) ? 1.0f : 0.0f;

		const float effectiveK = ComputeEffectiveSpringK(s_params.springK).effectiveK;
		const float c = MathUtils::CriticalDamping(effectiveK, s_params.dampingRatio);
		MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
			const float accel = effectiveK * (target - s_factor) - c * s_velocity;
			s_velocity += accel * stepDt;
			s_factor += s_velocity * stepDt;
		});

		s_factor = std::clamp(s_factor, 0.0f, 1.0f);
	}

	void Reset()
	{
		s_desiredOn = false;
		s_factor    = 0.f;
		s_velocity  = 0.f;

		s_hipfireCamValid = false;
		s_notADSTimer     = 0.f;
		s_camCompScreen      = { 0.f, 0.f, 0.f };
		s_campCompFrozen     = false;
		s_campCompBlendTimer = 0.f;
		s_wasADSActiveForBlend = false;
	}

	void Toggle()
	{
		if (!kEnabled) return;

		if (ComputeAvailable()) {
			s_desiredOn = !s_desiredOn;
		}
	}

	void OnADSEnter()
	{
		if (!kEnabled) return;

		if (!s_remember) {
			s_desiredOn = false;
		}
	}

	void SetParams(const Params& params) { s_params = params; }
	Params GetParams() { return s_params; }

	void SetRemember(bool enabled) { s_remember = enabled; }
	bool GetRemember() { return s_remember; }

	bool IsActive()
	{
		return kEnabled && s_desiredOn && ComputeAvailable();
	}

	bool IsAvailable()
	{
		return kEnabled && ComputeAvailable();
	}

	float GetFactor() { return kEnabled ? s_factor : 0.f; }

	void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
	{
		if (!kEnabled) {
			outTranslate = { 0.f, 0.f, 0.f };
			outRotate.MakeIdentity();
			return;
		}

		const float f = s_factor;

		// s_camCompScreen (see UpdateCamComp) is a frozen screen-space value, already in the same
		// convention as this translate output, scaled by the live factor for its fade — a plain add
		// routes it through the SAME combinedTrans/legacy-translate pipeline as the authored pose
		// offset above (this function's translate is only consumed at InertiaUpdate.cpp's
		// GetProceduralTransform call site; the CameraHooks.cpp call site discards translate),
		// giving it the correct camera-local "rotates with the view" behavior. See
		// s_camCompScreen's declaration comment for why it must be frozen, not re-projected live.
		outTranslate = {
			s_params.translateX * f + s_camCompScreen.x * f,
			s_params.translateY * f + s_camCompScreen.y * f,
			s_params.translateZ * f + s_camCompScreen.z * f
		};

		outRotate = MathUtils::GetCameraRotationMatrix(
			s_params.rollAngle * f,
			s_params.pitchAngle * f,
			s_params.yawAngle * f
		);
	}

	// ---- TEMPORARY DIAGNOSTIC LOGGING (see UpdateCamComp) ----
	// Edge-detection state purely for tracing this session's camComp bug hunt (viewmodel jumping to
	// a wrong position on ADS entry when CQB is remembered on and the player crouches at the same
	// time). Not part of the feature's real logic — safe to delete along with the F4SE::log calls
	// below once root-caused.
	static bool          s_dbgWasADSActive    = false;
	static bool          s_dbgWasActive       = false;
	static bool          s_dbgWasFrozen       = false;
	static bool          s_dbgWasTransitioning = false;
	static std::uint32_t s_dbgLastStance      = 0xFFFFFFFFu;
	static int           s_dbgTrackFrameCount = 0;

	void UpdateCamComp(const RE::NiPoint3& a_camStanceFreeWorld, const RE::NiMatrix3& a_camRenderRot, bool a_isADSActive, float a_dt)
	{
		if (!kEnabled) {
			s_camCompScreen = { 0.f, 0.f, 0.f };
			return;
		}

		// ---- DIAGNOSTIC: log ADS edge, stance edge, and stance-transition-window edge ----
		auto* dbgPlayer = RE::PlayerCharacter::GetSingleton();
		const std::uint32_t dbgStance = dbgPlayer ? dbgPlayer->stance : 0xFFFFFFFFu;
		const bool dbgStanceTransitioning = CameraHooks::IsStanceTransitionActive();
		if (a_isADSActive != s_dbgWasADSActive) {
			F4SE::log::info("[CQB/ADS] {} stance={} transitioning={} camStanceFree=({:.2f},{:.2f},{:.2f}) hipfireValid={} hipfire=({:.2f},{:.2f},{:.2f})",
				a_isADSActive ? "ENTER" : "EXIT", dbgStance, dbgStanceTransitioning,
				a_camStanceFreeWorld.x, a_camStanceFreeWorld.y, a_camStanceFreeWorld.z,
				s_hipfireCamValid, s_hipfireCamPos.x, s_hipfireCamPos.y, s_hipfireCamPos.z);
			s_dbgWasADSActive = a_isADSActive;
		}
		if (dbgStance != s_dbgLastStance) {
			F4SE::log::info("[CQB/STANCE] {} -> {} adsActive={} transitioning={} camStanceFree=({:.2f},{:.2f},{:.2f})",
				s_dbgLastStance, dbgStance, a_isADSActive, dbgStanceTransitioning,
				a_camStanceFreeWorld.x, a_camStanceFreeWorld.y, a_camStanceFreeWorld.z);
			s_dbgLastStance = dbgStance;
		}
		if (dbgStanceTransitioning != s_dbgWasTransitioning) {
			F4SE::log::info("[CQB/TRANSITION] {} stance={} adsActive={} camStanceFree=({:.2f},{:.2f},{:.2f})",
				dbgStanceTransitioning ? "OPEN" : "CLOSE", dbgStance, a_isADSActive,
				a_camStanceFreeWorld.x, a_camStanceFreeWorld.y, a_camStanceFreeWorld.z);
			s_dbgWasTransitioning = dbgStanceTransitioning;
		}

		if (a_isADSActive) {
			s_notADSTimer = 0.f;
		} else {
			s_notADSTimer += a_dt;
			// See kCamCompHipfireSettleSec's declaration comment for why this waits instead of
			// capturing on the first not-ADS frame/call.
			if (s_notADSTimer >= kCamCompHipfireSettleSec) {
				const bool dbgFreshCapture = !s_hipfireCamValid ||
					MathUtils::LenSq(RE::NiPoint3{ a_camStanceFreeWorld.x - s_hipfireCamPos.x,
						a_camStanceFreeWorld.y - s_hipfireCamPos.y, a_camStanceFreeWorld.z - s_hipfireCamPos.z }) > 1.f;
				if (dbgFreshCapture) {
					F4SE::log::info("[CQB/HIPFIRE] capture stance={} transitioning={} pos=({:.2f},{:.2f},{:.2f}) prevValid={} prevPos=({:.2f},{:.2f},{:.2f})",
						dbgStance, dbgStanceTransitioning, a_camStanceFreeWorld.x, a_camStanceFreeWorld.y, a_camStanceFreeWorld.z,
						s_hipfireCamValid, s_hipfireCamPos.x, s_hipfireCamPos.y, s_hipfireCamPos.z);
				}
				s_hipfireCamPos   = a_camStanceFreeWorld;
				s_hipfireCamValid = true;
			}
		}

		// (Re)start the live-track/blend window on the not-ADS -> ADS edge — mirrors
		// ReloadADSHold::Begin() resetting its own s_camCompFrozen on each fresh hold engagement.
		//
		// Deliberately keyed off a_isADSActive, NOT CQBAiming::IsActive()/CQB's own toggle state.
		// camComp exists to capture the ADS anchor swap exactly ONCE per continuous ADS hold and
		// then hold it fixed for as long as ADS remains engaged — see this file's UpdateCamComp doc
		// comment in CQBAiming.h: "camComp only exists to capture the discrete, one-time ADS-anchor
		// teleport... freezing after that window IS the correct behavior." An earlier version keyed
		// this off CQB's OWN active edge instead, so toggling CQB off, changing stance, and toggling
		// it back on (all within the SAME continuous ADS hold) re-armed live tracking and resampled
		// the now-different-stance camera-bone position as a "fresh" anchor swap — confirmed in-game
		// as the viewmodel sliding to the wrong position on the next toggle-on. That's exactly the
		// "sliding to a wrong position on a stance change" failure mode CQBAiming.h's own doc comment
		// already warns continuous/repeated re-tracking causes (camera-bone position isn't actually
		// stance-invariant — see s_hipfireCamPos's own declaration comment). Tying the edge to the
		// ADS session instead means camComp tracks/freezes once per hold regardless of how many times
		// CQB itself is toggled on/off or how the player's stance changes in between; only a fresh
		// ADS entry (a genuine new anchor-swap event) re-arms it.
		const bool stanceTransitionNow = dbgStanceTransitioning;
		if (a_isADSActive && !s_wasADSActiveForBlend) {
			s_campCompFrozen     = false;
			s_campCompBlendTimer = 0.f;
			s_dbgTrackFrameCount = 0;
			F4SE::log::info("[CQB/CAMCOMP] tracking window (re)started stance={} transitioning={} hipfireValid={} hipfire=({:.2f},{:.2f},{:.2f})",
				dbgStance, stanceTransitionNow, s_hipfireCamValid, s_hipfireCamPos.x, s_hipfireCamPos.y, s_hipfireCamPos.z);
		}
		s_wasADSActiveForBlend = a_isADSActive;

		// Gated on a_isADSActive, not CQBAiming::IsActive() — tracking runs (and freezes) in the
		// background for the whole ADS hold regardless of whether CQB itself happens to be toggled
		// on at any given moment; GetNodeContribution is what gates the frozen value's actual visual
		// effect behind CQB's own pose-blend factor. This is what lets camComp finish tracking and
		// freeze correctly even if CQB is toggled on only well after ADS (and any stance transition
		// at ADS-entry) has already settled.
		//
		// If a stance transition is observed WHILE tracking is still open (unfrozen), COMMIT
		// IMMEDIATELY — freeze at whatever s_camCompScreen currently holds (0 if nothing has been
		// sampled yet this window) and never resume tracking for the rest of this ADS hold.
		//
		// An earlier version merely PAUSED sampling during the transition and resumed once it
		// closed, on the theory that a_camStanceFreeWorld only carries a TRANSIENT reconstruction
		// error mid-transition and is trustworthy again once settled. Diagnostic logging proved that
		// theory wrong: a_camStanceFreeWorld is NOT stance-invariant at rest — CameraHooks' own
		// stance-negation follower fully relaxes to 0 once a transition finishes, so at full settle
		// a_camStanceFreeWorld reduces to the raw current-stance camera position. Resuming a diff
		// against the OLD (pre-transition-stance) hipfire baseline after a crouch closed therefore
		// legitimately included the ENTIRE crouch height delta as if it were anchor-swap — confirmed
		// via logging: hipfire captured standing at z=120.48, tracking already ~19 frames in
		// (camCompScreen.z=1.44, a small genuine anchor-swap sample) when the player crouched;
		// pausing correctly held sampling for the whole OPEN->CLOSE window, but resuming immediately
		// on CLOSE computed disp.z=-41.44 (matches the learned crouch vector, -40) and froze there
		// ~0.13s later — a permanent, wrong ~41-unit jump, not the earlier ~1-unit anchor-swap value.
		// There is no valid "resume" here: the only hipfire baseline camComp ever has is captured in
		// ONE stance (pre-ADS), so once the player's stance changes mid-hold, diffing against it can
		// never again isolate anchor-swap from stance — committing whatever was captured BEFORE the
		// stance changed (a real, if incomplete, anchor-swap sample) is the only safe option. If a
        // transition is already open before this window ever samples anything, this commits 0 —
		// no anchor-swap compensation for that hold, but critically no wrong jump either.
		if (a_isADSActive && s_hipfireCamValid && !s_campCompFrozen) {
			if (stanceTransitionNow) {
				F4SE::log::info("[CQB/CAMCOMP] committing early due to stance transition stance={} value=({:.2f},{:.2f},{:.2f}) blendTimer={:.3f}",
					dbgStance, s_camCompScreen.x, s_camCompScreen.y, s_camCompScreen.z, s_campCompBlendTimer);
				s_campCompFrozen = true;
			} else {
				const RE::NiPoint3 disp = {
					a_camStanceFreeWorld.x - s_hipfireCamPos.x,
					a_camStanceFreeWorld.y - s_hipfireCamPos.y,
					a_camStanceFreeWorld.z - s_hipfireCamPos.z
				};
				// Projected fresh each call while still live-tracking — only the LIVE rotation is ever
				// used here; once frozen below, this projection never runs again, so a stale rotation
				// is never baked in. Negated: this function's outTranslate consumer (GetNodeContribution)
				// represents the offset actually applied to the camera, which needs to be the NEGATION
				// of the raw measured drift — the same transDev->appliedTrans relationship ReloadADSHold
				// uses (see its Update()'s "appliedTrans = -transDev * negTrans"). Dropping this negation
				// during a refactor previously left camComp pushing the SAME direction as the drift
				// instead of cancelling it — confirmed in-game as the viewmodel ending up pushed even
				// further away, as if camComp were doing nothing (it was doing the opposite of nothing).
				const RE::NiPoint3 dispScreen = ProjectDispToScreen(disp, a_camRenderRot);
				s_camCompScreen = { -dispScreen.x, -dispScreen.y, -dispScreen.z };

				// DIAGNOSTIC: log every frame of the live-tracking window (bounded, ~0.3s worth).
				F4SE::log::info("[CQB/TRACK] frame={} stance={} disp=({:.2f},{:.2f},{:.2f}) camCompScreen=({:.2f},{:.2f},{:.2f}) blendTimer={:.3f}",
					s_dbgTrackFrameCount++, dbgStance, disp.x, disp.y, disp.z,
					s_camCompScreen.x, s_camCompScreen.y, s_camCompScreen.z, s_campCompBlendTimer);

				s_campCompBlendTimer += a_dt;
				if (s_campCompBlendTimer >= kCamCompBlendWindowSec) {
					s_campCompFrozen = true;
				}
			}
		}
		// else: not actively (re)tracking —
		// s_camCompScreen holds whatever it was last set to (zero if never engaged, or the frozen
		// value from the settled blend window).

		// ---- DIAGNOSTIC: log CQB's own active edge + camComp freeze edge ----
		const bool activeNow = IsActive();
		if (activeNow != s_dbgWasActive) {
			F4SE::log::info("[CQB/ACTIVE] {} stance={} adsActive={} transitioning={} hipfireValid={} hipfire=({:.2f},{:.2f},{:.2f}) camStanceFree=({:.2f},{:.2f},{:.2f}) frozenCamComp=({:.2f},{:.2f},{:.2f})",
				activeNow ? "ON" : "OFF", dbgStance, a_isADSActive, stanceTransitionNow, s_hipfireCamValid,
				s_hipfireCamPos.x, s_hipfireCamPos.y, s_hipfireCamPos.z,
				a_camStanceFreeWorld.x, a_camStanceFreeWorld.y, a_camStanceFreeWorld.z,
				s_camCompScreen.x, s_camCompScreen.y, s_camCompScreen.z);
			s_dbgWasActive = activeNow;
		}
		if (s_campCompFrozen != s_dbgWasFrozen) {
			F4SE::log::info("[CQB/CAMCOMP] frozen={} stance={} transitioning={} value=({:.2f},{:.2f},{:.2f})",
				s_campCompFrozen, dbgStance, stanceTransitionNow, s_camCompScreen.x, s_camCompScreen.y, s_camCompScreen.z);
			s_dbgWasFrozen = s_campCompFrozen;
		}
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		const SpringKBreakdown b = ComputeEffectiveSpringK(s_params.springK);
		const float c = MathUtils::CriticalDamping(b.effectiveK, s_params.dampingRatio);

		return DebugData{
			.active     = IsActive(),
			.available  = ComputeAvailable(),
			.desiredOn  = s_desiredOn,
			.remember   = s_remember,
			.factor     = s_factor,
			.velocity   = s_velocity,
			.stiffnessK = b.effectiveK,
			.dampingC   = c,
			.camCompScreen = s_camCompScreen,
			.weightMult = b.weightMult,
			.statMult = b.statMult,
			.fatigueMult = b.fatigueMult,
			.armCondMult = b.armCondMult,
			.moveMult = b.moveMult,
			.crouchMult = b.crouchMult,
			.combatPressureMult = b.combatPressureMult,
			.powerArmorMult = b.powerArmorMult
		};
	}
#endif
}
