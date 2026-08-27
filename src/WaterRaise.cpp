#include "pch.h"
#include "WaterRaise.h"
#include "AnimEventHook.h"
#include "CameraHooks.h"
#include "WetShiver.h"
#include "MathUtils.h"

// ============================================================
//  WaterRaise
//
//  ARCHITECTURE NOTE — why s_raiseZ is gated on the "Weapon" node but chases the MUZZLE:
//  WaterRaise's translate/rotate contribution never touches a skeleton node at all. It's
//  collected by InertiaUpdate::GetProceduralTransform/GetOrbitedRotation into
//  s_procTranslate/s_procRotate (CameraHooks.cpp) and applied to the CAMERA in
//  Set1stPersonCameraLocation — the same path SpeedLower/CrouchLower/ProximityLower/etc. use.
//  The real, live "Weapon" bone (CameraHooks::GetWeaponNodeCamRelRenderPos()) is only ever
//  used elsewhere as a fixed PIVOT to orbit the camera around — our own Z/rotation never
//  moves it. That makes it USELESS as a cumulative "current + deficit" feedback target (an
//  earlier version tried that and s_raiseZ climbed without bound, since the node's measured
//  clearance never budged in response), but it's exactly the right tool for a DIRECT,
//  non-cumulative gate: since our own correction can't influence it, its live clearance is a
//  clean, bounded read of "does the grip/attachment point already clear the water, right now,
//  regardless of what we're doing" — see s_raiseZ's target formula in ComputeMeasurements().
//  The MUZZLE (CameraHooks::GetMuzzleCamRelRenderPos(), the same recipe FireDeviationHook uses
//  for real bullet origin) is the only quantity that DOES respond to both channels (translate
//  lifts it via the camera, rotation tilts it), so it's what both channels' actual convergence
//  is measured against.
//
//  One spring, two channels — s_raiseZ (Z translate, unbounded: moves "as much as it needs to")
//  and s_levelFactor ([0,1] rotation blend, hard-capped at 1.0 so the barrel can never rotate
//  past level) — are stepped by the SAME StepSpringChannel() update rule under the SAME
//  kSpringK/kDampingRatio, in the same substep loop, so the viewmodel's rise and its leveling
//  move with identical timing/character instead of reading as two independently-paced systems.
//  They still need separate position/velocity state (not one shared scalar) because they track
//  different-unit targets with different caps (Z: unbounded; level: [0,1]) — sharing the update
//  FUNCTION is what makes this "one spring," not sharing the state itself, the same way this
//  codebase's other multi-channel springs (e.g. the ADS/Recoil SpringState's x/y/z offset) keep
//  per-axis state under one K/C.
//
//  s_raiseZ's target is gated on the NODE (direct, see above) while s_levelFactor's target keeps
//  chasing the MUZZLE (cumulative "current + deficit", valid there since the muzzle responds).
//  This reproduces three distinct, emergent behaviors with no explicit case branching — node
//  clearance decides whether Z engages at all, muzzle clearance decides whether leveling engages:
//    node >= target, muzzle < target  -> zTarget clamps to 0                -> level only
//    node <  target, muzzle >= target -> zTarget > 0, muzzle deficit <= 0   -> Z only
//    node <  target, muzzle < target  -> both targets > 0                  -> both
//  Sharing spring DYNAMICS while splitting the two channels' TARGETS between node/muzzle avoids
//  the raise/lower oscillation the very first version of this file had (which derived rotation
//  from raiseFactor, a near-instant step function of s_raiseZ's own position): both channels are
//  independent, smoothly-damped closed loops, so neither can overshoot and yank the other around.
//
//  Remaining 5 DOF (roll/yaw, translate X/Y) — scaled by a [0,1] factor DERIVED from
//  raiseZ itself (clamp(raiseZ / kRaiseZFullPoseRange, 0, 1)), not measured independently.
//  This factor is also what external systems (RelaxedLower, InputBlockHooks,
//  ProximityLower, CrouchLower) read via GetRaiseFactor() to decide when WaterRaise
//  dominates them.
// ============================================================

namespace
{
    using namespace WaterRaise;  // tuning constants live in WaterRaise.h

    static constexpr float kRaiseRollAngle  = MathUtils::DegToRad(kRaiseRollAngleDeg);
    static constexpr float kRaisePitchAngle = MathUtils::DegToRad(kRaisePitchAngleDeg);
    static constexpr float kRaiseYawAngle   = MathUtils::DegToRad(kRaiseYawAngleDeg);

