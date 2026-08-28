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
#include <mutex>
#include <unordered_map>
#include <cmath>
#include <algorithm>

namespace
{
	using namespace Flinch;  // tuning constants now live in Flinch.h

	static float s_sprintBlockTimer = 0.0f; // don't touch this
	static float s_flinchAccumulation = 0.0f; // don't touch this
	static float s_combatPressure = 0.0f;

	// 0..1 blend easing grenade-whoosh's ADS attenuation toward RaiseSuppression::IsADSActive() —
	// same idiom as StrafeRoll's s_adsBlend. See kGrenadeWhooshADSBlendSpringK for why this can't
	// just gate on the raw bool.
	static float s_grenadeADSBlend    = 0.0f;
	static float s_grenadeADSBlendVel = 0.0f;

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

	// Projectile tracking
	struct ProjectileState {
		RE::NiPoint3 lastPos;
		bool hasValidLastPos = false;
		bool handledBeam = false;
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

	// Vignette state
	static RE::TESImageSpaceModifier* s_vignetteIMOD  = nullptr;
	static float                      s_vignetteLevel = 0.0f;  // budget used; decays at 1/kFlinchVignetteDuration per second

	// Interrupt sprint if the player was sprinting and the effective flinch intensity is above threshold.
	// Perception (via GetFlinchImpulseMult) reduces the effective intensity — higher PER means the player
	// concentrates through the stimulus more easily, raising the effective threshold and shortening duration.
	void TriggerSprintInterrupt(float a_rawIntensity)
	{
		// Perception scales down the perceived intensity before the threshold check.
		const float effectiveIntensity = a_rawIntensity * Flinch::GetFlinchImpulseMult();
		if (effectiveIntensity < kSprintInterruptThreshold) return;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		// Detect sprint via toggle flag or speed above the sprint threshold.
		const bool isSprinting = player->sprintToggled ||
		                         (MovementScaling::GetCurrentSpeed() > kSprintSpeedThreshold);
		if (!isSprinting) return;

		const float normalizedExcess = (effectiveIntensity - kSprintInterruptThreshold) /
		                               (1.0f - kSprintInterruptThreshold);
		const float duration = MathUtils::Lerp(kSprintInterruptMinDuration, kSprintInterruptMaxDuration,
		                                       std::clamp(normalizedExcess, 0.0f, 1.0f));

		// Don't shorten an already longer block already in progress.
		if (duration > s_sprintBlockTimer) {
			s_sprintBlockTimer = duration;
			// Send the stop event immediately for responsive feel; Tick will suppress re-entry.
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

	// a_accumRateScale governs only escalation-under-sustained-fire terms (flinch accumulation,
	// combat pressure, vignette budget) — NOT the base impulse, which stays purely intensity-driven.
	void TriggerFlinch(const RE::NiPoint3& a_closestPoint, float a_intensity, bool a_isGrenade, float a_accumRateScale = 1.0f)
	{
		if (!Flinch::kEnabled) return;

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
		s_hasLastFlinch = true;
		s_lastFlinchVector = dir;
		s_lastFlinchIntensity = a_intensity;
		s_lastFlinchDist = dist;
		s_lastFlinchIsGrenade = a_isGrenade;
#endif

		// Rotation: head turns toward the near-miss
		// InertiaUpdate mapping: spring x=Pitch, y=Yaw, z=Roll
		float pitchImpulse = -dir.z * kFlinchMaxRot * a_intensity;
		float yawImpulse   = -dir.x * kFlinchMaxRot * a_intensity;
		float rollImpulse  =  (dir.x * dir.z) * kFlinchMaxRot * 1.5f * a_intensity;

		// Translation: body recoils away from the projectile path
		// dir points toward the projectile, so negate for "away" direction
		float transX = -dir.x * kFlinchMaxTrans * a_intensity;
		float transZ = -dir.z * kFlinchMaxTrans * a_intensity;

		// Weight (heavier = less flinch), Perception (higher = less flinch), Crouch (less flinch), Bracing (less flinch)
		float flinchScale = Flinch::GetFlinchImpulseScale() * Flinch::GetFlinchImpulseMult();
		if (player->stance == 1u) flinchScale *= (1.0f - kFlinchCrouchBonusFrac);
		flinchScale *= (1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kFlinch));

		pitchImpulse *= flinchScale;
		yawImpulse   *= flinchScale;
		rollImpulse  *= flinchScale;
		transX       *= flinchScale;
		transZ       *= flinchScale;

		TriggerSprintInterrupt(a_intensity);  // raw intensity — physical force, not player resistance

		if (a_isGrenade) {
			pitchImpulse *= (1.0f + kGrenadeWhooshBonusFrac);
			yawImpulse   *= (1.0f + kGrenadeWhooshBonusFrac);
			rollImpulse  *= (1.0f + kGrenadeWhooshBonusFrac);
			transX       *= (1.0f + kGrenadeWhooshBonusFrac);
			transZ       *= (1.0f + kGrenadeWhooshBonusFrac);

			// Attenuate while ADS (eased via s_grenadeADSBlend, not a hard IsADSActive() gate — see
			// kGrenadeWhooshADSBlendSpringK) so unattenuated whoosh doesn't disrupt aiming.
			const float adsMult = 1.0f - kGrenadeWhooshADSBonusFrac * s_grenadeADSBlend;
			pitchImpulse *= adsMult;
			yawImpulse   *= adsMult;
			rollImpulse  *= adsMult;
			transX       *= adsMult;
			transZ       *= adsMult;
		} else {
			// Bullet/beam accumulation: first near-miss is soft; sustained suppression escalates.
			// Applied on top of flinchScale; grenades and explosions are exempt.
			//
			// Accum-rise multiplier: penalty fatigue, bonus perception/crouch/power-armor. Deliberately
			// applied ONLY to s_flinchAccumulation below, NOT to s_combatPressure's rise further down —
			// Flinch itself drives combat pressure, so it must not be rescaled by these player-state
			// factors, and its rise uses its own independent constant (kCombatPressureRisePerEvent),
			// not kFlinchAccumRisePerEvent.
			const float fK = FatigueSystem::GetControlFactor();
			const float fatigueMult = 1.0f + kFlinchAccum_FatiguePenaltyFrac * (1.0f - fK);
			const float percMult = 1.0f - kFlinchAccum_PerceptionBonusFrac_Max * SpecialScaling::GetPerceptionLerp();
			const float crouchMult = (player->stance == 1u) ? (1.0f - kFlinchAccum_CrouchBonusFrac) : 1.0f;
			const float powerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f - kFlinchAccum_PowerArmorBonusFrac) : 1.0f;
			const float accumRiseMult = fatigueMult * percMult * crouchMult * powerArmorMult;
#ifdef GUNSAREHEAVY_OVERLAY
			s_accumRiseMult = accumRiseMult;
#endif

			s_flinchAccumulation = std::min(1.0f, s_flinchAccumulation + kFlinchAccumRisePerEvent * a_intensity * a_accumRateScale * accumRiseMult);
			const float accumMult = kFlinchAccumMinScale + (1.0f - kFlinchAccumMinScale) * std::pow(s_flinchAccumulation, kFlinchAccumCurve);
			pitchImpulse *= accumMult;
			yawImpulse   *= accumMult;
			rollImpulse  *= accumMult;
			transX       *= accumMult;
			transZ       *= accumMult;
		}

		// Combat pressure: bullets/missiles/grenades all fire frame-by-frame now, so both use
		// per-tick-sized rises, each with its own dedicated constant. Explosions (ProcessExplosion)
		// are the only genuine one-shot event and keep kCombatPressureLargeRise.
		if (a_isGrenade) {
			s_combatPressure = std::min(1.0f, s_combatPressure + kGrenadeCombatPressureRisePerEvent * a_intensity);
		} else {
			s_combatPressure = std::min(1.0f, s_combatPressure + kCombatPressureRisePerEvent * a_intensity * a_accumRateScale);
		}

		InertiaUpdate::ApplyImpulse(pitchImpulse, yawImpulse, rollImpulse, InertiaUpdate::SpringType::kFlinch_Rot);
		InertiaUpdate::ApplyImpulse(transX, 0.0f, transZ, InertiaUpdate::SpringType::kFlinch_Trans);

		if (!a_isGrenade && s_vignetteIMOD && s_vignetteLevel < kFlinchVignetteMaxLevel) {
			using ApplyIMOD_t = void(*)(RE::TESImageSpaceModifier*, float, RE::NiAVObject*);
			static REL::Relocation<ApplyIMOD_t> s_applyIMOD{ REL::ID(179769) };
			const float vigScale = Flinch::GetFlinchVignetteMult();
			s_vignetteLevel = std::min(s_vignetteLevel + a_intensity * vigScale * a_accumRateScale, kFlinchVignetteMaxLevel);
			s_applyIMOD(s_vignetteIMOD, a_intensity * kFlinchVignetteStrength * vigScale, nullptr);
		}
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
		float measuredSpeed  = 0.f;  // grenade/missile only — measured from actual position delta, NOT
		                             // a_proj->velocity (unreliable at rest: the engine appears to stop
		                             // meaningfully updating it once a projectile settles, so a truly
		                             // stationary mine/grenade could otherwise still read a nonzero speed)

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
				if (segLenSq > 1e-6f && MathUtils::Dot(eyePos - beamOrigin, seg) > segLenSq) {
					// Wall stopped beam before the player's depth — trigger at half intensity
					wallBlocked = true;
					livePoint = beamEnd;
					firePoint = livePoint;
					trigger = true;
					goto check_distance;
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

			livePoint = GetClosestPointOnSegment(eyePos, beamOrigin, beamEnd);
			firePoint = livePoint;
			trigger = true;
		} else {
			if (!state.hasValidLastPos) {
				state.lastPos = a_proj->data.location;
				state.hasValidLastPos = true;
				return;
			}

			const float moveDistSq = MathUtils::DistSq(state.lastPos, a_proj->data.location);
			measuredSpeed = (a_dt > 1e-5f) ? std::sqrt(moveDistSq) / a_dt : 0.f;

			livePoint = GetClosestPointOnSegment(eyePos, state.lastPos, a_proj->data.location);
			state.lastPos = a_proj->data.location;
			firePoint = livePoint;
			trigger = true;
		}

		check_distance:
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
					if (wallBlocked) intensity *= 0.5f;

					float whooshScale = 1.0f;
					float accumRateScale = 1.0f;
					if (isGrenade) {
						// Whoosh scales continuously from 0 at rest — no whoosh for stationary
						// mines/landed grenades, full intensity once flying at reference speed.
						whooshScale = MathUtils::SmoothStep01(std::clamp(measuredSpeed / kGrenadeWhooshRefSpeed, 0.0f, 1.0f));
						intensity *= whooshScale;
					} else if (!a_proj->IsBeamProjectile()) {
						// Slower missiles escalate flinch accumulation/suppression more slowly
						// than faster ones under sustained fire — see kMissileSpeedRef. The base
						// per-hit reaction (impulse) is left untouched by this.
						accumRateScale = MathUtils::SmoothStep01(std::clamp(measuredSpeed / kMissileSpeedRef, 0.0f, 1.0f));
					}

					if (!isGrenade || whooshScale > 0.0f) {
						TriggerFlinch(firePoint, intensity, isGrenade, accumRateScale);
					}
				}
			}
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
		float maxDist = std::max(outerR * kExplosionFlinchRadiusMult, kExplosionFlinchMinRadius);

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
		s_hasLastFlinch = true;
		s_lastFlinchVector.x = -localDir.x;
		s_lastFlinchVector.y = -localDir.y;
		s_lastFlinchVector.z = -localDir.z;
		s_lastFlinchIntensity = intensity;
		s_lastFlinchDist = dist;
		s_lastFlinchIsGrenade = false;
#endif

