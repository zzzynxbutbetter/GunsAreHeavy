#include "pch.h"
#include "MovementScaling.h"
#include "SharedTuning.h"

namespace
{
    // ============================================================
    //  TUNING PARAMETERS
    // ============================================================

    // ---- Global Speed Thresholds ----
    // Reference speed / moving dead-zone are provider intrinsics — see SharedTuning::kRefSpeed /
    // SharedTuning::kMovingThreshold.

    // ---- Feature-specific response fracs have all moved to their owning features ----
    //   sway speed/crouch   -> FatigueOscillator (kSwaySpeedPenaltyFrac / kCrouchSwayBonusFrac)
    //   recoil speed/crouch  -> ProcRecoil (kRecoilSpeedPenaltyFrac / kCrouchRecoilBonusFrac)
    //   lowering curve       -> SpeedLower (kLoweringCurveExp)
    //   crouch AP flow rate  -> FatigueSystem (kCrouchFatigueRateFrac)
    // MovementScaling now exposes only raw movement data. kCrouchBlendSpeed / kRefSpeed /
    // kMovingThreshold are provider intrinsics — see SharedTuning.


    // ============================================================
    //  INTERNAL STATE & MATH
    // ============================================================

    static float s_currentSpeed = 0.f;
    static float s_smoothedSpeed = 0.f; // rate-limited follower of s_currentSpeed; opt-in per consumer
    static float s_strafeFactor = 0.f;
    static bool  s_isCrouching  = false;
    static float s_crouchBlend  = 0.f; // [0.0 = standing, 1.0 = fully crouched]

    void ComputeMovementData(RE::PlayerCharacter* a_player, float& a_outSpeed, float& a_outStrafeFactor)
    {
        if (!a_player) {
            a_outSpeed = 0.f;
            a_outStrafeFactor = 0.f;
            return;
        }

        RE::NiPoint3 vel;
        a_player->GetLinearVelocity(vel);
        
        a_outSpeed = std::sqrt(vel.x * vel.x + vel.y * vel.y);

        if (a_outSpeed < SharedTuning::kMovingThreshold) {
            a_outStrafeFactor = 0.f;
            return;
        }

        // Project world velocity onto player's local "Right" vector.
        // FO4 Yaw (data.angle.z) is radians, 0 is North, increases CW.
        // Right Vector = (cos(yaw), -sin(yaw))
        const float yaw = a_player->data.angle.z;
        const float strafeSpeed = vel.x * std::cos(yaw) - vel.y * std::sin(yaw);
        a_outStrafeFactor = strafeSpeed / SharedTuning::kRefSpeed;
    }
}

namespace MovementScaling
{
    void Tick(RE::PlayerCharacter* a_player, float a_dt)
    {
        ComputeMovementData(a_player, s_currentSpeed, s_strafeFactor);
        s_isCrouching  = a_player && (a_player->stance == 1u);

        const float blendTarget = s_isCrouching ? 1.0f : 0.0f;
        s_crouchBlend += (blendTarget - s_crouchBlend) * std::min(1.0f, a_dt * SharedTuning::kCrouchBlendSpeed);

        s_smoothedSpeed += (s_currentSpeed - s_smoothedSpeed) * std::min(1.0f, a_dt * SharedTuning::kSmoothedSpeedRate);
    }

    float GetCurrentSpeed()      { return s_currentSpeed; }
    float GetSpeedFactor()       { return s_currentSpeed / SharedTuning::kRefSpeed; }
    float GetSmoothedSpeed()       { return s_smoothedSpeed; }
    float GetSmoothedSpeedFactor() { return s_smoothedSpeed / SharedTuning::kRefSpeed; }
    float GetStrafeFactor()      { return s_strafeFactor; }
    float GetRefSpeed()          { return SharedTuning::kRefSpeed; }
    float GetMovingThreshold()   { return SharedTuning::kMovingThreshold; }
    bool  IsCrouching()          { return s_isCrouching; }
    float GetCrouchBlend()       { return s_crouchBlend; }

#ifdef GUNSAREHEAVY_OVERLAY
    MovementScaling::DebugData MovementScaling::GetDebugData()
    {
        DebugData dd;
        dd.currentSpeed = s_currentSpeed;
        dd.smoothedSpeed = s_smoothedSpeed;
        dd.speedFactor = s_currentSpeed / SharedTuning::kRefSpeed;
        dd.strafeFactor = s_strafeFactor;
        dd.refSpeed = SharedTuning::kRefSpeed;
        dd.movingThreshold = SharedTuning::kMovingThreshold;
        dd.isCrouching = s_isCrouching;
        dd.crouchBlend = s_crouchBlend;

        return dd;
    }
#endif
}
