#include "pch.h"
#include "LookInertia.h"
#include "MathUtils.h"
#include "WeightScaling.h"
#include "FatigueSystem.h"
#include "SpecialScaling.h"
#include "RaiseSuppression.h"
#include "MovementScaling.h"
#include "Flinch.h"
#include "FidgetSound.h"

#include <deque>

namespace
{
	static LookInertia::Params s_params{};
	static LookInertia::Mode   s_mode = LookInertia::Mode::kConventional;

	struct AxisSpring
	{
		float offset{ 0.f };
		float velocity{ 0.f };
		void Reset() { offset = 0.f; velocity = 0.f; }
	};

	// Yaw/pitch lag springs. See ARCHITECTURE.md#LookInertia for the mode split.
	static AxisSpring s_turnRot, s_pitchRot;

	// Bodycam-only undershoot-lag hold: pos/neg envelopes (offset = pos - neg), not one signed
	// spring — see ARCHITECTURE.md#LookInertia.
	static AxisSpring s_turnRotPos, s_turnRotNeg, s_pitchRotPos, s_pitchRotNeg;

	// Bodycam-only roll ("bank into the turn"): independent rate-driven spring.
	static AxisSpring s_rollRot;

	// Bodycam-only simulated input delay. s_unwrappedYaw/Pitch are wrap-safe running totals, raw/
	// unfiltered — see ARCHITECTURE.md#LookInertia.
	struct DelaySample { float t; float value; };
	static std::deque<DelaySample> s_turnDelayBuf, s_pitchDelayBuf;
	static float s_delayClock = 0.f;
	static float s_unwrappedYaw = 0.f, s_unwrappedPitch = 0.f;

	// Bodycam-only: dedicated smoothing spring for the viewmodel-facing copy of the hold-gap
	// offset — see ARCHITECTURE.md#LookInertia.
	static AxisSpring s_bodycamViewYaw, s_bodycamViewPitch;

	// Returns the buffered value from delaySeconds ago (linear interpolation), passing through
	// currentValue while there isn't enough history yet.
	float PushAndSampleDelayed(std::deque<DelaySample>& buf, float now, float currentValue, float delaySeconds)
	{
		constexpr float kMaxDelay = 0.5f; // must match the overlay's slider max
		buf.push_back({ now, currentValue });
		while (buf.size() > 1 && buf.front().t < now - kMaxDelay) {
			buf.pop_front();
		}

		if (delaySeconds <= 0.f) {
			return currentValue;
		}

		const float targetT = now - delaySeconds;
		if (buf.front().t > targetT) {
			// Not enough history yet — pass through undelayed rather than snapping/spiking.
			return currentValue;
		}

		// Walk from the newest sample backward to find the pair bracketing targetT.
		for (std::size_t i = buf.size() - 1; i > 0; --i) {
			const DelaySample& newer = buf[i];
			const DelaySample& older = buf[i - 1];
			if (older.t <= targetT && targetT <= newer.t) {
				const float span = newer.t - older.t;
				const float a    = span > 0.f ? (targetT - older.t) / span : 0.f;
				return MathUtils::Lerp(older.value, newer.value, a);
			}
		}
		return buf.front().value;
	}

	static bool  s_hasLast = false;
	static float s_lastYaw = 0.f;
	static float s_lastPitch = 0.f;
	static float s_yawVelRaw = 0.f, s_pitchVelRaw = 0.f;
	static float s_yawVelSmoothed = 0.f, s_pitchVelSmoothed = 0.f;

	// Bodycam-only: look-speed feeding the stiffness-velocity driver, filtered on its own
	// asymmetric attack/release tau — see ARCHITECTURE.md#LookInertia.
	static float s_velMagSmoothed = 0.f;

	// Dedicated ADS fade spring — fixed ~0.35s settle toward s_params.adsMult. See ARCHITECTURE.md#LookInertia.
	static float s_adsFade    = 1.f;
	static float s_adsFadeVel = 0.f;
	static constexpr float kAdsFadeSpringK = 180.f; // matches LeanPositioning's kAdsFadeSpringK

	// ADS Bodycam-blend (see SetBodycamInADS). s_bodycamBlendWeight is a critically-damped 0..1
	// spring for how much of Bodycam's simulation blends into the output.
	static bool  s_bodycamInADSEnabled   = false;
	static float s_bodycamBlendWeight    = 0.f;
	static float s_bodycamBlendWeightVel = 0.f;
	static constexpr float kBodycamBlendSpringK = 180.f; // matches kAdsFadeSpringK