    // Two channels of ONE spring (kSpringK/kDampingRatio, integrated together in Tick()), both
    // driven by the muzzle clearance deficit — see the file header for why.
    static float s_raiseZ         = 0.0f; // channel 1: muzzle-clearance-tracking Z offset — unbounded
    static float s_raiseZVelocity = 0.0f;
    static float s_raiseFactor    = 0.0f; // derived from s_raiseZ every Tick — no spring of its own

    static float s_levelFactor         = 0.0f; // channel 2: [0,1] — 0 natural pose, 1 exactly level (never more)
    static float s_levelFactorVelocity = 0.0f;
    static float s_downPitch           = 0.0f; // player's current downward look pitch, >= 0

    // Raw trigger condition (not spring output) — see IsMuzzleUnderClearance()'s doc comment.
    static bool s_muzzleUnderClearance = false;

#ifdef GUNSAREHEAVY_OVERLAY
    static WaterRaise::DebugData s_lastDebug{};
#endif

    // The one update rule both spring channels share (see file header) — critically/over-damped
    // toward target, using the caller's own k/c so both channels move under identical dynamics.
    void StepSpringChannel(float target, float& pos, float& vel, float k, float c, float stepDt)
    {
        const float accel = k * (target - pos) - c * vel;
        vel += accel * stepDt;
        pos += vel * stepDt;
    }

    struct Measurements
    {
        bool  haveWater  = false;
        bool  haveNode   = false;
        bool  haveMuzzle = false;

        float waterHeightGame = 0.f;

        float nodeWorldZ         = 0.f;
        float nodeClearance      = 0.f;
        float nodeMuzzleHorizDist = 0.f;

        float muzzleWorldZ  = 0.f;
        float muzzleClearance = 0.f;

        float zTarget           = 0.f; // desired s_raiseZ this frame
        float levelFactorTarget = 0.f; // desired s_levelFactor this frame
    };

    // Gathers this frame's node/muzzle/water measurements and derives both spring targets.
    // Also fills the debug fields so Tick() and GetDebugData() share one code path.
    Measurements ComputeMeasurements()
    {
        Measurements m{};

        if (AnimEventHook::IsMeleeEquipped()) {
            return m;  // no muzzle/weapon-node to speak of; both springs decay to 0
        }

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return m;

        float waterHeightGame = 0.f;
        if (!WetShiver::TryGetWaterHeightGame(waterHeightGame)) {
            return m;  // interior, or no water nearby
        }
        m.haveWater = true;
        m.waterHeightGame = waterHeightGame;

        // TRUE world camera position — RE::PlayerCamera's own cameraRoot, same idiom
        // ProximityLower::DoRaycast() / WetShiver::GetTestOrigin() use, including WetShiver's exact
        // zero-guard fallback for the frames cameraRoot hasn't resolved yet. NOT the first-person
        // skeleton's "Camera" bone (CameraHooks::GetRenderCameraTransform()/GetWeaponNodeCamRelRenderPos()'s
        // basis) — that bone is camera-relative RENDER space (small magnitude, re-centered on the
        // camera each frame for float precision), not a true world coordinate. Both the node and
        // muzzle offsets below are relative-to-that-render-space vectors and must be added to THIS
        // true-world position, never compared against waterHeightGame directly — mixing the two
        // bases previously sent s_raiseZ to several thousand units (the node offset was being
        // treated as if it were already a true world Z).
        RE::NiPoint3 camPos{ 0.f, 0.f, 0.f };
        if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->cameraRoot) {
            camPos = cam->cameraRoot->world.translate;
        }
        if (camPos.x == 0.f && camPos.y == 0.f && camPos.z == 0.f) {
            camPos = { player->data.location.x, player->data.location.y, player->data.location.z + 120.f };
        }

        // Weapon node — real, live "Weapon" skeleton bone, expressed relative to the render-space
        // Camera bone (see GetWeaponNodeCamRelRenderPos's doc comment). Gates s_raiseZ's target
        // below (direct, non-cumulative — see file header for why); never used for s_levelFactor.
        const RE::NiPoint3 nodeCamRel = CameraHooks::GetWeaponNodeCamRelRenderPos();
        if (nodeCamRel.x != FLT_MAX) {
            m.haveNode = true;
            m.nodeWorldZ = camPos.z + nodeCamRel.z;
            m.nodeClearance = m.nodeWorldZ - waterHeightGame;

            // Direct target, NOT "current + deficit" — the node never responds to our own
            // correction (see file header), so there's nothing to close a feedback loop against.
            // A plain point for the spring to chase: reads 0 (Z decays away) once the node already
            // clears, and the node's own deficit otherwise.
            m.zTarget = std::max(0.0f, kMuzzleClearanceTarget - m.nodeClearance);
        }

