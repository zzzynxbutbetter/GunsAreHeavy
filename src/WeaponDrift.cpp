#include "pch.h"
#include "WeaponDrift.h"
#include "RaiseSuppression.h"
#include "MathUtils.h"
#include <random>

namespace
{
	using namespace WeaponDrift;  // tuning constants now live in WeaponDrift.h

	static constexpr float kMaxRoll  = MathUtils::DegToRad(kMaxRollDeg);
	static constexpr float kMaxPitch = MathUtils::DegToRad(kMaxPitchDeg);
	static constexpr float kMaxYaw   = MathUtils::DegToRad(kMaxYawDeg);

	// --- Per-axis oscillator state (X / Y / Z / Roll / Pitch / Yaw) ---
	// Each axis is fully independent: cycle [0,1], current freq, target freq, drift timer.

	static float s_cycleX{ 0.f };    static float s_freqX{ 1.f / 75.f };
	static float s_targetFreqX{ 1.f / 75.f };   static float s_timerX{ 0.f };

	static float s_cycleY{ 0.f };    static float s_freqY{ 1.f / 90.f };
	static float s_targetFreqY{ 1.f / 90.f };   static float s_timerY{ 0.f };

	static float s_cycleZ{ 0.f };    static float s_freqZ{ 1.f / 120.f };
	static float s_targetFreqZ{ 1.f / 120.f };  static float s_timerZ{ 0.f };

	static float s_cycleRoll{ 0.f }; static float s_freqRoll{ 1.f / 100.f };
	static float s_targetFreqRoll{ 1.f / 100.f }; static float s_timerRoll{ 0.f };

	static float s_cyclePitch{ 0.f }; static float s_freqPitch{ 1.f / 150.f };
	static float s_targetFreqPitch{ 1.f / 150.f }; static float s_timerPitch{ 0.f };

	static float s_cycleYaw{ 0.f };  static float s_freqYaw{ 1.f / 80.f };
	static float s_targetFreqYaw{ 1.f / 80.f };  static float s_timerYaw{ 0.f };

	static float s_blendFactor{ 0.f };
	static float s_adsFade{ 1.f };
	static float s_adsFadeVel{ 0.f };
	static bool  s_wasADSActive{ false };

	static std::mt19937 s_rng{ std::random_device{}() };

	inline float RandomCycleTime()
	{
		return std::uniform_real_distribution<float>(kMinCycleTime, kMaxCycleTime)(s_rng);
	}

	inline float RandomDriftTimer()
	{
		return std::uniform_real_distribution<float>(kDriftTimerMin, kDriftTimerMax)(s_rng);
	}

	// Trapezoidal wave with smoothstep-rounded corners.
	// t in [0,1]. Returns value in [-1, +1].
	float TrapezoidWave(float t)
	{
		auto smoothstep = [](float x) {
			return x * x * (3.f - 2.f * x);
		};
		if (t < kRampFraction) {
			return -1.f + 2.f * smoothstep(t / kRampFraction);
		} else if (t < 0.5f) {
			return 1.f;
		} else if (t < 0.5f + kRampFraction) {
			return 1.f - 2.f * smoothstep((t - 0.5f) / kRampFraction);
		} else {
			return -1.f;
		}
	}

	void TickAxis(float a_dt, float& a_cycle, float& a_freq, float& a_targetFreq, float& a_timer)
	{
		const float lerpAlpha = std::min(1.0f, a_dt * kFreqLerpRate);
		a_timer -= a_dt;
		if (a_timer <= 0.f) {
			a_targetFreq = 1.f / RandomCycleTime();
			a_timer = RandomDriftTimer();
		}
		a_freq += (a_targetFreq - a_freq) * lerpAlpha;
		a_cycle = std::fmod(a_cycle + a_freq * a_dt, 1.0f);
	}
}