	// Settle fidget — see ARCHITECTURE.md#FidgetSound.
	static MathUtils::NumericVelocityTracker s_bodycamFidgetTracker{};
	static float s_fidgetSpeed = 0.f;
	static FidgetSound::SettleFidgetState s_fidgetState{};

	// Bodycam uses Agility, Conventional uses Strength — see ARCHITECTURE.md#LookInertia.
	float GetStatLerp(bool isBodycamBranch)
	{
		return isBodycamBranch ? SpecialScaling::GetAgilityLerp() : SpecialScaling::GetStrengthLerp();
	}

	// Breakdown returned by GetMagnitudeScale/GetStiffnessScale below (same pattern as CQBAiming's
	// SpringKBreakdown / InertiaUpdate's SpringScaleData).
	struct ScaleBreakdown
	{
		float total = 1.f;
		float weightMult = 1.f, statMult = 1.f, fatigueMult = 1.f, condMult = 1.f,
		      moveMult = 1.f, crouchMult = 1.f, combatPressureMult = 1.f, powerArmorMult = 1.f,
		      velocityMult = 1.f, velocityLerp = 0.f;
	};

	// Scales the TARGET MAGNITUDE (same mechanism as adsMult). Params/isBodycamBranch are explicit
	// so Conventional and Bodycam can be scaled independently in the same frame during the ADS blend.
	ScaleBreakdown GetMagnitudeScale(const LookInertia::Params& params, bool isBodycamBranch)
	{
		const float fKSpring = FatigueSystem::GetSpringControlFactor();
		const float armCond  = FatigueSystem::GetArmConditionFactor();
		const float statLerp = GetStatLerp(isBodycamBranch);
		const float weaponCurve = std::pow(WeightScaling::GetWeaponWeightLerp(), 1.5f);
		const float speedFactor = MovementScaling::GetSpeedFactor();
		const float crouchBlend = MovementScaling::GetCrouchBlend();
		const float combatPressure = Flinch::GetCombatPressure();
		const bool  inPowerArmor = SpecialScaling::IsInPowerArmor();

		ScaleBreakdown b{};
		b.weightMult  = 1.0f + params.magWeightPenaltyFrac * weaponCurve;
		if (isBodycamBranch) {
			b.weightMult *= MathUtils::Lerp(1.0f, 1.4f, WeightScaling::GetTotalArmorWeightLerp());
		} else {
			b.weightMult *= MathUtils::Lerp(1.0f, 1.4f, WeightScaling::GetArmArmorWeightLerp());
		}
		b.fatigueMult = 1.0f + params.magFatiguePenaltyFrac * (1.0f - fKSpring);
		b.condMult    = 1.0f + params.magArmConditionPenaltyFrac * (1.0f - armCond);
		b.statMult    = MathUtils::LinearPenaltyKMult(statLerp, params.magStatBonusFrac);
		b.moveMult    = 1.0f + params.magMovePenaltyFrac * speedFactor;
		b.crouchMult  = MathUtils::LinearPenaltyKMult(crouchBlend, params.magCrouchBonusFrac);
		// Combat pressure flips shape between modes — see ARCHITECTURE.md#LookInertia.
		b.combatPressureMult = isBodycamBranch
			? MathUtils::LinearPenaltyKMult(combatPressure, params.magCombatPressureFrac)
			: 1.0f + params.magCombatPressureFrac * combatPressure;
		b.powerArmorMult = inPowerArmor ? (1.0f - params.magPowerArmorBonusFrac) : 1.0f;

		b.total = b.weightMult * b.statMult * b.fatigueMult * b.condMult
		        * b.moveMult * b.crouchMult * b.combatPressureMult * b.powerArmorMult;
		return b;
	}

