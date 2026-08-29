#include "pch.h"
#include "RelaxedLower.h"
#include "LoweringBlock.h"
#include "RaiseSuppression.h"
#include "MathUtils.h"
#include "FidgetSound.h"
#include "WeightScaling.h"
#include "SpecialScaling.h"
#include "FatigueSystem.h"
#include "MovementScaling.h"
#include "AnimEventHook.h"
#include "WaterRaise.h"
#include "Flinch.h"

namespace
{
    using namespace RelaxedLower;  // tuning constants now live in RelaxedLower.h

    // ---- State Variables ----
    static bool  s_active          = false;
    static float s_lowerFactor     = 0.0f;
    static float s_lowerVelocity   = 0.0f;
    static bool  s_fastRaiseActive = false;

    static bool  s_lowerFidgetFired = false;
    static bool  s_raiseFidgetFired = false;

    static float s_transitionTimer  = 0.0f;

    // ---- Transition tracking state ----
    static bool          s_lowering = false;
    static bool          s_raising  = false;
    static RE::NiPoint3  s_startRelPos{ FLT_MAX, FLT_MAX, FLT_MAX };
    static RE::NiMatrix3 s_startRelRotMatrix;
    static RE::NiPoint3  s_lastTransDev{ 0.f, 0.f, 0.f };
    static RE::NiPoint3  s_lastRelRotEuler{ 0.f, 0.f, 0.f };

    // ---- Steady state cache (updated every frame) ----
    static RE::NiPoint3  s_cachedSteadyPos{ FLT_MAX, FLT_MAX, FLT_MAX };
    static RE::NiMatrix3 s_cachedSteadyRotMatrix;

    // ---- Spring offsets ----
    static RE::NiPoint3  s_transOffset{ 0.f, 0.f, 0.f };
    static RE::NiPoint3  s_transVelocity{ 0.f, 0.f, 0.f };
    static RE::NiPoint3  s_rotOffset{ 0.f, 0.f, 0.f };
    static RE::NiPoint3  s_rotVelocity{ 0.f, 0.f, 0.f };