		// localDir = camera-local direction from blast to player (already points AWAY from blast).
		// TriggerFlinch negates dir because dir points TOWARD the stimulus; here no negation is
		// needed — localDir already points the right way for "push weapon away from blast."
		// spring channel mapping: x=Pitch, y=Yaw, z=Roll (same as TriggerFlinch).
		float pitchImpulse =  localDir.z * kExplosionMaxRot * intensity;
		float yawImpulse   =  -localDir.x * kExplosionMaxRot * intensity;
		float rollImpulse = -(localDir.x * localDir.z) * kExplosionMaxRot * 1.5f * intensity;

		// Translation: weapon pushed away from blast (localDir already points away, no negation needed).
		float transX = localDir.x * kExplosionMaxTrans * intensity;
		float transZ = localDir.z * kExplosionMaxTrans * intensity;

		// Weight (heavier = less flinch), Perception (higher = less flinch), Crouch (less flinch), Bracing (less flinch)
		float flinchScale = Flinch::GetFlinchImpulseScale() * Flinch::GetFlinchImpulseMult();
		if (player->stance == 1u) flinchScale *= (1.0f - kFlinchCrouchBonusFrac);
		flinchScale *= (1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kFlinch));

		pitchImpulse *= flinchScale;
		yawImpulse   *= flinchScale;
		rollImpulse  *= flinchScale;
		transX       *= flinchScale;
		transZ       *= flinchScale;

		TriggerSprintInterrupt(intensity);  // raw intensity — physical force, not player resistance

		InertiaUpdate::ApplyImpulse(pitchImpulse, yawImpulse, rollImpulse, InertiaUpdate::SpringType::kExplosion_Rot);
		InertiaUpdate::ApplyImpulse(transX, 0.0f, transZ,                  InertiaUpdate::SpringType::kExplosion_Trans);

		if (s_vignetteIMOD && s_vignetteLevel < kFlinchVignetteMaxLevel) {
			using ApplyIMOD_t = void(*)(RE::TESImageSpaceModifier*, float, RE::NiAVObject*);
			static REL::Relocation<ApplyIMOD_t> s_applyIMOD{ REL::ID(179769) };
			const float vigScale = Flinch::GetFlinchVignetteMult();
			s_vignetteLevel = std::min(s_vignetteLevel + intensity * vigScale, kFlinchVignetteMaxLevel);
			s_applyIMOD(s_vignetteIMOD, intensity * kFlinchVignetteStrength * vigScale, nullptr);
		}

		s_combatPressure = std::min(1.0f, s_combatPressure + kCombatPressureLargeRise * intensity);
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
	// Weight-based flinch damping (heavier weapon/armor resists involuntary flinch). Formerly
	// WeightScaling::GetFlinchImpulseScale — Flinch is the sole consumer.
	float GetFlinchImpulseScale()
	{
		if (!kEnabled) return 1.0f;
		const float weaponMult = 1.0f - kFlinchWeaponBonusFrac_Heavy * WeightScaling::GetWeaponWeightLerp();
		const float armorMult  = 1.0f - kFlinchArmorBonusFrac_Heavy * WeightScaling::GetArmArmorWeightLerp();
		return std::clamp(weaponMult * armorMult, SharedTuning::kMinScale, SharedTuning::kMaxScale);
	}

	// PER-based flinch-impulse reduction (+flat power-armor bonus). Formerly
	// SpecialScaling::GetFlinchImpulseMult.
	float GetFlinchImpulseMult()
	{
		if (!kEnabled) return 1.0f;
		float m = (std::max)(SharedTuning::kStatMinMultFloor, 1.0f - kPerFlinchBonusFrac_Max * SpecialScaling::GetPerceptionLerp());
		if (SpecialScaling::IsInPowerArmor()) m *= (1.0f - kPowerArmorFlinchBonusFrac);
		return m;
	}

	// PER-based flinch-vignette reduction (+flat power-armor bonus). Formerly
	// SpecialScaling::GetFlinchVignetteMult.
	float GetFlinchVignetteMult()
	{
		if (!kEnabled) return 1.0f;
		float m = (std::max)(SharedTuning::kStatMinMultFloor, 1.0f - kPerVignetteBonusFrac_Max * SpecialScaling::GetPerceptionLerp());
		if (SpecialScaling::IsInPowerArmor()) m *= (1.0f - kPowerArmorFlinchBonusFrac);
		return m;
	}

	void Install()
	{
		InertiaUpdate::SpringParams rotParams;
		rotParams.stiffness   = kFlinchStiffness;
		rotParams.dampingMult = kFlinchDamping;
		rotParams.maxOffset   = 20.0f;
		rotParams.maxSpeed    = 1000.0f;
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kFlinch_Rot, rotParams);

		InertiaUpdate::SpringParams transParams;
		transParams.stiffness   = kFlinchStiffness;
		transParams.dampingMult = kFlinchDamping;
		transParams.maxOffset   = 10.0f;
		transParams.maxSpeed    = 1000.0f;
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kFlinch_Trans, transParams);

		constexpr std::uint32_t kUpdateImplIndex = 0xCF;

		auto hook_vtable = [](REL::ID a_id, std::uint32_t a_index, void* a_hook, void** a_orig) {
			REL::Relocation<std::uintptr_t> vtable{ a_id };
			*a_orig = reinterpret_cast<void*>(vtable.write_vfunc(a_index, reinterpret_cast<std::uintptr_t>(a_hook)));
		};

		hook_vtable(REL::ID(1432029), kUpdateImplIndex, &MissileUpdate_Hook, reinterpret_cast<void**>(&g_origMissileUpdate));
		hook_vtable(REL::ID(700255),  kUpdateImplIndex, &BeamUpdate_Hook,    reinterpret_cast<void**>(&g_origBeamUpdate));
		hook_vtable(REL::ID(17672),   kUpdateImplIndex, &GrenadeUpdate_Hook, reinterpret_cast<void**>(&g_origGrenadeUpdate));

		InertiaUpdate::SpringParams explosionRotParams;
		explosionRotParams.stiffness   = kExplosionStiffness;
		explosionRotParams.dampingMult = kExplosionDamping;
		explosionRotParams.maxOffset   = kExplosionMaxRotOffset;
		explosionRotParams.maxSpeed    = 1000.0f;
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kExplosion_Rot, explosionRotParams);

		InertiaUpdate::SpringParams explosionTransParams;
		explosionTransParams.stiffness   = kExplosionStiffness;
		explosionTransParams.dampingMult = kExplosionDamping;
		explosionTransParams.maxOffset   = kExplosionMaxTransOffset;
		explosionTransParams.maxSpeed    = 1000.0f;
		InertiaUpdate::SetSpringParams(InertiaUpdate::SpringType::kExplosion_Trans, explosionTransParams);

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
			s_vignetteIMOD->data.duration = kFlinchVignetteDuration;
		}
	}

	float GetCombatPressure()
	{
		return kEnabled ? s_combatPressure : 0.0f;
	}

	float GetVignetteLevel()
	{
		return kEnabled ? s_vignetteLevel : 0.0f;
	}

	void Tick(float a_dt)
	{
		if (!kEnabled) {
			// Hold the vignette at 0 while disabled — TriggerFlinch/ProcessExplosion are
			// themselves gated so s_vignetteLevel never accumulates, but push 0 explicitly so a
			// stale nonzero level from before a runtime toggle-off doesn't stick on screen.
			VignetteOverlay::UpdateAlpha(0.0f);
			return;
		}

		if (s_vignetteLevel > 0.0f)
			s_vignetteLevel = std::max(0.0f, s_vignetteLevel - a_dt / kFlinchVignetteDuration);

		VignetteOverlay::UpdateAlpha(s_vignetteLevel);

		// Ease the grenade-whoosh ADS attenuation toward the current ADS state — see
		// kGrenadeWhooshADSBlendSpringK for why this can't be a hard bool gate.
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

		if (s_flinchAccumulation > 0.0f)
			s_flinchAccumulation = std::max(0.0f, s_flinchAccumulation - kFlinchAccumDecayRate * a_dt);

		if (s_combatPressure > 0.0f)
			s_combatPressure = std::max(0.0f, s_combatPressure - kCombatPressureDecayRate * a_dt);

		if (s_sprintBlockTimer > 0.0f) {
			s_sprintBlockTimer = std::max(0.0f, s_sprintBlockTimer - a_dt);
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (player) {
				// Suppress sprint state every frame of the block window.
				// Clears toggle-sprint; SprintStop event was already fired at block onset.
				player->sprintToggled = false;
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
		pd.vignetteLevel = s_vignetteLevel;
		pd.flinchAccumulation = s_flinchAccumulation;
		pd.sprintBlockTimer = s_sprintBlockTimer;
		pd.accumRiseMult = s_accumRiseMult;
		pd.grenadeADSBlend = s_grenadeADSBlend;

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