	// Scales SPRING STIFFNESS with the standard penalty shape (1 - frac*driver); independent of
	// (and stacks with) GetMagnitudeScale's own scaling. See GetMagnitudeScale re: the explicit
	// Params/isBodycamBranch parameters.
	ScaleBreakdown GetStiffnessScale(const LookInertia::Params& params, bool isBodycamBranch)
	{
		const float fKSpring = FatigueSystem::GetSpringControlFactor();
		const float armCond  = FatigueSystem::GetArmConditionFactor();
		const float statLerp = GetStatLerp(isBodycamBranch);
		const float weaponCurve = std::pow(WeightScaling::GetWeaponWeightLerp(), 1.5f);
		const float speedFactor = MovementScaling::GetSpeedFactor();
		const float crouchBlend = MovementScaling::GetCrouchBlend();
		const float combatPressure = Flinch::GetCombatPressure();
		const bool  inPowerArmor = SpecialScaling::IsInPowerArmor();

		ScaleBreakdown b{};
		b.weightMult  = MathUtils::LinearPenaltyKMult(weaponCurve, params.stiffWeightPenaltyFrac);
		if (isBodycamBranch) {
			b.weightMult *= MathUtils::Lerp(1.0f, 0.6f, WeightScaling::GetTotalArmorWeightLerp());
		} else {
			b.weightMult *= MathUtils::Lerp(1.0f, 0.6f, WeightScaling::GetArmArmorWeightLerp());
		}
		b.fatigueMult = MathUtils::LinearPenaltyKMult(1.0f - fKSpring, params.stiffFatiguePenaltyFrac);
		b.condMult    = MathUtils::LinearPenaltyKMult(1.0f - armCond, params.stiffArmConditionPenaltyFrac);
		b.statMult    = 1.0f + params.stiffStatBonusFrac * statLerp;
		b.moveMult    = MathUtils::LinearPenaltyKMult(speedFactor, params.stiffMovePenaltyFrac);
		b.crouchMult  = 1.0f + params.stiffCrouchBonusFrac * crouchBlend;
		// Combat pressure flips shape between modes — see ARCHITECTURE.md#LookInertia.
		b.combatPressureMult = isBodycamBranch
			? 1.0f + params.stiffCombatPressureFrac * combatPressure
			: MathUtils::LinearPenaltyKMult(combatPressure, params.stiffCombatPressureFrac);
		b.powerArmorMult = inPowerArmor ? (1.0f + params.stiffPowerArmorBonusFrac) : 1.0f;

		// Bodycam-only, yaw/pitch only (excluded from b.total, so roll never sees it). See
		// ARCHITECTURE.md#LookInertia for the curve shape and why roll is excluded.
		b.velocityLerp = MathUtils::InverseLerp(0.f, params.velocityStiffnessRefSpeed, s_velMagSmoothed);
		const float velocityCurve = std::pow(b.velocityLerp, (std::max)(params.stiffVelocityCurveExp, 0.01f));
		b.velocityMult = MathUtils::Lerp(params.velocityStiffnessFloor, 1.0f, velocityCurve);

		b.total = b.weightMult * b.statMult * b.fatigueMult * b.condMult
		        * b.moveMult * b.crouchMult * b.combatPressureMult * b.powerArmorMult;
		return b;
	}

	void IntegrateAxis(AxisSpring& s, float target, float k, float c, float maxOffset, float stepDt)
	{
		const float accel = k * (target - s.offset) - c * s.velocity;
		s.velocity += accel * stepDt;
		s.offset   += s.velocity * stepDt;
		s.offset    = std::clamp(s.offset, -maxOffset, maxOffset);
	}
}

namespace LookInertia
{
	void Install()
	{
		Reset();
		F4SE::log::info("LookInertia::Install - ready");
	}

	void SetParams(const Params& params)
	{
		s_params = params;
	}

	Params GetParams()
	{
		return s_params;
	}

	void SetMode(Mode mode)
	{
		s_mode = mode;
		SetParams(mode == Mode::kBodycam ? kBodycamDefaults : kConventionalDefaults);
		Reset();
	}

	Mode GetMode()
	{
		return s_mode;
	}

	void SetBodycamInADS(bool enabled)
	{
		s_bodycamInADSEnabled = enabled;
	}

	bool GetBodycamInADS()
	{
		return s_bodycamInADSEnabled;
	}

