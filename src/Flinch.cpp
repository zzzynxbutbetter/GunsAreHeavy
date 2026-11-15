#include "pch.h"
#include "Flinch.h"
#include "VignetteOverlay.h"
#include "InertiaUpdate.h"
#include "MathUtils.h"
#include "CameraHooks.h"
#include "WeightScaling.h"
#include "SpecialScaling.h"
#include "SharedTuning.h"
#include "MovementScaling.h"
#include "ProximityBrace.h"
#include "RaycastUtils.h"
#include "FatigueSystem.h"
#include "RaiseSuppression.h"
#include "FidgetSound.h"
#include <mutex>
#include <unordered_map>
#include <cmath>
#include <algorithm>
#include <cstdio>

namespace
{
	using namespace Flinch;  // tuning constants now live in Flinch.h

	static float s_sprintBlockTimer = 0.0f; // don't touch this
	static float s_flinchAccumulation = 0.0f; // don't touch this
	static float s_combatPressure = 0.0f;

	static float s_grenadeADSBlend    = 0.0f; // eases toward RaiseSuppression::IsADSActive() — see kGrenadeWhooshADSBlendSpringK
	static float s_grenadeADSBlendVel = 0.0f;

	// Last real Tick() delta, used as dt for the simulate grid's synthetic events.
	static float s_lastRealDt = 1.0f / 60.0f;

	// 5-second-delayed Sprint Interrupt simulate buttons — see SimulateSprintInterruptBlock.
	static bool  s_pendingSprintInterrupt = false;
	static float s_pendingSprintInterruptTimer = 0.0f;
	static float s_pendingSprintInterruptDuration = 0.0f;
	static bool  s_pendingSprintInterruptIsMax = false; // which button's Notice to update

	// One in-flight direction-grid flyby simulation: constant max-intensity impulse for the flyby duration.
	// Only one runs at a time. See ARCHITECTURE.md#Flinch.
	struct DirFlybySim {
		bool active = false;
		RE::NiPoint3 dir{};
		bool isGrenade = false;
		bool skipAccumulation = true, skipVignette = true, skipCombatPressure = true, skipSprintInterrupt = true;
		float duration = 0.f;
		float elapsed = 0.f;
	};
	static DirFlybySim s_dirFlyby;

	// Starts (or replaces) the flyby simulation. a_maxDist/a_speed only set how long it lasts
	// (2 * a_maxDist / a_speed, a real projectile's time within detection range).
	void StartDirFlyby(const RE::NiPoint3& a_dir, bool a_isGrenade, float a_maxDist, float a_speed,
	                    bool a_skipAccumulation, bool a_skipVignette, bool a_skipCombatPressure, bool a_skipSprintInterrupt)
	{
		s_dirFlyby.active = true;
		s_dirFlyby.dir = a_dir;
		s_dirFlyby.isGrenade = a_isGrenade;
		s_dirFlyby.skipAccumulation = a_skipAccumulation;
		s_dirFlyby.skipVignette = a_skipVignette;
		s_dirFlyby.skipCombatPressure = a_skipCombatPressure;
		s_dirFlyby.skipSprintInterrupt = a_skipSprintInterrupt;
		s_dirFlyby.duration = (a_speed > 1e-3f) ? (2.0f * a_maxDist / a_speed) : 0.0f;
		s_dirFlyby.elapsed = 0.f;
	}

	// Forward-declared: defined further down, shared with the real projectile path.
	void ApplyFlinchImpulseFromDir(const RE::NiPoint3& a_dir, float a_intensity, bool a_isGrenade, float a_dt,
	                                float a_accumRateScale, bool a_skipAccumulation, bool a_skipVignette,
	                                bool a_skipCombatPressure, bool a_skipSprintInterrupt);

	// Advances the in-flight flyby simulation by a_dt, applying a constant maximum-intensity
	// impulse every tick until its duration elapses.
	void TickDirFlyby(float a_dt)
	{
		if (!s_dirFlyby.active) return;

		// Last step is truncated to the remaining time, so total applied is rate * duration at any framerate.
		const float step = std::min(a_dt, s_dirFlyby.duration - s_dirFlyby.elapsed);
		s_dirFlyby.elapsed += std::max(step, 0.0f);
		if (s_dirFlyby.elapsed >= s_dirFlyby.duration) s_dirFlyby.active = false;
		if (step <= 0.0f) return;

		ApplyFlinchImpulseFromDir(s_dirFlyby.dir, 1.0f, s_dirFlyby.isGrenade, step, /*accumRateScale=*/1.0f,
			s_dirFlyby.skipAccumulation, s_dirFlyby.skipVignette, s_dirFlyby.skipCombatPressure, s_dirFlyby.skipSprintInterrupt);
	}

	// Settle-fidget: numeric-diff pseudo-velocity of the flinch spring's rotational magnitude — see
	// ARCHITECTURE.md#FidgetSound.
	static MathUtils::NumericVelocityTracker s_fidgetSpeedTracker{};
	static float s_fidgetSpeed = 0.0f;
	static FidgetSound::SettleFidgetState s_fidgetState{};

	// Shared 8-direction table (N, NE, E, SE, S, SW, W, NW); only x (right) and z (forward) matter.
	// Forward must go in the z slot or pitch is always zero. See ARCHITECTURE.md#Flinch.
	constexpr float kInvSqrt2 = 0.70710678f;
	static const RE::NiPoint3 kDirectionVectors[8] = {
		{  0.0f,       0.0f,  1.0f }, // N
		{  kInvSqrt2,  0.0f,  kInvSqrt2 }, // NE
		{  1.0f,       0.0f,  0.0f }, // E
		{  kInvSqrt2,  0.0f, -kInvSqrt2 }, // SE
		{  0.0f,       0.0f, -1.0f }, // S
		{ -kInvSqrt2,  0.0f, -kInvSqrt2 }, // SW
		{ -1.0f,       0.0f,  0.0f }, // W
		{ -kInvSqrt2,  0.0f,  kInvSqrt2 }, // NW
	};

	// Ground-truth isolation shared by the Flinch Scaling getters: six simulate toggles, the rest neutral.
	// See ARCHITECTURE.md#Flinch.
	bool AnyImpulseScalingSim()
	{
		return kSimImpulseWeaponBonus || kSimImpulseArmorBonus || kSimImpulsePerBonus ||
			kSimImpulseVignettePerBonus || kSimImpulseCrouchBonus || kSimImpulsePowerArmorBonus;
	}

