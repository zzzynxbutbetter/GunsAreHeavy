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
#include "MotionLimits.h"

namespace
{
    using namespace RelaxedLower;  // tuning constants now live in RelaxedLower.h

    // ---- State Variables ----
    static bool  s_active          = false;
    static float s_lowerFactor     = 0.0f;
    static float s_lowerVelocity   = 0.0f;

    static FidgetSound::FidgetState s_fidgetState{}; // driven by the pose-lock spring's settle — see Tick()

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
    // Shared by Tick() and GetDebugData() — see ARCHITECTURE.md#RelaxedLower.
    struct SpringKBreakdown
    {
        float effectiveK = 0.f, effectiveC = 0.f;
        float weightMult = 1.f, statMult = 1.f, fatigueMult = 1.f, armCondMult = 1.f,
              moveMult = 1.f, crouchMult = 1.f, powerArmorMult = 1.f, combatPressureMult = 1.f;
    };

    // Each Scaling group's simulate toggles, in declaration order. While any toggle in the ACTIVE
    // stack's pool is on, every other term in that stack reads neutral (ground-truth isolation).
    struct SimPool {
        TunableRegistry::GAHTunable<bool>* weapon; TunableRegistry::GAHTunable<bool>* arm;
        TunableRegistry::GAHTunable<bool>* fatigue; TunableRegistry::GAHTunable<bool>* str;
        TunableRegistry::GAHTunable<bool>* move; TunableRegistry::GAHTunable<bool>* crouch;
        TunableRegistry::GAHTunable<bool>* powerArmor; TunableRegistry::GAHTunable<bool>* armCond;
        TunableRegistry::GAHTunable<bool>* combat;
    };

    const SimPool& GetSimPool(bool a_isLowering)
    {
        static const SimPool lower{ &kSimLowerWeaponWeight, &kSimLowerArmArmorWeight, &kSimLowerFatigue, &kSimLowerStr,
            &kSimLowerMove, &kSimLowerCrouch, &kSimLowerPowerArmor, &kSimLowerArmCondition, &kSimLowerCombatPressure };
        static const SimPool raise{ &kSimRaiseWeaponWeight, &kSimRaiseArmArmorWeight, &kSimRaiseFatigue, &kSimRaiseStr,
            &kSimRaiseMove, &kSimRaiseCrouch, &kSimRaisePowerArmor, &kSimRaiseArmCondition, &kSimRaiseCombatPressure };
        return a_isLowering ? lower : raise;
    }