	void Tick(float dt)
	{
		if (!kEnabled) return;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		const float curYaw   = player->data.angle.z;
		const float curPitch = player->data.angle.x;

		// First tick after (re)install has no previous sample to difference against.
		if (!s_hasLast) {
			s_lastYaw   = curYaw;
			s_lastPitch = curPitch;
			s_hasLast   = true;
			return;
		}

		// Yaw/pitch stay separate scalar channels, differenced independently (never composed into a
		// matrix and decomposed back) — keeps the effect heading-independent.
		const float yawDeltaRaw   = MathUtils::NormalizeAngle(curYaw - s_lastYaw);
		const float pitchDeltaRaw = MathUtils::NormalizeAngle(curPitch - s_lastPitch);
		s_yawVelRaw   = std::clamp(yawDeltaRaw / dt, -s_params.maxAngularVelocity, s_params.maxAngularVelocity);
		s_pitchVelRaw = std::clamp(pitchDeltaRaw / dt, -s_params.maxAngularVelocity, s_params.maxAngularVelocity);
		s_lastYaw   = curYaw;
		s_lastPitch = curPitch;

		// Unclamped, so the Bodycam delay line always reflects exactly how far the camera moved.
		s_unwrappedYaw   += yawDeltaRaw;
		s_unwrappedPitch += pitchDeltaRaw;

		const float smoothAlpha = 1.0f - std::exp(-dt / (std::max)(s_params.velocitySmoothingTau, 0.001f));
		s_yawVelSmoothed   = MathUtils::Lerp(s_yawVelSmoothed, s_yawVelRaw, smoothAlpha);
		s_pitchVelSmoothed = MathUtils::Lerp(s_pitchVelSmoothed, s_pitchVelRaw, smoothAlpha);

		// ---- ADS fade (s_adsFade) — scoped to the Conventional branch's target magnitude only. ----
		{
			const float adsFadeTarget = RaiseSuppression::IsADSActive() ? s_params.adsMult : 1.0f;
			const float adsFadeC = 2.f * std::sqrt(kAdsFadeSpringK);
			MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
				const float accel = kAdsFadeSpringK * (adsFadeTarget - s_adsFade) - adsFadeC * s_adsFadeVel;
				s_adsFadeVel += accel * stepDt;
				s_adsFade    += s_adsFadeVel * stepDt;
			});
			s_adsFade = std::clamp(s_adsFade, 0.f, 1.f);
		}

		// Not mutually exclusive during the ADS blend — see ARCHITECTURE.md#LookInertia.
		const bool tickConventionalBranch  = (s_mode == Mode::kConventional);
		const bool adsBlendActive    = s_bodycamInADSEnabled && tickConventionalBranch;
		const bool tickBodycamBranch = (s_mode == Mode::kBodycam) || adsBlendActive;
		{
			const float blendTarget = (adsBlendActive && RaiseSuppression::IsADSActive()) ? 1.f : 0.f;
			const float blendC = 2.f * std::sqrt(kBodycamBlendSpringK);
			MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
				const float accel = kBodycamBlendSpringK * (blendTarget - s_bodycamBlendWeight) - blendC * s_bodycamBlendWeightVel;
				s_bodycamBlendWeightVel += accel * stepDt;
				s_bodycamBlendWeight    += s_bodycamBlendWeightVel * stepDt;
			});
			s_bodycamBlendWeight = std::clamp(s_bodycamBlendWeight, 0.f, 1.f);
			if (!adsBlendActive) {
				// Inert this frame — force to 0 instantly rather than spring-decaying toward it.
				s_bodycamBlendWeight    = 0.f;
				s_bodycamBlendWeightVel = 0.f;
			}
		}

		// ---- Bodycam branch: ticks for native Bodycam mode OR the ADS-blend simulation. ----
		if (tickBodycamBranch) {
			// ADS-blend simulation always uses fixed kBodycamDefaults, not live-tunable s_params.
			const bool nativeBodycam = (s_mode == Mode::kBodycam);
			const LookInertia::Params& bodycamParams = nativeBodycam ? s_params : kBodycamDefaults;

			// Feeds GetStiffnessScale's velocity-stiffness driver. Asymmetric attack/release, same
			// idiom as kHoldAttackTau's envelopes — see ARCHITECTURE.md#LookInertia.
			{
				const float velMagRaw = std::hypot(s_yawVelSmoothed, s_pitchVelSmoothed);
				const bool  rising = velMagRaw >= s_velMagSmoothed;
				const float tau = rising ? bodycamParams.velocityStiffnessAttackTau : bodycamParams.velocityStiffnessReleaseTau;
				const float velStiffAlpha = 1.0f - std::exp(-dt / (std::max)(tau, 0.001f));
				s_velMagSmoothed = MathUtils::Lerp(s_velMagSmoothed, velMagRaw, velStiffAlpha);
			}

			const auto mag = GetMagnitudeScale(bodycamParams, true);
			const float magnitudeMult = mag.total;
			// s_adsFade only applies in native mode; kBodycamDefaults.adsMult is 1.0f so it'd be a no-op anyway.
			const float totalMult = nativeBodycam ? magnitudeMult * s_adsFade : magnitudeMult;

			const auto stiff = GetStiffnessScale(bodycamParams, true);
			const float stiffnessScale = stiff.total;

			// Yaw/pitch alone also get the velocity-driven penalty (stiff.velocityMult) — deliberately
			// not applied to roll's stiffness. See GetStiffnessScale's velocity-driver comment.
			const float effectiveK      = bodycamParams.springK * stiffnessScale * stiff.velocityMult;
			const float effectiveC      = 2.0f * bodycamParams.dampingMult * std::sqrt(effectiveK);
			const float effectivePitchK = bodycamParams.pitchSpringK * stiffnessScale * stiff.velocityMult;
			const float effectivePitchC = 2.0f * bodycamParams.pitchDampingMult * std::sqrt(effectivePitchK);
			const float effectiveRollK  = bodycamParams.rollSpringK * stiffnessScale;
			const float effectiveRollC  = 2.0f * bodycamParams.rollDampingMult * std::sqrt(effectiveRollK);
			const float effectiveMaxAngle = bodycamParams.maxAngle * totalMult;

			// Spring target = gap between camera-now and the delayed hold sample — see ARCHITECTURE.md#LookInertia.
			s_delayClock += dt;
			const float delayedYaw   = PushAndSampleDelayed(s_turnDelayBuf, s_delayClock, s_unwrappedYaw, bodycamParams.inputDelay);
			const float delayedPitch = PushAndSampleDelayed(s_pitchDelayBuf, s_delayClock, s_unwrappedPitch, bodycamParams.inputDelay);
			const float turnRotTarget  = std::clamp((s_unwrappedYaw - delayedYaw)   * totalMult, -effectiveMaxAngle, effectiveMaxAngle);
			const float pitchRotTarget = std::clamp((s_unwrappedPitch - delayedPitch) * totalMult, -effectiveMaxAngle, effectiveMaxAngle);

			// Fast EMA attack while growing, normal spring K/C decay while shrinking — see ARCHITECTURE.md#LookInertia.
			constexpr float kHoldAttackTau = 0.01f;
			auto ApplyEnvelope = [&](AxisSpring& env, float targetMag, float axisK, float axisC) {
				if (targetMag >= env.offset) {
					const float alpha = 1.f - std::exp(-dt / kHoldAttackTau);
					env.offset   = MathUtils::Lerp(env.offset, targetMag, alpha);
					env.velocity = 0.f;
				} else {
					MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
						IntegrateAxis(env, 0.f, axisK, axisC, effectiveMaxAngle, stepDt);
					});
					env.offset = (std::max)(env.offset, 0.f); // guard vs. underdamped undershoot past zero
				}
			};
			ApplyEnvelope(s_turnRotPos, (std::max)(turnRotTarget, 0.f), effectiveK, effectiveC);
			ApplyEnvelope(s_turnRotNeg, (std::max)(-turnRotTarget, 0.f), effectiveK, effectiveC);
			ApplyEnvelope(s_pitchRotPos, (std::max)(pitchRotTarget, 0.f), effectivePitchK, effectivePitchC);
			ApplyEnvelope(s_pitchRotNeg, (std::max)(-pitchRotTarget, 0.f), effectivePitchK, effectivePitchC);

			// Independent of the undershoot-lag hold envelopes above.
			const float effectiveRollGain     = bodycamParams.rollGain * totalMult;
			const float effectiveMaxRollAngle = bodycamParams.maxRollAngle * totalMult;
			const float rollTarget = std::clamp(s_yawVelSmoothed * effectiveRollGain, -effectiveMaxRollAngle, effectiveMaxRollAngle);
			MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
				IntegrateAxis(s_rollRot, rollTarget, effectiveRollK, effectiveRollC, effectiveMaxRollAngle, stepDt);
			});

			// Dedicated viewmodel-only jitter filter — see ARCHITECTURE.md#LookInertia.
			{
				const float rawBodycamYaw   = s_turnRotPos.offset  - s_turnRotNeg.offset;
				const float rawBodycamPitch = s_pitchRotPos.offset - s_pitchRotNeg.offset;
				const float viewK = bodycamParams.viewmodelSmoothingK;
				const float viewC = 2.f * std::sqrt(viewK);
				MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
					IntegrateAxis(s_bodycamViewYaw,   rawBodycamYaw,   viewK, viewC, effectiveMaxAngle, stepDt);
					IntegrateAxis(s_bodycamViewPitch, rawBodycamPitch, viewK, viewC, effectiveMaxAngle, stepDt);
				});
			}
		}

		// ---- Conventional branch (always uses live-tunable s_params) ----
		if (tickConventionalBranch) {
			const auto mag = GetMagnitudeScale(s_params, false);
			const float magnitudeMult = mag.total;
			const float totalMult     = magnitudeMult * s_adsFade;

			const auto stiff = GetStiffnessScale(s_params, false);
			const float stiffnessScale = stiff.total;

			// Heavier/fatigued/weaker-armed -> softer spring (slower settle); Strength -> stiffer.
			const float effectiveK = s_params.springK * stiffnessScale;
			const float effectiveC = 2.0f * s_params.dampingMult * std::sqrt(effectiveK);
			const float effectivePitchK = s_params.pitchSpringK * stiffnessScale;
			const float effectivePitchC = 2.0f * s_params.pitchDampingMult * std::sqrt(effectivePitchK);

			// Gain and clamp ceiling both scale with totalMult, so swing genuinely grows/shrinks
			// rather than just reaching the same fixed cap faster/slower.
			const float effectiveRotGain      = s_params.rotGain * totalMult;
			const float effectiveMaxAngle     = s_params.maxAngle * totalMult;

			const float turnRotTarget  = std::clamp(s_yawVelSmoothed   * effectiveRotGain, -effectiveMaxAngle, effectiveMaxAngle);
			const float pitchRotTarget = std::clamp(s_pitchVelSmoothed * effectiveRotGain, -effectiveMaxAngle, effectiveMaxAngle);
			MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
				IntegrateAxis(s_turnRot, turnRotTarget, effectiveK, effectiveC, effectiveMaxAngle, stepDt);
				IntegrateAxis(s_pitchRot, pitchRotTarget, effectivePitchK, effectivePitchC, effectiveMaxAngle, stepDt);
			});
		}

		// Settle fidget — see ARCHITECTURE.md#FidgetSound.
		if (s_mode == Mode::kBodycam) {
			const float bodycamYaw   = s_turnRotPos.offset  - s_turnRotNeg.offset;
			const float bodycamPitch = s_pitchRotPos.offset - s_pitchRotNeg.offset;
			const float mag = std::hypot(bodycamYaw, bodycamPitch);
			s_fidgetSpeed = s_bodycamFidgetTracker.Update(mag, dt);
		} else {
			s_fidgetSpeed = std::hypot(s_turnRot.velocity, s_pitchRot.velocity);
		}
		FidgetSound::TryTriggerSettleFidget(s_fidgetState, s_fidgetSpeed, kFidgetSettleSpeedThreshold);
	}

	void Reset()
	{
		s_turnRot.Reset();
		s_pitchRot.Reset();
		s_turnRotPos.Reset();
		s_turnRotNeg.Reset();
		s_pitchRotPos.Reset();
		s_pitchRotNeg.Reset();
		s_rollRot.Reset();

		s_turnDelayBuf.clear();
		s_pitchDelayBuf.clear();
		s_delayClock     = 0.f;
		s_unwrappedYaw   = 0.f;
		s_unwrappedPitch = 0.f;

		s_bodycamViewYaw.Reset();
		s_bodycamViewPitch.Reset();

		s_hasLast = false;
		s_yawVelRaw = s_pitchVelRaw = 0.f;
		s_yawVelSmoothed = s_pitchVelSmoothed = 0.f;
		s_velMagSmoothed = 0.f;

		s_adsFade    = 1.f;
		s_adsFadeVel = 0.f;

		// s_bodycamInADSEnabled deliberately not reset here — user/overlay toggle, survives SetMode().
		s_bodycamBlendWeight    = 0.f;
		s_bodycamBlendWeightVel = 0.f;

		s_bodycamFidgetTracker.Reset();
		s_fidgetSpeed = 0.f;
		s_fidgetState = {};
	}

	void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
	{
		if (!kEnabled) {
			outTranslate = { 0.f, 0.f, 0.f };
			outRotate.MakeIdentity();
			return;
		}

		if (s_mode == LookInertia::Mode::kBodycam) {
			// Feeds the orbit path — uses the smoothed s_bodycamViewYaw/Pitch copy, not the raw
			// offset GetStanceLagContribution reads. See ARCHITECTURE.md#LookInertia.
			outRotate = MathUtils::GetCameraRotationMatrix(
				s_rollRot.offset, -s_bodycamViewPitch.offset, -s_bodycamViewYaw.offset);
			outTranslate = { 0.f, 0.f, 0.f };
			return;
		}

		// Blends Conventional's rotation with Bodycam's (negated) by s_bodycamBlendWeight — see ARCHITECTURE.md#LookInertia.
		const float w = s_bodycamBlendWeight;

		// Rotation convention (validated ground truth, see InertiaUpdate::GetTotalDeviation):
		// param1 = roll (lean, unused in pure Conventional), param2 = pitch (barrel up/down), param3 = yaw (barrel left/right).
		const float blendedRoll  = MathUtils::Lerp(0.f,               s_rollRot.offset, w);
		const float blendedPitch = MathUtils::Lerp(s_pitchRot.offset, -s_bodycamViewPitch.offset, w);
		const float blendedYaw   = MathUtils::Lerp(s_turnRot.offset,  -s_bodycamViewYaw.offset,   w);
		outRotate = MathUtils::GetCameraRotationMatrix(blendedRoll, blendedPitch, blendedYaw);

		outTranslate = { 0.f, 0.f, 0.f }; // rotation-only, see Mode::kConventional comment above
	}

	void GetStanceLagContribution(RE::NiMatrix3& outRotate)
	{
		if (!kEnabled) {
			outRotate.MakeIdentity();
			return;
		}

		if (s_mode == LookInertia::Mode::kBodycam) {
			// Negated sign relative to GetNodeContribution — see ARCHITECTURE.md#LookInertia.
			const float bodycamYaw   = s_turnRotPos.offset  - s_turnRotNeg.offset;
			const float bodycamPitch = s_pitchRotPos.offset - s_pitchRotNeg.offset;
			outRotate = MathUtils::GetCameraRotationMatrix(s_rollRot.offset, -bodycamPitch, -bodycamYaw);
			return;
		}

		const float w = s_bodycamBlendWeight; // identity at w=0
		const float bodycamYaw   = s_turnRotPos.offset  - s_turnRotNeg.offset;
		const float bodycamPitch = s_pitchRotPos.offset - s_pitchRotNeg.offset;
		const float blendedRoll  = MathUtils::Lerp(0.f, s_rollRot.offset, w);
		const float blendedPitch = MathUtils::Lerp(0.f, -bodycamPitch,    w);
		const float blendedYaw   = MathUtils::Lerp(0.f, -bodycamYaw,      w);
		outRotate = MathUtils::GetCameraRotationMatrix(blendedRoll, blendedPitch, blendedYaw);
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		const bool isBodycam = (s_mode == LookInertia::Mode::kBodycam);

		const auto mag = GetMagnitudeScale(s_params, isBodycam);
		const float magnitudeMult = mag.total;
		const float totalMult     = magnitudeMult * s_adsFade;

		const auto stiff = GetStiffnessScale(s_params, isBodycam);
		const float stiffnessScale = stiff.total;
		// Mirrors Tick()'s Bodycam branch: velocity penalty hits yaw/pitch only, never roll.
		const float effectiveK    = s_params.springK * stiffnessScale * stiff.velocityMult;
		const float effectiveC    = 2.0f * s_params.dampingMult * std::sqrt(effectiveK);
		const float effectivePitchK = s_params.pitchSpringK * stiffnessScale * stiff.velocityMult;
		const float effectivePitchC = 2.0f * s_params.pitchDampingMult * std::sqrt(effectivePitchK);
		const float effectiveRollK  = s_params.rollSpringK * stiffnessScale;
		const float effectiveRollC  = 2.0f * s_params.rollDampingMult * std::sqrt(effectiveRollK);

		// Mirrors GetNodeContribution/GetStanceLagContribution's blend math for display purposes.
		const float w = s_bodycamBlendWeight;
		const float bodycamYaw   = s_turnRotPos.offset  - s_turnRotNeg.offset;
		const float bodycamPitch = s_pitchRotPos.offset - s_pitchRotNeg.offset;
		float blendedNodeRoll = 0.f, blendedNodePitch = 0.f, blendedNodeYaw = 0.f;
		float blendedStanceRoll = 0.f, blendedStancePitch = 0.f, blendedStanceYaw = 0.f;
		if (s_mode == LookInertia::Mode::kBodycam) {
			blendedNodeRoll   = s_rollRot.offset;
			blendedNodePitch  = -s_bodycamViewPitch.offset;
			blendedNodeYaw    = -s_bodycamViewYaw.offset;
			blendedStanceRoll  = s_rollRot.offset;
			blendedStancePitch = -bodycamPitch;
			blendedStanceYaw   = -bodycamYaw;
		} else {
			blendedNodeRoll  = MathUtils::Lerp(0.f,               s_rollRot.offset, w);
			blendedNodePitch = MathUtils::Lerp(s_pitchRot.offset, -s_bodycamViewPitch.offset, w);
			blendedNodeYaw   = MathUtils::Lerp(s_turnRot.offset,  -s_bodycamViewYaw.offset,   w);
			blendedStanceRoll  = MathUtils::Lerp(0.f, s_rollRot.offset, w);
			blendedStancePitch = MathUtils::Lerp(0.f, -bodycamPitch,    w);
			blendedStanceYaw   = MathUtils::Lerp(0.f, -bodycamYaw,      w);
		}

		return DebugData{
			.mode = s_mode,
			.yawVelRaw = s_yawVelRaw,
			.yawVelSmoothed = s_yawVelSmoothed,
			.pitchVelRaw = s_pitchVelRaw,
			.pitchVelSmoothed = s_pitchVelSmoothed,

			// Native Bodycam never writes s_turnRot/s_pitchRot — report the pos/neg envelope readout instead.
			.yawRotOffset = (s_mode == LookInertia::Mode::kBodycam) ? bodycamYaw : s_turnRot.offset,
			.yawRotVelocity = s_turnRot.velocity,
			.pitchRotOffset = (s_mode == LookInertia::Mode::kBodycam) ? bodycamPitch : s_pitchRot.offset,
			.pitchRotVelocity = s_pitchRot.velocity,
			.rollRotOffset = s_rollRot.offset,   // Bodycam only; stays 0 in Conventional.
			.rollRotVelocity = s_rollRot.velocity,

			.stiffnessK = effectiveK,
			.dampingC = effectiveC,
			.pitchStiffnessK = effectivePitchK,
			.pitchDampingC = effectivePitchC,
			.rollStiffnessK = effectiveRollK,
			.rollDampingC = effectiveRollC,
			.maxAngle = s_params.maxAngle * totalMult,

			.magnitudeMult = magnitudeMult,
			.weightMult = mag.weightMult,
			.statMult = mag.statMult,
			.fatigueMult = mag.fatigueMult,
			.condMult = mag.condMult,
			.moveMult = mag.moveMult,
			.crouchMult = mag.crouchMult,
			.combatPressureMult = mag.combatPressureMult,
			.powerArmorMult = mag.powerArmorMult,
			.adsMult = s_adsFade,

			.stiffnessScale = stiffnessScale,
			.stiffnessWeightMult = stiff.weightMult,
			.stiffnessStatMult = stiff.statMult,
			.stiffnessFatigueMult = stiff.fatigueMult,
			.stiffnessCondMult = stiff.condMult,
			.stiffnessMoveMult = stiff.moveMult,
			.stiffnessCrouchMult = stiff.crouchMult,
			.stiffnessCombatPressureMult = stiff.combatPressureMult,
			.stiffnessPowerArmorMult = stiff.powerArmorMult,
			.stiffnessVelocityMult = stiff.velocityMult,
			.velocityLerp = stiff.velocityLerp,

			.bodycamInADSEnabled = s_bodycamInADSEnabled,
			.bodycamBlendWeight  = s_bodycamBlendWeight,

			.blendedNodeRoll  = blendedNodeRoll,
			.blendedNodePitch = blendedNodePitch,
			.blendedNodeYaw   = blendedNodeYaw,
			.blendedStanceRoll  = blendedStanceRoll,
			.blendedStancePitch = blendedStancePitch,
			.blendedStanceYaw   = blendedStanceYaw,

			.adsBodycamYawOffset   = bodycamYaw,
			.adsBodycamPitchOffset = bodycamPitch,
			.adsBodycamRollOffset  = s_rollRot.offset,

			.fidgetSpeed = s_fidgetSpeed,
			.fidgetWasMoving = s_fidgetState.wasMoving
		};
	}
#endif
}
