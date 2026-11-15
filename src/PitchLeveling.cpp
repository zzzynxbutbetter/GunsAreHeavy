#include "pch.h"
#include "PitchLeveling.h"
#include "RaiseSuppression.h"
#include "WaterRaise.h"
#include "MathUtils.h"

// PitchLeveling: deadzone/ramp design, why ADS/movement/fire suppress engagement, and the simulate pair are in
// ARCHITECTURE.md#PitchLeveling.

namespace
{
    using namespace PitchLeveling;

    static float s_levelBlend         = 0.0f; // [0,1] sprung engagement
    static float s_levelBlendVelocity = 0.0f;
    static float s_currentPitchRad    = 0.0f; // live signed camera pitch, cached each Tick()

#ifdef GUNSAREHEAVY_OVERLAY
    static PitchLeveling::DebugData s_lastDebug{};
#endif

    // Un-sprung [0,1] ramp from pitch alone, no suppression applied.
    float ComputeRamp(float pitchRad)
    {
        const float pitchDeg  = MathUtils::RadToDeg(pitchRad);
        const float absPitch  = std::abs(pitchDeg);
        const float excess    = std::max(0.0f, absPitch - kPitchWindowDeg);
        const float maxExcess = kMaxPitchAngleDeg - kPitchWindowDeg;
        return (maxExcess <= 0.0f)
            ? (excess > 0.0f ? 1.0f : 0.0f)
            : MathUtils::SmootherStep01(std::clamp(excess / maxExcess, 0.0f, 1.0f));
    }

    // Un-sprung [0,1] engagement target: 0 while suppressed, else ComputeRamp()'s value.
    float ComputeTarget(float pitchRad, bool& outSuppressedADS, bool& outSuppressedMovement,
                         bool& outSuppressedFire, bool& outSuppressedWater)
    {
        outSuppressedADS      = RaiseSuppression::IsADSActive();
        outSuppressedMovement = RaiseSuppression::IsMovementSuppressed();
        outSuppressedFire     = RaiseSuppression::IsFireSuppressActive();
        outSuppressedWater    = false;
        if (outSuppressedADS || outSuppressedMovement || outSuppressedFire) {
            return 0.0f;
        }

        const float ramp = ComputeRamp(pitchRad);

        // Favor whichever system's correction is larger instead of stacking both.
        const float candidateRad = std::abs(pitchRad) * ramp * (1.0f - kMinFollowFrac);
        if (WaterRaise::GetLevelCorrectionRad() >= candidateRad) {
            outSuppressedWater = true;
            return 0.0f;
        }
        return ramp;
    }
}

namespace PitchLeveling
{
    void Install()
    {
        Reset();
        F4SE::log::info("PitchLeveling::Install - ready");
    }

    // Turning either toggle on drives it true and its sibling false (the camera can't be pitched both ways);
    // turning one off clears both. Direct .value writes never re-trigger onChanged.
    void SyncSimMaxPitch(bool a_value, bool a_isUp)
    {
        kSimMaxPitchUp.value   = a_value && a_isUp;
        kSimMaxPitchDown.value = a_value && !a_isUp;
    }

    void Tick(float dt)
    {
        if (!kEnabled) {
            Reset();   // clear so IsActive()/GetLevelBlend()/ShouldExcludeGroundFromProximity() don't freeze
            return;
        }

        const bool simActive = kSimMaxPitchUp || kSimMaxPitchDown;
        if (simActive) {
            // Preview: override the pitch, but keep ComputeTarget()'s suppression live. The toggles name the weapon
            // correction direction, which counter-rotates the camera pitch, so "Up" uses a positive s_currentPitchRad.
            const float sign = kSimMaxPitchUp ? 1.0f : -1.0f;
            s_currentPitchRad = sign * MathUtils::DegToRad(kMaxPitchAngleDeg);
        } else {
            s_currentPitchRad = 0.0f;
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                s_currentPitchRad = player->data.angle.x;
            }
        }

        bool suppressedADS      = false;
        bool suppressedMovement = false;
        bool suppressedFire     = false;
        bool suppressedWater    = false;
        const float target = ComputeTarget(s_currentPitchRad, suppressedADS, suppressedMovement, suppressedFire, suppressedWater);

        const float c = MathUtils::CriticalDamping(kSpringK, kDampingRatio);
        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            MathUtils::StepSpring(target, s_levelBlend, s_levelBlendVelocity, kSpringK, c, stepDt);
        });

        if (s_levelBlend >= 1.0f && s_levelBlendVelocity > 0.0f) s_levelBlendVelocity = 0.0f;
        if (s_levelBlend <= 0.0f && s_levelBlendVelocity < 0.0f) s_levelBlendVelocity = 0.0f;
        s_levelBlend = std::clamp(s_levelBlend, 0.0f, 1.0f);

#ifdef GUNSAREHEAVY_OVERLAY
        const float correctionRad = s_currentPitchRad * s_levelBlend * (1.0f - kMinFollowFrac);
        s_lastDebug = DebugData{
            .suppressedADS = suppressedADS,
            .suppressedMovement = suppressedMovement,
            .suppressedFire = suppressedFire,
            .suppressedWater = suppressedWater,
            .simActive = simActive,
            .simIsUp = kSimMaxPitchUp,
            .cameraPitchDeg = MathUtils::RadToDeg(s_currentPitchRad),
            .windowDeg = kPitchWindowDeg,
            .maxPitchDeg = kMaxPitchAngleDeg,
            .minFollowFrac = kMinFollowFrac,
            .rampTarget = target,
            .levelBlend = s_levelBlend,
            .levelBlendVelocity = s_levelBlendVelocity,
            .appliedCorrectionDeg = MathUtils::RadToDeg(correctionRad),
            .stiffnessK = kSpringK,
            .dampingC = c
        };
#endif
    }

    void Reset()
    {
        s_levelBlend         = 0.f;
        s_levelBlendVelocity = 0.f;
        s_currentPitchRad    = 0.f;
    }

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
    {
        outTranslate = { 0.f, 0.f, 0.f };

        if (!kEnabled) {
            outRotate.MakeIdentity();
            return;
        }

        const float correctionRad = s_currentPitchRad * s_levelBlend * (1.0f - kMinFollowFrac);
        outRotate = MathUtils::GetCameraRotationMatrix(0.f, correctionRad, 0.f);
    }

    bool IsActive()
    {
        return s_levelBlend > 0.05f;
    }

    float GetLevelBlend()
    {
        return s_levelBlend;
    }

    bool ShouldExcludeGroundFromProximity()
    {
        return ComputeRamp(s_currentPitchRad) >= kProximityExcludeGroundRampThreshold;
    }

#ifdef GUNSAREHEAVY_OVERLAY
    DebugData GetDebugData()
    {
        return s_lastDebug;
    }
#endif
}