	// Returns [0, 1]: 1.0 = fully open LOS, lower = attenuated by geometry.
	float ComputeExplosionOcclusion(const RE::NiPoint3& a_eyePos, const RE::NiPoint3& a_blastCenter, float& a_outCoveredDist)
	{
		a_outCoveredDist = 0.0f;
		if (!RaycastUtils::TryInitLayer()) return 1.0f;
		auto* cell = RaycastUtils::GetCellForPlayer();
		if (!cell) return 1.0f;

		const float totalDist = std::sqrt(MathUtils::LenSq(a_blastCenter - a_eyePos));
		if (totalDist < 1.0f) return 1.0f;

		// Forward ray: camera → blast center
		const float fwdFrac = RaycastUtils::CastRayFraction(cell, a_eyePos, a_blastCenter);
		if (fwdFrac >= 1.0f) return 1.0f;

		// Reverse ray: blast center → camera
		const float revFrac = RaycastUtils::CastRayFraction(cell, a_blastCenter, a_eyePos);

		const float d_front     = fwdFrac * totalDist;
		const float d_rev       = (revFrac < 1.0f) ? revFrac * totalDist : 0.0f;
		const float coveredDist = std::max(0.0f, totalDist - d_front - d_rev);

		a_outCoveredDist = coveredDist;
		const float thicknessAtten = std::exp(-coveredDist / kOcclusionThicknessScale);
		return kOcclusionMinTransmission + (1.0f - kOcclusionMinTransmission) * thicknessAtten;
	}

	// A one-shot event (hitscan beam, missile wall impact) has no transit time; it lasts a fixed 1/90 s.
	constexpr float kOneShotEventDt = 1.0f / 90.0f;

	// Fraction [0, 1] of segment a->b lying inside the sphere (center, radius).
	float SegmentFractionInSphere(const RE::NiPoint3& a_a, const RE::NiPoint3& a_b, const RE::NiPoint3& a_center, float a_radius)
	{
		const RE::NiPoint3 d = a_b - a_a;
		const RE::NiPoint3 f = a_a - a_center;
		const float A = MathUtils::Dot(d, d);
		const float C = MathUtils::Dot(f, f) - a_radius * a_radius;
		if (A < 1e-6f) return C <= 0.0f ? 1.0f : 0.0f;
		const float B = 2.0f * MathUtils::Dot(f, d);
		const float disc = B * B - 4.0f * A * C;
		if (disc <= 0.0f) return 0.0f;
		const float root = std::sqrt(disc);
		const float t0 = std::clamp((-B - root) / (2.0f * A), 0.0f, 1.0f);
		const float t1 = std::clamp((-B + root) / (2.0f * A), 0.0f, 1.0f);
		return t1 - t0;
	}

	// Projectile tracking
	struct ProjectileState {
		RE::NiPoint3 lastPos;
		bool hasValidLastPos = false;
		bool handledBeam = false;
		bool handledImpact = false; // missile wall-impact flinch already applied
		float lastSpeed = 0.0f;     // last full-frame measured speed; the impact frame's own is truncated
	};
	static std::unordered_map<std::uint32_t, ProjectileState> s_projectileTracker;
	static std::mutex s_trackerMutex;

#ifdef GUNSAREHEAVY_OVERLAY
	struct TrackingProj {
		std::uint32_t formID;
		RE::NiPoint3 pos;
		float distanceToPlayer;
		bool inRange;
		bool isBeam;
		bool isMissile;
		bool isGrenade;
		float speed = 0.f;  // grenades only; units/s — used to tune kGrenadeWhooshRefSpeed
		float age = 0.f;
	};

	struct TrackingExpl {
		std::uint32_t formID;
		RE::NiPoint3 pos;
		float radius;
		float maxDist;
		float force;
		float distanceToPlayer;
		float occlusion;
		float coveredDist;
		float groundZ;
		float age = 0.f;
	};

	static std::vector<TrackingProj> s_activeProjectiles;
	static std::vector<TrackingExpl> s_activeExplosions;
	static std::mutex s_telemetryMutex;

	// Last flinch variables
	static bool s_hasLastFlinch = false;
	static RE::NiPoint3 s_lastFlinchVector;
	static float s_lastFlinchIntensity = 0.f;
	static float s_lastFlinchDist = 0.f;
	static bool s_lastFlinchIsGrenade = false;
	static float s_accumRiseMult = 1.0f; // last bullet/beam near-miss event's accum-rise multiplier
#endif

	// Vignette state — strength derives from the shared s_flinchAccumulation (bullet/beam and
	// explosions both rise it; grenade whoosh does not — see ApplyFlinchImpulse/ApplyExplosionImpulse).
	static RE::TESImageSpaceModifier* s_vignetteIMOD  = nullptr;

	// Interrupts sprint if effective flinch intensity (Perception-scaled) is above threshold.
	void TriggerSprintInterrupt(float a_rawIntensity)
	{
		const float effectiveIntensity = a_rawIntensity * Flinch::GetFlinchImpulseMult();
		if (effectiveIntensity < kSprintInterruptThreshold) return;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		// Detect sprint via toggle flag or speed above the sprint threshold.
		const bool isSprinting = player->sprintToggled ||
		                         (MovementScaling::GetCurrentSpeed() > MovementScaling::GetRefSpeed());
		if (!isSprinting) return;

		const float normalizedExcess = (effectiveIntensity - kSprintInterruptThreshold) /
		                               (1.0f - kSprintInterruptThreshold);
		const float duration = MathUtils::Lerp(kSprintInterruptMinDuration, kSprintInterruptMaxDuration,
		                                       std::clamp(normalizedExcess, 0.0f, 1.0f));

		if (duration > s_sprintBlockTimer) {
			s_sprintBlockTimer = duration;
			player->sprintToggled = false;
			player->NotifyAnimationGraphImpl("SprintStop");
		}
	}