    // ---- Helpers ----
    void GetStiffnessAndDamping(float& outK, float& outC, bool isLowering, bool isFastRaise)
    {
        const float weaponLerp  = WeightScaling::GetWeaponWeightLerp();
        const float armLerp     = WeightScaling::GetArmArmorWeightLerp();
        const float strLerp     = SpecialScaling::GetStrengthLerp();
        const float fKSpring    = FatigueSystem::GetSpringControlFactor();
        const float armCond     = FatigueSystem::GetArmConditionFactor();
        const float speedFactor = MovementScaling::GetSpeedFactor();
        const float weaponCurve = std::pow(weaponLerp, 1.5f);

        float baseK                  = 0.0f;
        float dampingRatio           = 0.0f;
        float weightPenaltyFrac      = 0.0f;
        float armArmorWeightPenaltyFrac = 0.0f;
        float fatiguePenaltyFrac     = 0.0f;
        float armConditionPenaltyFrac = 0.0f;
        float movePenaltyFrac        = 0.0f;
        float strBonusFrac           = 0.0f;
        float crouchBonusFrac        = 0.0f;
        float powerArmorBonusFrac    = 0.0f;
        float combatPressureFrac     = 0.0f;

        if (isFastRaise) {
            baseK             = kFastRaise_BaseK;
            dampingRatio      = kFastRaise_DampingRatio;
            weightPenaltyFrac       = kRaise_WeightPenaltyFrac;
            armArmorWeightPenaltyFrac = kRaise_ArmArmorWeightPenaltyFrac;
            fatiguePenaltyFrac      = kRaise_FatiguePenaltyFrac;
            armConditionPenaltyFrac = kRaise_ArmConditionPenaltyFrac;
            movePenaltyFrac       = kRaise_MovePenaltyFrac;
            strBonusFrac          = kRaise_StrBonusFrac;
            crouchBonusFrac       = kRaise_CrouchBonusFrac;
            powerArmorBonusFrac   = kRaise_PowerArmorBonusFrac;
            combatPressureFrac    = kRaise_CombatPressureBonusFrac;
        }
        else if (isLowering) {
            baseK             = kLower_BaseK;
            dampingRatio      = kLower_DampingRatio;
            weightPenaltyFrac       = kLower_WeightPenaltyFrac;
            armArmorWeightPenaltyFrac = kLower_ArmArmorWeightPenaltyFrac;
            fatiguePenaltyFrac      = kLower_FatiguePenaltyFrac;
            armConditionPenaltyFrac = kLower_ArmConditionPenaltyFrac;
            movePenaltyFrac       = kLower_MovePenaltyFrac;
            strBonusFrac          = kLower_StrBonusFrac;
            crouchBonusFrac       = kLower_CrouchBonusFrac;
            powerArmorBonusFrac   = kLower_PowerArmorBonusFrac;
            combatPressureFrac    = kLower_CombatPressurePenaltyFrac;
        }
        else {
            baseK             = kRaise_BaseK;
            dampingRatio      = kRaise_DampingRatio;
            weightPenaltyFrac       = kRaise_WeightPenaltyFrac;
            armArmorWeightPenaltyFrac = kRaise_ArmArmorWeightPenaltyFrac;
            fatiguePenaltyFrac      = kRaise_FatiguePenaltyFrac;
            armConditionPenaltyFrac = kRaise_ArmConditionPenaltyFrac;
            movePenaltyFrac       = kRaise_MovePenaltyFrac;
            strBonusFrac          = kRaise_StrBonusFrac;
            crouchBonusFrac       = kRaise_CrouchBonusFrac;
            powerArmorBonusFrac   = kRaise_PowerArmorBonusFrac;
            combatPressureFrac    = kRaise_CombatPressureBonusFrac;
        }

        // Apply weight scaling
        float weightMult = (1.0f - weightPenaltyFrac * weaponCurve) * (1.0f - armArmorWeightPenaltyFrac * armLerp);
        // Apply strength bonus
        float statMult = 1.0f + (strBonusFrac * strLerp);
        // Apply fatigue penalty
        float fatigueMult = 1.0f - fatiguePenaltyFrac * (1.0f - fKSpring);
        // Apply arm condition penalty
        float armCondMult = 1.0f - armConditionPenaltyFrac * (1.0f - armCond);
        // Apply movement penalty
        float moveMult = MathUtils::LinearPenaltyKMult(speedFactor, movePenaltyFrac);
        // Apply crouch bonus
        float crouchMult = 1.0f + crouchBonusFrac * MovementScaling::GetCrouchBlend();
        // Apply power armor bonus
        float powerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f + powerArmorBonusFrac) : 1.0f;
        // Apply combat pressure: penalty (softer) while lowering, bonus (stiffer) while raising/fast-raising
        float combatPressureMult = isLowering
            ? MathUtils::LinearPenaltyKMult(Flinch::GetCombatPressure(), combatPressureFrac)
            : 1.0f + combatPressureFrac * Flinch::GetCombatPressure();

        outK = baseK * weightMult * statMult * fatigueMult * armCondMult * moveMult
             * crouchMult * powerArmorMult * combatPressureMult;
        outC = 2.0f * dampingRatio * std::sqrt(outK);
    }
}

namespace RelaxedLower
{
    void Install()
    {
        Reset();
    }