    SpringKBreakdown GetStiffnessAndDamping(bool isLowering)
    {
        const SimPool& sim = GetSimPool(isLowering);
        const bool anySim = sim.weapon->value || sim.arm->value || sim.fatigue->value || sim.str->value ||
            sim.move->value || sim.crouch->value || sim.powerArmor->value || sim.armCond->value || sim.combat->value;

        const float weaponLerp     = sim.weapon->value  ? 1.0f : (anySim ? 0.0f : WeightScaling::GetWeaponWeightLerp());
        const float armLerp        = sim.arm->value     ? 1.0f : (anySim ? 0.0f : WeightScaling::GetArmArmorWeightLerp());
        const float strLerp        = sim.str->value     ? 1.0f : (anySim ? 0.0f : SpecialScaling::GetStrengthLerp());
        const float fatigueFactor  = sim.fatigue->value ? 0.0f : (anySim ? 1.0f : FatigueSystem::GetControlFactor());
        const float armCond        = sim.armCond->value ? 0.0f : (anySim ? 1.0f : FatigueSystem::GetArmConditionFactor());
        const float speedFactor    = sim.move->value    ? 1.0f : (anySim ? 0.0f : MovementScaling::GetSpeedFactor());
        const float crouchBlend    = sim.crouch->value  ? 1.0f : (anySim ? 0.0f : MovementScaling::GetCrouchBlend());
        const float combatPressure = sim.combat->value  ? 1.0f : (anySim ? 0.0f : Flinch::GetCombatPressure());
        const bool  inPowerArmor   = sim.powerArmor->value || (!anySim && SpecialScaling::IsInPowerArmor());
        const float weaponCurve = std::pow(weaponLerp, kWeaponWeightCurveExp.value);

        float baseK, dampingRatio, weightPenaltyFrac, armArmorWeightPenaltyFrac, fatiguePenaltyFrac,
              armConditionPenaltyFrac, movePenaltyFrac, strBonusFrac, crouchBonusFrac, powerArmorBonusFrac,
              combatPressureFrac;

        if (isLowering) {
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

        SpringKBreakdown b{};
        b.weightMult = MathUtils::PenaltyMult(weightPenaltyFrac, weaponCurve) * MathUtils::PenaltyMult(armArmorWeightPenaltyFrac, armLerp);
        b.statMult = MathUtils::BonusMult(strBonusFrac, strLerp);
        b.fatigueMult = MathUtils::PenaltyMult(fatiguePenaltyFrac, 1.0f - fatigueFactor);
        b.armCondMult = MathUtils::PenaltyMult(armConditionPenaltyFrac, 1.0f - armCond);
        b.moveMult = MathUtils::LinearPenaltyKMult(speedFactor, movePenaltyFrac);
        b.crouchMult = MathUtils::BonusMult(crouchBonusFrac, crouchBlend);
        b.powerArmorMult = MathUtils::ConditionalBonusMult(inPowerArmor, powerArmorBonusFrac);
        // Penalty (softer) while lowering, bonus (stiffer) while raising.
        b.combatPressureMult = isLowering
            ? MathUtils::LinearPenaltyKMult(combatPressure, combatPressureFrac)
            : MathUtils::BonusMult(combatPressureFrac, combatPressure);

        b.effectiveK = baseK * b.weightMult * b.statMult * b.fatigueMult * b.armCondMult
                     * b.moveMult * b.crouchMult * b.powerArmorMult * b.combatPressureMult;
        b.effectiveC = 2.0f * dampingRatio * std::sqrt(b.effectiveK);
        return b;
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

        // Checked first — must win over fire-suppress/sprint below, which Reset() silently with no GunUp notify.
        if (WaterRaise::GetRaiseFactor() > WaterRaise::kInputBlockThreshold)
        {
            if (s_active || s_lowerFactor > 0.05f) {
                s_active = false;
                s_raising = true; // mirrors Toggle()'s raise setup, unlike the ADS branch below, so Update() keeps tracking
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

        // A gate above ended the lowering — the simulated lowering ends with it.
        if (kSimToggleLowering.value && !s_active) {
            kSimToggleLowering.value = false;
        }

        float target = s_active ? 1.0f : 0.0f;
        const bool isLowering = target > 0.5f;

        const SpringKBreakdown spring = GetStiffnessAndDamping(isLowering);
        const float k = spring.effectiveK;
        const float c = spring.effectiveC;

        const float maxOffset = kPoseSpring_MaxTransLen;
        const float maxRot = MathUtils::DegToRad(kPoseSpring_MaxRotLenDeg);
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
                MathUtils::SpringVelocityStep(s_transOffset, s_transVelocity, k, c, stepDt);
                s_transVelocity = MathUtils::ClampLen(s_transVelocity, maxSpeed);
                MathUtils::SpringPositionStep(s_transOffset, s_transVelocity, stepDt);
                s_transOffset = MathUtils::ClampLen(s_transOffset, maxOffset);

                // Rotation spring
                MathUtils::SpringVelocityStep(s_rotOffset, s_rotVelocity, k, c, stepDt);
                s_rotVelocity = MathUtils::ClampLen(s_rotVelocity, maxSpeed);
                MathUtils::SpringPositionStep(s_rotOffset, s_rotVelocity, stepDt);
                s_rotOffset = MathUtils::ClampLen(s_rotOffset, maxRot);
            });
        }

        MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
            MathUtils::StepSpring(target, s_lowerFactor, s_lowerVelocity, k, c, stepDt);
        });

        s_lowerFactor = std::clamp(s_lowerFactor, 0.0f, 1.0f);

        // Pose-lock spring's speed, not s_lowerVelocity's — see ARCHITECTURE.md#FidgetSound.
        const float poseSpeed = std::sqrt(MathUtils::LenSq(s_transVelocity) + MathUtils::LenSq(s_rotVelocity));
        FidgetSound::UpdateLowerRaiseFidget(s_fidgetState, isLowering, poseSpeed, kFidgetSettleSpeedThreshold);
    }

    void Toggle()
    {
        if (!kEnabled) return;

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;

        s_active = !s_active;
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

    // Mirrors the hotkey path in InertiaUpdate.cpp, including its WaterRaise guard against lowering
    // the weapon into water. Only toggles when the real state differs from the requested one.
    void SetSimulatedLowered(bool a_on)
    {
        if (a_on == s_active) return;
        if (a_on && WaterRaise::GetRaiseFactor() > WaterRaise::kInputBlockThreshold) {
            kSimToggleLowering.value = false;
            return;
        }
        Toggle();
    }

    // Pose-scaling simulations only show up while lowered, so they start a lowering if none is running.
    void EngageSimLoweringIfIdle()
    {
        if (!s_active) {
            kSimToggleLowering.value = true;
            SetSimulatedLowered(true);
        }
    }

    void Reset()
    {
        s_active           = false;
        s_lowerFactor      = 0.0f;
        s_lowerVelocity    = 0.0f;
        s_fidgetState      = {};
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
    // Hard-gated to false when disabled — CameraHooks reads this to close the ADS-follower tracking gate, so it
    // must never get stuck true regardless of internal transition-timer state.
    bool IsGatingADS() noexcept { return kEnabled && s_transitionTimer > 0.0f; }
    bool IsTransitioning() noexcept { return kEnabled && (s_lowering || s_raising); }
    float GetLowerFactor() noexcept { return kEnabled ? s_lowerFactor : 0.0f; }

    void Update(const RE::NiPoint3& relPosScreen, const RE::NiMatrix3& relRotMatrix, float dt, const RE::NiPoint3& a_stanceDeltaScreen)
    {
        const float rotLimit = MotionLimits::RotSpikeRad();
        if (!kEnabled) return;

        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;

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
                const auto reproj = MathUtils::ReprojectRelativePose(s_startRelPos, s_startRelRotMatrix, relPosScreen, relRotMatrix);
                const RE::NiPoint3& relRotEuler = reproj.relRotEuler;
                const RE::NiPoint3& transDev = reproj.transDev;

                const RE::NiPoint3 transDelta = transDev - s_lastTransDev;
                const RE::NiPoint3 rotDelta = MathUtils::GetAngleDelta(relRotEuler, s_lastRelRotEuler);

                // Reject teleport/anim-swap spikes.
                bool transOk = MathUtils::LenSq(RE::NiPoint3{ transDelta.x + a_stanceDeltaScreen.x, transDelta.y + a_stanceDeltaScreen.y, transDelta.z + a_stanceDeltaScreen.z }) < MotionLimits::kTeleportDistSq;
                bool rotOk = std::abs(rotDelta.x) < rotLimit &&
                          std::abs(rotDelta.y) < rotLimit &&
                          std::abs(rotDelta.z) < rotLimit;

                if (transOk && rotOk) {
                    s_transOffset.x -= transDelta.x;
                    s_transOffset.y -= transDelta.y;
                    s_transOffset.z -= transDelta.z;
                    s_transOffset = MathUtils::ClampLen(s_transOffset, kPoseSpring_MaxTransLen);

                    s_rotOffset.x += rotDelta.x;
                    s_rotOffset.y += rotDelta.y;
                    s_rotOffset.z += rotDelta.z;
                    s_rotOffset = MathUtils::ClampLen(s_rotOffset, MathUtils::DegToRad(kPoseSpring_MaxRotLenDeg));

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
		const bool isLowering = s_active;
		const SpringKBreakdown b = GetStiffnessAndDamping(isLowering);

		return DebugData{
			.active = s_active,
			.lowerFactor = s_lowerFactor,
			.lowerVelocity = s_lowerVelocity,
			.transitionTimer = s_transitionTimer,
			.lowering = s_lowering,
			.raising = s_raising,
			.transOffset = s_transOffset,
			.transVelocity = s_transVelocity,
			.rotOffset = s_rotOffset,
			.rotVelocity = s_rotVelocity,
			.stiffnessK = b.effectiveK,
			.dampingC = b.effectiveC,
			.weightMult = b.weightMult,
			.statMult = b.statMult,
			.fatigueMult = b.fatigueMult,
			.armCondMult = b.armCondMult,
			.moveMult = b.moveMult,
			.crouchMult = b.crouchMult,
			.powerArmorMult = b.powerArmorMult,
			.combatPressureMult = b.combatPressureMult,
			.maxTransLen = kPoseSpring_MaxTransLen,
			.maxRotLen = MathUtils::DegToRad(kPoseSpring_MaxRotLenDeg),
			.fidgetSpeed = std::sqrt(MathUtils::LenSq(s_transVelocity) + MathUtils::LenSq(s_rotVelocity)),
			.fidgetWasMoving = s_fidgetState.settle.wasMoving
		};
	}
#endif
}
