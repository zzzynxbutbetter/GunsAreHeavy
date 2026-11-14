#include "pch.h"
#include "WeaponDrift.h"
#include "RaiseSuppression.h"
#include "MathUtils.h"
#include "FidgetSound.h"
#include <random>

namespace
{
	using namespace WeaponDrift;  // tuning constants now live in WeaponDrift.h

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

	// Indices match the {X, Y, Z, Roll, Pitch, Yaw} order used below. See ARCHITECTURE.md#FidgetSound.
	static constexpr int kNumDriftAxes = 6;
	static MathUtils::NumericVelocityTracker s_fidgetSpeedTrackers[kNumDriftAxes]{};
	static FidgetSound::SettleFidgetState s_fidgetStates[kNumDriftAxes]{};
	static float s_fidgetCooldownTimer{ 0.f };

	static std::mt19937 s_rng{ std::random_device{}() };

	// min/max are order-guarded in case a loaded config has them swapped.
	inline float RandomCycleTime()
	{
		const auto [lo, hi] = std::minmax(kMinCycleTime.value, kMaxCycleTime.value);
		return std::uniform_real_distribution<float>(lo, hi)(s_rng);
	}

	inline float RandomDriftTimer()
	{
		const auto [lo, hi] = std::minmax(kDriftTimerMin.value, kDriftTimerMax.value);
		return std::uniform_real_distribution<float>(lo, hi)(s_rng);
	}

	// Trapezoidal wave with smoothstep-rounded corners.
	// t in [0,1]. Returns value in [-1, +1].
	float TrapezoidWave(float t)
	{
		auto smoothstep = [](float x) {
			return x * x * (3.f - 2.f * x);
		};
		const float ramp = kRampFraction.value;
		if (t < ramp) {
			return -1.f + 2.f * smoothstep(t / ramp);
		} else if (t < 0.5f) {
			return 1.f;
		} else if (t < 0.5f + ramp) {
			return 1.f - 2.f * smoothstep((t - 0.5f) / ramp);
		} else {
			return -1.f;
		}
	}

	// The simulate toggles hold every axis at its extreme instead of following the cycle.
	float Wave(float a_cycle)
	{
		if (kSimMaxDriftPositive.value) return 1.f;
		if (kSimMaxDriftNegative.value) return -1.f;
		return TrapezoidWave(a_cycle);
	}

	void TickAxis(float a_dt, float& a_cycle, float& a_freq, float& a_targetFreq, float& a_timer)
	{
		const float lerpAlpha = std::min(1.0f, a_dt * kFreqLerpRate.value);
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
	// Turning either simulate toggle ON drives it true and its sibling false; OFF clears both.
	// Direct .value writes never re-trigger onChanged.
	void SyncSimMaxDrift(bool a_value, bool a_positive)
	{
		kSimMaxDriftPositive.value = a_value && a_positive;
		kSimMaxDriftNegative.value = a_value && !a_positive;
	}

	// A min/max pair can't cross: the slider just moved drags its partner along.
	void ClampCycleTimes(bool a_minChanged)
	{
		if (kMinCycleTime.value <= kMaxCycleTime.value) return;
		if (a_minChanged) kMaxCycleTime.value = kMinCycleTime.value;
		else              kMinCycleTime.value = kMaxCycleTime.value;
	}

	void ClampDriftTimers(bool a_minChanged)
	{
		if (kDriftTimerMin.value <= kDriftTimerMax.value) return;
		if (a_minChanged) kDriftTimerMax.value = kDriftTimerMin.value;
		else              kDriftTimerMin.value = kDriftTimerMax.value;
	}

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

		for (auto& tracker : s_fidgetSpeedTrackers) tracker.Reset();
		for (auto& state : s_fidgetStates) state = {};
		s_fidgetCooldownTimer = 0.f;
	}

