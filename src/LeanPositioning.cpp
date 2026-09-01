#include "pch.h"
#include <fstream>
#include "LeanPositioning.h"
#include "CameraHooks.h"
#include "ProximityLower.h"
#include "RelaxedLower.h"
#include "MathUtils.h"
#include "RaiseSuppression.h"
#include "InertiaUpdate.h"

namespace
{
    using namespace LeanPositioning;  // lean-max tuning constants now live in LeanPositioning.h

    static constexpr float kRightMaxRoll  = MathUtils::DegToRad(kRightMaxRollDeg);
    static constexpr float kRightMaxPitch = MathUtils::DegToRad(kRightMaxPitchDeg);
    static constexpr float kRightMaxYaw   = MathUtils::DegToRad(kRightMaxYawDeg);
    static constexpr float kLeftMaxRoll  = MathUtils::DegToRad(kLeftMaxRollDeg);
    static constexpr float kLeftMaxPitch = MathUtils::DegToRad(kLeftMaxPitchDeg);
    static constexpr float kLeftMaxYaw   = MathUtils::DegToRad(kLeftMaxYawDeg);

    static float s_leanMaxRad      = MathUtils::DegToRad(kDefaultLeanMaxDeg);
    static float s_springOffset    = 0.f;  // signed [-1, +1]; spring-smoothed lean factor
    static float s_springVelocity  = 0.f;
    static float s_factor          = 0.f;  // final output after fades applied
    static float s_adsFade         = 1.f;  // 1 = fully hip-fire (leaned), 0 = fully ADS (centered)
    static float s_adsFadeVel      = 0.f;

    // Minimal INI reader: scans for [section] then key=value, returns value string or "".
    std::string ReadIniValue(const char* path, const char* section, const char* key)
    {
        std::ifstream f(path);
        if (!f.is_open()) return {};

        const std::string sectionHeader = std::string("[") + section + "]";
        bool inSection = false;
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line == sectionHeader) { inSection = true; continue; }
            if (inSection) {
                if (!line.empty() && line[0] == '[') break; // next section
                const auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string k = line.substr(0, eq);
                while (!k.empty() && k.back() == ' ') k.pop_back();
                if (k == key) return line.substr(eq + 1);
            }
        }
        return {};
    }

    float ReadLeanMaxDeg()
    {
        for (const char* path : {
            "Data\\MCM\\Settings\\UneducatedShooter.ini",
            "Data\\MCM\\Config\\UneducatedShooter\\settings.ini" })
        {
            const std::string val = ReadIniValue(path, "Leaning", "fleanMax");
            if (!val.empty()) {
                try { return std::stof(val); } catch (...) {}
            }
        }
        return kDefaultLeanMaxDeg;
    }
}

namespace LeanPositioning
{
    void Install()
    {
        const float leanMaxDeg = ReadLeanMaxDeg();
        s_leanMaxRad = MathUtils::DegToRad(leanMaxDeg);
        if (s_leanMaxRad < 0.001f)
            s_leanMaxRad = MathUtils::DegToRad(kDefaultLeanMaxDeg);
        Reset();
        F4SE::log::info("LeanPositioning::Install - ready");
    }

    void Tick(float dt)
    {
        if (!kEnabled) return;

        const float smoothedLeanRollRad = CameraHooks::GetSmoothedLeanRollRad();

        // Smoothly fade out lean positioning during ADS via a damped spring (K + ratio in the header).
        const float target = RaiseSuppression::IsADSActive() ? 0.f : 1.f;
        const float c = MathUtils::CriticalDamping(kAdsFadeSpringK, kAdsFadeDampingRatio);

        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            const float accel = kAdsFadeSpringK * (target - s_adsFade) - c * s_adsFadeVel;
            s_adsFadeVel += accel * stepDt;
            s_adsFade     += s_adsFadeVel * stepDt;
        });
        s_adsFade = std::clamp(s_adsFade, 0.f, 1.f);

        s_springOffset = std::clamp(smoothedLeanRollRad / s_leanMaxRad, -1.f, 1.f) * s_adsFade;
        s_springVelocity = 0.f; // no integrated spring here — direct proportional readout;
                                 // smoothing already happens upstream in GetSmoothedLeanRollRad()

        const float proxFade    = 1.f - std::clamp(ProximityLower::GetLowerFactor(), 0.f, 1.f);
        const float relaxedFade = 1.f - std::clamp(RelaxedLower::GetLowerFactor(),   0.f, 1.f);

        s_factor = s_springOffset * proxFade * relaxedFade;
    }

    void Reset()
    {
        s_springOffset   = 0.f;
        s_springVelocity = 0.f;
        s_factor         = 0.f;
        s_adsFade        = 1.f;
        s_adsFadeVel     = 0.f;
    }

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
    {
        if (!kEnabled) {
            outTranslate = { 0.f, 0.f, 0.f };
            outRotate.MakeIdentity();
            return;
        }

        float roll, pitch, yaw, tx, ty, tz;

        if (s_factor >= 0.f) {
            roll  = s_factor * kRightMaxRoll;
            pitch = s_factor * kRightMaxPitch;
            yaw   = s_factor * kRightMaxYaw;
            tx    = s_factor * kRightTransX;
            ty    = s_factor * kRightTransY;
            tz    = s_factor * kRightTransZ;
        } else {
            const float f = -s_factor;
            roll  = f * kLeftMaxRoll;
            pitch = f * kLeftMaxPitch;
            yaw   = f * kLeftMaxYaw;
            tx    = f * kLeftTransX;
            ty    = f * kLeftTransY;
            tz    = f * kLeftTransZ;
        }

        outRotate    = MathUtils::GetCameraRotationMatrix(roll, pitch, yaw);
        outTranslate = { tx, ty, tz };
    }

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		const float leanRollRad = CameraHooks::GetCurrentLeanRollRad();
		float target = RaiseSuppression::IsADSActive()
			? 0.f
			: std::clamp(leanRollRad / s_leanMaxRad, -1.f, 1.f);

		const auto stanceRotParams = InertiaUpdate::GetSpringParams(InertiaUpdate::SpringType::kStance_Rot);
		const float springK = stanceRotParams.stiffness;
		const float springC = 2.0f * stanceRotParams.dampingMult * std::sqrt(springK);

		const float proxFade    = 1.f - std::clamp(ProximityLower::GetLowerFactor(), 0.f, 1.f);
		const float relaxedFade = 1.f - std::clamp(RelaxedLower::GetLowerFactor(),   0.f, 1.f);

		return DebugData{
			.springOffset = s_springOffset,
			.springVelocity = s_springVelocity,
			.factor = s_factor,
			.leanMaxRad = s_leanMaxRad,
			.currentLeanRoll = leanRollRad,
			.target = target,
			.proxFade = proxFade,
			.relaxedFade = relaxedFade,
			.stiffnessK = springK,
			.dampingC = springC,
			.maxTransX = kRightTransX,
			.maxTransY = kRightTransY,
			.maxTransZ = kRightTransZ,
			.maxRollAngle = kRightMaxRoll,
			.maxPitchAngle = kRightMaxPitch,
			.maxYawAngle = kRightMaxYaw
		};
	}
#endif
}
