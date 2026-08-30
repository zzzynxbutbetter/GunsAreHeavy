#include "pch.h"
#include "CameraHooks.h"
#include "SprintSpeedModulation.h"
#include <MinHook.h>
#include <vector>
#include <string>
#include <algorithm>
#include <cctype>
#include <cstring>
#include "MathUtils.h"
#include "InertiaUpdate.h"
#include "SkeletonUtils.h"
#include "AnimEventHook.h"
#include "SprintTransition.h"
#include "ReloadADSHold.h"
#include "CQBAiming.h"
#include "Flinch.h"
#include "RelaxedLower.h"
#include "JumpImpulse.h"
#include "LookInertia.h"
#include "RaiseSuppression.h"
#include "ClipSpeed.h"
#include "TransitionTuning.h"
#include "FovSmoothing.h"
#include <RE/Bethesda/IMovementInterface.h>
#include <RE/Bethesda/Movement.h>

namespace RE
{
	struct NiFrustum
	{
		float fLeft;   // 00
		float fRight;  // 04
		float fTop;    // 08
		float fBottom; // 0C
		float fNear;   // 10
		float fFar;    // 14
		bool  bOrtho;  // 18
	};

	class NiCamera : public NiAVObject
	{
	public:
		float         worldToCam[4][4]; // 120
		NiFrustum     frustum;          // 160
		float         minPrecip;        // 178
	};
}

namespace
{
	static RE::NiPoint3 s_procTranslate{ 0.f, 0.f, 0.f };
	static RE::NiMatrix3 s_procRotate;

	static RE::NiPoint3  s_muzzleCamRelRenderPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static std::uint64_t s_frameCounter{ 0 };

	// Actual first-person "Camera" bone transform, refreshed each HookedRunActorUpdates call,
	// expressed in the same world-space basis as s_muzzleCamRelRenderPos (see fireCamRender
	// below). Exposed via GetRenderCameraTransform() so debug overlays can project against the
	// TRUE rotated camera instead of an idealized yaw/pitch-only one — see the reticle-desync
	// investigation: any rotation baked into the skeleton bone (lean roll, stance/bodycam lag)
	// that isn't reflected in player->data.angle silently desyncs a projection built from that
	// angle alone, while pure translation (crouch) does not.
	static RE::NiPoint3 s_renderCamPos{ 0.f, 0.f, 0.f };
	static RE::NiPoint3 s_renderCamFwd{ 0.f, 0.f, 0.f };
	static RE::NiPoint3 s_renderCamRight{ 0.f, 0.f, 0.f };
	static RE::NiPoint3 s_renderCamUp{ 0.f, 0.f, 0.f };