    void Tick(float dt)
    {
        if (!kEnabled) return;

        if (s_transitionTimer > 0.0f) {
            s_transitionTimer -= dt;
            if (s_transitionTimer <= 0.0f) {
                s_lowering = false;
                s_raising = false;
            }
        }

        // WaterRaise dominance is checked FIRST — it must win over fire-suppress/sprint (which
        // only Reset() silently, with no GunUp notify) or the animation graph never actually
        // leaves the lowered pose even though this system thinks it forced a raise.
        if (WaterRaise::GetRaiseFactor() > WaterRaise::kInputBlockThreshold)
        {
            if (s_active || s_lowerFactor > 0.05f) {
                s_active = false;
                s_fastRaiseActive = false;

                // Mirror Toggle()'s raise-direction setup (NOT the ADS branch's s_raising=false),
                // so Update()'s "hold behind the animation, then release" pose-delta tracking keeps
                // running through this transition — otherwise the animation graph raises the
                // weapon on its own but this system's own offset spring (kRaise_BaseK) never gets
                // fed real motion and just sits inert, since s_transOffset/s_rotOffset were already
                // at rest.
                s_raising = true;
                s_lowering = false;
                s_transitionTimer = kTransitionDuration;
                if (s_cachedSteadyPos.x != FLT_MAX) {
                    s_startRelPos = s_cachedSteadyPos;
                    s_startRelRotMatrix = s_cachedSteadyRotMatrix;
                    s_lastTransDev = { 0.f, 0.f, 0.f };
                    s_lastRelRotEuler = { 0.f, 0.f, 0.f };
                } else {
                    s_startRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
                }

                RaiseSuppression::SetHardLowered(false);

                auto* player = RE::PlayerCharacter::GetSingleton();
                if (player) {
                    LoweringBlock::SetInternalRequest(true);
                    auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(player);
                    holder->NotifyAnimationGraphImpl("WPNReady");
                    holder->NotifyAnimationGraphImpl("GunUp");
                    LoweringBlock::SetInternalRequest(false);
                }
            }
            else if (s_transitionTimer > 0.0f) {
                s_transitionTimer = 0.0f;
                s_raising = false;
                s_lowering = false;
            }
        }
        else if (RaiseSuppression::IsFireSuppressActive())
        {
            if (s_active || s_lowerFactor > 0.05f) {
                Reset();
            }
        }
        else if (RaiseSuppression::IsSprinting())
        {
            if (s_active || s_lowerFactor > 0.01f || s_transOffset.x != 0.0f || s_rotOffset.x != 0.0f) {
                Reset();
            }
        }
        else if (RaiseSuppression::IsADSActive())
        {
            if (s_active || s_lowerFactor > 0.05f) {
                s_active = false;
                s_fastRaiseActive = false;

                s_raising = false;
                s_lowering = false;
                s_transitionTimer = 0.0f;
                s_startRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };

                RaiseSuppression::SetHardLowered(false);

                auto* player = RE::PlayerCharacter::GetSingleton();
                if (player) {
                    LoweringBlock::SetInternalRequest(true);
                    auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(player);
                    holder->NotifyAnimationGraphImpl("WPNReady");
                    holder->NotifyAnimationGraphImpl("GunUp");
                    LoweringBlock::SetInternalRequest(false);
                }
            }
            else if (s_transitionTimer > 0.0f) {
                s_transitionTimer = 0.0f;
                s_raising = false;
                s_lowering = false;
            }
        }

        float target = s_active ? 1.0f : 0.0f;
        const bool isLowering = target > 0.5f;

        // Fidget sounds
        if (isLowering) {
            s_raiseFidgetFired = false;
            if (!s_lowerFidgetFired && s_lowerFactor >= kLowerFidgetThreshold)
            {
                FidgetSound::PlayLowerSound();
                FidgetSound::TriggerFidget();
                s_lowerFidgetFired = true;
            }
        }
        else {
            s_lowerFidgetFired = false;
            if (!s_raiseFidgetFired && s_lowerFactor <= kRaiseFidgetThreshold)
            {
                FidgetSound::PlayRaiseSound();
                FidgetSound::TriggerFidget();
                s_raiseFidgetFired = true;
            }
        }

        if (s_lowerFactor <= 0.01f)
        {
            s_fastRaiseActive = false;
        }

        // Spring integration
        float k = 0.0f;
        float c = 0.0f;
        GetStiffnessAndDamping(k, c, isLowering, s_fastRaiseActive);