namespace WeaponDrift
{
	void Install()
	{
		s_cycleX = 0.f; s_freqX = 1.f / 75.f;  s_targetFreqX = s_freqX; s_timerX = 0.f;
		s_cycleY = 0.f; s_freqY = 1.f / 90.f;  s_targetFreqY = s_freqY; s_timerY = 0.f;
		s_cycleZ = 0.f; s_freqZ = 1.f / 120.f; s_targetFreqZ = s_freqZ; s_timerZ = 0.f;

		s_cycleRoll  = 0.f; s_freqRoll  = 1.f / 100.f; s_targetFreqRoll  = s_freqRoll;  s_timerRoll  = 0.f;
		s_cyclePitch = 0.f; s_freqPitch = 1.f / 150.f; s_targetFreqPitch = s_freqPitch; s_timerPitch = 0.f;
		s_cycleYaw   = 0.f; s_freqYaw   = 1.f / 80.f;  s_targetFreqYaw   = s_freqYaw;   s_timerYaw   = 0.f;

		s_blendFactor = 0.f;
		s_adsFade = 1.f;
		s_adsFadeVel = 0.f;
		s_wasADSActive = false;
	}

	void Tick(float a_dt, RE::NiPoint3& a_outTranslate, RE::NiMatrix3& a_outRotate)
	{
		if (!kEnabled) {
			a_outTranslate = { 0.f, 0.f, 0.f };
			a_outRotate.MakeIdentity();
			return;
		}

		s_blendFactor = std::min(1.0f, s_blendFactor + a_dt * kBlendInSpeed);

		const bool adsActive = RaiseSuppression::IsADSActive();
		s_wasADSActive = adsActive;

		// s_adsFade is a critically-damped spring toward 0 (ADS active) or 1 (hip-fire), fading
		// this channel's own amplitude to zero in place — the same way every other orbited channel
		// (SpeedLower, LeanPositioning, etc.) fades out on ADS — instead of the old instant-cut +
		// TransferDriftOffset hand-off. That hand-off repositioned this rotation from its sandwiched
		// spot inside ComputeOrbitedRotationNoJitter's matrix-multiplication chain (flinchExplosionRot
		// * recoilRot * swayRot * driftRot * lowerRot * lookInertiaRot) to the outermost factor of a
		// completely different composition (the legacy ADS/RelaxedLower path); since 3D rotation
		// composition doesn't commute, the same numeric value produced a different net camera
		// rotation in the two positions — a real single-frame spike confirmed via geodesic
		// rotation-delta diagnostics. A continuous spring (rather than a fixed-duration progress
		// timer that gets reset on every transition) is required, not optional: resetting a
		// timer-driven fade on a direction change forces the fade to jump to whatever value the
		// curve takes at t=1 under the NEW direction, discarding wherever the fade actually was —
		// confirmed in-game as a second snap when ADS is toggled again before the previous fade
		// finished. A spring has no such reset; reversing its target just continues integrating
		// smoothly from the current offset/velocity in the opposite direction.
		const float target = adsActive ? 0.f : 1.f;
		const float c = MathUtils::CriticalDamping(kAdsFadeSpringK, kAdsFadeDampingRatio);
		const float accel = kAdsFadeSpringK * (target - s_adsFade) - c * s_adsFadeVel;
		s_adsFadeVel += accel * a_dt;
		s_adsFade += s_adsFadeVel * a_dt;
		s_adsFade = std::clamp(s_adsFade, 0.f, 1.f);

		TickAxis(a_dt, s_cycleX,     s_freqX,     s_targetFreqX,     s_timerX);
		TickAxis(a_dt, s_cycleY,     s_freqY,     s_targetFreqY,     s_timerY);
		TickAxis(a_dt, s_cycleZ,     s_freqZ,     s_targetFreqZ,     s_timerZ);
		TickAxis(a_dt, s_cycleRoll,  s_freqRoll,  s_targetFreqRoll,  s_timerRoll);
		TickAxis(a_dt, s_cyclePitch, s_freqPitch, s_targetFreqPitch, s_timerPitch);
		TickAxis(a_dt, s_cycleYaw,   s_freqYaw,   s_targetFreqYaw,   s_timerYaw);

		const float amplitude = s_blendFactor * s_adsFade;
		a_outTranslate.x = kMaxTransX * amplitude * TrapezoidWave(s_cycleX);
		a_outTranslate.y = kMaxTransY * amplitude * TrapezoidWave(s_cycleY);
		a_outTranslate.z = kMaxTransZ * amplitude * TrapezoidWave(s_cycleZ);

		const float roll  = kMaxRoll  * amplitude * TrapezoidWave(s_cycleRoll);
		const float pitch = kMaxPitch * amplitude * TrapezoidWave(s_cyclePitch);
		const float yaw   = kMaxYaw   * amplitude * TrapezoidWave(s_cycleYaw);
		a_outRotate = MathUtils::GetCameraRotationMatrix(roll, pitch, -yaw);
	}