	// Weapon node position relative to the render-space "Camera" bone (s_renderCamPos), refreshed
	// each HookedRunActorUpdates call alongside it. s_currentWeaponNode->world.translate is, like
	// the Camera bone itself, expressed in camera-relative render space (small magnitude,
	// re-centered on the camera each frame for float precision) — NOT true world coordinates. This
	// offset is meant to be added to the TRUE world camera position (RE::PlayerCamera's cameraRoot,
	// not this render-space Camera bone) by the caller, the same way GetMuzzleCamRelRenderPos() is
	// combined with true camPos everywhere it's used. {FLT_MAX,...} until a Weapon node is resolved.
	static RE::NiPoint3 s_weaponNodeCamRelRenderPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiPoint3 s_fireNodeAdjustDiff{ 0.f, 0.f, 0.f };
	static RE::NiPoint3 s_cachedProjectileNodeLocal{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiNode*  s_cachedFireNode = nullptr;

	// ADS origin blend: 0 = projectile origin at the muzzle (hip-fire), 1 = origin pulled back
	// to the camera/eye (ADS). Critically-damped spring toward the ADS state so the origin
	// slides at roughly the ADS transition rate — this keeps long-barrel weapons from
	// originating inside cover or past a ledge while aiming down sights.
	static float s_adsOriginBlend = 0.f;
	static float s_adsOriginVel   = 0.f;
	// ADS-follower fade/spike/teleport guards live in TransitionTuning::ADS (kOriginSpringK,
	// kRotSpikeThreshold, kTrackTeleportDistSq). The ADS spike threshold is deliberately looser
	// (1.2 rad) than RelaxedLower/SprintTransition's 0.5: ADS enter/exit is a vanilla animation-graph
	// blend whose camera-anchor swap (hip cam <-> ADS/scope cam bone) can legitimately produce a
	// single-frame delta past 0.5 rad, while still catching genuine teleports (cell/VATS ~1 rad+).
	static constexpr const char* kProjCacheNodeName = "_GunsAreHeavy_ORIGPROJ";

	static RE::NiPoint3  s_oldADSRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3 s_oldADSRelRotMatrix;                  // baseline rotation matrix for ADS follower
	static bool          s_oldADSRelRotValid = false;           // NiMatrix3 has no FLT_MAX-style sentinel
	static RE::NiPoint3  s_lastADSRelRotEuler{ 0.f, 0.f, 0.f };  // previous frame's relRot euler, for frame deltas
	static RE::NiPoint3  s_lastFrameRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3 s_lastFrameRelRotMatrix;                // one-frame-back rotation, mirrors s_lastFrameRelPos
	static bool          s_lastFrameRelRotValid = false;
	static RE::NiPoint3  s_lastFrameCamPos{ 0.f, 0.f, 0.f };     // one-frame-back "Camera" bone world translate, mirrors s_lastFrameRelPos (ReloadADSHold anchor-swap compensation)
	static float        s_adsExitTrackTimer = 0.0f;
	static float        s_adsEnterTrackTimer = 0.0f;
	static bool          s_wasADSActive = false;

#ifdef GUNSAREHEAVY_OVERLAY
	// ADS-follower gate diagnostics — snapshot + previous-frame copy (for edge detection) + flap
	// suppression. Purely additive: read by DebugOverlay and the [ADSFOLLOW...] logger, never by
	// the real gating logic. See CameraHooks::DebugData in CameraHooks.h.
	static CameraHooks::DebugData s_adsFollowerDebug;
	static CameraHooks::DebugData s_adsFollowerDebugPrev;
	static bool  s_adsFollowerDebugPrevValid = false;

	// Flap suppression: events within kADSFollowerFlapWindowSec of the previous event belong to the
	// same "burst" — the first kADSFollowerBurstLogCap of a burst log normally, the rest are counted
	// and collapsed into one [ADSFOLLOW/FLAP] summary line once the burst goes quiet.
	static float s_adsFollowerLogClock       = 0.f;    // monotonic seconds, advanced by dt each frame
	static float s_adsFollowerLastEventTime  = -1000.f;
	static float s_adsFollowerBurstStartTime = 0.f;
	static int   s_adsFollowerBurstEventCount = 0;
	static constexpr float kADSFollowerFlapWindowSec = 0.25f;
	static constexpr int   kADSFollowerBurstLogCap    = 3;

	// Heartbeat: unconditional (not edge-triggered) periodic full-state dump, independent of
	// whether anything changed since the last frame. Edge-triggered logging alone can't
	// distinguish "the block isn't running" from "the block is running but stuck holding a gate
	// closed for a long time" — both look like silence. This closes that gap, and its own
	// presence/absence in the log directly proves whether this code path executed at all during
	// any given second, regardless of the gate-chain outcome.
	static float s_adsFollowerHeartbeatTimer = 0.f;
	static constexpr float kADSFollowerHeartbeatIntervalSec = 1.0f;

	// Returns true if this event should actually be logged, or false if it should be folded into
	// a flap-suppression burst (events arriving faster than kADSFollowerFlapWindowSec apart) —
	// flushing a single [ADSFOLLOW/FLAP] summary line once the burst goes quiet. Call site is
	// responsible for the actual F4SE::log::info(...) call so it can keep using plain fmt-style
	// arguments (matching the rest of this codebase) instead of pre-formatting a string.
	bool ShouldLogADSFollowerEvent()
	{
		const float now = s_adsFollowerLogClock;
		const float gapSinceLastEvent = now - s_adsFollowerLastEventTime;

		if (gapSinceLastEvent >= kADSFollowerFlapWindowSec) {
			// Previous burst (if any) has gone quiet — flush its suppressed tail as one summary.
			if (s_adsFollowerBurstEventCount > kADSFollowerBurstLogCap) {
				F4SE::log::info("[ADSFOLLOW/FLAP] {} events suppressed over {:.0f}ms",
					s_adsFollowerBurstEventCount - kADSFollowerBurstLogCap,
					(s_adsFollowerLastEventTime - s_adsFollowerBurstStartTime) * 1000.f);
			}
			s_adsFollowerBurstStartTime  = now;
			s_adsFollowerBurstEventCount = 0;
		}

		s_adsFollowerLastEventTime = now;
		++s_adsFollowerBurstEventCount;

		return s_adsFollowerBurstEventCount <= kADSFollowerBurstLogCap;
	}
#endif

	static float        s_currentZoomMagnification = 1.0f;
	static float        s_currentLeanRollRad = 0.0f;
	static float        s_smoothedLeanRollRad = 0.0f;
	static RE::NiNode*  s_cachedComNode = nullptr;

	// Barrel pose deviation: neutral "ready" reference (weapon-vs-camera when idle)
	// and the live pose measured relative to it, as screen-frame euler radians.
	static RE::NiMatrix3 s_neutralWeaponRelRot;
	static bool          s_neutralWeaponRelRotValid = false;
	static RE::NiPoint3  s_barrelPoseEuler{ 0.f, 0.f, 0.f };

	// Live Weapon node, refreshed each HookedRunActorUpdates call — read-only, used directly (same
	// translation unit) as the pivot for orbit-correcting camera rotation (see
	// MathUtils::OrbitAroundPivot and HookedMove1stPersonToOrigin).
	static RE::NiNode* s_currentWeaponNode = nullptr;

	inline RE::NiMatrix3 GetRenderRotationFromNode(const RE::NiMatrix3& a_nodeRot)
	{
		RE::NiMatrix3 renderRot;
		// Row 0 = -Row 2
		renderRot.entry[0].pt[0] = -a_nodeRot.entry[2].pt[0];
		renderRot.entry[0].pt[1] = -a_nodeRot.entry[2].pt[1];
		renderRot.entry[0].pt[2] = -a_nodeRot.entry[2].pt[2];

		// Row 1 = Row 1
		renderRot.entry[1].pt[0] = a_nodeRot.entry[1].pt[0];
		renderRot.entry[1].pt[1] = a_nodeRot.entry[1].pt[1];
		renderRot.entry[1].pt[2] = a_nodeRot.entry[1].pt[2];

		// Row 2 = Row 0
		renderRot.entry[2].pt[0] = a_nodeRot.entry[0].pt[0];
		renderRot.entry[2].pt[1] = a_nodeRot.entry[0].pt[1];
		renderRot.entry[2].pt[2] = a_nodeRot.entry[0].pt[2];

		return renderRot;
	}

	using Set1stPersonCameraLocationFn = void(*)(RE::NiPoint3&);
	using Move1stPersonToOriginFn = void(*)();
	using MuzzleFlashPosition3DFn = void(*)(void*, RE::TESObjectREFR*, bool);
	using RunActorUpdatesFn = void(*)(void*, float, bool);

	static Set1stPersonCameraLocationFn s_origSet1stPersonCameraLocation = nullptr;
	static Move1stPersonToOriginFn s_origMove1stPersonToOrigin = nullptr;
	static MuzzleFlashPosition3DFn s_origMuzzleFlashPosition3D = nullptr;
	static RunActorUpdatesFn s_origRunActorUpdates = nullptr;



	// ============================================================================
	//  CAMERA IDENTITY — read this before touching any comment that says "render
	//  camera," "the real camera," or "viewport" elsewhere in this file.
	//
	//  s_ptr_1stPersonCamera (REL::ID 380177, hooked via Set1stPersonCameraLocation
	//  598404 / Move1stPersonToOrigin 76526 / the muzzle-flash position hook) is a
	//  VIEWMODEL-ONLY camera. Moving it changes how the weapon/hands render on
	//  screen and nothing else — it does NOT change what the player sees of NPCs,
	//  buildings, or any other world geometry. Confirmed against GunMover (a
	//  separate, unrelated mod at ...\OTHER PPLS MODS\gunmover source code\Hooks.cpp),
	//  whose entire stated purpose is "move the arms and gun on screen only," and
	//  which hooks this exact same triad/REL::ID for that purpose while never
	//  touching the skeleton. EVERY system in this file that manipulates
	//  s_ptr_1stPersonCamera — SpeedLower, CrouchLower, RelaxedLower, Sprint, the
	//  ADS spring, ReloadADSHold, StrafeRoll, ProximityLower, JumpImpulse,
	//  LeanPositioning, LookInertia, AdrenalineJitter, WaterRaise, the sway/jitter
	//  oscillators — is therefore, by construction, confined to the viewmodel.
	//
	//  Contrast this with stanceProxy (declared right below): it is a skeleton node
	//  injected UPSTREAM of the "Camera" bone inside firstPerson3D, mirroring the
	//  node-insertion technique in UneducatedShooter (a third, separate mod — see
	//  ...\OTHER PPLS MODS\UneducatedShooter-main\src\main.cpp's CameraInserted1st/
	//  ChestInserted1st nodes, used there for lean). Moving a node upstream of
	//  "Camera" changes what the ENGINE itself derives the real, world-visible
	//  camera position from (Set1stPersonCameraLocation's a_loc parameter is
	//  computed by the engine FROM that bone) — so stanceProxy's smoothed crouch/
	//  lean motion genuinely reaches the real camera (what the player sees of the
	//  world), and the viewmodel just naturally rides along because vanilla
	//  renders firstPerson3D relative to wherever that real camera ends up. These
	//  are two different mechanisms reaching two different things — do not
	//  conflate them.
	//
	//  Worked example, confirmed by direct in-game testing: src/InstabilityLayer.cpp reads
	//  GetWeaponNodeCamRelRenderPos/GetBarrelPoseDeviation (the "Camera" bone / world-camera side)
	//  as its PRIMARY signal, specifically so it reacts to real animation-driven weapon swing
	//  (firing kick, sprint/ADS/reload pose transitions) while staying blind to purely-cosmetic
	//  viewmodel-only oscillators (FatigueOscillator's sway, WeaponDrift, AdrenalineJitter, and its
	//  own output). An earlier version instead read the weapon node relative to s_ptr_1stPersonCamera
	//  directly (a since-deleted GetWeaponRelToViewmodelCamera helper — do not re-add it without
	//  re-reading this whole paragraph first) and that measurably lost sprint/ADS sensitivity
	//  (because SprintTransition/the ADS follower/RelaxedLower actively smooth THAT camera to hide
	//  the very swing being measured) and gained spurious motion while the player stood perfectly
	//  idle (because the always-on cosmetic oscillators above all live on that camera and nowhere
	//  else).
	//
	//  Thirteen other systems (CQB Aiming, WeaponDrift, Flinch, Flinch Explosion, SpeedLower,
	//  CrouchLower, LeanPositioning, LookInertia, PitchLeveling, ProximityLower, JumpImpulse,
	//  StrafeRoll, WaterRaise) are still meant to register, though, and none of them ever reach the
	//  world-camera signal (all confirmed purely-viewmodel effects, per the system list above).
	//  InstabilityLayer.cpp resolves this WITHOUT touching s_ptr_1stPersonCamera at all: it reads
	//  each system's own GetNodeContribution-style API directly (or a small InertiaUpdate accessor
	//  for the ones with no such API of their own — WeaponDrift, Flinch, Flinch Explosion) and sums
	//  their combined delta on top of the (separately gated) world-camera delta — sidestepping the
	//  two-camera question for these systems instead of re-litigating which camera to read. The
	//  world-camera source itself is further gated to only accumulate while one of several systems
	//  that interact with the game's own animations is actively mid-effect (ClipSpeed's draw/
	//  sheathe, chamber, and reload clips independently, RelaxedLower, ReloadADSHold,
	//  SprintTransition, the ADS follower) — see InstabilityLayer.cpp's Tick() for the full
	//  writeup — read it before adding a similar feature that needs to pick one of these two
	//  cameras (or, per this precedent, sidestep the choice by reading a specific system's own
	//  contribution API directly instead).
	// ============================================================================
	static REL::Relocation<RE::NiAVObject**> s_ptr_1stPersonCamera{ REL::ID(380177) };

	static constexpr const char* kStanceProxyName = "GunsAreHeavy_StanceProxy";

	inline float GetEngineDeltaTime() {
		static REL::Relocation<float*> s_deltaTime(REL::ID(1013228));
		return *s_deltaTime;
	}

	// ============================================================================
	//  OVERLAY SCREEN-LOCK CORRECTION  (persistent)
	//
	//  The vignette quad sits ~30 units in FRONT of the viewmodel camera (see the
	//  CAMERA IDENTITY note above s_ptr_1stPersonCamera), so when the mod
	//  rotates/translates it to fake viewmodel motion, that forward point pivots
	//  like a barrel tip -> the ring "follows the weapon" (a POSITION swing, not
	//  an orientation roll, so world.rotate can't touch it).
	//
	//  Same pivot problem the fire-node compensation solves for the muzzle, but the
	//  muzzle's local frame is camera-aligned (its bone) while the overlay's is not
	//  (ScaleHelper), so the local-frame form there inverts the overlay's translation.
	//  Instead, do the pivot against the viewmodel camera's ACTUAL transform (no
	//  frame assumption): keep each geom at a CONSTANT position in the camera frame.
	//      offset = camR_orig^T * (geom.world.translate - camT_orig)
	//      each frame: geom.world.translate = camT_new + camR_new * offset
	//  This tracks the camera's translation AND rotation, killing the swing. It reduces
	//  to the confirmed-good -A when the camera only translates (camT carries -A), and
	//  is facing-independent because it uses the camera's real rotation. Orientation is
	//  left alone (radial vignette is roll-symmetric).
	//  
	//  To support Gas Masks of the Wasteland (GMOTW) and other third-party mods, we
	//  recursively traverse the 1st-person skeleton tree and apply this correction to
	//  any geometry that has a name or ancestor containing "overlay" or "vignette".
	// ============================================================================
	static float           s_lockBaseTanHalfFOV  = 0.577f; // base tan(FOV_v/2) at rest
	static float           s_lockBaseForwardDist = 32.0f;  // vignette forward dist at rest, captured per overlay
	static bool            s_fovStable           = false;  // true when FOV isn't mid-transition this frame — see the `stable` computation in HookedMove1stPersonToOrigin
	static RE::NiPoint3    s_origCamT{ FLT_MAX, FLT_MAX, FLT_MAX };
	static RE::NiMatrix3   s_origCamR;

	inline bool CaseInsensitiveContains(const char* a_str, const char* a_pattern)
	{
		if (!a_str || !a_pattern) return false;
		
		const size_t patternLen = std::strlen(a_pattern);
		if (patternLen == 0) return true;

		const size_t strLen = std::strlen(a_str);
		if (strLen < patternLen) return false;

		for (size_t i = 0; i <= strLen - patternLen; ++i) {
			bool match = true;
			for (size_t j = 0; j < patternLen; ++j) {
				char c1 = static_cast<char>(std::tolower(static_cast<unsigned char>(a_str[i + j])));
				char c2 = static_cast<char>(std::tolower(static_cast<unsigned char>(a_pattern[j])));
				if (c1 != c2) {
					match = false;
					break;
				}
			}
			if (match) return true;
		}
		return false;
	}

	static bool IsOverlayNode(RE::NiAVObject* a_obj)
	{
		if (!a_obj) return false;
		const char* name = a_obj->name.c_str();
		if (!name) return false;

		if (CaseInsensitiveContains(name, "overlay") || 
		    CaseInsensitiveContains(name, "vignette") ||
		    CaseInsensitiveContains(name, "HandRefraction")) {
			return true;
		}

		if (CaseInsensitiveContains(name, "Blood") ||
		    CaseInsensitiveContains(name, "Dirt") ||
		    CaseInsensitiveContains(name, "Dust") ||
		    CaseInsensitiveContains(name, "Snow")) {
			
			// Safety check: verify it is attached under the Camera node to prevent matching weapon parts
			RE::NiAVObject* cur = a_obj;
			while (cur) {
				const char* curName = cur->name.c_str();
				if (curName && (std::strcmp(curName, "Camera") == 0)) {
					return true;
				}
				cur = cur->parent;
			}
		}

		return false;
	}

	static void ProcessOverlaysRecursive(RE::NiAVObject* a_obj, const RE::NiMatrix3& a_camR, const RE::NiPoint3& a_camT, const RE::NiMatrix3& a_origCamRT, const RE::NiPoint3& a_origCamT, float a_zoomFactor, bool a_isOverlayAncestor, bool a_isGunsAreHeavyVignette)
	{
		if (!a_obj) return;

		bool isOverlay = a_isOverlayAncestor;
		bool isVig = a_isGunsAreHeavyVignette;

		if (!isOverlay) {
			isOverlay = IsOverlayNode(a_obj);
		}

		const char* name = a_obj->name.c_str();
		if (name) {
			// Always identify if this specific node or its ancestors represent our vignette overlay
			if (CaseInsensitiveContains(name, "AnimInertia_Vignette")) {
				isVig = true;
			}
		}

		if (isOverlay && a_obj->IsGeometry()) {
			// Calculate the geometry's rest offset relative to the original camera position/rotation
			const RE::NiPoint3 rel = {
				a_obj->world.translate.x - a_origCamT.x,
				a_obj->world.translate.y - a_origCamT.y,
				a_obj->world.translate.z - a_origCamT.z
			};

			// Project geometry's current world transform into the original camera's local frame
			RE::NiPoint3 localOffset = MathUtils::VecMatMul(rel, a_origCamRT);
			RE::NiMatrix3 localRot   = MathUtils::MatMul(a_obj->world.rotate, a_origCamRT);
			float localScale         = a_obj->world.scale;

			// Only apply FOV zoom factor to our own vignette overlay.
			// Modded overlays (like GMOTW) are excluded (activeZoom = 1.0f).
			const float activeZoom = isVig ? a_zoomFactor : 1.0f;

			// Distance-compensated zoom for scale: maintains identical screen-space coverage
			// even when the overlay moves forward/backward during ADS (scope pushes it from
			// ~32 to ~63 units). Formula: scaleZoom = (curDist/baseDist) × (curTanHalf/baseTanHalf).
			// Equivalent to activeZoom × (localOffset.x / s_lockBaseForwardDist). This term is
			// mathematically required in ALL states, including CQB: CQB forces the camera FOV back
			// to hipfire but does NOT undo the ADS weapon-raise pose, so the vignette node stays
			// physically shifted forward — without this term's distance ratio, the node would sit
			// farther from the camera at its base (unscaled) size and read as visibly SMALLER than
			// genuine hipfire, not matching it.
			float scaleZoom = activeZoom;
			if (isVig && localOffset.x > 0.001f) {
				// Capture the natural forward distance ONLY while genuinely not-ADS at all — CQB
				// overrides FOV back to hipfire but never lowers the weapon, so the node stays
				// physically shifted forward the entire CQB hold, and a sustained-stability streak
				// (not a single-frame delta) guards against natural view-sway jitter falsely
				// reading as "settled" for one lucky frame.
				static float s_prevVigForwardDist  = -1.0f;
				static int   s_vigDistStableStreak = 0;
				const bool trueNotAiming = !RaiseSuppression::IsADSActive();
				const bool frameStable   = s_prevVigForwardDist >= 0.0f
					&& std::abs(localOffset.x - s_prevVigForwardDist) < 0.25f;
				s_prevVigForwardDist = localOffset.x;

				if (trueNotAiming && frameStable) {
					++s_vigDistStableStreak;
				} else {
					s_vigDistStableStreak = 0;
				}

				constexpr int kRequiredStableFrames = 10; // ~0.15s at 60fps
				if (a_zoomFactor >= 0.95f && s_fovStable && s_vigDistStableStreak >= kRequiredStableFrames) {
					s_lockBaseForwardDist = localOffset.x;
				}

				// Apply the distance-ratio term ONLY while actually ADS or CQB — the ONE scenario
				// this compensation exists for (the scope pushing the node forward). Outside that,
				// e.g. a flinch/hit-reaction moving the node for unrelated reasons, this term must
				// not run at all — applying it there would "compensate" for motion that was never
				// an ADS zoom shift, dragging localOffset.x/scaleZoom toward zero and collapsing
				// the vignette. The baseline capture above stays unconditional (it only fires at a
				// verified-at-rest moment either way); only the term's application is gated here.
				const bool applyDistanceCompensation = RaiseSuppression::IsADSActive() || CQBAiming::IsActive();
				if (applyDistanceCompensation && s_lockBaseForwardDist > 0.001f) {
					scaleZoom = activeZoom * (localOffset.x / s_lockBaseForwardDist);
				} else if (s_lockBaseForwardDist > 0.001f) {
					// Outside ADS/CQB, pin the vignette's actual DEPTH (localOffset.x — not just its
					// scale, already pinned via activeZoom above) to the known rest distance too.
					// The vignette is meant to be a fixed screen-space overlay, not something
					// rigidly riding along with the weapon's own pose animation (e.g. a post-ADS
					// relax/lower settle), so its depth must stay fixed at rest whenever we're not
					// actively compensating for a real ADS zoom shift.
					localOffset.x = s_lockBaseForwardDist;
				}
			}

			// Scale the lateral offsets by distance-corrected zoom to maintain screenspace position.
			localOffset.y *= scaleZoom;
			localOffset.z *= scaleZoom;

			// Project the local frame back into the modified viewmodel camera's world space
			const RE::NiPoint3 w = MathUtils::VecMatMul(localOffset, a_camR);
			a_obj->world.translate = { a_camT.x + w.x, a_camT.y + w.y, a_camT.z + w.z };
			a_obj->world.rotate    = MathUtils::MatMul(localRot, a_camR);
			a_obj->world.scale     = localScale * scaleZoom;
		}

		if (auto* node = a_obj->IsNode()) {
			for (auto& childPtr : node->children) {
				if (auto* child = childPtr.get()) {
					ProcessOverlaysRecursive(child, a_camR, a_camT, a_origCamRT, a_origCamT, a_zoomFactor, isOverlay, isVig);
				}
			}
		}
	}

	static void ApplyScreenLock(RE::PlayerCharacter* a_player)
	{
		if (!a_player || !a_player->firstPerson3D) return;
		auto* root = a_player->firstPerson3D.get();
		if (!root) return;

		auto* cam = *s_ptr_1stPersonCamera;
		if (!cam) return;

		if (s_origCamT.x == FLT_MAX) return;

		const RE::NiMatrix3& camR = cam->world.rotate;
		const RE::NiPoint3&  camT = cam->world.translate;

		auto* niCam = reinterpret_cast<RE::NiCamera*>(cam);

		float zoomFactor = 1.0f;
		float currentTanHalfFOV = 0.577f;
		if (niCam && niCam->frustum.fNear > 0.001f && s_lockBaseTanHalfFOV > 0.001f) {
			currentTanHalfFOV = niCam->frustum.fTop / niCam->frustum.fNear;
			zoomFactor = currentTanHalfFOV / s_lockBaseTanHalfFOV;
			s_currentZoomMagnification = (currentTanHalfFOV > 0.001f) ? (s_lockBaseTanHalfFOV / currentTanHalfFOV) : 1.0f;
			zoomFactor = std::clamp(zoomFactor, 0.001f, 2.0f);
		}

		RE::NiMatrix3 origCamRT = MathUtils::MatTranspose(s_origCamR);

		ProcessOverlaysRecursive(root, camR, camT, origCamRT, s_origCamT, zoomFactor, false, false);
	}

	void HookedSet1stPersonCameraLocation(RE::NiPoint3& a_loc)
	{
		s_origCamT = a_loc; // Save original camera location — read by ApplyScreenLock.

		// s_procTranslate (the combined viewmodel-only translate from every
		// GetProceduralTransform contributor — SpeedLower, CrouchLower, StrafeRoll,
		// ProximityLower, RelaxedLower's rotation partner, JumpImpulse, LookInertia, sway,
		// Sprint hold, ReloadADSHold, WaterRaise, AdrenalineJitter) is deliberately NOT
		// applied here. This function runs before HookedMove1stPersonToOrigin refreshes
		// s_origCamR for the frame, so reprojecting a translation through it here would use
		// a one-hook-call-stale rotation — confirmed in-game as the source of a look/lean
		// ADS-reload-hold jitter (up to ~0.86 units/frame error, scaling with s_procTranslate's
		// magnitude and the camera's angular velocity). s_procTranslate is instead folded into
		// HookedMove1stPersonToOrigin's combinedTrans, which already reprojects through a
		// same-call, fresh s_origCamR — see that function.
		if (s_origSet1stPersonCameraLocation)
			s_origSet1stPersonCameraLocation(a_loc);
	}

	void HookedMove1stPersonToOrigin()
	{
		if (s_origMove1stPersonToOrigin)
			s_origMove1stPersonToOrigin();

		// Smooth the ADS FOV zoom toward vanilla's own fovAdjustTarget, in sync with the ADS
		// position/rotation spring (shares InertiaUpdate::GetADSKScale()). Runs before the
		// natural-FOV-base tracking / frustum read below so the smoothed value is what this
		// frame's render actually sees.
		FovSmoothing::Tick(GetEngineDeltaTime());

		if (*s_ptr_1stPersonCamera) {
			// Save original rotation — the FRESH rotation for this frame (vanilla's own
			// Move1stPersonToOrigin, called just above, has already updated it). All translation
			// channels below (adsTrans, relaxedTrans, s_procTranslate) are deliberately reprojected
			// through THIS same-call value rather than a cached one from elsewhere in the frame —
			// see s_procTranslate's comment in HookedSet1stPersonCameraLocation for why that matters.
			s_origCamR = (*s_ptr_1stPersonCamera)->world.rotate;

			// Retrieve and apply ADS & RelaxedLower translation offset to the viewmodel camera.
			// Suppressed during camera override. Applied BEFORE both the legacy and orbited
			// rotation composition below — RelaxedLower's rotation deliberately stays off the orbit
			// path (see InertiaUpdate::GetProceduralTransform's exclusion comment: it measures a
			// live pose delta and applies a tightly coupled rotation+translation hold-then-release
			// illusion as one unit, same architecture as SprintTransition, which is excluded for the
			// same reason), so this channel is unaffected by OrbitAroundPivot and stays in its
			// original position.
			RE::NiPoint3 adsTrans{ 0.f, 0.f, 0.f };
			RE::NiPoint3 adsRot{ 0.f, 0.f, 0.f };
			InertiaUpdate::GetADSSpringOffset(adsTrans, adsRot);

			RE::NiPoint3 relaxedTrans{ 0.f, 0.f, 0.f };
			RE::NiMatrix3 relaxedRot;
			relaxedRot.MakeIdentity();
			RelaxedLower::GetNodeContribution(relaxedTrans, relaxedRot);

			// s_procTranslate (SpeedLower, CrouchLower, StrafeRoll, ProximityLower, JumpImpulse,
			// LookInertia, sway, Sprint hold, ReloadADSHold, WaterRaise, AdrenalineJitter — see
			// GetProceduralTransform) is folded in here specifically so it shares this same-call,
			// fresh s_origCamR instead of the stale one HookedSet1stPersonCameraLocation used to
			// read — that mismatch was the confirmed source of the look/lean ADS-reload-hold jitter.
			RE::NiPoint3 combinedTrans = adsTrans + relaxedTrans + s_procTranslate;

			// CQB Aiming's rotation is folded into the PROJECTION matrix here, not into the local
			// vector above (three attempts at pre-rotating the local vector — see
			// InertiaUpdate::GetProceduralTransform's note at the reverted call site — were all
			// confirmed in-game wrong, the last producing a visible orbit as roll changed). The
			// camera RENDERS rolled by cqbRot (it's part of finalProc, applied to world.rotate
			// further below), but this translate was being projected via s_origCamR alone — the
			// camera's real, un-rolled current orientation — so on screen (as seen through the
			// rolled render) a "straight" world-space move appeared skewed by the roll amount.
			// Prepending cqbRot onto s_origCamR (same "camera-local, on top of the real view"
			// composition already used for Sprint's rotation just below) makes this projection match
			// what the camera actually renders as. A local copy — s_origCamR itself is read again
			// further below for the legacy/orbit rotation composition and must stay un-rolled there.
			RE::NiPoint3  cqbTransUnused{ 0.f, 0.f, 0.f };
			RE::NiMatrix3 cqbRot;
			cqbRot.MakeIdentity();
			CQBAiming::GetNodeContribution(cqbTransUnused, cqbRot);
			const RE::NiMatrix3 camRotForTrans = MathUtils::MatMul(cqbRot, s_origCamR);

			if (MathUtils::LenSq(combinedTrans) > 1e-6f && !AnimEventHook::IsIncapacitated()) {
				RE::NiPoint3 transTranslateGame = { combinedTrans.y, combinedTrans.z, combinedTrans.x };
				RE::NiPoint3 transAdjustWorld = MathUtils::VecMatMul(transTranslateGame, camRotForTrans);

				(*s_ptr_1stPersonCamera)->world.translate.x -= transAdjustWorld.x;
				(*s_ptr_1stPersonCamera)->world.translate.y -= transAdjustWorld.y;
				(*s_ptr_1stPersonCamera)->world.translate.z -= transAdjustWorld.z;
			}

			// Apply Procedural Rotation to the Viewhands Render Pass (legacy: camera-pivot —
			// Sprint, ADS, Stance, and RelaxedLower only; every other rotation source orbits
			// instead, see below).
			RE::NiMatrix3 origRot = (*s_ptr_1stPersonCamera)->world.rotate;

			// Sprint hold rotation. S is measured directly in the render-camera frame, so we prepend
			// it on the left of origRot as a camera-local rotation. No conjugation is needed,
			// which keeps it heading-independent.
			RE::NiMatrix3 finalProc = s_procRotate;
			if (SprintTransition::IsTracking() || SprintTransition::IsExiting()) {
				RE::NiMatrix3 S;
				InertiaUpdate::GetSprintRotation(S);
				finalProc = MathUtils::MatMul(S, finalProc);
			}
			// Reload-ADS-hold rotation — same "own multiplicand, camera-local" treatment as Sprint
			// (see InertiaUpdate::GetOrbitedRotation's exclusion comment): applied defensively so
			// an (in-practice-impossible) overlap with Sprint composes rather than silently drops one.
			RE::NiPoint3 reloadHoldPosDelta{ 0.f, 0.f, 0.f };
			if (ReloadADSHold::IsActive() || ReloadADSHold::IsExiting()) {
				RE::NiMatrix3 R;
				InertiaUpdate::GetReloadHoldRotation(R);
				finalProc = MathUtils::MatMul(R, finalProc);

				// camComp (see ReloadADSHold.cpp) bakes a constant translation into the weapon's
				// held offset to cancel the LATERAL/VERTICAL component of the engine's ADS<->hipfire
				// anchor-swap teleport — negligible for irons, up to tens of units for reflex sights
				// (the depth/forward component is deliberately NOT included here — see
				// ReloadADSHold.cpp's RemoveDepthComponent/"full depth cancellation": that axis is
				// left uncancelled so the camera dollies forward at the true anchor-swap depth,
				// getting the arms out of the sight picture on scopes, instead of being held back
				// and needing a synthetic push here). Rotating the camera about its own eye (the
				// plain composition above) sweeps anything offset from that eye through an arc
				// proportional to the offset — invisible for irons, but visible sway for reflex
				// sights since negRot never fully suppresses rotation (see kReloadHold_SustainFrac).
				// Compensate by pivoting JUST an extra position correction around a point offset from
				// the camera by camComp's (depth-excluded) world-space vector — NOT the real Weapon
				// node (that's the general orbit path below, which RelaxedLower/SprintTransition
				// already proved breaks the pose-delta hold-then-release coupling ReloadADSHold
				// shares with them if their rotation is split onto it). The rotation composition
				// (finalProc, above) is intentionally untouched by this — only an extra
				// camera-position correction is folded in below so the camComp lever arm doesn't
				// sweep. The depth dolly itself needs no equivalent pivot correction here: it flows
				// through the ordinary transDev->appliedTrans->s_procTranslate legacy-translate path
				// above (reprojected fresh through s_origCamR every frame, same as adsTrans/
				// relaxedTrans), and the camera's real position now tracks the true anchor-swap depth
				// directly rather than being held back by a virtual pivot offset.
				RE::NiPoint3 camCompWorldOffset;
				ReloadADSHold::GetCamCompWorldOffset(camCompWorldOffset);
				const float camCompMagSq = MathUtils::LenSq(camCompWorldOffset);
				if (camCompMagSq > 1e-6f) {
					const RE::NiPoint3 camPos = (*s_ptr_1stPersonCamera)->world.translate;
					const RE::NiPoint3 pivot  = camPos - camCompWorldOffset; // sign confirmed empirically in-game
					RE::NiPoint3  reloadNewPos;
					RE::NiMatrix3 reloadNewRotUnused;
					MathUtils::OrbitAroundPivot(camPos, origRot, R, pivot, reloadNewPos, reloadNewRotUnused);
					reloadHoldPosDelta = reloadNewPos - camPos;
				}
			}

			// Orbited rotation (recoil, Flinch, Explosion, FatigueOscillator sway, WeaponDrift,
			// SpeedLower, CrouchLower, StrafeRoll, ProximityLower, JumpImpulse, LeanPositioning,
			// LookInertia, AdrenalineJitter — see InertiaUpdate::GetOrbitedRotation for the full
			// membership and exclusions; ADS/Sprint/RelaxedLower/Stance are NOT here, see above):
			// instead of composing camera-local like the legacy path (which pivots around the
			// camera's own eye and makes the weapon visibly arc across the screen), orbit the
			// camera around the real, live "Weapon" node position — a point that this mod never
			// writes — so the weapon appears to spin about ITSELF. See MathUtils::OrbitAroundPivot
			// for the derivation (note it applies rotDelta on the RIGHT/camera-local, not left, for
			// heading-independence). When no weapon node is resolved (e.g. sheathed), pivot ==
			// camPos, which makes OrbitAroundPivot degenerate to a plain in-place (position-
			// unchanged) rotation.
			//
			// Computed against origRot (the untouched, pre-legacy rotation), NOT against a camera
			// that already has the legacy rotation baked in. Every orbited system's pivot-relative
			// lever arm is derived from this camRot input (see MathUtils::OrbitAroundPivot's
			// relLocal), so if the fast-changing legacy rotation (ADS in particular, which swings
			// hardest right at sightedStateEnter/sightedStateExit) were baked in first, it would
			// distort the orbited systems' geometry and desync their blending from the ADS
			// transition — confirmed in-game as a visible snap at those two events when ADS was
			// briefly folded into this pre-orbit rotation.
			RE::NiMatrix3 orbitedRot;
			InertiaUpdate::GetOrbitedRotation(orbitedRot);

			// CQB Aiming: an earlier attempt here conjugated orbitedRot by cqbRot (A*B*A^-1) while
			// leaving cqbRot untouched in finalProc below — confirmed in-game still wrong. Re-deriving
			// algebraically: with cqbRot present in BOTH finalProc and the conjugation, the two don't
			// cancel (they're separated by near-identity strafe/relaxed/ads terms), so cqbRot ends up
			// applied roughly TWICE — a real bug in that attempt, not just an ineffective one.
			//
			// This instead follows the SAME pattern already confirmed correct for the translate fix
			// just above (augment the PROJECTION/reference matrix with cqbRot, rather than
			// pre/post-multiplying the delta or output): feed OrbitAroundPivot a camRot that already
			// includes cqbRot, so both its rotation term (outCamRot = MatMul(rotDelta, camRot)) and
			// its position/lever-arm term treat "camera-local, as if identity" as CQB's tilted frame
			// instead of true identity. rotDelta (orbitedRot) itself stays untouched and small — this
			// only changes the REFERENCE frame it's expressed against, not its own magnitude, so it
			// can't reproduce the unbounded position-drift bug documented for feeding a LARGE rotDelta
			// directly (ReloadADSHold's orbit-pivot dead end): drift there came from rotDelta's own
			// size, and rotDelta isn't touched here.
			//
			// This DOES touch origRot, which this file's own comment on the call below warns against
			// for a different, narrower reason (ADS's FAST-CHANGING legacy rotation baked in here
			// desynced the orbited systems' blending right at sightedStateEnter/Exit, seen as a visible
			// snap). CQB's rotation is spring-driven and changes smoothly rather than snapping at an
			// animation event, so that specific failure mode is less likely to apply — but this is a
			// genuine, not-fully-proven risk; watch for any snap/distortion at ADS transitions in
			// addition to checking whether the lag now tracks CQB's tilt.
			// CQB Aiming's own camComp (anchor-swap/depth-cancellation compensation) is folded into
			// CQBAiming::GetNodeContribution()'s translate directly (see CQBAiming.cpp's
			// UpdateCamComp/GetNodeContribution) and flows through the ordinary combinedTrans/
			// legacy-translate path above (cqbTransUnused is discarded here on purpose — see that
			// variable's own comment — but InertiaUpdate::GetProceduralTransform's call to the same
			// function DOES consume the translate). A standalone world-space camera-position
			// correction (bypassing combinedTrans, via a plain subtract or MathUtils::OrbitAroundPivot)
			// was also tried and got the positioning wrong both times — confirmed in-game.
			const RE::NiMatrix3 origRotWithCqb = MathUtils::MatMul(cqbRot, origRot);

			const RE::NiPoint3 weaponPivot = s_currentWeaponNode
				? s_currentWeaponNode->world.translate
				: (*s_ptr_1stPersonCamera)->world.translate;
			RE::NiPoint3 newCamPos;
			RE::NiMatrix3 newCamRot;
			MathUtils::OrbitAroundPivot(
				(*s_ptr_1stPersonCamera)->world.translate,
				origRotWithCqb,
				orbitedRot, weaponPivot,
				newCamPos, newCamRot);

			// Legacy rotation applied LAST, on top of the orbit result — keeps ADS/Sprint/
			// RelaxedLower out of the pivot-coupled math entirely (preserving their correct
			// in-place handedness) while no longer distorting the orbited systems' reference frame.
			// reloadHoldPosDelta (see above) is the ReloadADSHold camComp-sway compensation — added
			// on top of the orbited-set translate, zero whenever ReloadADSHold isn't active/exiting
			// or camComp is negligible (irons).
			//
			// CQB Aiming's rotation was experimentally moved here (conjugated around newCamRot,
			// instead of living in finalProc alongside ADS/Sprint/RelaxedLower) to try to make
			// LookInertia's lag track CQB's tilted axes — confirmed in-game WORSE: it broke ordinary
			// look-tracking, the viewmodel sliding off-axis from camera movement generally, not just
			// under CQB. Reverted back to the known-good arrangement (cqbRot composed inside
			// GetProceduralTransform's legacy a_rotate, see InertiaUpdate.cpp). The
			// LookInertia-lag-vs-CQB-tilt mismatch this was meant to fix remains unresolved — do not
			// retry a rotation-composition-reorder variant here without new information (same
			// precedent as ReloadADSHold's orbit-pivot dead end: this pipeline has bitten the project
			// before on exactly this kind of change).
			(*s_ptr_1stPersonCamera)->world.translate = newCamPos + reloadHoldPosDelta;
			(*s_ptr_1stPersonCamera)->world.rotate    = MathUtils::MatMul(finalProc, newCamRot);
		}

		// Update natural-FOV base independently of ADS state.
		// FO4's first-person PlayerCamera state stays kFirstPerson for the entire ADS hold
		// (there is no distinct iron-sights camera mode like Skyrim's), so camera state
		// alone cannot distinguish "resting" from "steady, fully zoomed" — both look
		// identical (kFirstPerson + stable FOV). The old heuristic ("newFOV >= base*0.85",
		// a self-referential ratio against the CURRENT base) also fails: it's a one-way
		// ratchet, so raising the viewmodel FOV via the console `fov` command (e.g.
		// "fov 120 90") correctly ratchets the base up, but lowering it back afterward can
		// never satisfy the ratio against that now-inflated base, leaving the base (and every
		// derived zoom magnification) stuck permanently high.
		//
		// Use the project's real ADS ground truth instead: RaiseSuppression::IsADSActive(),
		// driven by the sightedStateEnter/sightedStateExit animation events (see
		// AnimEventHook.cpp), which is true only for an actual ADS hold — independent of
		// weapon-drawn state and of the FOV value itself. Any stable, non-ADS reading is by
		// definition the true resting FOV, so it can resync the base unconditionally in
		// either direction, whether or not the weapon happens to be drawn at the time.
		if (*s_ptr_1stPersonCamera) {
			auto* niCam = reinterpret_cast<RE::NiCamera*>(*s_ptr_1stPersonCamera);
			if (niCam && niCam->frustum.fNear > 0.001f) {
				const float newFOV = niCam->frustum.fTop / niCam->frustum.fNear;

				static float s_prevFrameFOV = 0.f;
				const float fovDelta = std::abs(newFOV - s_prevFrameFOV);
				s_prevFrameFOV = newFOV;

				const bool stable   = fovDelta < 0.004f; // not mid-animation; 0.008 was too loose (early scope frames ~0.006–0.007 slipped through)
				s_fovStable = stable; // read by ProcessOverlaysRecursive's forward-dist recapture gate below

				// CQB Aiming forces the live FOV back to hipfire (FovSmoothing.cpp) without ever
				// exiting ADS state, so RaiseSuppression::IsADSActive() alone never lets this base
				// resync during a CQB hold — meaning a stale/wrong base captured before CQB engaged
				// has no way to correct itself for the rest of the hold, which is what left the
				// vignette's screen-lock zoom keyed to the scoped framing after toggling CQB on.
				// Trust a settled (stable == true) CQB-forced-hipfire read the same way a genuine
				// non-ADS read is trusted, gated on FovSmoothing having captured a real hipfire
				// sample this session (IsHipfireFovValid()) so an early/pre-capture CQB toggle can't
				// resync against an unset value.
				const bool notAiming = !RaiseSuppression::IsADSActive()
					|| (CQBAiming::IsActive() && FovSmoothing::IsHipfireFovValid());

				// Sustained-stability requirement, gated on notAiming for the accumulation itself,
				// not just the final resync check — FOV reads equally "stable" (small frame-to-frame
				// delta) while steadily held at full ADS zoom as it does genuinely at rest, so a
				// streak that ignores aiming state free-runs during any steady ADS hold and
				// instantly satisfies the threshold the moment aiming ends, rebaselining against the
				// still-zoomed value.
				//
				// Stability is measured as real elapsed seconds (not a frame count, so it isn't
				// frame-rate-dependent), and the resync is a ONE-SHOT capture — taken once, then
				// latched until the next active-aiming period re-arms it — rather than a continuous
				// re-lock. A continuous re-lock would force this base to match the live FOV every
				// frame for as long as the streak holds, making zoomFactor (current/base) trivially
				// exactly 1.0 for the remainder of the settle even though the FOV spring's long
				// exponential tail is still genuinely converging — a one-shot capture instead lets
				// the ratio keep reading the real, still-converging value all the way to the end.
				static float s_fovStableElapsed = 0.f;
				static bool  s_fovBaseCaptured   = false;
				if (stable && notAiming) {
					s_fovStableElapsed += GetEngineDeltaTime();
				} else {
					s_fovStableElapsed = 0.f;
				}
				if (!notAiming) {
					s_fovBaseCaptured = false; // re-arm for the next rest period once aiming resumes
				}

				constexpr float kRequiredFovStableSeconds = 1.0f; // comfortably past the FOV spring's real settle time
				if (!s_fovBaseCaptured && s_fovStableElapsed >= kRequiredFovStableSeconds) {
					s_lockBaseTanHalfFOV = newFOV;
					s_fovBaseCaptured = true;
				}
			}
		}

		// Screen-lock the camera-attached overlay against the procedural delta.
		// Runs after the viewmodel camera is finalized; modifies overlay geom WORLD,
		// so the diagnostic below logs the CORRECTED geometry transform.
		ApplyScreenLock(RE::PlayerCharacter::GetSingleton());
	}

	void HookedPosition3D(void* a_muz, RE::TESObjectREFR* a_ref, bool a_updateNode)
	{
		if (s_origMuzzleFlashPosition3D)
			s_origMuzzleFlashPosition3D(a_muz, a_ref, a_updateNode);

		if (a_muz) {
			// MUZZLE FLASH CORRECTION:
			// Realigns the visible muzzle flash to account for the proxy bone's offset
			RE::NiNode* muzNode = *reinterpret_cast<RE::NiNode**>(reinterpret_cast<std::uintptr_t>(a_muz) + 0x10);
			if (muzNode) {
				muzNode->local.translate.x -= s_fireNodeAdjustDiff.x;
				muzNode->local.translate.y -= s_fireNodeAdjustDiff.y;
				muzNode->local.translate.z -= s_fireNodeAdjustDiff.z;
			}
		}
	}

	// ============================================================================
	//  STANCE COMPONENT ISOLATION
	//
	//  The stance follower negates the Camera bone's stance motion so the spring can re-apply it
	//  smoothly. It must cancel ONLY stance motion: everything else the animator does to that bone
	//  — reload, jump, draw, sheathe, idle sway — has to pass through untouched. Driving the bone
	//  to an absolute rest pose cancels all of it indiscriminately, so the two stance sources are
	//  separated instead:
	//
	//  LEAN — lives entirely in Uneducated Shooter's CameraInserted1st node, plus s_bodyLeanOffset
	//    on the third-person side. Exactly separable, and therefore never gated: recompose the
	//    chain with that one node forced to its rest transform and the result is "the bone, with
	//    the lean removed but every animation still present". The difference between the two poses
	//    is the lean and nothing else, because a reload appears identically in both and cancels.
	//
	//  CROUCH — shares the Camera bone's own local translate with every other animation, so it is
	//    not separable by source. It is separated in TIME instead, the way the ADS follower gates
	//    on sightedStateEnter/Exit: a window opens when player->stance flips and lasts exactly
	//    TransitionTuning::Stance::kCrouchTransitionSec (vanilla's flat 0.25s transition). Inside the window the crouch
	//    offset accumulates; outside it, it is frozen, which is what lets a reload while crouched
	//    move the camera freely. At the window close the offset is snapped to an exact multiple of
	//    the learned crouch vector, so nothing an animation happened to be doing during the window
	//    can be baked in permanently.
	//
	//  BODY DISPLACEMENT — UES's lean does not merely rotate the view, it physically moves the
	//    player: data.location slides by exactly -s_bodyLeanOffset (confirmed at 10 and 60 degrees
	//    in both lean styles) and the world camera rides along with it. That displacement appears
	//    nowhere in firstPerson3D, so it is read straight off UES's third-person CameraInserted
	//    node — it is the only visibility we have into it.
	// ============================================================================

	// UES's third-person "CameraInserted" node and its lateral, which is the body displacement.
	static RE::NiNode*   s_camInserted3P = nullptr;
	static RE::NiPoint3  s_bodyLeanOffset{ 0.f, 0.f, 0.f };

	// The Camera bone's standing rest pose in the stance proxy's own frame. Its value is only used
	// by the upward self-heal below; its real job is to establish that "no crouch offset" means
	// "standing", which is the basis s_crouchNeg is measured against, and to gate the negation off
	// entirely until that basis exists.
	static RE::NiPoint3  s_stanceRestPos{ 0.f, 0.f, 0.f };
	static bool          s_stanceRestValid = false;

	static RE::NiPoint3  s_leanRestT{ 0.f, 0.f, 0.f };
	static RE::NiMatrix3 s_leanRestR;
	static bool          s_leanRestValid = false;

	// Rest capture must see the bone hold still, not merely see the stance flag say "standing".
	// Rest-recapture guards live in TransitionTuning::Stance (kRestStableFrames / kRestHealZ).
	static RE::NiPoint3    s_stanceRestProbePos{ FLT_MAX, FLT_MAX, FLT_MAX };
	static int             s_stanceRestStillFrames = 0;

	// Crouch: the offset currently being suppressed, and the bone displacement standing -> crouched.
	static RE::NiPoint3  s_crouchNeg{ 0.f, 0.f, 0.f };
	static RE::NiPoint3  s_crouchVec{ 0.f, 0.f, 0.f };
	static bool          s_crouchVecValid = false;

	static bool          s_crouchWindowOpen = false;
	static float         s_crouchWindowTimer = 0.f;
	static std::uint32_t s_prevStance = 0;
	static bool          s_prevStanceValid = false;
	static RE::NiPoint3  s_prevNoLeanPos{ 0.f, 0.f, 0.f };
	static bool          s_prevNoLeanValid = false;

	// Vanilla's crouch transition is a flat 0.25s of ANIMATION, so the window is simply that long —
	// but the accumulator advances in animation-time (dt * animationMult), not wall-clock time, so
	// a slowed graph (e.g. RelaxedLower's GunDown pose) still gets the full transition observed
	// before the window closes. A settle heuristic was tried first and is strictly worse: it has to
	// infer a duration the game already fixes, and it cannot tell "the bone stopped because the
	// crouch finished" from "the bone stopped because nothing is animating" — fragile exactly when
	// something else IS animating the camera mid-transition. Value lives in
	// TransitionTuning::Stance::kCrouchTransitionSec.

	// The full-negation transform from the previous frame. Differencing it gives this frame's
	// stance-only camera delta, which is what the follower spring consumes.
	static RE::NiPoint3  s_prevNegTrans{ 0.f, 0.f, 0.f };
	static RE::NiPoint3  s_prevNegEuler{ 0.f, 0.f, 0.f };
	static bool          s_prevNegValid = false;

	// The Camera bone's SMOOTHED stance displacement (crouch + lean + body-lean, as eased by the
	// stance follower spring), in WORLD space — i.e. the stance component cameraNode->world actually
	// exhibits after the stanceProxy is applied. ReloadADSHold subtracts this from the Camera-bone
	// position it uses for its anchor-swap compensation (camComp) so body motion the weapon SHARES
	// cancels instead of being negated as a viewmodel drift, and the weapon eases with the follower
	// spring rather than snapping with the vanilla stance. Unlike a raw body bone (COM/Chest), this
	// signal excludes the reload animation by construction (see the stance block). 0 when stance isn't
	// valid -> ReloadADSHold falls back to raw camera (v1). Written each frame in the stance block,
	// which now runs BEFORE ReloadADSHold::Update (it was moved above the if (weaponNode) block), so
	// Update reads THIS frame's value — the earlier ordering (written after Update) left a one-frame
	// stance lag that showed as viewmodel jitter when crouching during an ADS reload.
	static RE::NiPoint3  s_camStanceDispWorld{ 0.f, 0.f, 0.f };

	// ---- Engine node composition ----
	// Verified against live world data:
	//     childWorld.translate = parentWorld.translate + VecMatMul(childLocal.translate, parentWorld.rotate)
	//     childWorld.rotate    = MatMul(childLocal.rotate, parentWorld.rotate)
	//
	// MathUtils::MatVecMul(R, v) is the TRANSPOSE of the first line, so it is the INVERSE map:
	// world direction -> parent frame. That makes it correct for asking "what local vector produces
	// this world displacement" (see the world-up projection in the stance negation) and wrong for
	// composing a transform — composing with it is what made the old pivot correction reinforce the
	// lever-arm swing instead of cancelling it.
	inline RE::NiPoint3 ApplyNodeRot(const RE::NiMatrix3& a_rot, const RE::NiPoint3& a_v)
	{
		return MathUtils::VecMatMul(a_v, a_rot);
	}

	struct NodePose
	{
		RE::NiPoint3  pos{ 0.f, 0.f, 0.f };
		RE::NiMatrix3 rot;
	};

	// Pose of a_from in a_stopAt's LOCAL frame, composed purely from local transforms up the parent
	// chain. Deliberately never reads world.*: the engine's world data inside this hook is from its
	// own pass, so it already carries our previous frame's proxy, and UpdateWorldData does not
	// propagate to descendants to let us refresh it.
	//
	// a_override, when given, is composed with a_ovT/a_ovR in place of its own live local. That is
	// how the lean is isolated — see STANCE COMPONENT ISOLATION above.
	NodePose ComposeUpTo(RE::NiAVObject* a_from, RE::NiAVObject* a_stopAt,
		RE::NiAVObject* a_override = nullptr,
		const RE::NiPoint3* a_ovT = nullptr, const RE::NiMatrix3* a_ovR = nullptr)
	{
		NodePose p;
		p.pos = a_from->local.translate;
		p.rot = a_from->local.rotate;

		RE::NiAVObject* cur = a_from->parent;
		int depth = 0;
		while (cur && cur != a_stopAt && depth < 32) {
			const bool useOv = (a_override && cur == a_override && a_ovT && a_ovR);
			const RE::NiPoint3&  lt = useOv ? *a_ovT : cur->local.translate;
			const RE::NiMatrix3& lr = useOv ? *a_ovR : cur->local.rotate;

			p.pos = lt + ApplyNodeRot(lr, p.pos);
			p.rot = MathUtils::MatMul(p.rot, lr);
			cur = cur->parent;
			++depth;
		}
		return p;
	}

	// Clears everything the stance negation learned from the live skeleton. The rest pose and the
	// crouch vector are properties of the rig, so a rebuilt one must re-learn them before the
	// negation may run again — otherwise it would drive the camera toward a pose from the old rig.
	void ResetStanceNegation()
	{
		s_stanceRestValid       = false;
		s_stanceRestStillFrames = 0;
		s_stanceRestProbePos    = { FLT_MAX, FLT_MAX, FLT_MAX };

		s_leanRestValid    = false;
		s_crouchNeg        = { 0.f, 0.f, 0.f };
		s_crouchVecValid   = false;
		s_crouchWindowOpen = false;
		s_prevStanceValid  = false;
		s_prevNoLeanValid  = false;
		s_prevNegValid     = false;

		// Until rest is re-learned the stance block won't recompute this; zero it so ReloadADSHold
		// falls back to the raw Camera position (v1) rather than a stale displacement from the old rig.
		s_camStanceDispWorld = { 0.f, 0.f, 0.f };
	}

	void HookedRunActorUpdates(void* a_list, float a_dt, bool a_instant)
	{
		++s_frameCounter;

		auto* player = RE::PlayerCharacter::GetSingleton();
		RE::NiNode* cameraNode = nullptr;
		RE::NiNode* weaponNode = nullptr;
		RE::NiNode* leanNode = nullptr;
		RE::NiNode* stanceProxy = nullptr;

		if (player && player->firstPerson3D) {
			auto* root1P = player->firstPerson3D.get();
			
			static RE::NiAVObject* s_lastFirstPerson3D = nullptr;
			static RE::NiNode* s_cachedCameraNode = nullptr;
			static RE::NiNode* s_cachedWeaponNode = nullptr;
			static RE::NiNode* s_cachedLeanNode = nullptr;
			static RE::NiNode* s_cachedStanceProxy = nullptr;

			if (root1P != s_lastFirstPerson3D) {
				s_lastFirstPerson3D = root1P;
				s_cachedCameraNode = static_cast<RE::NiNode*>(root1P->GetObjectByName(RE::BSFixedString("Camera")));
				s_cachedWeaponNode = static_cast<RE::NiNode*>(root1P->GetObjectByName(RE::BSFixedString("Weapon")));
				s_cachedLeanNode = static_cast<RE::NiNode*>(root1P->GetObjectByName(RE::BSFixedString("CameraInserted1st")));
				s_cachedComNode  = static_cast<RE::NiNode*>(root1P->GetObjectByName(RE::BSFixedString("COMInserted1st")));

				s_neutralWeaponRelRotValid = false;

				if (s_cachedCameraNode) {
					RE::NiNode* viewmodelRoot = nullptr;
					RE::NiAVObject* biped = root1P->GetObjectByName(RE::BSFixedString("Biped"));
					if (biped && biped->IsNode()) {
						viewmodelRoot = static_cast<RE::NiNode*>(biped);
					}
					else {
						RE::NiAVObject* rootNode = root1P->GetObjectByName(RE::BSFixedString("ROOT"));
						if (rootNode && rootNode->IsNode()) {
							viewmodelRoot = static_cast<RE::NiNode*>(rootNode);
						}
					}

					if (!viewmodelRoot) viewmodelRoot = s_cachedCameraNode;

					s_cachedStanceProxy = SkeletonUtils::InsertBone(root1P, viewmodelRoot, kStanceProxyName);
					InertiaUpdate::ResetStanceFollower();
					ResetStanceNegation();
					SprintTransition::Reset();
					SprintSpeedModulation::Reset();
				}
				else {
					s_cachedStanceProxy = nullptr;
				}
			}

			cameraNode = s_cachedCameraNode;
			weaponNode = s_cachedWeaponNode;
			leanNode = s_cachedLeanNode;
			stanceProxy = s_cachedStanceProxy;
		}

		s_currentWeaponNode = weaponNode;

#ifdef GUNSAREHEAVY_OVERLAY
		// ---- ADS-follower node-resolution diagnostics ----
		// Everything instrumented so far (the gate chain, the spring offset, the pipboy-fader
		// kill-switch) lives inside `if (cameraNode && stanceProxy) { ... if (weaponNode) { ... } }`
		// further down this function — if any of those three are null on a frame, that ENTIRE block
		// (real follower logic included, not just diagnostics) is skipped outright, with no gate
		// flip and nothing to log from inside it. This check runs unconditionally, before any of
		// those guards, specifically to catch that: RaiseSuppression::IsADSActive() can legitimately
		// flip true (sightedStateEnter fired, SetADS(true) ran) while the node-resolution block is
		// being skipped, and the follower would never get a chance to see it.
		{
			static bool s_prevNodesValid = true;
			static bool s_prevAdsActiveForNodeCheck = false;
			const bool nodesValid = (cameraNode != nullptr) && (stanceProxy != nullptr) && (weaponNode != nullptr);
			const bool adsActiveNow = RaiseSuppression::IsADSActive();
			if (CameraHooks::kDiagLoggingEnabled &&
				(nodesValid != s_prevNodesValid || adsActiveNow != s_prevAdsActiveForNodeCheck)) {
				F4SE::log::info(
					"[ADSFOLLOW/NODES] cameraNode={} stanceProxy={} weaponNode={} (nodesValid={}) adsActive={}{}",
					cameraNode != nullptr, stanceProxy != nullptr, weaponNode != nullptr, nodesValid, adsActiveNow,
					(!nodesValid && adsActiveNow) ?
						" <<< FOLLOWER BLOCKED: ADS active but node(s) unresolved this frame" : "");
			}
			s_prevNodesValid = nodesValid;
			s_prevAdsActiveForNodeCheck = adsActiveNow;
		}
#endif

		// Engine update runs here
		if (s_origRunActorUpdates)
			s_origRunActorUpdates(a_list, a_dt, a_instant);

		// ---- Body displacement (UES third-person side) ----
		// UES's lean slides the player's actual world position; the camera rides along with the
		// body. That displacement is equal and opposite to this node's lateral, and appears nowhere
		// in firstPerson3D, so this is the only place we can see it.
		s_bodyLeanOffset = { 0.f, 0.f, 0.f };
		if (player) {
			static RE::NiAVObject* s_lastThirdPerson3D = nullptr;
			auto* tp3D = player->Get3D(false);
			if (tp3D != s_lastThirdPerson3D) {
				s_lastThirdPerson3D = tp3D;
				s_camInserted3P = tp3D ? static_cast<RE::NiNode*>(tp3D->GetObjectByName(RE::BSFixedString("CameraInserted"))) : nullptr;
			}
			if (s_camInserted3P) {
				s_bodyLeanOffset = s_camInserted3P->local.translate;
			}
		}

		if (cameraNode && stanceProxy) {
			// The Camera bone as the engine and UES left it this frame, with our own proxy excluded
			// by construction (the chain walk stops at it).
			const NodePose raw = ComposeUpTo(cameraNode, stanceProxy);

			// ---- Rest-pose capture ----
			// Rest is the basis of the whole negation: get it wrong and the camera is driven toward
			// the wrong pose indefinitely. Three guards, each closing a different failure:
			//
			// 1. STILLNESS. player->stance flips to standing on the frame the crouch key is RELEASED,
			//    while the bone is still ~40 units down and rising. A gate that only checked the
			//    stance flag re-captured that mid-transition pose as "rest": the target snapped down
			//    to meet the bone, the Z offset collapsed in one frame, and the camera jumped.
			//    (Crouching DOWN never did this — stance becomes 1 immediately and blocks the capture
			//    for the whole descent.) The pose is never still mid-transition, so requiring it to
			//    hold for TransitionTuning::Stance::kRestStableFrames closes that window.
			//
			// 2. NEUTRAL STANCE. Standing, un-crouched, un-leaned, body offset at zero. Loading in
			//    while leaning therefore cannot capture, in either lean style: R6 still dips the lean
			//    node, and the body offset is nonzero at any lean angle regardless of style.
			//
			// 3. UPWARD SELF-HEAL. Guard 2 leans on player->stance reading 1 when a save is loaded in
			//    a crouch. That should hold — but the cost if it doesn't is a permanently wrong basis,
			//    so it is not taken on trust: a still, standing, un-leaned pose sitting HIGHER than
			//    the stored rest replaces it. Standing is always higher than crouching, so this can
			//    only ever correct a crouched capture upward. Being one-directional, it can never
			//    absorb a LOWER pose (sitting, furniture) the way an unconditional re-capture would.
			const bool neutral =
				(!leanNode ||
					(MathUtils::LenSq(leanNode->local.translate) < 1e-4f &&
						std::abs(leanNode->local.rotate.entry[0].pt[2]) < 1e-3f)) &&
				MathUtils::LenSq(s_bodyLeanOffset) < 1e-4f &&
				player->stance != 1u;

			const bool still = MathUtils::DistSq(raw.pos, s_stanceRestProbePos) < 0.0001f;

			if (neutral && still) {
				if (s_stanceRestStillFrames < TransitionTuning::Stance::kRestStableFrames) {
					++s_stanceRestStillFrames;
				}
				if (s_stanceRestStillFrames >= TransitionTuning::Stance::kRestStableFrames) {
					// The lean node's rest local is what ComposeUpTo overrides with to isolate the
					// lean. Captured under the same gate, since "un-leaned" is exactly the condition
					// under which its live local IS its rest local.
					if (leanNode && !s_leanRestValid) {
						s_leanRestT     = leanNode->local.translate;
						s_leanRestR     = leanNode->local.rotate;
						s_leanRestValid = true;
					}

					const bool healUpward = s_stanceRestValid && raw.pos.z > s_stanceRestPos.z + TransitionTuning::Stance::kRestHealZ;
					if (!s_stanceRestValid || healUpward) {
						F4SE::log::info(
							"CameraHooks: stance rest pose {} at ({:.4f},{:.4f},{:.4f}) (previous z {:.4f})",
							healUpward ? "RE-captured, healed upward" : "captured",
							raw.pos.x, raw.pos.y, raw.pos.z,
							s_stanceRestValid ? s_stanceRestPos.z : 0.f);

						s_stanceRestPos   = raw.pos;
						s_stanceRestValid = true;
					}
				}
			} else {
				s_stanceRestStillFrames = 0;
			}
			s_stanceRestProbePos = raw.pos;
		}

		// Read absolute lean yaw from COMInserted1st (written by US each frame).
		// Using the yaw channel (z) — US's rotation maps to yaw in our Rz·Rx·Ry convention.
		if (s_cachedComNode) {
			RE::NiPoint3 comRot;
			MathUtils::GetEulerAngles(s_cachedComNode->local.rotate, comRot.x, comRot.y, comRot.z);
			s_currentLeanRollRad = comRot.z;
		} else {
			s_currentLeanRollRad = 0.f;
		}
		s_smoothedLeanRollRad = s_currentLeanRollRad;

		if (cameraNode && stanceProxy) {
			const float dt = GetEngineDeltaTime();
			const bool incapacitated = AnimEventHook::IsIncapacitated();

			// ---- Camera-bone render-space transform (debug overlay projection basis) ----
			// NOT s_ptr_1stPersonCamera (see the CAMERA IDENTITY note near its declaration) —
			// this reads the skeleton's own "Camera" bone directly. Independent of weaponNode:
			// reflects the true rotated skeleton "Camera" bone
			// (lean roll, stance/bodycam lag) whenever it exists, so overlays keep working
			// even when no weapon is drawn. Uses the same screen<->world permutation recipe
			// validated below for s_muzzleCamRelRenderPos (VecMatMul(gameTriple, camRenderRot),
			// with gameTriple = (screen.Y, screen.Z, screen.X) for screen-basis vectors), so
			// the extracted fwd/right/up land in the identical basis the muzzle offset does.
			{
				const RE::NiMatrix3 camRenderRot = GetRenderRotationFromNode(cameraNode->world.rotate);
				s_renderCamPos   = cameraNode->world.translate;
				s_renderCamFwd   = MathUtils::VecMatMul(RE::NiPoint3{ 1.f, 0.f, 0.f }, camRenderRot); // screen Fwd=(0,1,0) -> gameTriple(1,0,0)
				s_renderCamUp    = MathUtils::VecMatMul(RE::NiPoint3{ 0.f, 1.f, 0.f }, camRenderRot); // screen Up=(0,0,1)  -> gameTriple(0,1,0)
				s_renderCamRight = MathUtils::VecMatMul(RE::NiPoint3{ 0.f, 0.f, 1.f }, camRenderRot); // screen Right=(1,0,0) -> gameTriple(0,0,1)

				// Both nodes are read from the same skeleton in the same frame, so their raw
				// world.translate DIFFERENCE is a valid offset even though neither is individually
				// a true world coordinate (the render-space re-centering cancels out of a delta).
				s_weaponNodeCamRelRenderPos = s_currentWeaponNode
					? (s_currentWeaponNode->world.translate - cameraNode->world.translate)
					: RE::NiPoint3{ FLT_MAX, FLT_MAX, FLT_MAX };
			}

			// ---- Stance negation ----
			// Cancels the stance component of the Camera bone and nothing else, then hands the
			// resulting delta to the follower spring, which eases the camera into the new stance.
			// See the STANCE COMPONENT ISOLATION block above for why lean is separated by source
			// and crouch by time.
			//
			// Runs BEFORE the weaponNode block below (which computes camStanceFree and calls
			// ReloadADSHold::Update) so that s_camStanceDispWorld is published for the CURRENT frame
			// before ReloadADSHold consumes it — this ordering is what removes the one-frame stance
			// lag that caused viewmodel jitter when crouching mid-ADS-reload. It is deliberately kept
			// OUTSIDE if (weaponNode): stance negation must still run with no weapon drawn. It reads
			// nothing the weaponNode block produces, and writes only stanceProxy->local (not
			// cameraNode->world — see the UpdateWorldData note below), so the weaponNode block's
			// cameraNode->world reads are unaffected by this running first.
			if (s_stanceRestValid) {
				// raw       — the bone as the engine and UES left it this frame.
				// rawNoLean — the same bone with UES's lean node forced to rest. Identical to raw in
				//             every respect EXCEPT the lean, so the difference is the lean alone: a
				//             reload appears in both poses and cancels out of it.
				const NodePose raw = ComposeUpTo(cameraNode, stanceProxy);
				const NodePose rawNoLean = (leanNode && s_leanRestValid)
					? ComposeUpTo(cameraNode, stanceProxy, leanNode, &s_leanRestT, &s_leanRestR)
					: raw;

				// ---- crouch window ----
				// Opens on a stance flip and lasts exactly TransitionTuning::Stance::kCrouchTransitionSec. Only inside the
				// window does the crouch offset move; outside, it is frozen, which is what lets a
				// reload or a jump while crouched move the camera freely.
				const std::uint32_t stance = player->stance;
				if (s_prevStanceValid && stance != s_prevStance) {
					s_crouchWindowOpen  = true;
					s_crouchWindowTimer = 0.f;
				}
				s_prevStance      = stance;
				s_prevStanceValid = true;

				if (s_crouchWindowOpen && s_prevNoLeanValid) {
					// kCrouchTransitionSec is 0.25s of ANIMATION, not 0.25s of wall-clock time. The
					// animation graph's playback rate is scaled by the animationMult actor value —
					// RelaxedLower's GunDown pose (and potentially other vanilla states) drives it
					// below 1.0, which we must not touch (see TransitionTuning.h/CameraHooks.cpp
					// callers of RelaxedLower). Left as a raw `dt` accumulator, the window closed on
					// real-time schedule while the bone was still mid-descent under a slowed graph,
					// which (a) visibly snapped the camera the remaining distance every time it
					// happened, and (b) if it happened on the very first crouch, permanently latched
					// a truncated s_crouchVec magnitude via the "learn on first completed descent"
					// branch below — every later crouch then snapped to that wrong baseline even at
					// normal playback speed. Scaling by animationMult converts the accumulator to
					// animation-time, so the window keeps pace with however long the transition
					// actually takes in real time. animationMult == 0 (e.g. paused graph) simply
					// stalls the window open rather than risking a divide — it never closes early.
					// ActorValues in this family are percent-scaled (100 == 1.0x — see
					// SprintSpeedModulation.cpp's speedMult handling), not a literal multiplier.
					auto* avs = RE::ActorValue::GetSingleton();
					const float animMult = avs && avs->animationMult
						? player->GetActorValue(*avs->animationMult) / 100.0f
						: 1.0f;
					s_crouchWindowTimer += dt * animMult;

					// Track the bone: whatever it does this frame, undo it.
					s_crouchNeg = s_crouchNeg - (rawNoLean.pos - s_prevNoLeanPos);

					if (s_crouchWindowTimer >= TransitionTuning::Stance::kCrouchTransitionSec) {
						s_crouchWindowOpen = false;

						// Learn the crouch vector from the first completed descent.
						if (stance == 1u && !s_crouchVecValid && MathUtils::LenSq(s_crouchNeg) > 1.f) {
							s_crouchVec      = s_crouchNeg * -1.f;
							s_crouchVecValid = true;
							F4SE::log::info("CameraHooks: crouch vector learned = ({:.3f},{:.3f},{:.3f})",
								s_crouchVec.x, s_crouchVec.y, s_crouchVec.z);
						}

						if (s_crouchVecValid) {
							const RE::NiPoint3 snapTo = (stance == 1u) ? (s_crouchVec * -1.f) : RE::NiPoint3{ 0.f, 0.f, 0.f };

							// Snapping to an exact 0 or -crouchVec is what stops an animation that
							// happened to overlap the window from leaving an offset baked into the
							// accumulator forever. It should be a no-op: at 0.25s the bone is already
							// at its new stance pose. If it isn't, the window is closing before the
							// bone arrives, and the leftover shows up as a visible step — which means
							// TransitionTuning::Stance::kCrouchTransitionSec is wrong for this rig, not that the snap is at
							// fault. Loud, because it would otherwise self-correct silently.
							const float snapErr = std::sqrt(MathUtils::DistSq(s_crouchNeg, snapTo));
							if (snapErr > 0.5f) {
								F4SE::log::warn(
									"CameraHooks: crouch window closed {:.2f} units short of the stance pose "
									"(kCrouchTransitionSec={:.2f}s may not match this rig)",
									snapErr, TransitionTuning::Stance::kCrouchTransitionSec);
							}

							s_crouchNeg = snapTo;
						} else if (stance != 1u) {
							s_crouchNeg = { 0.f, 0.f, 0.f };
						}
					}
				}
				s_prevNoLeanPos   = rawNoLean.pos;
				s_prevNoLeanValid = true;

				// ---- full negation ----
				// The transform that would hold the camera perfectly still against the stance:
				//   rotation:    rawNoLean.rot — the lean roll removed, every animated rotation kept
				//   translation: the bone with its animations, minus the lean, minus the crouch,
				//                minus the body displacement UES applies on its third-person side
				const RE::NiPoint3 negTarget = rawNoLean.pos + s_crouchNeg + s_bodyLeanOffset;

				const RE::NiMatrix3 negRotFull = MathUtils::MatMul(MathUtils::MatTranspose(raw.rot), rawNoLean.rot);
				const RE::NiPoint3  negTransFull = negTarget - raw.pos;

				RE::NiPoint3 negEulerFull{ 0.f, 0.f, 0.f };
				MathUtils::GetEulerAngles(negRotFull, negEulerFull.x, negEulerFull.y, negEulerFull.z);

				// Differencing the full negation gives this frame's stance-only camera delta. Every
				// non-stance contributor cancels here by construction: a reload moves raw.pos and
				// rawNoLean.pos by the same amount, so negTransFull does not change at all.
				RE::NiPoint3 stanceTransDelta{ 0.f, 0.f, 0.f };
				RE::NiPoint3 stanceRotDelta{ 0.f, 0.f, 0.f };
				if (s_prevNegValid) {
					stanceTransDelta = s_prevNegTrans - negTransFull;
					stanceRotDelta   = s_prevNegEuler - negEulerFull;
				}
				s_prevNegTrans = negTransFull;
				s_prevNegEuler = negEulerFull;
				s_prevNegValid = true;

				// The spring absorbs the delta whole (camera holds still), then relaxes it to zero
				// (camera eases into the new stance). Pip-Boy / explosion / incapacitation suppression
				// is applied to its output inside UpdateStanceFollower.
				RE::NiPoint3 smoothTrans, smoothRot;
				InertiaUpdate::UpdateStanceFollower(stanceTransDelta, stanceRotDelta, dt, smoothTrans, smoothRot);

				// Publish the Camera bone's SMOOTHED stance displacement (crouch + lean + body-lean) in
				// WORLD space for ReloadADSHold's anchor-swap compensation. Reloads cancel out of this
				// by construction, which is why this works where a raw body bone (COM/Chest) did not.
				//
				// Measured directly rather than additively reconstructed from negTransFull/smoothTrans
				// (an earlier version did that — hand-pairing two differently-lagged signals — and still
				// left a ~1-2 unit residual even for crouch, tolerable there only because s_crouchNeg
				// freezes after kCrouchTransitionSec; lean has no such window and held the residual open
				// for the whole hold, baking a permanent viewmodel offset into ReloadADSHold's frozen
				// camComp whenever a lean transition overlapped the reload's opening blend window).
				// raw.pos is cameraNode's pose in stanceProxy's OWN local frame (by
				// ComposeUpTo's contract, current-frame, no lag); composing it directly onto
				// stanceProxy's PARENT's world transform (entirely outside this mod's own proxy
				// influence, so also current-frame) gives exactly where the camera would be THIS
				// FRAME with zero stance negation/easing applied — using the same composition rule
				// this file already validated (see the "Engine node composition" note above
				// ComposeUpTo). Diffing that against cameraNode->world.translate (the camera's real,
				// engine-provided position, whatever internal lag it carries from our own proxy
				// write) measures the stance system's total effect exactly, with no separate
				// horizontal/vertical split needed — that split only existed to patch a lever-arm
				// artifact of the additive reconstruction.
				const RE::NiPoint3  parentWorldPos = stanceProxy->parent ? stanceProxy->parent->world.translate : RE::NiPoint3{ 0.f, 0.f, 0.f };
				const RE::NiMatrix3 parentWorldRot = stanceProxy->parent ? stanceProxy->parent->world.rotate : [] { RE::NiMatrix3 id; id.MakeIdentity(); return id; }();
				const RE::NiPoint3  noStanceCamPos = parentWorldPos + MathUtils::VecMatMul(raw.pos, parentWorldRot);
				s_camStanceDispWorld = {
					cameraNode->world.translate.x - noStanceCamPos.x,
					cameraNode->world.translate.y - noStanceCamPos.y,
					cameraNode->world.translate.z - noStanceCamPos.z
				};

				// Compute the post-follower camera lean roll by combining the raw lean roll with the follower's roll negation offset.
				s_smoothedLeanRollRad = s_currentLeanRollRad + smoothRot.z;

				// Apply the EASED negation. The pivot term must follow the rotation actually applied,
				// not the full one, or the camera swings around the proxy origin ~120 units below the
				// eye — that lever arm was the original bug. Note this is exactly identity when the
				// spring has relaxed (smoothTrans = 0, R = I), leaving the camera entirely free.
				const RE::NiMatrix3 easedRot = MathUtils::GetCameraRotationMatrix(smoothRot.x, smoothRot.y, smoothRot.z);

				// The VERTICAL part of the offset must act along WORLD up, not along the proxy frame's
				// own Z. The first-person skeleton root pitches with the camera (its world rotation
				// carries the look angle), so a push along local Z tilts with it and the crouch slides
				// diagonally — forward when looking down, backward on the way up, scaling with
				// sin(pitch). The horizontal part needs no such treatment: pitch rotates about the
				// lateral axis, so local X is the player's right either way, which is where the lean
				// and the body displacement live.
				//
				// MatVecMul is the INVERSE of the node-composition rule (world direction -> parent
				// frame), which is exactly what is wanted here — as opposed to using it to compose a
				// transform, which is the transposed misuse that caused the lever-arm bug.
				const auto& parentRot = stanceProxy->parent ? stanceProxy->parent->world.rotate : cameraNode->world.rotate;
				const RE::NiPoint3 vertical = MathUtils::MatVecMul(parentRot, { 0.f, 0.f, smoothTrans.z });
				const RE::NiPoint3 easedTrans = {
					smoothTrans.x + vertical.x,
					smoothTrans.y + vertical.y,
					vertical.z
				};

				// Bodycam mode: fold LookInertia's lag onto the stance proxy too — it's the
				// node that actually reaches the world camera (see LookInertia::GetStanceLagContribution).
				// Identity in Conventional mode, so finalStanceRot == easedRot and this is a no-op.
				//
				// Two separate basis mismatches have to be corrected, not one:
				//
				// 1. GetStanceLagContribution's pitch/yaw are calibrated in RENDER/camera convention
				//    — the same convention GetCameraRotationMatrix is validated for when composed
				//    directly onto *s_ptr_1stPersonCamera's world.rotate (an NiCamera-style object).
				//    stanceProxy lives in skeleton NODE space, which this file already knows is a
				//    different axis convention from render space — that's exactly what
				//    GetRenderRotationFromNode converts elsewhere (used for cameraNode->world.rotate
				//    when computing relPosScreen). That conversion is a fixed permutation matrix P
				//    (render = P * node); reinterpreting a render-space rotation delta D in node
				//    space requires the similarity transform D_node = P^T * D * P, not a direct copy.
				//
				// 2. Even in node space, stanceProxy's own local axes aren't cameraNode's local axes
				//    — raw.rot (cameraNode's orientation expressed in stanceProxy's local frame, from
				//    ComposeUpTo above) is the basis-change matrix for that second offset.
				//
				// Skipping either conjugation reads on screen as axis-swapped lag (pitch producing
				// yaw- or roll-looking motion instead of pitch).
				RE::NiMatrix3 bodycamStanceRotRenderFrame;
				LookInertia::GetStanceLagContribution(bodycamStanceRotRenderFrame);

				static const RE::NiMatrix3 kNodeToRenderP = [] {
					RE::NiMatrix3 id;
					id.MakeIdentity();
					return GetRenderRotationFromNode(id);
				}();
				const RE::NiMatrix3 bodycamStanceRotNodeFrame = MathUtils::MatMul(
					MathUtils::MatTranspose(kNodeToRenderP), MathUtils::MatMul(bodycamStanceRotRenderFrame, kNodeToRenderP));

				const RE::NiMatrix3 bodycamStanceRot = MathUtils::MatMul(
					MathUtils::MatMul(MathUtils::MatTranspose(raw.rot), bodycamStanceRotNodeFrame), raw.rot);
				const RE::NiMatrix3 finalStanceRot = MathUtils::MatMul(bodycamStanceRot, easedRot);

				stanceProxy->local.rotate    = finalStanceRot;
				stanceProxy->local.translate = raw.pos + easedTrans - ApplyNodeRot(finalStanceRot, raw.pos);
			}

			// Nudge the world matrices. NOTE: this does NOT propagate to descendants (proven by
			// diagnostics — zeroing the proxy and calling this left cameraNode->world unchanged).
			// The engine's own pass picks the new locals up; nothing here should rely on world.*
			// being current within this hook.
			{
				RE::NiUpdateData updateData;
				updateData.time = 0.0f;
				updateData.flags = 0;
				stanceProxy->UpdateWorldData(&updateData);
			}

			if (weaponNode) {
				// ---- shared camera orientation, used by all blocks ----
				// Get render-space rotation from cameraNode's (the skeleton "Camera" bone's, NOT
				// s_ptr_1stPersonCamera's) orientation (heading-independent alignment).
				RE::NiMatrix3 curCamRenderRot = GetRenderRotationFromNode(cameraNode->world.rotate);

				// Weapon position relative to the camera, in the camera/screen frame.
				RE::NiPoint3 relPosWorld = {
					weaponNode->world.translate.x - cameraNode->world.translate.x,
					weaponNode->world.translate.y - cameraNode->world.translate.y,
					weaponNode->world.translate.z - cameraNode->world.translate.z
				};
				RE::NiPoint3 relPosScreenGame = MathUtils::VecMatMul(relPosWorld, MathUtils::MatTranspose(curCamRenderRot));
				RE::NiPoint3 relPosScreen = { relPosScreenGame.z, relPosScreenGame.x, relPosScreenGame.y }; // Map (Z,X,Y) -> (X,Y,Z)

				// Weapon orientation in the camera local frame.
				RE::NiMatrix3 relRotMatrix = MathUtils::MatMul(weaponNode->world.rotate, MathUtils::MatTranspose(curCamRenderRot));

				const bool weaponReady = AnimEventHook::IsWeaponDrawn() && !AnimEventHook::IsMeleeEquipped();
				const bool sprinting   = weaponReady && player->sprintToggled;

				// ---- Barrel pose deviation (animation-driven: sprint / relaxed-lower) ----
				// Measure the live weapon-vs-camera orientation against a neutral "ready"
				// reference so the bullet can follow where the animation actually points the
				// barrel. Because it is a direct pose measurement (not a follower), it stays
				// offset for as long as the weapon holds the pose and returns to ~0 at rest.
				//
				// Neutral is refreshed continuously while the weapon is drawn and idle (no
				// sprint / ADS / relaxed-lower), so it tracks the current weapon's rest pose.
				// ADS is excluded from BOTH capture and application: the ADS pose is handled
				// separately (s_adsRotState) and its own aim alignment should read as zero here.
				{
					const bool ads = RaiseSuppression::IsADSActive();

					// weaponReady (the "weaponDraw" event) does not mean the visual draw
					// animation has actually finished — confirmed by telemetry, the arm keeps
					// moving well after it fires in power armor. ClipSpeed already tracks the
					// real Havok equip clip's own local time/duration independent of animation
					// events, so defer to it: while it reports the draw clip is still active,
					// hold off capturing. The moment it reports finished (clip hit 100% progress,
					// disappeared, or was never found at all — e.g. a fast equip with no distinct
					// clip) is the correct calibration frame.
					if (weaponReady && !ads && !s_neutralWeaponRelRotValid && !ClipSpeed::IsDrawActive()) {
						s_neutralWeaponRelRot = relRotMatrix;
						s_neutralWeaponRelRotValid = true;
					}

					if (s_neutralWeaponRelRotValid && weaponReady && !ads) {
						const RE::NiMatrix3 poseDelta = MathUtils::MatMul(
							MathUtils::MatTranspose(s_neutralWeaponRelRot), relRotMatrix);
						MathUtils::GetEulerAngles(poseDelta,
							s_barrelPoseEuler.x, s_barrelPoseEuler.y, s_barrelPoseEuler.z);
					} else {
						s_barrelPoseEuler = { 0.f, 0.f, 0.f };
					}
				}

				// Update ADS enter/exit tracking timers — both are EDGE-triggered (armed once, on the
				// frame ADS actually starts/stops) rather than re-primed every active frame. The exit
				// timer used to be re-primed to kExitTrackWindowSec on every single frame ADS was
				// active, which was harmless under the old gate (IsADSActive() || exitTimer>0, where
				// the first clause already covered the whole active hold) but silently defeated the
				// enter-window gate below once it was added: exitTimer was ALWAYS > 0 throughout the
				// active hold, so the "|| exitTimer>0" clause alone kept tracking on forever regardless
				// of the enter timer. Arming both timers only on their respective edge — mirroring each
				// other — fixes that: exitTimer now stays at 0 for the whole active hold and only
				// starts counting down from the moment ADS actually turns off.
				const bool adsActiveNow = RaiseSuppression::IsADSActive();
				if (adsActiveNow && !s_wasADSActive) {
					// Rising edge: entering ADS. Caps tracking to the real 0.25s raise-to-ADS
					// transition instead of the player's whole ADS hold — without this, weapon-node
					// motion from firing recoil and bolt-chamber cycling while still aimed in kept
					// getting measured as "ADS delta" and accumulated into the follower spring.
					s_adsEnterTrackTimer = TransitionTuning::ADS::kEnterTrackWindowSec;
				} else if (!adsActiveNow && s_wasADSActive) {
					// Falling edge: exiting ADS. Same 0.25s cap on the exit side.
					s_adsExitTrackTimer = TransitionTuning::ADS::kExitTrackWindowSec;
				}
				if (s_adsEnterTrackTimer > 0.0f) {
					s_adsEnterTrackTimer -= dt;
				}
				if (s_adsExitTrackTimer > 0.0f) {
					s_adsExitTrackTimer -= dt;
				}
				s_wasADSActive = adsActiveNow;

				// Airborne detection for jump-while-sprint handling (mirrors FatigueSystem.cpp pattern)
				bool isAirborne = false;
				if (player->currentProcess && player->currentProcess->middleHigh) {
					if (auto* ctrl = player->currentProcess->middleHigh->charController.get()) {
						using StateType = RE::hknpCharacterState::hknpCharacterStateType;
						isAirborne = (ctrl->context.currentState == StateType::kJumping ||
						              ctrl->context.currentState == StateType::kInAir);
					}
				}

				SprintTransition::Update(relPosScreen, relRotMatrix, sprinting, isAirborne, dt);

				// Camera-bone position with its raw stance displacement removed, for ReloadADSHold's
				// anchor-swap compensation. Subtracting s_camStanceDispWorld (crouch/lean the weapon
				// SHARES, from the stance-negation system — see its declaration) cancels body motion in
				// camComp so the weapon follows the stance instead of drifting, while the ADS anchor
				// swap (camera-only) remains. The stance block now runs ABOVE (before if (weaponNode)),
				// so s_camStanceDispWorld holds THIS frame's value here — the previous ordering wrote it
				// after this point, leaving a one-frame stance lag that read as viewmodel jitter when
				// crouching mid-ADS-reload. Still 0 until stance rest is learned -> raw camera fallback
				// (v1). See ReloadADSHold's ProjectCamDispToScreen.
				const RE::NiPoint3 camStanceFree = {
					cameraNode->world.translate.x - s_camStanceDispWorld.x,
					cameraNode->world.translate.y - s_camStanceDispWorld.y,
					cameraNode->world.translate.z - s_camStanceDispWorld.z
				};

				// s_lastFrameRelPos/RelRotMatrix still hold LAST frame's pose here — this frame's
				// values aren't written until later below — which is exactly what
				// ReloadADSHold::CaptureExitPose needs (see its declaration comment).
				if (ReloadADSHold::Update(relPosScreen, relRotMatrix, s_lastFrameRelPos, s_lastFrameRelRotMatrix,
						camStanceFree, s_lastFrameCamPos, curCamRenderRot, dt)) {
					// Player deliberately released ADS input while the hold was active — run the
					// real ADS-off unwind now instead of waiting for reload-end (see AnimEventHook).
					AnimEventHook::OnReloadHoldPlayerReleased();
				}

				// CQB Aiming's own anchor-swap/depth-cancellation compensation (see CQBAiming.h's
				// UpdateCamComp doc comment) — reuses the same stance-free camera-bone position,
				// render rotation, and ADS-active flag ReloadADSHold::Update just consumed above.
				// Folds directly into CQBAiming::GetNodeContribution()'s translate; no separate
				// consumption needed here.
				CQBAiming::UpdateCamComp(camStanceFree, curCamRenderRot, RaiseSuppression::IsADSActive(), dt);

				RelaxedLower::Update(relPosScreen, relRotMatrix, dt);

				// World down (0,0,-1 in Gamebryo Z-up world) expressed in screen space.
				const RE::NiPoint3 worldDownGame     = { 0.f, 0.f, -1.f };
				const RE::NiPoint3 downInCamGame     = MathUtils::VecMatMul(worldDownGame, MathUtils::MatTranspose(curCamRenderRot));
				const RE::NiPoint3 worldDownInScreen = { downInCamGame.z, downInCamGame.x, downInCamGame.y };
				JumpImpulse::UpdateCameraInfo(relPosScreen.y, relPosScreen.z, worldDownInScreen);

				// ---- ADS follower (gated: sightedStateEnter → sightedStateExit) ----
				// Sprint owns this frame when tracking; ADS is dormant — but only while ACTIVELY
				// tracking (SprintTransition::IsExiting() deliberately does NOT exclude the ADS
				// follower; same precedent followed here). ReloadADSHold excludes it for IsActive()
				// AND IsLingering() (the initial full-negation portion of the exit — see its
				// declaration comment), but NOT for the rest of IsExiting() (the decay-to-zero
				// portion). Excluding it for the whole exit was tried and regressed twice: excluding
				// nothing let the follower's own corrective motion show through during the linger,
				// when the linger's whole purpose is to mask ALL motion; excluding the entire exit
				// (including decay) instead delayed the follower coming back on far longer than
				// needed, and separately starved CameraHooks::IsADSTracking()'s own
				// s_adsExitTrackTimer for a player-initiated release mid-reload. Also disabled during
				// camera override: the grab animation moves relPosScreen wildly; those deltas must
				// not accumulate into the ADS spring.
#ifdef GUNSAREHEAVY_OVERLAY
				// ---- ADS-follower gate diagnostics ----
				// Purely additive snapshot of every gate feeding the block below, for the
				// DebugOverlay panel and the [ADSFOLLOW...] edge-triggered logger. Redundantly
				// re-evaluates the 4 sub-checks IsADSTracking() computes internally but doesn't
				// expose — cheap (a handful of pointer/enum comparisons), and deliberately
				// duplicated rather than refactoring IsADSTracking() itself, so the real gating
				// path (called once, right below) can never be affected by this instrumentation.
				s_adsFollowerLogClock += dt;
				s_adsFollowerDebug.gatePipboyActive       = InertiaUpdate::IsPipboyActive();
				s_adsFollowerDebug.gateRelaxedLowerGating = RelaxedLower::IsGatingADS();
				s_adsFollowerDebug.gateWeaponDrawn        = player->weaponState == RE::WEAPON_STATE::kDrawn;
				s_adsFollowerDebug.gateMeleeEquipped      = AnimEventHook::IsMeleeEquipped();
				s_adsFollowerDebug.gateADSActive           = RaiseSuppression::IsADSActive();
				s_adsFollowerDebug.adsEnterTimer           = s_adsEnterTrackTimer;
				s_adsFollowerDebug.adsExitTimer            = s_adsExitTrackTimer;
				s_adsFollowerDebug.isADSTrackingResult     = CameraHooks::IsADSTracking();
				s_adsFollowerDebug.gateSprintTracking      = SprintTransition::IsTracking();
				s_adsFollowerDebug.gateReloadHoldActive    = ReloadADSHold::IsActive();
				s_adsFollowerDebug.gateReloadHoldLingering = ReloadADSHold::IsLingering();
				s_adsFollowerDebug.gateIncapacitated       = incapacitated;
				s_adsFollowerDebug.followerEngaged         = false; // set true below only if the spring actually gets fed
				s_adsFollowerDebug.lastRejectReason        = CameraHooks::DebugData::RejectReason::kNone;

				// Application-side: live spring state and the downstream output kill-switch. Read
				// every frame regardless of gate state — a gate can be fully open, engaged=true can
				// be firing every frame, and the output can STILL never reach the screen if this
				// fader is zeroing it (see CameraHooks::DebugData's declaration comment).
				InertiaUpdate::GetADSSpringOffset(s_adsFollowerDebug.springOffsetTrans, s_adsFollowerDebug.springOffsetRot);
				s_adsFollowerDebug.kScale = InertiaUpdate::GetADSKScale();
				s_adsFollowerDebug.pipboyFader = InertiaUpdate::GetPipboyFader();
				s_adsFollowerDebug.outputSuppressed = s_adsFollowerDebug.pipboyFader < 0.999f;
#endif

				if (!SprintTransition::IsTracking() && !ReloadADSHold::IsActive() && !ReloadADSHold::IsLingering()) {
					if (CameraHooks::IsADSTracking() && !incapacitated) {
						if (s_oldADSRelPos.x == FLT_MAX) {
							// Baseline (re)capture. Both channels reuse the LAST frame's pose when
							// available, not the current frame's — the ADS camera anchor can swap
							// (hip cam <-> ADS/scope cam bone) on the very frame tracking starts, so
							// baselining one frame early puts that swap itself into the delta computed
							// below (same frame — deliberately NOT an early-return/else branch here,
							// so the very first tracked frame still gets a real delta fed to the spring
							// instead of silently eating the swap jump). Restored to this exact form
							// (rather than the RelaxedLower/SprintTransition current-frame-baseline
							// pattern) after confirming via the pre-regression snapshot that this
							// gating logic was never the source of the reported snap — it's identical
							// there and was already proven smooth; the regression was isolated to
							// WeaponDrift's ADS-entry rotation transfer instead (see WeaponDrift.cpp).
							s_oldADSRelPos = (s_lastFrameRelPos.x != FLT_MAX) ? s_lastFrameRelPos : relPosScreen;
							s_oldADSRelRotMatrix = s_lastFrameRelRotValid ? s_lastFrameRelRotMatrix : relRotMatrix;
							s_oldADSRelRotValid = true;
							s_lastADSRelRotEuler = { 0.f, 0.f, 0.f };
#ifdef GUNSAREHEAVY_OVERLAY
							s_adsFollowerDebug.lastRejectReason = CameraHooks::DebugData::RejectReason::kBaselineRecapture;
#endif
						}

						RE::NiPoint3 adsDelta = {
							relPosScreen.x - s_oldADSRelPos.x,
							relPosScreen.y - s_oldADSRelPos.y,
							relPosScreen.z - s_oldADSRelPos.z
						};

						// Rotation delta from baseline — same construction as RelaxedLower::Update.
						RE::NiMatrix3 relRot = MathUtils::MatMul(MathUtils::MatTranspose(s_oldADSRelRotMatrix), relRotMatrix);
						RE::NiPoint3 relRotEuler;
						MathUtils::GetEulerAngles(relRot, relRotEuler.x, relRotEuler.y, relRotEuler.z);
						const RE::NiPoint3 adsRotDelta = MathUtils::GetAngleDelta(relRotEuler, s_lastADSRelRotEuler);

						const bool transOk = MathUtils::LenSq(adsDelta) < TransitionTuning::ADS::kTrackTeleportDistSq;
						const bool rotOk = std::abs(adsRotDelta.x) < TransitionTuning::ADS::kRotSpikeThreshold &&
						                    std::abs(adsRotDelta.y) < TransitionTuning::ADS::kRotSpikeThreshold &&
						                    std::abs(adsRotDelta.z) < TransitionTuning::ADS::kRotSpikeThreshold;

						if (transOk && rotOk) {
							InertiaUpdate::AccumulateAnimationDelta(adsDelta, adsRotDelta, InertiaUpdate::SpringType::kADS);
							s_lastADSRelRotEuler = relRotEuler;
#ifdef GUNSAREHEAVY_OVERLAY
							s_adsFollowerDebug.followerEngaged  = true;
							s_adsFollowerDebug.lastAdsDelta     = adsDelta;
							s_adsFollowerDebug.lastAdsRotDelta  = adsRotDelta;
#endif
						} else {
							// Telemetry spike — fully reset the tracking baseline (not just skip this
							// frame), matching RelaxedLower/SprintTransition. Spring OFFSETS are
							// deliberately left alone — the spring's own decay handles settling
							// whatever was already accumulated; zeroing it would cause a visible pop.
							s_oldADSRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
							s_oldADSRelRotValid = false;
#ifdef GUNSAREHEAVY_OVERLAY
							s_adsFollowerDebug.lastRejectReason = !transOk
								? CameraHooks::DebugData::RejectReason::kTeleport
								: CameraHooks::DebugData::RejectReason::kRotSpike;
#endif
						}

						if (s_oldADSRelPos.x != FLT_MAX) {
							s_oldADSRelPos = relPosScreen;
						}
					} else {
						s_oldADSRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
						s_oldADSRelRotValid = false;
#ifdef GUNSAREHEAVY_OVERLAY
						s_adsFollowerDebug.lastRejectReason = CameraHooks::DebugData::RejectReason::kGateClosed;
#endif
					}
				} else {
					s_oldADSRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
					s_oldADSRelRotValid = false;
#ifdef GUNSAREHEAVY_OVERLAY
					s_adsFollowerDebug.lastRejectReason = CameraHooks::DebugData::RejectReason::kGateClosed;
#endif
				}

#ifdef GUNSAREHEAVY_OVERLAY
				// ---- ADS-follower gate diagnostics: finalize + edge-triggered log ----
				s_adsFollowerDebug.baselineValid = (s_oldADSRelPos.x != FLT_MAX);

				// Heartbeat — unconditional, runs every frame this code executes regardless of
				// whether anything changed. See its declaration comment: this is what lets a future
				// log capture distinguish "the block stopped running" from "the block is running but
				// a gate has been stuck closed the whole time" — both produce silence from the
				// edge-triggered logger above on their own.
				if (CameraHooks::kDiagLoggingEnabled) {
					s_adsFollowerHeartbeatTimer += dt;
					if (s_adsFollowerHeartbeatTimer >= kADSFollowerHeartbeatIntervalSec) {
						s_adsFollowerHeartbeatTimer = 0.f;
						const auto& cur = s_adsFollowerDebug;
						const auto rh     = ReloadADSHold::GetDebugData();
						F4SE::log::info(
							"[ADSFOLLOW/HEARTBEAT] pipboy={} relaxedLower={} weaponDrawn={} melee={} adsActive={} "
							"enterT={:.2f} exitT={:.2f} isTracking={} | sprint={} reloadActive={} reloadLinger={} "
							"incap={} | engaged={} baseline={} | outputSuppressed={} pipboyFader={:.2f} "
							"springOffsetTrans=({:.2f},{:.2f},{:.2f}) | rh(active={},exiting={},suppressed={})",
							cur.gatePipboyActive, cur.gateRelaxedLowerGating, cur.gateWeaponDrawn, cur.gateMeleeEquipped,
							cur.gateADSActive, cur.adsEnterTimer, cur.adsExitTimer, cur.isADSTrackingResult,
							cur.gateSprintTracking, cur.gateReloadHoldActive, cur.gateReloadHoldLingering, cur.gateIncapacitated,
							cur.followerEngaged, cur.baselineValid, cur.outputSuppressed, cur.pipboyFader,
							cur.springOffsetTrans.x, cur.springOffsetTrans.y, cur.springOffsetTrans.z,
							rh.active, rh.exiting, rh.suppressedThisReload);
					}
				}

				if (s_adsFollowerDebugPrevValid) {
					const auto& cur  = s_adsFollowerDebug;
					const auto& prev = s_adsFollowerDebugPrev;

					if (CameraHooks::kDiagLoggingEnabled) {
						const auto rh     = ReloadADSHold::GetDebugData();
						const auto flinch = Flinch::GetDebugData();

						auto logGateFlip = [&](const char* a_name, bool a_prevVal, bool a_curVal) {
							if (a_prevVal == a_curVal || !ShouldLogADSFollowerEvent()) return;
							F4SE::log::info(
								"[ADSFOLLOW/GATE:{}] {}->{} | pipboy={} relaxedLower={} weaponDrawn={} melee={} "
								"adsActive={} enterT={:.2f} exitT={:.2f} isTracking={} | sprint={} reloadActive={} "
								"reloadLinger={} incap={} | engaged={} baseline={} | rh(active={},exiting={},"
								"suppressed={},exitT={:.2f}) flinch(sprintBlock={:.2f})",
								a_name, a_prevVal, a_curVal,
								cur.gatePipboyActive, cur.gateRelaxedLowerGating, cur.gateWeaponDrawn, cur.gateMeleeEquipped,
								cur.gateADSActive, cur.adsEnterTimer, cur.adsExitTimer, cur.isADSTrackingResult,
								cur.gateSprintTracking, cur.gateReloadHoldActive, cur.gateReloadHoldLingering, cur.gateIncapacitated,
								cur.followerEngaged, cur.baselineValid,
								rh.active, rh.exiting, rh.suppressedThisReload, rh.exitTimer,
								flinch.sprintBlockTimer);
						};

						logGateFlip("PipboyActive",       prev.gatePipboyActive,       cur.gatePipboyActive);
						logGateFlip("RelaxedLowerGating",  prev.gateRelaxedLowerGating, cur.gateRelaxedLowerGating);
						logGateFlip("WeaponDrawn",         prev.gateWeaponDrawn,        cur.gateWeaponDrawn);
						logGateFlip("MeleeEquipped",       prev.gateMeleeEquipped,      cur.gateMeleeEquipped);
						logGateFlip("ADSActive",           prev.gateADSActive,          cur.gateADSActive);
						logGateFlip("IsADSTracking",       prev.isADSTrackingResult,    cur.isADSTrackingResult);
						logGateFlip("SprintTracking",      prev.gateSprintTracking,     cur.gateSprintTracking);
						logGateFlip("ReloadHoldActive",    prev.gateReloadHoldActive,   cur.gateReloadHoldActive);
						logGateFlip("ReloadHoldLingering", prev.gateReloadHoldLingering, cur.gateReloadHoldLingering);
						logGateFlip("Incapacitated",       prev.gateIncapacitated,      cur.gateIncapacitated);

						if (prev.baselineValid != cur.baselineValid) {
							const char* reasonStr =
								cur.lastRejectReason == CameraHooks::DebugData::RejectReason::kTeleport ? "teleport" :
								cur.lastRejectReason == CameraHooks::DebugData::RejectReason::kRotSpike ? "rotspike" :
								cur.lastRejectReason == CameraHooks::DebugData::RejectReason::kGateClosed ? "gateclosed" :
								cur.lastRejectReason == CameraHooks::DebugData::RejectReason::kBaselineRecapture ? "recapture" : "none";
							const bool isSpike = cur.lastRejectReason == CameraHooks::DebugData::RejectReason::kTeleport ||
							                     cur.lastRejectReason == CameraHooks::DebugData::RejectReason::kRotSpike;
							if (ShouldLogADSFollowerEvent()) {
								if (isSpike) {
									F4SE::log::info(
										"[ADSFOLLOW/SPIKE] reason={} delta=({:.2f},{:.2f},{:.2f}) rotDelta=({:.3f},{:.3f},{:.3f}) "
										"transThreshold={:.2f} rotThreshold={:.2f}",
										reasonStr, cur.lastAdsDelta.x, cur.lastAdsDelta.y, cur.lastAdsDelta.z,
										cur.lastAdsRotDelta.x, cur.lastAdsRotDelta.y, cur.lastAdsRotDelta.z,
										TransitionTuning::ADS::kTrackTeleportDistSq, TransitionTuning::ADS::kRotSpikeThreshold);
								} else {
									F4SE::log::info("[ADSFOLLOW] baseline {} reason={}",
										cur.baselineValid ? "captured" : "cleared", reasonStr);
								}
							}
						}

						if (prev.followerEngaged != cur.followerEngaged && ShouldLogADSFollowerEvent()) {
							F4SE::log::info("[ADSFOLLOW] engaged={}", cur.followerEngaged);
						}

						// The downstream kill-switch (see DebugData's declaration comment) — this is
						// the one gate that can silently zero the follower's output while every gate
						// above reads as fully open and engaged=true is firing every frame.
						if (prev.outputSuppressed != cur.outputSuppressed && ShouldLogADSFollowerEvent()) {
							F4SE::log::info(
								"[ADSFOLLOW/SUPPRESSED] outputSuppressed={} pipboyFader={:.2f} "
								"(pipboyActive={}) | springOffsetTrans=({:.2f},{:.2f},{:.2f}) "
								"springOffsetRot=({:.3f},{:.3f},{:.3f}) kScale={:.3f} | engaged={} isTracking={}",
								cur.outputSuppressed, cur.pipboyFader, cur.gatePipboyActive,
								cur.springOffsetTrans.x, cur.springOffsetTrans.y, cur.springOffsetTrans.z,
								cur.springOffsetRot.x, cur.springOffsetRot.y, cur.springOffsetRot.z,
								cur.kScale, cur.followerEngaged, cur.isADSTrackingResult);
						}
					}
				}

				s_adsFollowerDebugPrev      = s_adsFollowerDebug;
				s_adsFollowerDebugPrevValid = true;
#endif

				if (weaponReady) {
					s_lastFrameRelPos = relPosScreen;
					s_lastFrameRelRotMatrix = relRotMatrix;
					s_lastFrameRelRotValid = true;
					s_lastFrameCamPos = camStanceFree; // stance-free Camera pos; mirrors s_lastFrameRelPos for ReloadADSHold anchor-swap compensation
				} else {
					s_lastFrameRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
					s_lastFrameRelRotValid = false;
				}
			}

			// Cache viewhands transform for Render Hook / Muzzle Flash
			InertiaUpdate::GetProceduralTransform(s_procTranslate, s_procRotate);


			// Projectile/Fire Node Compensation
			RE::NiNode* fireNode = nullptr;
			if (player->currentProcess) {
				std::lock_guard lock(player->currentProcess->middleHigh->equippedItemsLock);
				auto& equipped = player->currentProcess->middleHigh->equippedItems;
				if (!equipped.empty() && equipped[0].data) {
					auto* weapData = static_cast<RE::EquippedWeaponData*>(equipped[0].data.get());
					if (weapData->fireNode)
						fireNode = static_cast<RE::NiNode*>(weapData->fireNode);
				}
			}

			if (fireNode) {
				s_cachedFireNode = fireNode;
				s_fireNodeAdjustDiff = { 0.f, 0.f, 0.f };

				// Advance the ADS origin blend (critically damped) toward the ADS state.
				{
					const float c = 2.f * std::sqrt(TransitionTuning::ADS::kOriginSpringK);
					const float target = RaiseSuppression::IsADSActive() ? 1.f : 0.f;
					MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
						const float accel = TransitionTuning::ADS::kOriginSpringK * (target - s_adsOriginBlend) - c * s_adsOriginVel;
						s_adsOriginVel   += accel * stepDt;
						s_adsOriginBlend += s_adsOriginVel * stepDt;
					});
					s_adsOriginBlend = std::clamp(s_adsOriginBlend, 0.f, 1.f);
				}

				// Projectile origin / muzzle marker (white dot). Computed look-INDEPENDENTLY in
				// the camera frame, mirroring the proven relPosScreen path and the deviation
				// convention (so pitch moves the barrel vertically, yaw horizontally, roll barely
				// at all — matching GetTotalDeviation). Steps:
				//   1. raw barrel offset from camera, expressed in the screen frame (X=Right,
				//      Y=Fwd, Z=Up) via GetRenderRotationFromNode — same as relPosScreen.
				//   2. add the procedural translation smoothing (screen frame).
				//   3. rotate by finalProc (orbited rotation * sprint hold * procedural rotation) in
				//      the NODE frame (X=Fwd, Y=Up, Z=Right), where GetCameraRotationMatrix's
				//      Rz=pitch=vertical.
				//   4. convert back to world.
				// The mod's rotation smoothing is a viewmodel-camera illusion (the weapon world
				// transform follows the RAW animation), so applying finalProc here is what makes
				// the origin follow the smoothed, rendered barrel. No local override, so the
				// muzzle flash (child of the fire node) also stays naturally on the barrel.
				//
				// IMPORTANT: this is measured relative to cameraNode (the raw first-person skeleton
				// bone), NOT (*s_ptr_1stPersonCamera) (the viewmodel-only camera the mod perturbs —
				// see the CAMERA IDENTITY note near its declaration) — FireDeviationHook adds this
				// offset to s_shotCameraPos, which comes from the ENGINE's own projectile origin
				// (a_data->origin), tracking the true player eye/animation position, not this mod's
				// viewmodel-camera illusion. Using the viewmodel camera here previously broke
				// tracking (it isn't in the same coordinate reference as s_shotCameraPos and doesn't
				// respond correctly to RelaxedLower/SprintTransition smoothing) — do not "simplify"
				// this to read (*s_ptr_1stPersonCamera) again without re-validating in-game.
				const RE::NiMatrix3 fireCamRender = GetRenderRotationFromNode(cameraNode->world.rotate);
				RE::NiMatrix3 fireSprintHold;
				InertiaUpdate::GetSprintRotation(fireSprintHold);
				// Orbited rotation source (recoil, Flinch, Explosion, SpeedLower, CrouchLower,
				// StrafeRoll, ProximityLower, JumpImpulse, LeanPositioning, LookInertia,
				// AdrenalineJitter — see GetOrbitedRotation). Unlike fireSprintHold/s_procRotate
				// (legacy camera-local rotations applied in-place about the camera's own eye), the
				// viewmodel camera composes this one via MathUtils::OrbitAroundPivot around the live
				// Weapon node (HookedMove1stPersonToOrigin) — position AND rotation move together
				// so the weapon appears to spin about ITSELF rather than about the camera's eye.
				// A world-fixed point (the muzzle) as seen from an orbiting camera does NOT simply
				// rotate by the same delta — it needs the matching pivot-offset correction below
				// (naively rotating it instead reproduces OrbitAroundPivot's rotation term but
				// drops the position term, which is wrong whenever the camera itself sits off the
				// pivot — confirmed in-game via debug hotkeys: pure roll caused the muzzle marker
				// to spiral away from the visible barrel instead of tracking it).
				RE::NiMatrix3 fireOrbitedRot;
				InertiaUpdate::GetOrbitedRotation(fireOrbitedRot);
				const RE::NiMatrix3 fireLegacyRot = MathUtils::MatMul(fireSprintHold, s_procRotate);

				const RE::NiPoint3 fireRelWorld = {
					fireNode->world.translate.x - cameraNode->world.translate.x,
					fireNode->world.translate.y - cameraNode->world.translate.y,
					fireNode->world.translate.z - cameraNode->world.translate.z
				};
				// world -> screen (X=Right, Y=Fwd, Z=Up)
				const RE::NiPoint3 relScreenGame = MathUtils::VecMatMul(fireRelWorld, MathUtils::MatTranspose(fireCamRender));
				RE::NiPoint3 relScreen = { relScreenGame.z, relScreenGame.x, relScreenGame.y };

				// Translation smoothing. s_procTranslate is applied to the camera in
				// Set1stPersonCameraLocation; the ADS and relaxed-lower translation followers are
				// applied SEPARATELY to the camera in HookedMove1stPersonToOrigin (they are not in
				// s_procTranslate). Fetched here but added AFTER the rotation step below, NOT before
				// — the viewmodel camera applies all three as a pure position shift using the CURRENT
				// (pre-rotation-update) orientation, then rotates separately without re-rotating that
				// shift. Adding them before the rotation step here would rotate them along with the
				// muzzle offset, incorrectly coupling e.g. a system's own roll into its own vertical
				// translation (confirmed in-game: CrouchLower's -0.2 rad roll was leaking its -3 unit
				// vertical translation into a spurious ~-0.6 unit horizontal drift).
				RE::NiPoint3 fireAdsTrans{ 0.f, 0.f, 0.f }, fireAdsRot{ 0.f, 0.f, 0.f };
				InertiaUpdate::GetADSSpringOffset(fireAdsTrans, fireAdsRot);
				RE::NiPoint3  fireRelaxedTrans{ 0.f, 0.f, 0.f };
				RE::NiMatrix3 fireRelaxedRot; fireRelaxedRot.MakeIdentity();
				RelaxedLower::GetNodeContribution(fireRelaxedTrans, fireRelaxedRot);

				// Pivot offset (camera -> weapon node), converted through the SAME world->screen->node
				// pipeline as the muzzle offset above, so it's expressed in the identical basis needed
				// for the orbit correction term below. This is a pure position quantity — no proc
				// translation is added to it.
				const RE::NiPoint3 firePivotWorld = s_currentWeaponNode
					? s_currentWeaponNode->world.translate
					: cameraNode->world.translate;
				const RE::NiPoint3 firePivotRelWorld = {
					cameraNode->world.translate.x - firePivotWorld.x,
					cameraNode->world.translate.y - firePivotWorld.y,
					cameraNode->world.translate.z - firePivotWorld.z
				};
				const RE::NiPoint3 firePivotRelScreenGame = MathUtils::VecMatMul(firePivotRelWorld, MathUtils::MatTranspose(fireCamRender));
				const RE::NiPoint3 firePivotRelScreen = { firePivotRelScreenGame.z, firePivotRelScreenGame.x, firePivotRelScreenGame.y };
				RE::NiPoint3 firePivotRelNode = { firePivotRelScreen.y, firePivotRelScreen.z, firePivotRelScreen.x };

				// screen -> node (X=Fwd, Y=Up, Z=Right)
				RE::NiPoint3 relNode = { relScreen.y, relScreen.z, relScreen.x };

				// Orbited rotation FIRST — matches the corrected camera order in
				// HookedMove1stPersonToOrigin (orbit computed against the pre-legacy rotation, legacy
				// applied after). Reproduces OrbitAroundPivot's effect on a world-fixed point as seen
				// from the orbiting camera — MatVecMul(rotDelta, relNode) is the naive rotation term;
				// + MatVecMul(rotDelta, pivotRelNode) - pivotRelNode is the missing position-coupling
				// correction (derived from OrbitAroundPivot's camPos/camRot write-back).
				const RE::NiPoint3 orbitedRelNode   = MathUtils::MatVecMul(fireOrbitedRot, relNode);
				const RE::NiPoint3 orbitedPivotNode = MathUtils::MatVecMul(fireOrbitedRot, firePivotRelNode);
				relNode = {
					orbitedRelNode.x + orbitedPivotNode.x - firePivotRelNode.x,
					orbitedRelNode.y + orbitedPivotNode.y - firePivotRelNode.y,
					orbitedRelNode.z + orbitedPivotNode.z - firePivotRelNode.z
				};

				// Legacy rotation (sprint hold + ADS + RelaxedLower) applied in-place, on top of the
				// orbited result — matches the corrected camera order (legacy applied after orbit).
				relNode = MathUtils::MatVecMul(fireLegacyRot, relNode);

				// node -> screen
				relScreen = { relNode.z, relNode.x, relNode.y };

				// Add the translation channels now (un-rotated), matching how the viewmodel camera
				// applies them — see the comment above where they were fetched.
				relScreen.x += s_procTranslate.x + fireAdsTrans.x + fireRelaxedTrans.x;
				relScreen.y += s_procTranslate.y + fireAdsTrans.y + fireRelaxedTrans.y;
				relScreen.z += s_procTranslate.z + fireAdsTrans.z + fireRelaxedTrans.z;

				// screen -> world
				const RE::NiPoint3 relScreenGame2 = { relScreen.y, relScreen.z, relScreen.x };
				s_muzzleCamRelRenderPos = MathUtils::VecMatMul(relScreenGame2, fireCamRender);

				// ADS: slide the origin from the muzzle back to the camera/eye (offset -> 0) so
				// long barrels don't fire from inside cover or past a ledge while aiming.
				const float originScale = 1.f - s_adsOriginBlend;
				s_muzzleCamRelRenderPos.x *= originScale;
				s_muzzleCamRelRenderPos.y *= originScale;
				s_muzzleCamRelRenderPos.z *= originScale;
			}
			else {
				s_cachedFireNode = nullptr;
				s_fireNodeAdjustDiff = { 0.f, 0.f, 0.f };
				s_muzzleCamRelRenderPos = { FLT_MAX, FLT_MAX, FLT_MAX };
			}

			// Update sprint speed modulation timer exactly once per frame
			SprintSpeedModulation::Update(dt, SprintTransition::IsTracking());

			// Reload-in-ADS movement-speed clamp is now applied via a vtable hook on
			// IMovementPlayerControlsFilter::FilterControllerOutput (see ReloadADSHold::Install)
			// — it fires automatically every controller-output frame, no per-frame call needed here.
		}
	}


}