        // Clamping offsets to prevent clipping through the camera
        static constexpr float maxOffset = kPoseSpring_MaxTransLen;
        static constexpr float maxSpeed = 250.0f;

        bool isIdle = MathUtils::LenSq(s_transOffset) < 1e-6f && 
                      MathUtils::LenSq(s_transVelocity) < 1e-6f &&
                      MathUtils::LenSq(s_rotOffset) < 1e-6f &&
                      MathUtils::LenSq(s_rotVelocity) < 1e-6f;

        if (isIdle) {
            s_transOffset = { 0.f, 0.f, 0.f };
            s_transVelocity = { 0.f, 0.f, 0.f };
            s_rotOffset = { 0.f, 0.f, 0.f };
            s_rotVelocity = { 0.f, 0.f, 0.f };
        }
        else {
            MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
                // Translation spring
                const float ax = -k * s_transOffset.x - c * s_transVelocity.x;
                const float ay = -k * s_transOffset.y - c * s_transVelocity.y;
                const float az = -k * s_transOffset.z - c * s_transVelocity.z;

                s_transVelocity.x += ax * stepDt;
                s_transVelocity.y += ay * stepDt;
                s_transVelocity.z += az * stepDt;
                s_transVelocity = MathUtils::ClampLen(s_transVelocity, maxSpeed);

                s_transOffset.x += s_transVelocity.x * stepDt;
                s_transOffset.y += s_transVelocity.y * stepDt;
                s_transOffset.z += s_transVelocity.z * stepDt;
                s_transOffset = MathUtils::ClampLen(s_transOffset, maxOffset);

                // Rotation spring
                const float arx = -k * s_rotOffset.x - c * s_rotVelocity.x;
                const float ary = -k * s_rotOffset.y - c * s_rotVelocity.y;
                const float arz = -k * s_rotOffset.z - c * s_rotVelocity.z;

                s_rotVelocity.x += arx * stepDt;
                s_rotVelocity.y += ary * stepDt;
                s_rotVelocity.z += arz * stepDt;
                s_rotVelocity = MathUtils::ClampLen(s_rotVelocity, maxSpeed);

                s_rotOffset.x += s_rotVelocity.x * stepDt;
                s_rotOffset.y += s_rotVelocity.y * stepDt;
                s_rotOffset.z += s_rotVelocity.z * stepDt;
                s_rotOffset = MathUtils::ClampLen(s_rotOffset, kPoseSpring_MaxRotLen);
            });
        }

        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            const float accel = k * (target - s_lowerFactor) - c * s_lowerVelocity;
            s_lowerVelocity += accel * stepDt;
            s_lowerFactor += s_lowerVelocity * stepDt;
        });

        s_lowerFactor = std::clamp(s_lowerFactor, 0.0f, 1.0f);
    }

    void Toggle()
    {
        if (!kEnabled) return;

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;

        s_active = !s_active;
        s_fastRaiseActive = false;
        s_transitionTimer = kTransitionDuration;

        s_lowering = s_active;
        s_raising = !s_active;
        if (s_cachedSteadyPos.x != FLT_MAX) {
            s_startRelPos = s_cachedSteadyPos;
            s_startRelRotMatrix = s_cachedSteadyRotMatrix;
            s_lastTransDev = { 0.f, 0.f, 0.f };
            s_lastRelRotEuler = { 0.f, 0.f, 0.f };
        } else {
            s_startRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
        }

        RaiseSuppression::SetHardLowered(s_active);

        LoweringBlock::SetInternalRequest(true);
        auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(player);
        if (s_active) {
            holder->NotifyAnimationGraphImpl("GunDown");
        } else {
            holder->NotifyAnimationGraphImpl("WPNReady");
            holder->NotifyAnimationGraphImpl("GunUp");
        }
        LoweringBlock::SetInternalRequest(false);
    }

    void Reset()
    {
        s_active           = false;
        s_lowerFactor      = 0.0f;
        s_lowerVelocity    = 0.0f;
        s_fastRaiseActive  = false;
        s_lowerFidgetFired = false;
        s_raiseFidgetFired = false;
        s_transitionTimer  = 0.0f;

        s_lowering         = false;
        s_raising          = false;

        s_cachedSteadyPos  = { FLT_MAX, FLT_MAX, FLT_MAX };
        s_startRelPos      = { FLT_MAX, FLT_MAX, FLT_MAX };
        s_lastTransDev     = { 0.f, 0.f, 0.f };
        s_lastRelRotEuler  = { 0.f, 0.f, 0.f };

        s_transOffset      = { 0.f, 0.f, 0.f };
        s_transVelocity    = { 0.f, 0.f, 0.f };
        s_rotOffset        = { 0.f, 0.f, 0.f };
        s_rotVelocity      = { 0.f, 0.f, 0.f };

        RaiseSuppression::SetHardLowered(false);
    }

    bool IsActive() noexcept { return kEnabled && s_active; }
    bool IsFastRaise() noexcept { return kEnabled && s_fastRaiseActive; }
    // Hard-gated to false when disabled — CameraHooks reads this to directly block ADS, so it must
    // never get stuck true regardless of internal transition-timer state.
    bool IsGatingADS() noexcept { return kEnabled && s_transitionTimer > 0.0f; }
    bool IsTransitioning() noexcept { return kEnabled && (s_lowering || s_raising); }
    float GetLowerFactor() noexcept { return kEnabled ? s_lowerFactor : 0.0f; }

    void Update(const RE::NiPoint3& relPosScreen, const RE::NiMatrix3& relRotMatrix, float dt)
    {
        if (!kEnabled) return;

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;

        // Reset/skip if weapon is not drawn or if melee
        if (player->weaponState != RE::WEAPON_STATE::kDrawn || AnimEventHook::IsMeleeEquipped()) {
            if (s_lowering || s_raising || s_transOffset.x != 0.0f || s_rotOffset.x != 0.0f) {
                s_lowering = false;
                s_raising = false;
                s_transitionTimer = 0.0f;
                s_cachedSteadyPos = { FLT_MAX, FLT_MAX, FLT_MAX };
                s_startRelPos = { FLT_MAX, FLT_MAX, FLT_MAX };
                s_transOffset = { 0.f, 0.f, 0.f };
                s_transVelocity = { 0.f, 0.f, 0.f };
                s_rotOffset = { 0.f, 0.f, 0.f };
                s_rotVelocity = { 0.f, 0.f, 0.f };
                RaiseSuppression::SetHardLowered(false);
            }
            return;
        }

        if (s_lowering || s_raising) {
            if (s_startRelPos.x == FLT_MAX) {
                s_startRelPos = relPosScreen;
                s_startRelRotMatrix = relRotMatrix;
                s_lastTransDev = { 0.f, 0.f, 0.f };
                s_lastRelRotEuler = { 0.f, 0.f, 0.f };
            }
            else {
                // Calculate relRot (rotation from starting pose matrix to current matrix)
                RE::NiMatrix3 relRot = MathUtils::MatMul(MathUtils::MatTranspose(s_startRelRotMatrix), relRotMatrix);
                RE::NiPoint3 relRotEuler;
                MathUtils::GetEulerAngles(relRot, relRotEuler.x, relRotEuler.y, relRotEuler.z);

                // Calculate cumulative translation deviation in screen space
                RE::NiPoint3 initialRelPosGame = { s_startRelPos.y, s_startRelPos.z, s_startRelPos.x };
                RE::NiPoint3 relPosScreenGame2 = { relPosScreen.y, relPosScreen.z, relPosScreen.x };
                RE::NiPoint3 transDevGame = relPosScreenGame2 - MathUtils::VecMatMul(initialRelPosGame, relRot);
                RE::NiPoint3 transDev = { transDevGame.z, transDevGame.x, transDevGame.y };

                // Calculate frame-to-frame deltas
                const RE::NiPoint3 transDelta = transDev - s_lastTransDev;
                const RE::NiPoint3 rotDelta = MathUtils::GetAngleDelta(relRotEuler, s_lastRelRotEuler);

                // Telemetry spike check
                bool transOk = MathUtils::LenSq(transDelta) < kTeleportDistSqThreshold;
                bool rotOk = std::abs(rotDelta.x) < 0.5f &&
                             std::abs(rotDelta.y) < 0.5f &&
                             std::abs(rotDelta.z) < 0.5f;

                if (transOk && rotOk) {
                    s_transOffset.x -= transDelta.x;
                    s_transOffset.y -= transDelta.y;
                    s_transOffset.z -= transDelta.z;
                    s_transOffset = MathUtils::ClampLen(s_transOffset, kPoseSpring_MaxTransLen);

                    s_rotOffset.x += rotDelta.x;
                    s_rotOffset.y += rotDelta.y;
                    s_rotOffset.z += rotDelta.z;
                    s_rotOffset = MathUtils::ClampLen(s_rotOffset, kPoseSpring_MaxRotLen);

                    s_lastTransDev = transDev;
                    s_lastRelRotEuler = relRotEuler;
                }
                else {
                    s_lowering = false;
                    s_raising = false;
                    s_transitionTimer = 0.0f;
                }
            }
        }

        s_cachedSteadyPos = relPosScreen;
        s_cachedSteadyRotMatrix = relRotMatrix;
    }

    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
    {
        if (!kEnabled) {
            outTranslate = { 0.f, 0.f, 0.f };
            outRotate.MakeIdentity();
            return;
        }

        outTranslate.x = s_transOffset.x; // Forward
        outTranslate.y = s_transOffset.y; // Right
        outTranslate.z = s_transOffset.z; // Up

        outRotate = MathUtils::GetCameraRotationMatrix(
            s_rotOffset.x,
            s_rotOffset.y,
            s_rotOffset.z
        );
    }

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		const float weaponLerp  = WeightScaling::GetWeaponWeightLerp();
		const float armLerp     = WeightScaling::GetArmArmorWeightLerp();
		const float strLerp     = SpecialScaling::GetStrengthLerp();
		const float fKSpring    = FatigueSystem::GetSpringControlFactor();
		const float armCond     = FatigueSystem::GetArmConditionFactor();
		const float speedFactor = MovementScaling::GetSpeedFactor();
		const float weaponCurve = std::pow(weaponLerp, 1.5f);

		float baseK                  = 0.0f;
		float dampingRatio           = 0.0f;
		float weightPenaltyFrac      = 0.0f;
		float armArmorWeightPenaltyFrac = 0.0f;
		float fatiguePenaltyFrac     = 0.0f;
		float armConditionPenaltyFrac = 0.0f;
		float movePenaltyFrac        = 0.0f;
		float strBonusFrac           = 0.0f;
		float crouchBonusFrac        = 0.0f;
		float powerArmorBonusFrac    = 0.0f;
		float combatPressureFrac     = 0.0f;

		const bool isLowering = s_active;

		if (s_fastRaiseActive) {
			baseK             = kFastRaise_BaseK;
			dampingRatio      = kFastRaise_DampingRatio;
			weightPenaltyFrac       = kRaise_WeightPenaltyFrac;
			armArmorWeightPenaltyFrac = kRaise_ArmArmorWeightPenaltyFrac;
			fatiguePenaltyFrac      = kRaise_FatiguePenaltyFrac;
			armConditionPenaltyFrac = kRaise_ArmConditionPenaltyFrac;
			movePenaltyFrac       = kRaise_MovePenaltyFrac;
			strBonusFrac          = kRaise_StrBonusFrac;
			crouchBonusFrac       = kRaise_CrouchBonusFrac;
			powerArmorBonusFrac   = kRaise_PowerArmorBonusFrac;
			combatPressureFrac    = kRaise_CombatPressureBonusFrac;
		}
		else if (isLowering) {
			baseK             = kLower_BaseK;
			dampingRatio      = kLower_DampingRatio;
			weightPenaltyFrac       = kLower_WeightPenaltyFrac;
			armArmorWeightPenaltyFrac = kLower_ArmArmorWeightPenaltyFrac;
			fatiguePenaltyFrac      = kLower_FatiguePenaltyFrac;
			armConditionPenaltyFrac = kLower_ArmConditionPenaltyFrac;
			movePenaltyFrac       = kLower_MovePenaltyFrac;
			strBonusFrac          = kLower_StrBonusFrac;
			crouchBonusFrac       = kLower_CrouchBonusFrac;
			powerArmorBonusFrac   = kLower_PowerArmorBonusFrac;
			combatPressureFrac    = kLower_CombatPressurePenaltyFrac;
		}
		else {
			baseK             = kRaise_BaseK;
			dampingRatio      = kRaise_DampingRatio;
			weightPenaltyFrac       = kRaise_WeightPenaltyFrac;
			armArmorWeightPenaltyFrac = kRaise_ArmArmorWeightPenaltyFrac;
			fatiguePenaltyFrac      = kRaise_FatiguePenaltyFrac;
			armConditionPenaltyFrac = kRaise_ArmConditionPenaltyFrac;
			movePenaltyFrac       = kRaise_MovePenaltyFrac;
			strBonusFrac          = kRaise_StrBonusFrac;
			crouchBonusFrac       = kRaise_CrouchBonusFrac;
			powerArmorBonusFrac   = kRaise_PowerArmorBonusFrac;
			combatPressureFrac    = kRaise_CombatPressureBonusFrac;
		}

		float weight = (1.0f - weightPenaltyFrac * weaponCurve) * (1.0f - armArmorWeightPenaltyFrac * armLerp);
		float stat = 1.0f + (strBonusFrac * strLerp);
		float fatigue = 1.0f - fatiguePenaltyFrac * (1.0f - fKSpring);
		float armC = 1.0f - armConditionPenaltyFrac * (1.0f - armCond);
		float move = MathUtils::LinearPenaltyKMult(speedFactor, movePenaltyFrac);
		float crouch = 1.0f + crouchBonusFrac * MovementScaling::GetCrouchBlend();
		float powerArmor = SpecialScaling::IsInPowerArmor() ? (1.0f + powerArmorBonusFrac) : 1.0f;
		float combatPressure = isLowering
			? MathUtils::LinearPenaltyKMult(Flinch::GetCombatPressure(), combatPressureFrac)
			: 1.0f + combatPressureFrac * Flinch::GetCombatPressure();

		float outK = baseK * weight * stat * fatigue * armC * move * crouch * powerArmor * combatPressure;
		float outC = 2.0f * dampingRatio * std::sqrt(outK);

		return DebugData{
			.active = s_active,
			.lowerFactor = s_lowerFactor,
			.lowerVelocity = s_lowerVelocity,
			.fastRaiseActive = s_fastRaiseActive,
			.transitionTimer = s_transitionTimer,
			.lowering = s_lowering,
			.raising = s_raising,
			.transOffset = s_transOffset,
			.transVelocity = s_transVelocity,
			.rotOffset = s_rotOffset,
			.rotVelocity = s_rotVelocity,
			.stiffnessK = outK,
			.dampingC = outC,
			.weightMult = weight,
			.statMult = stat,
			.fatigueMult = fatigue,
			.armCondMult = armC,
			.moveMult = move,
			.crouchMult = crouch,
			.powerArmorMult = powerArmor,
			.combatPressureMult = combatPressure,
			.maxTransLen = kPoseSpring_MaxTransLen,
			.maxRotLen = kPoseSpring_MaxRotLen
		};
	}
#endif
}