	void Tick(float a_dt, RE::NiPoint3& a_outTranslate, RE::NiMatrix3& a_outRotate)
	{
		if (!kEnabled.value) {
			a_outTranslate = { 0.f, 0.f, 0.f };
			a_outRotate.MakeIdentity();
			return;
		}

		s_blendFactor = std::min(1.0f, s_blendFactor + a_dt * kBlendInSpeed.value);

		const bool adsActive = RaiseSuppression::IsADSActive();
		s_wasADSActive = adsActive;

		// Critically-damped spring, not a fixed-duration timer — see ARCHITECTURE.md#WeaponDrift for
		// the confirmed single-frame-spike and re-toggle-snap bugs this fixes.
		const float target = adsActive ? 0.f : 1.f;
		const float c = MathUtils::CriticalDamping(kAdsFadeSpringK.value, kAdsFadeDampingRatio.value);
		const float accel = kAdsFadeSpringK.value * (target - s_adsFade) - c * s_adsFadeVel;
		s_adsFadeVel += accel * a_dt;
		s_adsFade += s_adsFadeVel * a_dt;
		s_adsFade = std::clamp(s_adsFade, 0.f, 1.f);

		TickAxis(a_dt, s_cycleX,     s_freqX,     s_targetFreqX,     s_timerX);
		TickAxis(a_dt, s_cycleY,     s_freqY,     s_targetFreqY,     s_timerY);
		TickAxis(a_dt, s_cycleZ,     s_freqZ,     s_targetFreqZ,     s_timerZ);
		TickAxis(a_dt, s_cycleRoll,  s_freqRoll,  s_targetFreqRoll,  s_timerRoll);
		TickAxis(a_dt, s_cyclePitch, s_freqPitch, s_targetFreqPitch, s_timerPitch);
		TickAxis(a_dt, s_cycleYaw,   s_freqYaw,   s_targetFreqYaw,   s_timerYaw);

		const float waveX = Wave(s_cycleX);
		const float waveY = Wave(s_cycleY);
		const float waveZ = Wave(s_cycleZ);
		const float waveRoll  = Wave(s_cycleRoll);
		const float wavePitch = Wave(s_cyclePitch);
		const float waveYaw   = Wave(s_cycleYaw);

		const float amplitude = s_blendFactor * s_adsFade;
		a_outTranslate.x = kMaxTransX.value * amplitude * waveX;
		a_outTranslate.y = kMaxTransY.value * amplitude * waveY;
		a_outTranslate.z = kMaxTransZ.value * amplitude * waveZ;

		const float roll  = MathUtils::DegToRad(kMaxRollDeg.value)  * amplitude * waveRoll;
		const float pitch = MathUtils::DegToRad(kMaxPitchDeg.value) * amplitude * wavePitch;
		const float yaw   = MathUtils::DegToRad(kMaxYawDeg.value)   * amplitude * waveYaw;
		a_outRotate = MathUtils::GetCameraRotationMatrix(roll, pitch, -yaw);

		// See ARCHITECTURE.md#FidgetSound.
		const float waves[kNumDriftAxes] = { waveX, waveY, waveZ, waveRoll, wavePitch, waveYaw };
		for (int i = 0; i < kNumDriftAxes; ++i) {
			const float speed = s_fidgetSpeedTrackers[i].Update(waves[i], a_dt);
			if (s_fidgetCooldownTimer <= 0.f &&
				FidgetSound::TryTriggerSettleFidget(s_fidgetStates[i], speed, kFidgetSettleSpeedThreshold.value)) {
				s_fidgetCooldownTimer = kFidgetCooldown.value;
			}
		}
		s_fidgetCooldownTimer = std::max(0.f, s_fidgetCooldownTimer - a_dt);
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

		for (auto& tracker : s_fidgetSpeedTrackers) tracker.Reset();
		for (auto& state : s_fidgetStates) state = {};
		s_fidgetCooldownTimer = 0.f;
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
				.maxVal = kMaxTransX.value,
				.currentVal = kMaxTransX.value * amplitude * Wave(s_cycleX)
			},
			.y = {
				.cycle = s_cycleY,
				.freq = s_freqY,
				.targetFreq = s_targetFreqY,
				.timer = s_timerY,
				.maxVal = kMaxTransY.value,
				.currentVal = kMaxTransY.value * amplitude * Wave(s_cycleY)
			},
			.z = {
				.cycle = s_cycleZ,
				.freq = s_freqZ,
				.targetFreq = s_targetFreqZ,
				.timer = s_timerZ,
				.maxVal = kMaxTransZ.value,
				.currentVal = kMaxTransZ.value * amplitude * Wave(s_cycleZ)
			},
			.roll = {
				.cycle = s_cycleRoll,
				.freq = s_freqRoll,
				.targetFreq = s_targetFreqRoll,
				.timer = s_timerRoll,
				.maxVal = MathUtils::DegToRad(kMaxRollDeg.value),
				.currentVal = MathUtils::DegToRad(kMaxRollDeg.value) * amplitude * Wave(s_cycleRoll)
			},
			.pitch = {
				.cycle = s_cyclePitch,
				.freq = s_freqPitch,
				.targetFreq = s_targetFreqPitch,
				.timer = s_timerPitch,
				.maxVal = MathUtils::DegToRad(kMaxPitchDeg.value),
				.currentVal = MathUtils::DegToRad(kMaxPitchDeg.value) * amplitude * Wave(s_cyclePitch)
			},
			.yaw = {
				.cycle = s_cycleYaw,
				.freq = s_freqYaw,
				.targetFreq = s_targetFreqYaw,
				.timer = s_timerYaw,
				.maxVal = MathUtils::DegToRad(kMaxYawDeg.value),
				.currentVal = MathUtils::DegToRad(kMaxYawDeg.value) * amplitude * Wave(s_cycleYaw)
			},
			.blendFactor = s_blendFactor,
			.adsFade = s_adsFade,
			.adsProgress = s_adsFadeVel,
			.rampFraction = kRampFraction.value,
			.fidgetCooldownTimer = s_fidgetCooldownTimer
		};
	}
#endif
}