namespace CameraHooks
{
	bool IsADSTracking()
	{
		if (InertiaUpdate::IsPipboyActive()) return false;
		if (RelaxedLower::IsGatingADS()) return false;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return false;

		// 1. Must have a weapon drawn (not sheathed, sheathing, or drawing)
		if (player->weaponState != RE::WEAPON_STATE::kDrawn) return false;

		// 2. Must not be melee
		if (AnimEventHook::IsMeleeEquipped()) return false;

		// 3. Must be within 0.25s of starting aim (enter transition) or within 0.25s of stopping aim
		// (exit transition) — NOT the whole ADS hold, otherwise firing/chambering motion mid-aim gets
		// measured as ADS delta and accumulates into the follower spring indefinitely.
		return (RaiseSuppression::IsADSActive() && s_adsEnterTrackTimer > 0.0f) || s_adsExitTrackTimer > 0.0f;
	}

	bool IsStanceTransitionActive() { return s_crouchWindowOpen; }

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		return s_adsFollowerDebug;
	}
#endif

	RE::NiPoint3  GetMuzzleCamRelRenderPos()    { return s_muzzleCamRelRenderPos; }

	RE::NiPoint3  GetWeaponNodeCamRelRenderPos() { return s_weaponNodeCamRelRenderPos; }

	void GetRenderCameraTransform(RE::NiPoint3& outPos, RE::NiPoint3& outFwd, RE::NiPoint3& outRight, RE::NiPoint3& outUp)
	{
		outPos   = s_renderCamPos;
		outFwd   = s_renderCamFwd;
		outRight = s_renderCamRight;
		outUp    = s_renderCamUp;
	}

	void GetBarrelPoseDeviation(float& outRoll, float& outPitch, float& outYaw)
	{
		outRoll  = s_barrelPoseEuler.x;
		outPitch = s_barrelPoseEuler.y;
		outYaw   = s_barrelPoseEuler.z;
	}

	std::uint64_t GetFrameCounter()            { return s_frameCounter; }
	float         GetCurrentZoomMagnification() { return s_currentZoomMagnification; }

	float GetCurrentVerticalFovRad()
	{
		auto* cam = *s_ptr_1stPersonCamera;
		if (!cam) return 0.f;
		auto* niCam = reinterpret_cast<RE::NiCamera*>(cam);
		if (!niCam || niCam->frustum.fNear <= 0.001f) return 0.f;
		// NiFrustum is symmetric top/bottom around the view axis, so half-angle = atan(fTop / fNear).
		return 2.0f * std::atan(niCam->frustum.fTop / niCam->frustum.fNear);
	}
	float         GetCurrentLeanRollRad()       { return s_currentLeanRollRad; }
	float         GetSmoothedLeanRollRad()      { return s_smoothedLeanRollRad; }

	bool  IsSprintTracking()    { return SprintTransition::IsTracking(); }
	bool  IsSprintExiting()     { return SprintTransition::IsExiting(); }
	float GetSprintCurveTimer() { return SprintTransition::GetCurveTimer(); }

	void OpenADSDiagWindow(float seconds)
	{
	}

	void Install()
	{
		static bool installed = false;
		if (installed) return;
		installed = true;

		s_procRotate.MakeIdentity();
		s_origCamR.MakeIdentity();

		const MH_STATUS initStatus = MH_Initialize();
		if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
			F4SE::log::error("CameraHooks::Install - MH_Initialize failed ({})", MH_StatusToString(initStatus));
			return;
		}

		REL::Relocation<uintptr_t> locCamLoc{ REL::ID(598404) };
		MH_CreateHook(reinterpret_cast<void*>(locCamLoc.address()), reinterpret_cast<void*>(&HookedSet1stPersonCameraLocation), reinterpret_cast<void**>(&s_origSet1stPersonCameraLocation));
		MH_EnableHook(reinterpret_cast<void*>(locCamLoc.address()));

		REL::Relocation<uintptr_t> locCamRot{ REL::ID(76526) };
		MH_CreateHook(reinterpret_cast<void*>(locCamRot.address()), reinterpret_cast<void*>(&HookedMove1stPersonToOrigin), reinterpret_cast<void**>(&s_origMove1stPersonToOrigin));
		MH_EnableHook(reinterpret_cast<void*>(locCamRot.address()));

		REL::Relocation<uintptr_t> locMuzzle{ REL::ID(1311341) };
		MH_CreateHook(reinterpret_cast<void*>(locMuzzle.address()), reinterpret_cast<void*>(&HookedPosition3D), reinterpret_cast<void**>(&s_origMuzzleFlashPosition3D));
		MH_EnableHook(reinterpret_cast<void*>(locMuzzle.address()));

		REL::Relocation<uintptr_t> locUpdates{ REL::ID(556439) };
		MH_CreateHook(reinterpret_cast<void*>(locUpdates.address()), reinterpret_cast<void*>(&HookedRunActorUpdates), reinterpret_cast<void**>(&s_origRunActorUpdates));
		MH_EnableHook(reinterpret_cast<void*>(locUpdates.address()));

		F4SE::log::info("CameraHooks::Install - Hooked 1stPerson Rendering and Skeleton Proxy Logic");
	}
}