	// Applies a real sprint block of a_duration seconds; used by gameplay and the delayed Sprint Interrupt sims.
	void ApplySprintBlock(float a_duration)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;
		if (a_duration > s_sprintBlockTimer) {
			s_sprintBlockTimer = a_duration;
			player->sprintToggled = false;
			player->NotifyAnimationGraphImpl("SprintStop");
		}
	}

	// Trajectory math
	RE::NiPoint3 GetClosestPointOnSegment(const RE::NiPoint3& a_p, const RE::NiPoint3& a_a, const RE::NiPoint3& a_b)
	{
		RE::NiPoint3 ab = a_b - a_a;
		float l2 = MathUtils::Dot(ab, ab);
		if (l2 < 1e-6f) return a_a;
		float t = MathUtils::Dot(a_p - a_a, ab) / l2;
		return a_a + ab * std::clamp(t, 0.0f, 1.0f);
	}

	// Core impulse application from a local-space direction (x=right, z=forward); shared by the real
	// projectile path and the simulate grids. See ARCHITECTURE.md#Flinch.
	void ApplyFlinchImpulseFromDir(const RE::NiPoint3& a_dir, float a_intensity, bool a_isGrenade, float a_dt,
	                                float a_accumRateScale, bool a_skipAccumulation, bool a_skipVignette,
	                                bool a_skipCombatPressure, bool a_skipSprintInterrupt)
	{
		if (!Flinch::kEnabled) return;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		const RE::NiPoint3& dir = a_dir;

#ifdef GUNSAREHEAVY_OVERLAY
		s_hasLastFlinch = true;
		s_lastFlinchVector = dir;
		s_lastFlinchIntensity = a_intensity;
		s_lastFlinchDist = 0.f; // synthetic direction has no meaningful distance
		s_lastFlinchIsGrenade = a_isGrenade;
#endif

		// Rotation: head turns toward the near-miss
		// InertiaUpdate mapping: spring x=Pitch, y=Yaw, z=Roll
		// Rates are per second; a_dt (time spent in range this call) makes the kick framerate-independent.
		const float rotKick   = kFlinchRotImpulseRate * a_intensity * a_dt;
		const float transKick = kFlinchTransImpulseRate * a_intensity * a_dt;
		float pitchImpulse = -dir.z * rotKick;
		float yawImpulse   = -dir.x * rotKick;
		float rollImpulse  =  (dir.x * dir.z) * rotKick * 1.5f;

		// Translation: body recoils away from the projectile path
		// dir points toward the projectile, so negate for "away" direction
		float transX = -dir.x * transKick;
		float transZ = -dir.z * transKick;

		// Weight (heavier = less flinch), Perception (higher = less flinch), Crouch (less flinch), Bracing (less flinch)
		const bool anyImpulseSim = AnyImpulseScalingSim();
		float flinchScale = Flinch::GetFlinchImpulseScale() * Flinch::GetFlinchImpulseMult();
		const bool isCrouchingEff = kSimImpulseCrouchBonus || (!anyImpulseSim && player->stance == 1u);
		if (isCrouchingEff) flinchScale *= (1.0f - kFlinchCrouchBonusFrac);
		flinchScale *= (1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kFlinch));

		pitchImpulse *= flinchScale;
		yawImpulse   *= flinchScale;
		rollImpulse  *= flinchScale;
		transX       *= flinchScale;
		transZ       *= flinchScale;

		if (!a_skipSprintInterrupt) {
			TriggerSprintInterrupt(a_intensity);  // raw intensity — physical force, not player resistance
		}

		if (a_isGrenade) {
			pitchImpulse *= (1.0f + kGrenadeWhooshBonusFrac);
			yawImpulse   *= (1.0f + kGrenadeWhooshBonusFrac);
			rollImpulse  *= (1.0f + kGrenadeWhooshBonusFrac);
			transX       *= (1.0f + kGrenadeWhooshBonusFrac);
			transZ       *= (1.0f + kGrenadeWhooshBonusFrac);

			const float adsMult = 1.0f - kGrenadeWhooshADSBonusFrac * s_grenadeADSBlend;
			pitchImpulse *= adsMult;
			yawImpulse   *= adsMult;
			rollImpulse  *= adsMult;
			transX       *= adsMult;
			transZ       *= adsMult;
		} else {
			// Bullet/beam accumulation: first near-miss is soft, sustained suppression escalates.
			float accumMult;
			if (!a_skipAccumulation) {
				const float fatigueFactor = FatigueSystem::GetControlFactor();
				const float fatigueMult = 1.0f + kFlinchAccum_FatiguePenaltyFrac * (1.0f - fatigueFactor);
				const float percMult = 1.0f - kFlinchAccum_PerceptionBonusFrac_Max * SpecialScaling::GetPerceptionLerp();
				const float crouchMult = (player->stance == 1u) ? (1.0f - kFlinchAccum_CrouchBonusFrac) : 1.0f;
				const float powerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f - kFlinchAccum_PowerArmorBonusFrac) : 1.0f;
				const float accumRiseMult = fatigueMult * percMult * crouchMult * powerArmorMult;
#ifdef GUNSAREHEAVY_OVERLAY
				s_accumRiseMult = accumRiseMult;
#endif

				s_flinchAccumulation = std::min(1.0f, s_flinchAccumulation + kFlinchAccumRisePerEvent * a_intensity * a_accumRateScale * accumRiseMult * a_dt);
				accumMult = kFlinchAccumMinScale + (1.0f - kFlinchAccumMinScale) * std::pow(s_flinchAccumulation, kFlinchAccumCurve);
			} else {
				accumMult = 1.0f; // isolated preview: always shows the "maximum" shape
			}
			pitchImpulse *= accumMult;
			yawImpulse   *= accumMult;
			rollImpulse  *= accumMult;
			transX       *= accumMult;
			transZ       *= accumMult;
		}

		if (!a_skipCombatPressure) {
			if (a_isGrenade) {
				s_combatPressure = std::min(1.0f, s_combatPressure + kGrenadeCombatPressureRisePerEvent * a_intensity * a_dt);
			} else {
				s_combatPressure = std::min(1.0f, s_combatPressure + kCombatPressureRisePerEvent * a_intensity * a_accumRateScale * a_dt);
			}
		}

		InertiaUpdate::ApplyImpulse(pitchImpulse, yawImpulse, rollImpulse, InertiaUpdate::SpringType::kFlinch_Rot);
		InertiaUpdate::ApplyImpulse(transX, 0.0f, transZ, InertiaUpdate::SpringType::kFlinch_Trans);

		if (!a_isGrenade && !a_skipVignette && s_vignetteIMOD && s_flinchAccumulation < 1.0f) {
			using ApplyIMOD_t = void(*)(RE::TESImageSpaceModifier*, float, RE::NiAVObject*);
			static REL::Relocation<ApplyIMOD_t> s_applyIMOD{ REL::ID(179769) };
			const float vigScale = Flinch::GetFlinchVignetteMult();
			s_applyIMOD(s_vignetteIMOD, s_flinchAccumulation * kFlinchVignetteStrength * vigScale, nullptr);
		}
	}

	// Real projectile path: derives a local-space direction/intensity from an actual near-miss
	// world point, then applies it exactly like a real event (no bypass flags set).
	void TriggerFlinch(const RE::NiPoint3& a_closestPoint, float a_intensity, bool a_isGrenade, float a_dt, float a_accumRateScale = 1.0f)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		RE::NiPoint3 eyePos;
		RE::NiPoint3 eyeDir;
		player->GetEyeVector(eyePos, eyeDir, true);

		RE::NiPoint3 toProj = a_closestPoint - eyePos;
		float dist = std::sqrt(MathUtils::LenSq(toProj));
		if (dist < 0.1f) dist = 0.1f;

		RE::NiMatrix3 camRot = MathUtils::GetCameraRotationMatrix(-player->data.angle.x, -player->data.angle.z, 0.f);
		RE::NiMatrix3 invRot = MathUtils::MatTranspose(camRot);
		RE::NiPoint3 localToProj = MathUtils::MatVecMul(invRot, toProj);
		RE::NiPoint3 dir = localToProj * (1.0f / dist);

#ifdef GUNSAREHEAVY_OVERLAY
		s_lastFlinchDist = dist; // overwritten by ApplyFlinchImpulseFromDir's 0.f otherwise
#endif

		ApplyFlinchImpulseFromDir(dir, a_intensity, a_isGrenade, a_dt, a_accumRateScale,
			/*skipAccumulation=*/false, /*skipVignette=*/false, /*skipCombatPressure=*/false, /*skipSprintInterrupt=*/false);

