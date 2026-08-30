#include "pch.h"
#include "PitchLeveling.h"
#include "RaiseSuppression.h"
#include "MathUtils.h"

// ============================================================
//  PitchLeveling
//
//  Counter-rotates the viewmodel's pitch back toward level once the player's camera pitch moves
//  outside a configurable deadzone window (kPitchWindowDeg), scaling up progressively as pitch
//  approaches the game's real look-clamp (kMaxPitchAngleDeg) — same "current + deficit -> spring"
//  shape as WaterRaise.cpp's s_levelFactor channel, but driven directly off camera pitch instead
//  of a measured world-Z clearance, and symmetric (looking up levels exactly like looking down).
//
//  kMinFollowFrac caps how far leveling can ever pull the weapon: even at full ramp strength the
//  weapon still tracks kMinFollowFrac of the camera's own pitch, never snapped all the way to 0 deg
//  — the same "how far can this ever pull, not how strong is the pull" contract
//  ReloadADSHold::kReloadHold_SustainFrac uses for its rotation-negation floor.
//
//  Suppressed entirely (engagement target forced to 0) during ADS — sight alignment must never be
//  touched by an automatic correction — during a counter-strafe reversal or crouch-just-started via
//  RaiseSuppression::IsMovementSuppressed(), and while firing via
//  RaiseSuppression::IsFireSuppressActive(): recoil pushes the camera's pitch around exactly the
//  same way a deliberate look would, and without this leveling would fight recoil recovery by
//  counter-rotating the viewmodel back toward level mid-string, which reads as the weapon fighting
//  the player's own kick. Mirrors how SpeedLower.cpp calls RaiseSuppression::IsFastRaiseTriggered()
//  to force a fast response on the same class of trigger.
// ============================================================

namespace
{
    using namespace PitchLeveling;

    static float s_levelBlend         = 0.0f; // [0,1] sprung engagement — see file header
    static float s_levelBlendVelocity = 0.0f;
    static float s_currentPitchRad    = 0.0f; // live signed camera pitch, cached each Tick()

#ifdef GUNSAREHEAVY_OVERLAY
    static PitchLeveling::DebugData s_lastDebug{};
#endif

    // Same update rule WaterRaise.cpp's StepSpringChannel uses — critically/over-damped toward
    // target under the caller's own k/c.
    void StepSpringChannel(float target, float& pos, float& vel, float k, float c, float stepDt)
    {
        const float accel = k * (target - pos) - c * vel;
        vel += accel * stepDt;
        pos += vel * stepDt;
    }

    // Un-sprung [0,1] engagement target for this frame: 0 while suppressed (ADS, movement, or
    // firing), else ramped from the deadzone window out to the max pitch angle via SmootherStep01.
    float ComputeTarget(float pitchRad, bool& outSuppressedADS, bool& outSuppressedMovement, bool& outSuppressedFire)
    {
        outSuppressedADS      = RaiseSuppression::IsADSActive();
        outSuppressedMovement = RaiseSuppression::IsMovementSuppressed();
        outSuppressedFire     = RaiseSuppression::IsFireSuppressActive();
        if (outSuppressedADS || outSuppressedMovement || outSuppressedFire) {
            return 0.0f;
        }

        const float pitchDeg  = MathUtils::RadToDeg(pitchRad);
        const float absPitch  = std::abs(pitchDeg);
        const float excess    = std::max(0.0f, absPitch - kPitchWindowDeg);
        const float maxExcess = kMaxPitchAngleDeg - kPitchWindowDeg;
        if (maxExcess <= 0.0f) {
            return excess > 0.0f ? 1.0f : 0.0f;
        }
        const float linear = std::clamp(excess / maxExcess, 0.0f, 1.0f);
        return MathUtils::SmootherStep01(linear);
    }
}

namespace PitchLeveling
{
    void Install()
    {
        Reset();
        F4SE::log::info("PitchLeveling::Install - ready");
    }

    void Tick(float dt)
    {
        if (!kEnabled) return;

        s_currentPitchRad = 0.0f;
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            s_currentPitchRad = player->data.angle.x;
        }

        bool suppressedADS      = false;
        bool suppressedMovement = false;
        bool suppressedFire     = false;
        const float target = ComputeTarget(s_currentPitchRad, suppressedADS, suppressedMovement, suppressedFire);

        const float c = MathUtils::CriticalDamping(kSpringK, kDampingRatio);
        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            StepSpringChannel(target, s_levelBlend, s_levelBlendVelocity, kSpringK, c, stepDt);
        });

        // Same floor/ceiling velocity-zeroing fix WaterRaise.cpp applies to s_levelFactor — avoids
        // an unsmoothed bounce next frame from a velocity state that no longer matches the clamp.
        if (s_levelBlend >= 1.0f && s_levelBlendVelocity > 0.0f) s_levelBlendVelocity = 0.0f;
        if (s_levelBlend <= 0.0f && s_levelBlendVelocity < 0.0f) s_levelBlendVelocity = 0.0f;
        s_levelBlend = std::clamp(s_levelBlend, 0.0f, 1.0f);

#ifdef GUNSAREHEAVY_OVERLAY
        const float correctionRad = s_currentPitchRad * s_levelBlend * (1.0f - kMinFollowFrac);
        s_lastDebug = DebugData{
            .suppressedADS = suppressedADS,
            .suppressedMovement = suppressedMovement,
            .suppressedFire = suppressedFire,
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

#ifdef GUNSAREHEAVY_OVERLAY
    DebugData GetDebugData()
    {
        return s_lastDebug;
    }
#endif
}