        // Muzzle — same recipe FireDeviationHook uses for real bullet origin. Drives s_levelFactor
        // only (see file header for why the muzzle, not the node, is what leveling chases).
        const RE::NiPoint3 muzCamRel = CameraHooks::GetMuzzleCamRelRenderPos();
        if (muzCamRel.x != FLT_MAX) {
            m.haveMuzzle = true;
            m.muzzleWorldZ = camPos.z + muzCamRel.z;
            m.muzzleClearance = m.muzzleWorldZ - waterHeightGame;

            const float muzzleDeficit = kMuzzleClearanceTarget - m.muzzleClearance; // >0 == too low

            // Closed-loop deficit: muzzleWorldZ already reflects last frame's applied s_levelFactor
            // (and s_raiseZ, since Z also lifts the muzzle via the camera) — converted from a
            // world-Z deficit into a [0,1] factor increment via this gain rather than being a 1:1
            // position (pitch's effect on muzzle Z is a lever-arm relationship, not linear
            // translate like Z is).
            m.levelFactorTarget = std::clamp(s_levelFactor + muzzleDeficit * kLevelFactorGain, 0.0f, 1.0f);

            if (m.haveNode) {
                // Both offsets share the same render-relative basis, so their difference is a valid
                // horizontal distance without needing either in true world space.
                const RE::NiPoint3 horizDelta{
                    nodeCamRel.x - muzCamRel.x,
                    nodeCamRel.y - muzCamRel.y,
                    0.f
                };
                m.nodeMuzzleHorizDist = std::sqrt(MathUtils::LenSq(horizDelta));
            }
        }

        return m;
    }
}

namespace WaterRaise
{
    void Install()
    {
        Reset();
        F4SE::log::info("WaterRaise::Install - ready");
    }

    void Tick(float dt)
    {
        if (!kEnabled) return;

        const Measurements m = ComputeMeasurements();

        s_muzzleUnderClearance = m.haveMuzzle && (m.muzzleClearance < kMuzzleClearanceTarget);

        s_downPitch = 0.0f;
        if (auto* player = RE::PlayerCharacter::GetSingleton()) {
            s_downPitch = std::max(0.0f, player->data.angle.x);
        }

        // ── One spring, two channels — StepSpringChannel() is the single update rule both use
        // (see file header). Each channel keeps its own independently-measured target.
        const float c = MathUtils::CriticalDamping(kSpringK, kDampingRatio);
        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            StepSpringChannel(m.zTarget, s_raiseZ, s_raiseZVelocity, kSpringK, c, stepDt);
            StepSpringChannel(m.levelFactorTarget, s_levelFactor, s_levelFactorVelocity, kSpringK, c, stepDt);
        });

        if (s_raiseZ <= -0.5f && s_raiseZVelocity < 0.0f) {
            s_raiseZVelocity = 0.0f; // don't carry velocity through the floor clamp — avoids an
                                      // unsmoothed bounce next frame (spring damping can't act on a
                                      // velocity state that no longer matches the clamped position)
        }
        s_raiseZ = std::max(s_raiseZ, -0.5f);

        // Derived, not independently sprung — see the file header comment for why.
        s_raiseFactor = std::clamp(s_raiseZ / kRaiseZFullPoseRange, 0.0f, 1.0f);

        // Same floor/ceiling-clamp velocity fix as s_raiseZ above, applied at both ends since
        // s_levelFactor is bounded on both sides (0 = natural pose, 1 = hard "never past level" cap).
        if (s_levelFactor >= 1.0f && s_levelFactorVelocity > 0.0f) s_levelFactorVelocity = 0.0f;
        if (s_levelFactor <= 0.0f && s_levelFactorVelocity < 0.0f) s_levelFactorVelocity = 0.0f;
        s_levelFactor = std::clamp(s_levelFactor, 0.0f, 1.0f);

        // Force-interrupt an active Sprint every frame the raise factor is above threshold (not
        // just the frame it first crosses — a player already raised who THEN starts sprinting
        // needs to be caught too). Mirrors Flinch::TriggerSprintInterrupt (clear the toggle + fire
        // "SprintStop"). Sprint is a persistent toggle flag on the actor, not a per-frame held
        // state, so it needs this direct clear — unlike ADS, which InputBlockHooks alone is
        // sufficient to end (see its neutralize-without-disabling comment).
        if (s_raiseFactor >= kInputBlockThreshold) {
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                if (player->sprintToggled) {
                    player->sprintToggled = false;
                    player->NotifyAnimationGraphImpl("SprintStop");
                }
            }
        }