#ifdef GUNSAREHEAVY_OVERLAY
		s_lastFlinchDist = dist;
#endif
	}

	void ProcessProjectile(RE::Projectile* a_proj, float a_dt)
	{
		if (!a_proj) return;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		// Skip player-fired projectiles
		auto shooter = a_proj->shooter.get();
		if (shooter.get() == static_cast<RE::TESObjectREFR*>(player))
			return;

		// Skip if this projectile hit the player (handled as damage, not near-miss).
		// Set kFlinchOnDirectHit = true to fire flinch even on direct hits.
		if (!kFlinchOnDirectHit) {
			for (const auto& impact : a_proj->impacts) {
				auto collidee = impact.collidee.get();
				if (collidee.get() == static_cast<RE::TESObjectREFR*>(player))
					return;
			}
		}

		RE::NiPoint3 eyePos;
		RE::NiPoint3 eyeDir;
		player->GetEyeVector(eyePos, eyeDir, true);

		std::lock_guard<std::mutex> lock(s_trackerMutex);
		auto& state = s_projectileTracker[a_proj->formID];

		RE::NiPoint3 livePoint;  // this frame's closest-approach point — used for telemetry every frame
		RE::NiPoint3 firePoint;  // point to fire flinch at, only meaningful when trigger == true
		bool trigger        = false;  // fire TriggerFlinch this call
		bool wallBlocked    = false;
		float beamFlinchScale = 1.0f;
		float measuredSpeed  = 0.f;  // measured from position delta, not a_proj->velocity (unreliable at rest)
		RE::NiPoint3 segStart;       // this frame's travel segment (non-beam only)
		RE::NiPoint3 segEnd;
		bool hasSegment = false;

		if (a_proj->IsBeamProjectile()) {
			auto* beam = static_cast<RE::BeamProjectile*>(a_proj);

			// Detect FormID recycling: different muzzle origin means a new beam reused this ID
			if (state.handledBeam) {
				RE::NiPoint3 delta = beam->launchData.origin - state.lastPos;
				if (MathUtils::LenSq(delta) > 1.0f)
					state.handledBeam = false;
			}
			if (state.handledBeam) return;

			state.handledBeam = true;
			state.lastPos = beam->launchData.origin;
			beamFlinchScale = 1.0f + kBeamFlinchPenaltyFrac;

			RE::NiPoint3 beamOrigin = beam->launchData.origin;
			RE::NiPoint3 beamEnd;

			if (!a_proj->impacts.empty()) {
				beamEnd = a_proj->impacts[0].location;

				RE::NiPoint3 seg = beamEnd - beamOrigin;
				float segLenSq = MathUtils::LenSq(seg);
				const bool hitPlayer = a_proj->impacts[0].collidee.get().get() == static_cast<RE::TESObjectREFR*>(player);
				if (!hitPlayer && segLenSq > 1e-6f && MathUtils::Dot(eyePos - beamOrigin, seg) > segLenSq) {
					// Obstruction (wall, NPC, floor...) stopped beam before the player's depth
					wallBlocked = true;
					livePoint = beamEnd;
					firePoint = livePoint;
					trigger = true;
				}
			} else {
				// No impact — reconstruct direction from launch angles
				float zAng = beam->launchData.zAngle;
				float xAng = beam->launchData.xAngle;
				float cosX = std::cos(xAng);
				RE::NiPoint3 dir{
					std::sin(zAng) * cosX,
					std::cos(zAng) * cosX,
					-std::sin(xAng)
				};
				float len = std::sqrt(MathUtils::LenSq(dir));
				if (len < 0.001f) return;
				constexpr float kBeamTraceDistance = 5000.0f;
				beamEnd = beamOrigin + dir * (1.0f / len) * kBeamTraceDistance;
			}

			if (!wallBlocked) {
				livePoint = GetClosestPointOnSegment(eyePos, beamOrigin, beamEnd);
				firePoint = livePoint;
				trigger = true;
			}
		} else {
			if (!state.hasValidLastPos) {
				state.lastPos = a_proj->data.location;
				state.hasValidLastPos = true;
				return;
			}

			const float moveDistSq = MathUtils::DistSq(state.lastPos, a_proj->data.location);
			measuredSpeed = (a_dt > 1e-5f) ? std::sqrt(moveDistSq) / a_dt : 0.f;
			if (a_proj->impacts.empty()) state.lastSpeed = measuredSpeed;

			segStart = state.lastPos;
			segEnd = a_proj->data.location;
			hasSegment = true;
			livePoint = GetClosestPointOnSegment(eyePos, state.lastPos, a_proj->data.location);
			state.lastPos = a_proj->data.location;
			firePoint = livePoint;
			trigger = true;

			// Missile stopped short of the player by an obstruction: one extra flinch from the impact point.
			if (a_proj->impacts.empty()) {
				state.handledImpact = false;
			} else if (!state.handledImpact && !a_proj->IsGrenadeProjectile()) {
				state.handledImpact = true;
				const auto& impact = a_proj->impacts[0];
				const bool hitPlayer = impact.collidee.get().get() == static_cast<RE::TESObjectREFR*>(player);
				const RE::NiPoint3 seg = impact.location - segStart;
				const float segLenSq = MathUtils::LenSq(seg);
				const float impactDistSq = MathUtils::DistSq(eyePos, impact.location);
				if (!hitPlayer && kMissileWallImpactMult > 0.0f && segLenSq > 1e-6f &&
				    MathUtils::Dot(eyePos - segStart, seg) > segLenSq && impactDistSq < kFlinchMaxDistance * kFlinchMaxDistance) {
					const float falloff = 1.0f - std::sqrt(impactDistSq) / kFlinchMaxDistance;
					// The impact frame's measured speed is truncated (partial travel / full dt); use the last full frame's.
					const float impactSpeed = std::max(state.lastSpeed, measuredSpeed);
					const float speedScale = MathUtils::SmoothStep01(std::clamp(impactSpeed / kMissileSpeedRef, 0.0f, 1.0f));
					TriggerFlinch(impact.location, falloff * falloff * kMissileWallImpactMult, false, kOneShotEventDt, speedScale);				}
			}
		}

		{
			bool isGrenade = a_proj->IsGrenadeProjectile();
			float maxDist  = isGrenade ? kFlinchMaxDistance_Grenade : kFlinchMaxDistance;

#ifdef GUNSAREHEAVY_OVERLAY
			{
				std::lock_guard<std::mutex> telLock(s_telemetryMutex);
				float distVal = std::sqrt(MathUtils::DistSq(eyePos, livePoint));
				bool isBeam = a_proj->IsBeamProjectile();
				bool isMissile = !isGrenade && !isBeam;
				float speedVal = measuredSpeed;

				auto it = std::find_if(s_activeProjectiles.begin(), s_activeProjectiles.end(), [&](const TrackingProj& p) {
					return p.formID == a_proj->formID;
				});
				if (it != s_activeProjectiles.end()) {
					it->pos = a_proj->data.location;
					it->distanceToPlayer = distVal;
					it->inRange = (distVal < maxDist);
					it->speed = speedVal;
					it->age = 0.f;
				} else {
					s_activeProjectiles.push_back({
						.formID = a_proj->formID,
						.pos = a_proj->data.location,
						.distanceToPlayer = distVal,
						.inRange = (distVal < maxDist),
						.isBeam = isBeam,
						.isMissile = isMissile,
						.isGrenade = isGrenade,
						.speed = speedVal,
						.age = 0.f
					});
				}
			}
#endif

			if (trigger) {
				float distSq = MathUtils::DistSq(eyePos, firePoint);

				if (distSq < maxDist * maxDist) {
					float dist      = std::sqrt(distSq);
					float intensity = std::pow(1.0f - (dist / maxDist), 2.0f);
					intensity *= beamFlinchScale;
					if (wallBlocked) intensity *= kBeamWallBlockedMult;

					float whooshScale = 1.0f;
					float accumRateScale = 1.0f;
					if (isGrenade) {
						// 0 at rest (no whoosh for landed grenades/mines) to 1 at reference speed.
						whooshScale = MathUtils::SmoothStep01(std::clamp(measuredSpeed / kGrenadeWhooshRefSpeed, 0.0f, 1.0f));
						intensity *= whooshScale;
					} else if (!a_proj->IsBeamProjectile()) {
						accumRateScale = MathUtils::SmoothStep01(std::clamp(measuredSpeed / kMissileSpeedRef, 0.0f, 1.0f));
					}

					// Time actually spent in detection range this frame, so rates don't depend on framerate.
					float eventDt = a_dt;
					if (a_proj->IsBeamProjectile()) eventDt = kOneShotEventDt;
					else if (hasSegment) eventDt = a_dt * SegmentFractionInSphere(segStart, segEnd, eyePos, maxDist);

					if (!isGrenade || whooshScale > 0.0f) {
						TriggerFlinch(firePoint, intensity, isGrenade, eventDt, accumRateScale);
					}
				}
			}
		}
	}

	// Core explosion impulse from a local-space direction pointing away from the blast; shared by the
	// real explosion hook and the Explosions simulate grid.
	void ApplyExplosionImpulseFromDir(const RE::NiPoint3& a_localDir, float a_intensity, bool a_skipAccumulation,
	                                   bool a_skipVignette, bool a_skipCombatPressure, bool a_skipSprintInterrupt)
	{
		if (!Flinch::kEnabled) return;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		const RE::NiPoint3& localDir = a_localDir;

#ifdef GUNSAREHEAVY_OVERLAY
		s_hasLastFlinch = true;
		s_lastFlinchVector.x = -localDir.x;
		s_lastFlinchVector.y = -localDir.y;
		s_lastFlinchVector.z = -localDir.z;
		s_lastFlinchIntensity = a_intensity;
		s_lastFlinchIsGrenade = false;
#endif

		// localDir already points away from the blast, spring channel mapping: x=Pitch, y=Yaw, z=Roll.
		float pitchImpulse =  localDir.z * kExplosionMaxRot * a_intensity;
		float yawImpulse   =  -localDir.x * kExplosionMaxRot * a_intensity;
		float rollImpulse = -(localDir.x * localDir.z) * kExplosionMaxRot * 1.5f * a_intensity;

		float transX = localDir.x * kExplosionMaxTrans * a_intensity;
		float transZ = localDir.z * kExplosionMaxTrans * a_intensity;

		// Weight (heavier = less flinch), Perception (higher = less flinch), Crouch (less flinch), Bracing (less flinch)
		const bool anyImpulseSim = AnyImpulseScalingSim();
		float flinchScale = Flinch::GetFlinchImpulseScale() * Flinch::GetFlinchImpulseMult();
		const bool isCrouchingEff = kSimImpulseCrouchBonus || (!anyImpulseSim && player->stance == 1u);
		if (isCrouchingEff) flinchScale *= (1.0f - kFlinchCrouchBonusFrac);
		flinchScale *= (1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kFlinch));

		pitchImpulse *= flinchScale;
		yawImpulse   *= flinchScale;
		rollImpulse  *= flinchScale;
		transX       *= flinchScale;
		transZ       *= flinchScale;

		if (!a_skipSprintInterrupt) {
			TriggerSprintInterrupt(a_intensity);  // raw intensity — physical force, not player resistance
		}

		InertiaUpdate::ApplyImpulse(pitchImpulse, yawImpulse, rollImpulse, InertiaUpdate::SpringType::kExplosion_Rot);
		InertiaUpdate::ApplyImpulse(transX, 0.0f, transZ,                  InertiaUpdate::SpringType::kExplosion_Trans);

		if (!a_skipAccumulation) {
			s_flinchAccumulation = std::min(1.0f, s_flinchAccumulation + kExplosionFlinchAccumRise * a_intensity);
		}

		if (!a_skipVignette && s_vignetteIMOD && s_flinchAccumulation < 1.0f) {
			using ApplyIMOD_t = void(*)(RE::TESImageSpaceModifier*, float, RE::NiAVObject*);
			static REL::Relocation<ApplyIMOD_t> s_applyIMOD{ REL::ID(179769) };
			const float vigScale = Flinch::GetFlinchVignetteMult();
			s_applyIMOD(s_vignetteIMOD, s_flinchAccumulation * kFlinchVignetteStrength * vigScale, nullptr);
		}

		if (!a_skipCombatPressure) {
			s_combatPressure = std::min(1.0f, s_combatPressure + kCombatPressureLargeRise * a_intensity);
		}
	}

	void ProcessExplosion(RE::Explosion* a_expl)
	{
		if (!Flinch::kEnabled) return;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		RE::NiPoint3 eyePos;
		RE::NiPoint3 eyeDir;
		player->GetEyeVector(eyePos, eyeDir, true);

		RE::NiPoint3 blastCenter = a_expl->data.location;

		// Skip if position appears uninitialized (all-zero means Initialize hasn't set it yet)
		if (blastCenter.x == 0.0f && blastCenter.y == 0.0f && blastCenter.z == 0.0f) return;

		float outerR  = a_expl->outerRadius;
		float maxDist = std::max(outerR * kExplosionFlinchRadiusMult, static_cast<float>(kExplosionFlinchMinRadius));

		float distSq = MathUtils::DistSq(eyePos, blastCenter);
		float dist   = std::sqrt(distSq);

		if (distSq >= maxDist * maxDist) return;

		auto* base = a_expl->GetObjectReference();
		auto* explosionBase = base ? base->As<RE::BGSExplosion>() : nullptr;
		float actualForce = explosionBase ? explosionBase->data.force : kExplosionForceReference;
		float forceScale  = actualForce / kExplosionForceReference;

		float intensity = (1.0f - (dist / maxDist)) * forceScale;

		// Attenuate by geometry between player and blast.
		float coveredDist = 0.f;
		const float occlusionScale = ComputeExplosionOcclusion(eyePos, blastCenter, coveredDist);

		float groundZ = blastCenter.z - 10.0f;
		if (RaycastUtils::TryInitLayer()) {
			auto* cell = RaycastUtils::GetCellForPlayer();
			if (cell) {
				RE::NiPoint3 downPos = blastCenter;
				downPos.z -= 500.0f;
				float frac = RaycastUtils::CastRayFraction(cell, blastCenter, downPos);
				if (frac < 1.0f) {
					groundZ = blastCenter.z - frac * 500.0f;
				}
			}
		}

#ifdef GUNSAREHEAVY_OVERLAY
		{
			std::lock_guard<std::mutex> telLock(s_telemetryMutex);
			s_activeExplosions.push_back({
				.formID = a_expl->formID,
				.pos = blastCenter,
				.radius = outerR,
				.maxDist = maxDist,
				.force = actualForce,
				.distanceToPlayer = dist,
				.occlusion = occlusionScale,
				.coveredDist = coveredDist,
				.groundZ = groundZ,
				.age = 0.f
			});
		}
#endif

		intensity *= occlusionScale;
		if (intensity < 0.01f) return;

		RE::NiPoint3 toPlayer = eyePos - blastCenter;
		float toPlayerDist    = std::sqrt(MathUtils::LenSq(toPlayer));
		if (toPlayerDist < 0.1f) toPlayerDist = 0.1f;

		RE::NiMatrix3 camRot  = MathUtils::GetCameraRotationMatrix(-player->data.angle.x, -player->data.angle.z, 0.f);
		RE::NiMatrix3 invRot  = MathUtils::MatTranspose(camRot);
		RE::NiPoint3 localDir = MathUtils::MatVecMul(invRot, toPlayer * (1.0f / toPlayerDist));

#ifdef GUNSAREHEAVY_OVERLAY
		s_lastFlinchDist = dist; // overwritten by ApplyExplosionImpulseFromDir's default otherwise
#endif

		ApplyExplosionImpulseFromDir(localDir, intensity,
			/*skipAccumulation=*/false, /*skipVignette=*/false, /*skipCombatPressure=*/false, /*skipSprintInterrupt=*/false);

#ifdef GUNSAREHEAVY_OVERLAY
		s_lastFlinchDist = dist;
#endif
	}

	// ---- Hooks ----
	typedef void (*UpdateImpl_t)(RE::Projectile* a_this, float a_dt);
	static UpdateImpl_t g_origMissileUpdate = nullptr;
	static UpdateImpl_t g_origBeamUpdate    = nullptr;
	static UpdateImpl_t g_origGrenadeUpdate = nullptr;

	void MissileUpdate_Hook(RE::Projectile* a_this, float a_dt)
	{
		if (g_origMissileUpdate) g_origMissileUpdate(a_this, a_dt);
		ProcessProjectile(a_this, a_dt);
	}

	void BeamUpdate_Hook(RE::Projectile* a_this, float a_dt)
	{
		if (g_origBeamUpdate) g_origBeamUpdate(a_this, a_dt);
		ProcessProjectile(a_this, a_dt);
	}

	void GrenadeUpdate_Hook(RE::Projectile* a_this, float a_dt)
	{
		if (g_origGrenadeUpdate) g_origGrenadeUpdate(a_this, a_dt);
		ProcessProjectile(a_this, a_dt);
	}

	// Initialize fires exactly once per Explosion object (vtable slot 0xC6).
	// Using Initialize instead of Update eliminates the need for a per-explosion dedup set.
	typedef void (*ExplosionInit_t)(RE::Explosion* a_this);
	static ExplosionInit_t g_origExplosionInit      = nullptr;
	static ExplosionInit_t g_origChainExplosionInit = nullptr;

	void ExplosionInit_Hook(RE::Explosion* a_this)
	{
		if (g_origExplosionInit) g_origExplosionInit(a_this);
		if (!a_this) return;
		ProcessExplosion(a_this);
	}

	void ChainExplosionInit_Hook(RE::Explosion* a_this)
	{
		if (g_origChainExplosionInit) g_origChainExplosionInit(a_this);
		if (!a_this) return;
		ProcessExplosion(a_this);
	}

}

