#pragma once

namespace PitchLeveling
{
    // Master enable switch for this feature. When false, Tick() short-circuits (engagement spring
    // decays to 0) and GetNodeContribution() returns zero/identity. Maps 1:1 to a future MCM toggle.
    inline bool kEnabled = true;

    // ---- Deadzone window ----
    // Degrees of camera pitch (either up or down) within which the viewmodel stays fully locked to
    // the camera — no leveling correction applied at all. Only once the player's look pitch exceeds
    // this window does leveling begin to ramp in.
    inline constexpr float kPitchWindowDeg = 0.0f;

    // ---- Aggressiveness ramp ----
    // The game's real camera pitch clamp — the far end of the ramp. Between kPitchWindowDeg and
    // this angle, engagement ramps 0 -> 1 via MathUtils::SmootherStep01 over the excess angle, so
    // leveling is barely perceptible just outside the window and progressively more aggressive as
    // the player looks further toward straight up/down.
    inline constexpr float kMaxPitchAngleDeg = 80.0f;

    // ---- Leveling strength cap ----
    // Percentage [0,1] of the camera's own pitch the viewmodel is still allowed to follow even at
    // maximum ramp strength (i.e. at kMaxPitchAngleDeg). This is NOT "how strong is the leveling" —
    // it's "how far can the leveling ever pull the weapon," the same sustain-floor idiom
    // ReloadADSHold::kReloadHold_SustainFrac uses for its own rotation-negation curve. 1.0 = the
    // weapon always fully tracks camera pitch (leveling has no effect at any angle). 0.0 = at full
    // ramp strength the weapon pitch can be pulled all the way to world-level (0 deg), matching
    // WaterRaise::s_levelFactor's hard "never past level" cap. Values in between let some of the
    // extreme pitch through as tactile feel instead of a hard lock.
    inline constexpr float kMinFollowFrac = 0.20;

    // ---- Spring tuning ----
    // The [0,1] engagement blend (ramp x suppression) is sprung, not snapped, toward its target —
    // same StepSpringChannel idiom WaterRaise.cpp's s_levelFactor uses — so leveling ramps in/out
    // smoothly instead of visibly kicking in at the exact window edge, an ADS toggle, or a
    // suppression trigger. The live camera pitch that gets counter-rotated is NOT itself sprung —
    // only how aggressively it's being counter-rotated is.
    inline constexpr float kSpringK      = 80.0f;
    inline constexpr float kDampingRatio = 1.2f; // over-damped zeta (C = 2*zeta*sqrt(K))

    void Install();
    void Tick(float dt);
    void Reset();

    // Writes the calculated rotation-only contribution (outTranslate always zeroed) — a pure pitch
    // counter-rotation, same signature convention as WaterRaise::GetNodeContribution.
    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate);

    bool IsActive();

    // Current [0,1] engagement blend (ramp x suppression, sprung). 0 = weapon fully tracks camera
    // pitch, 1 = leveling applied at its full configured strength (still capped by kMinFollowFrac).
    float GetLevelBlend();

#ifdef GUNSAREHEAVY_OVERLAY
    struct DebugData
    {
        bool  suppressedADS      = false; // RaiseSuppression::IsADSActive()
        bool  suppressedMovement = false; // RaiseSuppression::IsMovementSuppressed()
        bool  suppressedFire     = false; // RaiseSuppression::IsFireSuppressActive()

        float cameraPitchDeg = 0.f; // live, signed — positive = looking down
        float windowDeg      = 0.f;
        float maxPitchDeg    = 0.f;
        float minFollowFrac  = 0.f;

        float rampTarget         = 0.f; // this frame's un-sprung engagement target
        float levelBlend         = 0.f; // sprung engagement blend actually applied
        float levelBlendVelocity = 0.f;

        float appliedCorrectionDeg = 0.f; // the counter-rotation actually written to outRotate

        float stiffnessK = 0.f;
        float dampingC   = 0.f;
    };

    DebugData GetDebugData();
#endif
}