	void Reset()
	{
		auto randCycle = [&] { return std::uniform_real_distribution<float>(0.f, 1.f)(s_rng); };

		s_cycleX = randCycle(); s_freqX = 1.f / RandomCycleTime(); s_targetFreqX = s_freqX; s_timerX = RandomDriftTimer();
		s_cycleY = randCycle(); s_freqY = 1.f / RandomCycleTime(); s_targetFreqY = s_freqY; s_timerY = RandomDriftTimer();
		s_cycleZ = randCycle(); s_freqZ = 1.f / RandomCycleTime(); s_targetFreqZ = s_freqZ; s_timerZ = RandomDriftTimer();

		s_cycleRoll  = randCycle(); s_freqRoll  = 1.f / RandomCycleTime(); s_targetFreqRoll  = s_freqRoll;  s_timerRoll  = RandomDriftTimer();
		s_cyclePitch = randCycle(); s_freqPitch = 1.f / RandomCycleTime(); s_targetFreqPitch = s_freqPitch; s_timerPitch = RandomDriftTimer();
		s_cycleYaw   = randCycle(); s_freqYaw   = 1.f / RandomCycleTime(); s_targetFreqYaw   = s_freqYaw;   s_timerYaw   = RandomDriftTimer();

		s_blendFactor = 0.f;
		s_adsFade = 1.f;
		s_adsFadeVel = 0.f;
		s_wasADSActive = false;
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		const float amplitude = s_blendFactor * s_adsFade;
		return DebugData{
			.x = {
				.cycle = s_cycleX,
				.freq = s_freqX,
				.targetFreq = s_targetFreqX,
				.timer = s_timerX,
				.maxVal = kMaxTransX,
				.currentVal = kMaxTransX * amplitude * TrapezoidWave(s_cycleX)
			},
			.y = {
				.cycle = s_cycleY,
				.freq = s_freqY,
				.targetFreq = s_targetFreqY,
				.timer = s_timerY,
				.maxVal = kMaxTransY,
				.currentVal = kMaxTransY * amplitude * TrapezoidWave(s_cycleY)
			},
			.z = {
				.cycle = s_cycleZ,
				.freq = s_freqZ,
				.targetFreq = s_targetFreqZ,
				.timer = s_timerZ,
				.maxVal = kMaxTransZ,
				.currentVal = kMaxTransZ * amplitude * TrapezoidWave(s_cycleZ)
			},
			.roll = {
				.cycle = s_cycleRoll,
				.freq = s_freqRoll,
				.targetFreq = s_targetFreqRoll,
				.timer = s_timerRoll,
				.maxVal = kMaxRoll,
				.currentVal = kMaxRoll * amplitude * TrapezoidWave(s_cycleRoll)
			},
			.pitch = {
				.cycle = s_cyclePitch,
				.freq = s_freqPitch,
				.targetFreq = s_targetFreqPitch,
				.timer = s_timerPitch,
				.maxVal = kMaxPitch,
				.currentVal = kMaxPitch * amplitude * TrapezoidWave(s_cyclePitch)
			},
			.yaw = {
				.cycle = s_cycleYaw,
				.freq = s_freqYaw,
				.targetFreq = s_targetFreqYaw,
				.timer = s_timerYaw,
				.maxVal = kMaxYaw,
				.currentVal = kMaxYaw * amplitude * TrapezoidWave(s_cycleYaw)
			},
			.blendFactor = s_blendFactor,
			.adsFade = s_adsFade,
			.adsProgress = s_adsFadeVel,
			.rampFraction = kRampFraction
		};
	}
#endif
}