namespace Flinch
{
	// Applies the Stiffness/Damping/Offset caps to InertiaUpdate's springs; called from Install() and
	// from onChanged of the six tunables it reads, so the sliders are live.
	void RefreshSpringParams()
	{
		InertiaUpdate::SpringParams rotParams;
		rotParams.stiffness   = kFlinchStiffness;
		rotParams.dampingMult = kFlinchDamping;
		// Rotation caps are configured in degrees; the spring itself works in spring units.
		rotParams.maxOffset   = kFlinchMaxRotDegrees / std::max(static_cast<float>(kFlinchRotDegreesPerUnit), 1e-3f);
		rotParams.maxSpeed    = 1000.0f;
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kFlinch_Rot, rotParams);

		InertiaUpdate::SpringParams transParams;
		transParams.stiffness   = kFlinchStiffness;
		transParams.dampingMult = kFlinchDamping;
		transParams.maxOffset   = kFlinchMaxTransOffset;
		transParams.maxSpeed    = 1000.0f;
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kFlinch_Trans, transParams);

		InertiaUpdate::SpringParams explosionRotParams;
		explosionRotParams.stiffness   = kExplosionStiffness;
		explosionRotParams.dampingMult = kExplosionDamping;
		explosionRotParams.maxOffset   = kExplosionMaxRotDegrees / std::max(static_cast<float>(kExplosionRotDegreesPerUnit), 1e-3f);
		explosionRotParams.maxSpeed    = 1000.0f;
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kExplosion_Rot, explosionRotParams);

		InertiaUpdate::SpringParams explosionTransParams;
		explosionTransParams.stiffness   = kExplosionStiffness;
		explosionTransParams.dampingMult = kExplosionDamping;
		explosionTransParams.maxOffset   = kExplosionMaxTransOffset;
		explosionTransParams.maxSpeed    = 1000.0f;
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kExplosion_Trans, explosionTransParams);
	}

	float GetFlinchImpulseScale()
	{
		if (!kEnabled) return 1.0f;
		const bool anySim = AnyImpulseScalingSim();
		const float weaponLerp = kSimImpulseWeaponBonus ? 1.0f : (anySim ? 0.0f : WeightScaling::GetWeaponWeightLerp());
		const float armorLerp  = kSimImpulseArmorBonus  ? 1.0f : (anySim ? 0.0f : WeightScaling::GetArmArmorWeightLerp());
		const float weaponMult = 1.0f - kFlinchWeaponBonusFrac_Heavy * weaponLerp;
		const float armorMult  = 1.0f - kFlinchArmorBonusFrac_Heavy * armorLerp;
		return std::clamp(weaponMult * armorMult, SharedTuning::kMinScale, SharedTuning::kMaxScale);
	}

	float GetFlinchImpulseMult()
	{
		if (!kEnabled) return 1.0f;
		const bool anySim = AnyImpulseScalingSim();
		const float perLerp = kSimImpulsePerBonus ? 1.0f : (anySim ? 0.0f : SpecialScaling::GetPerceptionLerp());
		const bool inPowerArmor = kSimImpulsePowerArmorBonus || (!anySim && SpecialScaling::IsInPowerArmor());
		float m = (std::max)(SharedTuning::kStatMinMultFloor, 1.0f - kPerFlinchBonusFrac_Max * perLerp);
		if (inPowerArmor) m *= (1.0f - kPowerArmorFlinchBonusFrac);
		return m;
	}

	float GetFlinchVignetteMult()
	{
		if (!kEnabled) return 1.0f;
		const bool anySim = AnyImpulseScalingSim();
		const float perLerp = kSimImpulseVignettePerBonus ? 1.0f : (anySim ? 0.0f : SpecialScaling::GetPerceptionLerp());
		const bool inPowerArmor = kSimImpulsePowerArmorBonus || (!anySim && SpecialScaling::IsInPowerArmor());
		float m = (std::max)(SharedTuning::kStatMinMultFloor, 1.0f - kPerVignetteBonusFrac_Max * perLerp);
		if (inPowerArmor) m *= (1.0f - kPowerArmorFlinchBonusFrac);
		return m;
	}

	void SimulateBallisticsDirection(int a_dirIndex)
	{
		if (a_dirIndex < 0 || a_dirIndex > 7) return;
		StartDirFlyby(kDirectionVectors[a_dirIndex], /*isGrenade=*/false, kFlinchMaxDistance, kMissileSpeedRef,
			/*skipAccumulation=*/true, /*skipVignette=*/true, /*skipCombatPressure=*/true, /*skipSprintInterrupt=*/true);
	}

	void SimulateExplosionDirection(int a_dirIndex)
	{
		if (a_dirIndex < 0 || a_dirIndex > 7) return;
		// Explosions are a single instantaneous detonation in real gameplay, not something that
		// flies by — kept as one instant impulse, unlike the other three grids.
		ApplyExplosionImpulseFromDir(kDirectionVectors[a_dirIndex], 1.0f,
			/*skipAccumulation=*/true, /*skipVignette=*/true, /*skipCombatPressure=*/true, /*skipSprintInterrupt=*/true);
	}

	void SimulateGrenadeWhooshDirection(int a_dirIndex)
	{
		if (a_dirIndex < 0 || a_dirIndex > 7) return;
		StartDirFlyby(kDirectionVectors[a_dirIndex], /*isGrenade=*/true, kFlinchMaxDistance_Grenade, kGrenadeWhooshRefSpeed,
			/*skipAccumulation=*/true, /*skipVignette=*/true, /*skipCombatPressure=*/true, /*skipSprintInterrupt=*/true);
	}

	void SimulateAccumulationDirection(int a_dirIndex)
	{
		if (a_dirIndex < 0 || a_dirIndex > 7) return;
		// The one deliberate exception: real accumulation/combat pressure/sprint interrupt,
		// only vignette suppressed. See ARCHITECTURE.md#Flinch.
		StartDirFlyby(kDirectionVectors[a_dirIndex], /*isGrenade=*/false, kFlinchMaxDistance, kMissileSpeedRef,
			/*skipAccumulation=*/false, /*skipVignette=*/true, /*skipCombatPressure=*/false, /*skipSprintInterrupt=*/false);
	}

	void SimulateVignettePulse()
	{
		if (!s_vignetteIMOD) return;
		using ApplyIMOD_t = void(*)(RE::TESImageSpaceModifier*, float, RE::NiAVObject*);
		static REL::Relocation<ApplyIMOD_t> s_applyIMOD{ REL::ID(179769) };
		s_applyIMOD(s_vignetteIMOD, kFlinchVignetteStrength, nullptr);
	}

	void SimulateSprintInterruptBlock(float a_duration, bool a_isMax)
	{
		s_pendingSprintInterrupt = true;
		s_pendingSprintInterruptDuration = a_duration;
		s_pendingSprintInterruptTimer = 5.0f;
		s_pendingSprintInterruptIsMax = a_isMax;
	}

	void Install()
	{
		RefreshSpringParams();

		constexpr std::uint32_t kUpdateImplIndex = 0xCF;

		auto hook_vtable = [](REL::ID a_id, std::uint32_t a_index, void* a_hook, void** a_orig) {
			REL::Relocation<std::uintptr_t> vtable{ a_id };
			*a_orig = reinterpret_cast<void*>(vtable.write_vfunc(a_index, reinterpret_cast<std::uintptr_t>(a_hook)));
		};

		hook_vtable(REL::ID(1432029), kUpdateImplIndex, &MissileUpdate_Hook, reinterpret_cast<void**>(&g_origMissileUpdate));
		hook_vtable(REL::ID(700255),  kUpdateImplIndex, &BeamUpdate_Hook,    reinterpret_cast<void**>(&g_origBeamUpdate));
		hook_vtable(REL::ID(17672),   kUpdateImplIndex, &GrenadeUpdate_Hook, reinterpret_cast<void**>(&g_origGrenadeUpdate));

		constexpr std::uint32_t kExplosionInitIndex = 0xC6;
		hook_vtable(REL::ID(1408942), kExplosionInitIndex, &ExplosionInit_Hook,      reinterpret_cast<void**>(&g_origExplosionInit));
		hook_vtable(REL::ID(276490),  kExplosionInitIndex, &ChainExplosionInit_Hook, reinterpret_cast<void**>(&g_origChainExplosionInit));

		auto* dh = RE::TESDataHandler::GetSingleton();
		for (auto* file : dh->compiledFileCollection.smallFiles) {
			if (file && _stricmp(file->GetFilename().data(), "GunsAreHeavy.esp") == 0) {
				std::uint32_t fullID = 0xFE000000
					| (std::uint32_t(file->GetSmallFileCompileIndex()) << 12)
					| 0x801;
				s_vignetteIMOD = static_cast<RE::TESImageSpaceModifier*>(RE::TESForm::GetFormByID(fullID));
				break;
			}
		}
		if (s_vignetteIMOD) {
			// Set once, not a GAHTunable: IMOD timing is asset-baked, so a slider wouldn't be live.
			// See ARCHITECTURE.md#ViewmodelDoFShader.
			s_vignetteIMOD->data.duration = 4.0f;
		}
	}

	float GetCombatPressure()
	{
		return kEnabled ? s_combatPressure : 0.0f;
	}

	float GetVignetteLevel()
	{
		if (!kEnabled) return 0.0f;
		if (kSimMaxVignetteAlpha) return 1.0f;
		return s_flinchAccumulation;
	}

	void Tick(float a_dt)
	{
		s_lastRealDt = a_dt > 1e-5f ? a_dt : s_lastRealDt;

		if (!kEnabled) {
			VignetteOverlay::UpdateAlpha(0.0f); // clears any stale level from before a runtime toggle-off
			return;
		}

		{
			const float blendTarget = RaiseSuppression::IsADSActive() ? 1.0f : 0.0f;
			const float blendC = MathUtils::CriticalDamping(kGrenadeWhooshADSBlendSpringK, 1.0f);
			MathUtils::ExecuteSubsteps(a_dt, [&](float stepDt) {
				const float accel = kGrenadeWhooshADSBlendSpringK * (blendTarget - s_grenadeADSBlend) - blendC * s_grenadeADSBlendVel;
				s_grenadeADSBlendVel += accel * stepDt;
				s_grenadeADSBlend    += s_grenadeADSBlendVel * stepDt;
			});
			s_grenadeADSBlend = std::clamp(s_grenadeADSBlend, 0.0f, 1.0f);
		}

		{
			RE::NiPoint3 flinchTrans, flinchRot;
			InertiaUpdate::GetFlinchContribution(flinchTrans, flinchRot);
			const float mag = std::sqrt(MathUtils::LenSq(flinchRot));
			s_fidgetSpeed = s_fidgetSpeedTracker.Update(mag, a_dt);
			FidgetSound::TryTriggerSettleFidget(s_fidgetState, s_fidgetSpeed, kFidgetSettleSpeedThreshold);
		}

		// Proximity Brace's Simulate Flinch toggles: a maximum ballistic flinch every couple of seconds,
		// cycling directions, so the brace reduction can be tuned against a live effect.
		{
			static float s_braceSimTimer = 0.0f;
			static int   s_braceSimDir = 0;
			if (ProximityBrace::IsSystemSimulated(ProximityBrace::SystemType::kFlinch)) {
				s_braceSimTimer -= a_dt;
				if (s_braceSimTimer <= 0.0f) {
					SimulateBallisticsDirection(s_braceSimDir);
					s_braceSimDir = (s_braceSimDir + 1) % 8;
					s_braceSimTimer = 2.0f;
				}
			} else {
				s_braceSimTimer = 0.0f;
			}
		}

		if (s_flinchAccumulation > 0.0f)
			s_flinchAccumulation = std::max(0.0f, s_flinchAccumulation - kFlinchAccumDecayRate * a_dt);

		VignetteOverlay::UpdateAlpha(GetVignetteLevel());

		if (s_combatPressure > 0.0f)
			s_combatPressure = std::max(0.0f, s_combatPressure - kCombatPressureDecayRate * a_dt);

		if (s_sprintBlockTimer > 0.0f) {
			s_sprintBlockTimer = std::max(0.0f, s_sprintBlockTimer - a_dt);
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (player) {
				player->sprintToggled = false;
			}
		}

		TickDirFlyby(a_dt);

		if (s_pendingSprintInterrupt) {
			s_pendingSprintInterruptTimer -= a_dt;
			auto& btn = s_pendingSprintInterruptIsMax ? kSimSprintInterruptMax : kSimSprintInterruptMin;
			if (s_pendingSprintInterruptTimer <= 0.0f) {
				ApplySprintBlock(s_pendingSprintInterruptDuration);
				s_pendingSprintInterrupt = false;
				btn.ClearNotice();
			} else {
				char buf[64];
				snprintf(buf, sizeof(buf), "Sprint will be blocked in %.1fs...", s_pendingSprintInterruptTimer);
				btn.SetNotice(TunableRegistry::Severity::kInfo, buf);
			}
		}

#ifdef GUNSAREHEAVY_OVERLAY
		{
			std::lock_guard<std::mutex> telLock(s_telemetryMutex);
			for (auto& p : s_activeProjectiles) {
				p.age += a_dt;
			}
			s_activeProjectiles.erase(
				std::remove_if(s_activeProjectiles.begin(), s_activeProjectiles.end(), [](const TrackingProj& p) {
					return p.age > 5.0f;  // long enough to actually read tuning data (e.g. grenade speed) after impact/despawn
				}),
				s_activeProjectiles.end()
			);

			for (auto& e : s_activeExplosions) {
				e.age += a_dt;
			}
			s_activeExplosions.erase(
				std::remove_if(s_activeExplosions.begin(), s_activeExplosions.end(), [](const TrackingExpl& e) {
					return e.age > 10.0f;
				}),
				s_activeExplosions.end()
			);
		}
#endif

		static float s_pruneTimer = 0.0f;
		s_pruneTimer += a_dt;
		if (s_pruneTimer > 10.0f) {
			s_pruneTimer = 0.0f;
			{
				std::lock_guard<std::mutex> lock(s_trackerMutex);
				if (s_projectileTracker.size() > 100) s_projectileTracker.clear();
			}
		}
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		DebugData pd;
		pd.combatPressure = s_combatPressure;
		pd.vignetteLevel = GetVignetteLevel();
		pd.flinchAccumulation = s_flinchAccumulation;
		pd.sprintBlockTimer = s_sprintBlockTimer;
		pd.accumRiseMult = s_accumRiseMult;
		pd.grenadeADSBlend = s_grenadeADSBlend;
		pd.fidgetSpeed = s_fidgetSpeed;
		pd.fidgetWasMoving = s_fidgetState.wasMoving;

		pd.hasLastFlinch = s_hasLastFlinch;
		pd.lastFlinchVector = s_lastFlinchVector;
		pd.lastFlinchIntensity = s_lastFlinchIntensity;
		pd.lastFlinchDist = s_lastFlinchDist;
		pd.lastFlinchIsGrenade = s_lastFlinchIsGrenade;

		pd.maxDistBullet = kFlinchMaxDistance;
		pd.maxDistGrenade = kFlinchMaxDistance_Grenade;
		pd.flinchOnDirectHit = kFlinchOnDirectHit;

		{
			std::lock_guard<std::mutex> telLock(s_telemetryMutex);
			pd.projectiles.reserve(s_activeProjectiles.size());
			for (const auto& sp : s_activeProjectiles) {
				pd.projectiles.push_back({
					.formID = sp.formID,
					.pos = sp.pos,
					.distanceToPlayer = sp.distanceToPlayer,
					.inRange = sp.inRange,
					.isBeam = sp.isBeam,
					.isMissile = sp.isMissile,
					.isGrenade = sp.isGrenade,
					.speed = sp.speed
				});
			}

			pd.explosions.reserve(s_activeExplosions.size());
			for (const auto& se : s_activeExplosions) {
				pd.explosions.push_back({
					.formID = se.formID,
					.pos = se.pos,
					.radius = se.radius,
					.maxDist = se.maxDist,
					.force = se.force,
					.distanceToPlayer = se.distanceToPlayer,
					.occlusion = se.occlusion,
					.coveredDist = se.coveredDist,
					.groundZ = se.groundZ
				});
			}
		}

		return pd;
	}
#endif
}
