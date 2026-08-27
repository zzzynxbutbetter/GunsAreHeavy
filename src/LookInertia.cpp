#include "pch.h"
#include "LookInertia.h"
#include "MathUtils.h"
#include "WeightScaling.h"
#include "FatigueSystem.h"
#include "SpecialScaling.h"
#include "RaiseSuppression.h"
#include "MovementScaling.h"
#include "Flinch.h"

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

	// s_turnRot is driven by yaw angular velocity; its offset is written out as YAW rotation in
	// both Conventional mode and Bodycam mode (undershoot lag) — see GetNodeContribution /
	// GetStanceLagContribution. Bodycam's roll uses a separate spring (s_rollRot, declared below)
	// so it no longer shares s_turnRot's offset. In Bodycam mode s_turnRot/s_pitchRot.offset is
	// written directly from the pos/neg envelope pair below each Tick (its own .velocity field
	// goes unused there) — see ApplyEnvelope.
	static AxisSpring s_turnRot, s_pitchRot;

	// ---- Bodycam-only: independent positive/negative hold envelopes ----
	// A single signed spring for the hold-then-decay logic below deadlocks on reversal: while
	// releasing (decaying toward zero) from an old-direction peak, a same-sign gate is needed to
	// stop a fast attack from sweeping straight across zero to a large opposite-sign target (a
	// visible pop) — but that gate also blocks any new-direction accumulation for as long as the
	// old release hasn't fully decayed, so fast reversals mid-hold were silently dropped.
	// Tracking the positive and negative hold amounts as two independent non-negative envelopes
	// (each with its own attack/release) and taking offset = pos - neg fixes both at once: a
	// reversal lets the new-direction envelope start attacking from 0 immediately while the old
	// one keeps releasing on its own schedule, so the net value moves smoothly and continuously
	// through the crossover instead of snapping or stalling.
	static AxisSpring s_turnRotPos, s_turnRotNeg, s_pitchRotPos, s_pitchRotNeg;

	// ---- Bodycam-only: independent roll ("bank into the turn") spring ----
	// Driven directly by yaw angular velocity through its own gain/clamp (rollGain/maxRollAngle),
	// integrated with the same standard critically/over-damped spring used elsewhere in this
	// file — NOT the pos/neg hold-envelope mechanism above, which exists only to simulate the
	// yaw undershoot-lag's delayed-camera hold and has nothing to do with banking. Keeping roll
	// on its own spring means its magnitude can never be silently coupled to the yaw lag's clamp.
	static AxisSpring s_rollRot;

	// ---- Bodycam-only simulated input delay ----
	// Real Bodycam holds the world camera at the orientation it had `inputDelay` seconds ago,
	// then lets the spring decay that hold gap back to zero once the true camera catches up
	// (rather than the spring chasing a moving target every frame). To do that we need a
	// wrap-safe running total of look rotation — s_unwrappedYaw/Pitch accumulate each frame's
	// NormalizeAngle'd delta forever, so unlike player->data.angle.z/x they never jump at the
	// +-pi seam, and a delayed sample can be diffed against the live value with a plain
	// subtraction (no NormalizeAngle needed) to get "how far the camera moved during the hold
	// window". This accumulator (and the resulting hold-gap offset it feeds) is deliberately kept
	// RAW/unfiltered — GetStanceLagContribution (world camera) reads it directly and is a
	// zero-arm self-rotation, so raw per-frame noise there is imperceptible; smoothing it here
	// would only add unwanted lag to the hold-gap's own timing. The viewmodel-only jitter this
	// same raw signal causes via the orbit's weapon-pivot arm gets its own DEDICATED filter
	// instead — see s_bodycamViewYaw/Pitch below. Conventional mode never touches this accumulator — it
	// stays empty at zero cost.
	struct DelaySample { float t; float value; };
	static std::deque<DelaySample> s_turnDelayBuf, s_pitchDelayBuf;
	static float s_delayClock = 0.f;
	static float s_unwrappedYaw = 0.f, s_unwrappedPitch = 0.f;

	// ---- Bodycam-only: dedicated viewmodel smoothing (jitter fix, not shared with the world) ----
	// The yaw/pitch hold-gap offset (s_turnRotPos/Neg, s_pitchRotPos/Neg — offset = pos - neg) is
	// read by two consumers: GetStanceLagContribution composes it onto the stance proxy as a
	// zero-arm self-rotation (world camera), where residual per-frame noise is imperceptible;
	// GetNodeContribution composes it into InertiaUpdate::GetOrbitedRotation ->
	// MathUtils::OrbitAroundPivot, which pivots the viewmodel/1st-person camera around the live
	// weapon-node position — a real, nonzero arm. That arm converts the SAME angular noise into
	// visible camera-position jitter (proportional to the arm length), which is why the viewmodel
	// looks jittery even though the world camera (reading the identical raw offset) does not.
	// Filtering the shared raw offset itself (e.g. via velocitySmoothingTau) would fix the
	// viewmodel but also delay the world camera's already-fine hold-gap timing, and dulls the
	// viewmodel's "locked to raw mouse input" responsiveness since that filter is shared with
	// roll's own feel and the hold-gap's own attack/release timing. Instead, GetNodeContribution's
	// Bodycam-facing yaw/pitch gets a SEPARATE, independently-tunable copy, smoothed through a
	// critically-damped spring (viewmodelSmoothingK, see Params) rather than a one-pole EMA — a
	// 2nd-order filter attenuates high-frequency noise much more steeply per unit of tracking
	// delay than a 1-pole filter, so it can kill the amplified jitter with far less dulling than
	// raising velocitySmoothingTau did. World camera / hold-gap timing are completely unaffected.
	static AxisSpring s_bodycamViewYaw, s_bodycamViewPitch;

	// Pushes (now, currentValue) onto buf, trims samples older than the max delay this system
	// will ever be asked to serve, and returns the value from delaySeconds ago via linear
	// interpolation between the two bracketing samples. Falls back to currentValue when the
	// buffer doesn't yet have enough history (avoids a pop/spike right after Reset()).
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

	// Dedicated ADS fade — same technique as LeanPositioning::s_adsFade: a critically-damped
	// spring toward s_params.adsMult (ADS) / 1.0 (hip-fire), independent of the main lag spring's
	// own (weight/fatigue-scaled, therefore variable) stiffness. Without this, adsMult applied as
	// an instant step on the target meant the transition speed into/out of ADS was whatever the
	// main spring happened to be tuned to for that character/weapon — inconsistent, and on a soft
	// spring could visibly lag behind the ADS pose settling in, making it look like ADS "didn't
	// account for" the outstanding look-inertia offset. This spring guarantees the same ~0.35s
	// settle every time, regardless of build.
	static float s_adsFade    = 1.f;
	static float s_adsFadeVel = 0.f;
	static constexpr float kAdsFadeSpringK = 180.f; // matches LeanPositioning's kAdsFadeSpringK

	// ADS Bodycam-blend (see LookInertia::SetBodycamInADS). s_bodycamInADSEnabled is a plain
	// user/overlay toggle, independent of s_mode -- analogous to s_mode itself, so Reset() never
	// touches it (see Reset()). s_bodycamBlendWeight is a critically-damped 0..1 spring (same
	// idiom as s_adsFade above) that says how much of Bodycam's already-running parallel
	// simulation is blended into the output on top of the Conventional base mode -- see
	// GetNodeContribution/GetStanceLagContribution for how the blend is composed, and Tick() for
	// why both modes' springs can run in the same frame without interference.
	static bool  s_bodycamInADSEnabled   = false;
	static float s_bodycamBlendWeight    = 0.f;
	static float s_bodycamBlendWeightVel = 0.f;
	static constexpr float kBodycamBlendSpringK = 180.f; // matches kAdsFadeSpringK

	// Bodycam moves the real world camera on a simulated handheld-rig delay, which reads more as
	// a dexterity/handling trait than a raw-power one — so Bodycam's SPECIAL scaling substitutes
	// Agility for Strength here. Conventional's illusion-only viewmodel lag keeps using Strength
	// unchanged. Every other driver (weight/fatigue/arm condition) is identical between modes.
	//
	// Takes an explicit isBodycamBranch instead of reading s_mode directly so that during the ADS
	// blend, the Bodycam branch's own scaling (ticked in parallel while s_mode == kConventional) still
	// resolves to Agility -- see the two separate GetMagnitudeScale/GetStiffnessScale call sites
	// in Tick().
	float GetStatLerp(bool isBodycamBranch)
	{
		return isBodycamBranch ? SpecialScaling::GetAgilityLerp() : SpecialScaling::GetStrengthLerp();
	}

	// Breakdown returned by GetMagnitudeScale/GetStiffnessScale below — replaces a growing list of
	// individual out-params (now 8 drivers) with a single struct, same pattern CQBAiming's
	// SpringKBreakdown / InertiaUpdate's SpringScaleData already use.
	struct ScaleBreakdown
	{
		float total = 1.f;
		float weightMult = 1.f, statMult = 1.f, fatigueMult = 1.f, condMult = 1.f,
		      moveMult = 1.f, crouchMult = 1.f, combatPressureMult = 1.f, powerArmorMult = 1.f;
	};

	// Scales the TARGET MAGNITUDE directly (same mechanism as adsMult) — heavier weapons, worse
	// arm condition, more fatigue, faster movement, and higher combat pressure all make the lag
	// swing FURTHER; Strength (Conventional) / Agility (Bodycam), crouching, and power armor pull it
	// back down. Spring stiffness/damping (springK/dampingMult) stay constant regardless of these
	// factors — they only shape how the lag decays back to zero, not how large it gets.
	// Takes an explicit Params/isBodycamBranch so the Conventional and Bodycam branches can be scaled
	// independently in the same frame during the ADS blend (Conventional passes s_params/false,
	// Bodycam always passes kBodycamDefaults/true -- see Tick()) instead of both reading the
	// single shared s_params.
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
		// Combat pressure: PENALTY in Conventional (more swing under fire, illusion-only viewmodel lag),
		// but BONUS in Bodycam (character reads as more focused/agile under fire — see
		// magCombatPressureFrac's declaration comment).
		b.combatPressureMult = isBodycamBranch
			? MathUtils::LinearPenaltyKMult(combatPressure, params.magCombatPressureFrac)
			: 1.0f + params.magCombatPressureFrac * combatPressure;
		b.powerArmorMult = inPowerArmor ? (1.0f - params.magPowerArmorBonusFrac) : 1.0f;

		b.total = b.weightMult * b.statMult * b.fatigueMult * b.condMult
		        * b.moveMult * b.crouchMult * b.combatPressureMult * b.powerArmorMult;
		return b;
	}

	// Scales SPRING STIFFNESS — same real-world drivers and same tuning constants as
	// GetMagnitudeScale above, but the standard penalty shape (1 - frac*driver) every other
	// channel in InertiaUpdate.cpp uses for stiffness: heavier weapons, more fatigue, worse arm
	// condition, faster movement, and higher combat pressure all make the spring SOFTER (slower
	// to settle, mushier); Strength (Conventional) / Agility (Bodycam), crouching, and power armor
	// stiffen it. This is independent of (and stacks with) the magnitude scaling — a tired,
	// heavy-weapon, low-stat character gets a BIGGER swing that also takes longer to settle.
	// See GetMagnitudeScale above re: the explicit Params/isBodycamBranch parameters.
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
		// Combat pressure: PENALTY in Conventional (softer spring under fire), but BONUS in Bodycam
		// (stiffer spring under fire — see stiffCombatPressureFrac's declaration comment).
		b.combatPressureMult = isBodycamBranch
			? 1.0f + params.stiffCombatPressureFrac * combatPressure
			: MathUtils::LinearPenaltyKMult(combatPressure, params.stiffCombatPressureFrac);
		b.powerArmorMult = inPowerArmor ? (1.0f + params.stiffPowerArmorBonusFrac) : 1.0f;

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

		// ---- Sample & condition angular velocity ----
		// Two permanently separate scalar channels, differenced independently — never composed
		// into a matrix and decomposed back. Heading never enters this calculation, which is what
		// keeps the effect direction-independent (see SkyrimSE-FPInertia in the design notes).
		const float yawDeltaRaw   = MathUtils::NormalizeAngle(curYaw - s_lastYaw);
		const float pitchDeltaRaw = MathUtils::NormalizeAngle(curPitch - s_lastPitch);
		s_yawVelRaw   = std::clamp(yawDeltaRaw / dt, -s_params.maxAngularVelocity, s_params.maxAngularVelocity);
		s_pitchVelRaw = std::clamp(pitchDeltaRaw / dt, -s_params.maxAngularVelocity, s_params.maxAngularVelocity);
		s_lastYaw   = curYaw;
		s_lastPitch = curPitch;

		// Wrap-safe running totals (see s_unwrappedYaw/Pitch comment above) — unclamped, so the
		// Bodycam delay line always reflects exactly how far the camera actually moved.
		s_unwrappedYaw   += yawDeltaRaw;
		s_unwrappedPitch += pitchDeltaRaw;

		const float smoothAlpha = 1.0f - std::exp(-dt / (std::max)(s_params.velocitySmoothingTau, 0.001f));
		s_yawVelSmoothed   = MathUtils::Lerp(s_yawVelSmoothed, s_yawVelRaw, smoothAlpha);
		s_pitchVelSmoothed = MathUtils::Lerp(s_pitchVelSmoothed, s_pitchVelRaw, smoothAlpha);

		// ---- ADS fade: smooth, fixed-duration spring toward adsMult, independent of the main
		// spring's (variable) stiffness — see comment on s_adsFade above. Scoped to the Conventional
		// branch's own target magnitude only, keyed to s_params.adsMult (see the Conventional branch
		// below and the nativeBodycam/bodycamParams handling in the Bodycam branch).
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

		// ---- Which branch(es) tick this frame, and the ADS Bodycam-blend weight ----
		// tickConventionalBranch/tickBodycamBranch are NOT mutually exclusive: while the ADS-blend
		// toggle is enabled and the base mode is Conventional, BOTH branches run every frame
		// (regardless of live ADS state) so Bodycam's delay buffers/hold envelopes stay warm the
		// instant ADS starts, instead of ramping up from a cold simulation. When the toggle is
		// off, or base mode is already kBodycam, these reduce to exactly today's mutually
		// exclusive if/else on s_mode.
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
				// Feature itself is inert this frame (toggle off, or base mode already
				// kBodycam) — force to 0 instantly rather than spring-decaying toward a state
				// that's already meaningless.
				s_bodycamBlendWeight    = 0.f;
				s_bodycamBlendWeightVel = 0.f;
			}
		}

		// Rotation orbits the weapon pivot (InertiaUpdate::GetOrbitedRotation, Conventional-mode only —
		// Bodycam's GetStanceLagContribution below is a separate, non-orbiting mechanism). Instead
		// of composing camera-local like the legacy channels (which pivots around the camera's own
		// eye and makes the weapon visibly arc/translate across the screen), CameraHooks orbits the
		// camera around the real, live "Weapon" node position via MathUtils::OrbitAroundPivot, so
		// the weapon appears to spin about ITSELF with genuine pivot displacement. The sign
		// convention is unchanged from the old camera-pivot mechanism — extra-rotating the camera
		// right still makes everything static in view (the weapon) appear to swing LEFT on screen —
		// so the rotation target still uses a POSITIVE sign (matches the turn direction) to make the
		// weapon appear to lag opposite it once rendered; only the pivot point changed, not the
		// rotation's handedness.
		//
		// Conventional mode is rotation-only — no translation channel. The orbit correction above already
		// gives the weapon genuine pivot displacement (unlike the old camera-pivot-only mechanism,
		// which needed a separate translate to sell the illusion), so a dedicated translation spring
		// is no longer needed for a convincing sense of inertia.

		// ---- Bodycam branch: ticks for native Bodycam mode OR the ADS-blend simulation. ----
		if (tickBodycamBranch) {
			// Native Bodycam mode uses the live-tunable s_params (byte-for-byte identical to
			// today's behavior, including any overlay retuning); the ADS-blend simulation (base
			// mode Conventional) always uses the fixed compiled kBodycamDefaults instead, per design —
			// overlay tuning of the Conventional base mode's Params must never leak into the ADS blend.
			const bool nativeBodycam = (s_mode == Mode::kBodycam);
			const LookInertia::Params& bodycamParams = nativeBodycam ? s_params : kBodycamDefaults;

			const auto mag = GetMagnitudeScale(bodycamParams, true);
			const float magnitudeMult = mag.total;
			// s_adsFade tracks s_params.adsMult, meaningful only when s_params IS bodycamParams
			// (native mode). The ADS-blend simulation skips it entirely — kBodycamDefaults.adsMult
			// is 1.0f, so a fade toward it would be a no-op anyway.
			const float totalMult = nativeBodycam ? magnitudeMult * s_adsFade : magnitudeMult;

			const auto stiff = GetStiffnessScale(bodycamParams, true);
			const float stiffnessScale = stiff.total;

			const float effectiveK      = bodycamParams.springK * stiffnessScale;
			const float effectiveC      = 2.0f * bodycamParams.dampingMult * std::sqrt(effectiveK);
			const float effectivePitchK = bodycamParams.pitchSpringK * stiffnessScale;
			const float effectivePitchC = 2.0f * bodycamParams.pitchDampingMult * std::sqrt(effectivePitchK);
			const float effectiveRollK  = bodycamParams.rollSpringK * stiffnessScale;
			const float effectiveRollC  = 2.0f * bodycamParams.rollDampingMult * std::sqrt(effectiveRollK);
			const float effectiveMaxAngle = bodycamParams.maxAngle * totalMult;

			// ---- Simulated input delay drives the spring target ----
			// Real Bodycam holds the world camera at its orientation from `inputDelay` seconds
			// ago; the gap between "where the camera truly is now" and "where the held/delayed
			// sample says it should be" IS the spring target — so the offset naturally grows
			// while turning continues, then DECAYS via the spring's own K/C once motion stops
			// and the delayed sample catches back up (rather than the spring chasing a new,
			// already-delayed instantaneous target every frame, which never actually holds the
			// camera still). totalMult still scales the hold amount for weight/fatigue.
			s_delayClock += dt;
			const float delayedYaw   = PushAndSampleDelayed(s_turnDelayBuf, s_delayClock, s_unwrappedYaw, bodycamParams.inputDelay);
			const float delayedPitch = PushAndSampleDelayed(s_pitchDelayBuf, s_delayClock, s_unwrappedPitch, bodycamParams.inputDelay);
			const float turnRotTarget  = std::clamp((s_unwrappedYaw - delayedYaw)   * totalMult, -effectiveMaxAngle, effectiveMaxAngle);
			const float pitchRotTarget = std::clamp((s_unwrappedPitch - delayedPitch) * totalMult, -effectiveMaxAngle, effectiveMaxAngle);

			// The hold gap (turnRotTarget/pitchRotTarget above) must reach the camera almost
			// INSTANTLY while it's growing — that's what makes the world camera appear to not
			// move at all during the delay window. A spring here would let some of the true
			// motion bleed through immediately, defeating the hold. Only once the gap starts
			// SHRINKING (the delayed sample has caught up and is releasing) does the spring take
			// over, decaying the offset back down with the normal K/C feel instead of snapping.
			//
			// Each axis is tracked as two independent non-negative peak-hold/release envelopes,
			// one per sign (see s_turnRotPos/Neg comment above) — offset = pos - neg, read
			// directly by GetNodeContribution/GetStanceLagContribution (no longer copied into
			// s_turnRot/s_pitchRot, which are exclusively the Conventional branch's state now — see the
			// s_turnRotPos/Neg comment above and the state-decoupling note there).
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

			// Roll ("bank into the turn") is a plain rate-driven spring, independent of the
			// undershoot-lag hold envelopes above — see s_rollRot comment. Positive yaw velocity
			// (turning right) drives a positive roll target, matching the yaw undershoot-lag's
			// existing same-sign-as-turn convention for the roll slot (see GetStanceLagContribution).
			const float effectiveRollGain     = bodycamParams.rollGain * totalMult;
			const float effectiveMaxRollAngle = bodycamParams.maxRollAngle * totalMult;
			const float rollTarget = std::clamp(s_yawVelSmoothed * effectiveRollGain, -effectiveMaxRollAngle, effectiveMaxRollAngle);
			MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
				IntegrateAxis(s_rollRot, rollTarget, effectiveRollK, effectiveRollC, effectiveMaxRollAngle, stepDt);
			});

			// Dedicated viewmodel-only jitter filter (see s_bodycamViewYaw/Pitch comment above) —
			// a SEPARATE critically-damped spring chasing the same raw hold-gap offset that
			// GetStanceLagContribution reads directly, used only by GetNodeContribution's
			// orbit-bound output. Independent from the position spring's own K/C (which shapes the
			// hold-then-decay feel, not noise rejection) and from velocitySmoothingTau (shared with
			// roll and the hold-gap's own timing).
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

		// ---- Conventional branch: ticks whenever base mode is Conventional (never when base mode is
		// Bodycam — there is no "blend back to Conventional" scenario in that case, the feature is a
		// no-op there). Always uses the live-tunable s_params, byte-for-byte unchanged from
		// today's else branch. ----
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

			// The whole envelope scales with totalMult — gain AND the clamp ceiling both grow/shrink
			// together, so a heavier/fatigued/weaker character's swing genuinely gets bigger (not just
			// faster to reach the same fixed cap), and a strong character's swing genuinely shrinks.
			const float effectiveRotGain      = s_params.rotGain * totalMult;
			const float effectiveMaxAngle     = s_params.maxAngle * totalMult;

			const float turnRotTarget  = std::clamp(s_yawVelSmoothed   * effectiveRotGain, -effectiveMaxAngle, effectiveMaxAngle);
			const float pitchRotTarget = std::clamp(s_pitchVelSmoothed * effectiveRotGain, -effectiveMaxAngle, effectiveMaxAngle);
			MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
				IntegrateAxis(s_turnRot, turnRotTarget, effectiveK, effectiveC, effectiveMaxAngle, stepDt);
				IntegrateAxis(s_pitchRot, pitchRotTarget, effectivePitchK, effectivePitchC, effectiveMaxAngle, stepDt);
			});
		}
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

		s_adsFade    = 1.f;
		s_adsFadeVel = 0.f;

		// Deliberately NOT resetting s_bodycamInADSEnabled here — it's user/overlay-selected
		// state analogous to s_mode itself (also never touched by Reset()), so it must survive a
		// SetMode() call on the other axis (e.g. clicking the Conventional/Bodycam radio buttons
		// shouldn't silently disable this toggle).
		s_bodycamBlendWeight    = 0.f;
		s_bodycamBlendWeightVel = 0.f;
	}

	void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
	{
		if (!kEnabled) {
			outTranslate = { 0.f, 0.f, 0.f };
			outRotate.MakeIdentity();
			return;
		}

		if (s_mode == LookInertia::Mode::kBodycam) {
			// Native Bodycam mode: does NOT delegate to GetStanceLagContribution (unlike before) —
			// this path feeds InertiaUpdate::GetOrbitedRotation -> MathUtils::OrbitAroundPivot,
			// which pivots around the live weapon node and so needs the DEDICATED, smoothed
			// s_bodycamViewYaw/Pitch copy (see the comment above their declaration) instead of the
			// raw hold-gap offset GetStanceLagContribution reads — otherwise per-frame noise in that
			// raw offset gets lever-arm-amplified into visible viewmodel jitter. Same sign
			// convention as GetStanceLagContribution (negated pitch/yaw) so the viewmodel still
			// cancels the world's lag, just from the filtered copy. Roll is unaffected (s_rollRot is
			// already a proper critically-damped spring). No translation contribution in this mode.
			outRotate = MathUtils::GetCameraRotationMatrix(
				s_rollRot.offset, -s_bodycamViewPitch.offset, -s_bodycamViewYaw.offset);
			outTranslate = { 0.f, 0.f, 0.f };
			return;
		}

		// Conventional base mode: blend Conventional's own (positive-sign) camera-rotation args with
		// Bodycam's (negated-sign) args by s_bodycamBlendWeight — see the sign-convention note on
		// GetStanceLagContribution below for why raw offsets can't be lerped directly. At w=0
		// this reduces exactly to Conventional's original output; at w=1 it matches native Bodycam's.
		// Bodycam's yaw/pitch here use the same dedicated smoothed copy as the native-Bodycam
		// branch above (s_bodycamViewYaw/Pitch, NOT the raw pos/neg envelope offsets
		// GetStanceLagContribution's blend below reads) — this whole function is always the
		// orbit-bound (viewmodel) output, so it always needs the jitter-filtered copy.
		const float w = s_bodycamBlendWeight;

		// Rotation convention (validated ground truth, see InertiaUpdate::GetTotalDeviation):
		// param1 = roll (lean, unused in pure Conventional), param2 = pitch (barrel up/down), param3 = yaw (barrel left/right).
		const float blendedRoll  = MathUtils::Lerp(0.f,               s_rollRot.offset, w);
		const float blendedPitch = MathUtils::Lerp(s_pitchRot.offset, -s_bodycamViewPitch.offset, w);
		const float blendedYaw   = MathUtils::Lerp(s_turnRot.offset,  -s_bodycamViewYaw.offset,   w);
		outRotate = MathUtils::GetCameraRotationMatrix(blendedRoll, blendedPitch, blendedYaw);

		// Rotation-only — see Mode::kConventional comment above for why translation was removed.
		outTranslate = { 0.f, 0.f, 0.f };
	}

	void GetStanceLagContribution(RE::NiMatrix3& outRotate)
	{
		if (!kEnabled) {
			outRotate.MakeIdentity();
			return;
		}

		if (s_mode == LookInertia::Mode::kBodycam) {
			// Native Bodycam mode: unchanged from today, no blend math on this always-hot path.
			// Negated relative to GetNodeContribution's Conventional-mode sign. That sign makes a camera
			// it's composed onto overshoot IN the turn direction, which — composed onto the
			// viewmodel-only camera with the weapon left untouched — reads as the weapon lagging
			// by contrast. Composed directly onto the world camera (via stanceProxy) with nothing to
			// contrast against, that same sign instead reads as the world itself leading/overshooting
			// the turn. Negating makes the world camera undershoot the turn (lag) instead.
			//
			// Roll comes from its own independent rate-driven spring (s_rollRot, see comment above its
			// declaration) — NOT from the yaw/pitch undershoot-lag — so its magnitude/feel can be
			// tuned via rollGain/maxRollAngle without touching the yaw undershoot-lag clamp.
			//
			// Yaw/pitch undershoot-lag is read directly from the pos/neg hold envelopes (offset =
			// pos - neg) — NOT from s_turnRot/s_pitchRot, which are now exclusively the Conventional
			// branch's own state (see the s_turnRotPos/Neg comment above and the ADS-blend state
			// decoupling note there); s_turnRot/s_pitchRot are never written while in native
			// Bodycam mode.
			const float bodycamYaw   = s_turnRotPos.offset  - s_turnRotNeg.offset;
			const float bodycamPitch = s_pitchRotPos.offset - s_pitchRotNeg.offset;
			outRotate = MathUtils::GetCameraRotationMatrix(s_rollRot.offset, -bodycamPitch, -bodycamYaw);
			return;
		}

		// Conventional base mode: identity at w=0 (world camera untouched in pure Conventional, matching
		// today's MakeIdentity()), blending toward the same negated Bodycam args used above as
		// s_bodycamBlendWeight rises during the ADS blend. GetCameraRotationMatrix(0,0,0) is the
		// identity matrix by construction, so this is an exact match to today's behavior at rest.
		const float w = s_bodycamBlendWeight;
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
		const float effectiveK    = s_params.springK * stiffnessScale;
		const float effectiveC    = 2.0f * s_params.dampingMult * std::sqrt(effectiveK);
		const float effectivePitchK = s_params.pitchSpringK * stiffnessScale;
		const float effectivePitchC = 2.0f * s_params.pitchDampingMult * std::sqrt(effectivePitchK);
		const float effectiveRollK  = s_params.rollSpringK * stiffnessScale;
		const float effectiveRollC  = 2.0f * s_params.rollDampingMult * std::sqrt(effectiveRollK);

		// Mirrors GetNodeContribution/GetStanceLagContribution's blend math exactly (cheap scalar
		// duplication rather than calling those functions and decomposing the resulting matrices
		// back, which would reintroduce roundoff/gimbal-lock purely for a debug display).
		// blendedNode* (viewmodel/orbit-bound, matches GetNodeContribution) reads the dedicated
		// smoothed s_bodycamViewYaw/Pitch copy; blendedStance* (world, matches
		// GetStanceLagContribution) reads the raw pos/neg envelope offset — see the jitter-fix
		// comment above s_bodycamViewYaw/Pitch's declaration for why these two intentionally differ.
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

			// Native Bodycam mode never writes s_turnRot/s_pitchRot (exclusively the Conventional
			// branch's state now) -- report the pos/neg envelope readout instead so the overlay's
			// deflection bars reflect what's actually driving the camera in that mode.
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
			.adsBodycamRollOffset  = s_rollRot.offset
		};
	}
#endif
}