#ifdef GUNSAREHEAVY_OVERLAY
        s_lastDebug = DebugData{
            .raiseFactor = s_raiseFactor,
            .raiseZ = s_raiseZ,
            .raiseZVelocity = s_raiseZVelocity,
            .zTarget = m.zTarget,
            .haveMuzzle = m.haveMuzzle,
            .haveWater = m.haveWater,
            .muzzleWorldZ = m.muzzleWorldZ,
            .waterHeightGame = m.waterHeightGame,
            .clearance = m.muzzleClearance,
            .haveNode = m.haveNode,
            .nodeWorldZ = m.nodeWorldZ,
            .nodeClearance = m.nodeClearance,
            .nodeMuzzleHorizDist = m.nodeMuzzleHorizDist,
            .stiffnessK = kSpringK,
            .dampingC = c,
            .levelFactor = s_levelFactor,
            .levelFactorVelocity = s_levelFactorVelocity,
            .levelFactorTarget = m.levelFactorTarget,
            .maxRollAngle = kRaiseRollAngle,
            .maxPitchAngle = kRaisePitchAngle,
            .maxYawAngle = kRaiseYawAngle,
            .maxTranslateX = kRaiseTranslateX,
            .maxTranslateY = kRaiseTranslateY,
            .downPitch = s_downPitch
        };
#endif
    }

    void Reset()
    {
        s_raiseZ               = 0.f;
        s_raiseZVelocity       = 0.f;
        s_raiseFactor          = 0.f;
        s_levelFactor          = 0.f;
        s_levelFactorVelocity  = 0.f;
        s_downPitch            = 0.f;
        s_muzzleUnderClearance = false;
    }

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
    {
        if (!kEnabled) {
            outTranslate = { 0.f, 0.f, 0.f };
            outRotate.MakeIdentity();
            return;
        }

        const float rf = s_raiseFactor;

        const RE::NiMatrix3 raisePoseRot = MathUtils::GetCameraRotationMatrix(rf * kRaiseRollAngle,
                                                                                rf * kRaisePitchAngle,
                                                                                rf * kRaiseYawAngle);

        // Counter-rotate against the player's own downward look pitch so the barrel holds level
        // instead of following the camera down toward the water once raised. s_levelFactor is its
        // own closed loop against measured muzzle clearance (see file header) and is hard-clamped
        // to [0,1], so this can never rotate the muzzle past level. Composed as the outer (left)
        // factor relative to the raise pose so it sits as close as possible to the outermost
        // operator among WaterRaise's own terms in the larger orbited-rotation chain
        // (InertiaUpdate::GetOrbitedRotation) — that chain is otherwise all small-angle
        // perturbations, so this composition is visually correct though not exact at extreme
        // look-down angles.
        const RE::NiMatrix3 levelCorrection = MathUtils::GetCameraRotationMatrix(
            0.f, s_downPitch * s_levelFactor, 0.f);

        outRotate = MathUtils::MatMul(levelCorrection, raisePoseRot);
        outTranslate = { rf * kRaiseTranslateX, rf * kRaiseTranslateY, s_raiseZ };
    }

    bool IsActive()
    {
        return s_raiseFactor > 0.05f || s_raiseZ > 0.5f || s_levelFactor > 0.05f;
    }

    bool IsMuzzleUnderClearance()
    {
        return s_muzzleUnderClearance;
    }

    float GetRaiseFactor()
    {
        return s_raiseFactor;
    }

    float GetRaiseZ()
    {
        return s_raiseZ;
    }

    float GetInputBlockThreshold()
    {
        return kInputBlockThreshold;
    }

#ifdef GUNSAREHEAVY_OVERLAY
    DebugData GetDebugData()
    {
        return s_lastDebug;
    }
#endif
}
