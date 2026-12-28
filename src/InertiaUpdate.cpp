#include "pch.h"
#include "SimIsolation.h"
#include "InertiaUpdate.h"
#include "FatigueSystem.h"
#include "LimbPainOverride.h"
#include "FatigueOscillator.h"
#include "AdrenalineJitter.h"
#include "WeightScaling.h"
#include "AttachmentScaling.h"
#include "SpeedLower.h"
#include "MovementScaling.h"
#include "CameraHooks.h"
#include "AnimEventHook.h"
#include "MathUtils.h"
#include "SpecialScaling.h"
#include "CrouchLower.h"
#include "CQBAiming.h"
#include "HotkeyBinding.h"
#include "ReloadADSHold.h"
#include "RaiseSuppression.h"
#include "StrafeRoll.h"
#include "LoweringBlock.h"
#include "ProximityLower.h"
#include "ProximityBrace.h"
#include "RelaxedLower.h"
#include "Flinch.h"
#include "ClipSpeed.h"
#include "ProcRecoil.h"
#include "TransitionTuning.h"
#include "WeaponDrift.h"
#include "JumpImpulse.h"
#include "LeanPositioning.h"
#include "LookInertia.h"
#include "WetShiver.h"
#include "FovSmoothing.h"
#include "WaterRaise.h"
#include "PitchLeveling.h"
#include "InstabilityLayer.h"
#include "Fidgets.h"
#include "SprintTransition.h"
#include "SprintSpeedModulation.h"
#include "FireDeviationHook.h"
#include "Misc.h"
#include "VignetteOverlay.h"
#include "PoseGuard.h"
#include "Plugin.h"

// Internal types and state
namespace
{
	struct SpringState
	{
		RE::NiPoint3 offset{ 0.f, 0.f, 0.f };
		RE::NiPoint3 velocity{ 0.f, 0.f, 0.f };
		RE::NiPoint3 pendingImpulse{ 0.f, 0.f, 0.f };
		bool         hasPending{ false };

		bool IsIdle() const noexcept
		{
			return MathUtils::LenSq(offset) < 1e-6f && MathUtils::LenSq(velocity) < 1e-6f;
		}

		void Reset()
		{
			offset = { 0.f, 0.f, 0.f };
			velocity = { 0.f, 0.f, 0.f };
			pendingImpulse = { 0.f, 0.f, 0.f };
			hasPending = false;
		}
	};

	static SpringState             s_adsState;
	static SpringState             s_adsRotState;
	static InertiaUpdate::SpringParams s_adsParams;
	static InertiaUpdate::SpringParams s_adsRotParams;

	static SpringState             s_recoilRotState;
	static InertiaUpdate::SpringParams s_recoilRotParams;
	static SpringState             s_recoilTransState;
	static InertiaUpdate::SpringParams s_recoilTransParams;

	static SpringState             s_stanceState;
	static SpringState             s_stanceRotState;
	static InertiaUpdate::SpringParams s_stanceParams;
	static InertiaUpdate::SpringParams s_stanceRotParams;

	// Direct-assignment only — SprintTransition/ReloadADSHold own their own easing curves and write
	// the result via Set*Offset, so no SpringParams/K/damping config exists for these channels.
	static SpringState             s_sprintState;
	static SpringState             s_sprintRotState;

	static SpringState             s_reloadHoldState;
	static SpringState             s_reloadHoldRotState;

	static SpringState             s_flinchRotState;
	static SpringState             s_flinchTransState;
	static InertiaUpdate::SpringParams s_flinchRotParams;
	static InertiaUpdate::SpringParams s_flinchTransParams;

	static SpringState             s_explosionRotState;
	static SpringState             s_explosionTransState;
	static InertiaUpdate::SpringParams s_explosionRotParams;
	static InertiaUpdate::SpringParams s_explosionTransParams;

	static float  s_pipboyFader    = 1.0f;
	static bool  s_pipboyActive   = false; // driven by pipboyLightOff/pipboyLightOn events

	static RE::TESQuest*  s_explosionReactionQuest = nullptr;
	static bool           s_checkedExplosionMod     = false;
	static bool           s_explosionModFound       = false;

	void UpdatePipboyFader()
	{
		static std::uint64_t lastFrame = 0xFFFFFFFFFFFFFFFF;
		std::uint64_t curFrame = CameraHooks::GetFrameCounter();
		if (curFrame == lastFrame) {
			return;
		}
		lastFrame = curFrame;

		if (!s_checkedExplosionMod) {
			auto* dh = RE::TESDataHandler::GetSingleton();
			if (dh) {
				auto check = [&](const RE::BSTArray<RE::TESFile*>& arr) {
					for (auto* f : arr)
						if (f && _stricmp(f->GetFilename().data(), "ExplosionReactions.esp") == 0)
							return true;
					return false;
				};
				if (check(dh->compiledFileCollection.files) || check(dh->compiledFileCollection.smallFiles)) {
					s_explosionModFound = true;
					auto& quests = dh->GetFormArray<RE::TESQuest>();
					auto* vm = RE::GameVM::GetSingleton();
					auto* bvm = vm ? vm->GetVM().get() : nullptr;
					if (bvm) {
						for (auto* q : quests) {
							if (!q) continue;
							std::uint64_t handle = vm->handlePolicy.GetHandleForObject(static_cast<std::uint32_t>(RE::TESQuest::FORM_ID), q);
							RE::BSTSmartPointer<RE::BSScript::Object> scriptObj;
							if (bvm->FindBoundObject(handle, "Stentorious:ExplosionReactions:Quest", false, scriptObj, false)) {
								s_explosionReactionQuest = q;
								break;
							}
						}
					}
				}
			}
			s_checkedExplosionMod = true;
		}

		bool explosionActive = false;
		if (s_explosionModFound && s_explosionReactionQuest) {
			auto* vm = RE::GameVM::GetSingleton();
			auto* bvm = vm ? vm->GetVM().get() : nullptr;
			if (bvm) {
				std::uint64_t handle = vm->handlePolicy.GetHandleForObject(static_cast<std::uint32_t>(RE::TESQuest::FORM_ID), s_explosionReactionQuest);
				RE::BSScript::Variable inputLayerVar;
				if (bvm->GetVariableValue(handle, "Stentorious:ExplosionReactions:Quest", 19, inputLayerVar)) {
					if (inputLayerVar.is<RE::BSScript::Object>() && RE::BSScript::get<RE::BSScript::Object>(inputLayerVar) != nullptr) {
						explosionActive = true;
					}
				}
			}
		}

		s_pipboyFader = (s_pipboyActive || explosionActive || AnimEventHook::IsIncapacitated()) ? 0.0f : 1.0f;
	}

	static constexpr float kMaxUpwardZ = 1.0f; // clamps stock clipping through the camera, game units

	// K-scale fracs live with their owning feature (TransitionTuning::ADS/Stance, ProcRecoil, Flinch).
	float GetMovementKMult(float a_penaltyFrac) {
		return MathUtils::LinearPenaltyKMult(MovementScaling::GetSpeedFactor(), a_penaltyFrac);
	}


	float GetEffectiveKScale(InertiaUpdate::SpringType a_type) {
		using namespace MathUtils;

		const float fatigueFactor = FatigueSystem::GetControlFactor(); // shared by every case below
		const float armCond = FatigueSystem::GetArmConditionFactor();
		const float legCond = FatigueSystem::GetLegConditionFactor();
		
		const float strLerp = SpecialScaling::GetStrengthLerp();
		const float agiLerp = SpecialScaling::GetAgilityLerp();
		const float perLerp = SpecialScaling::GetPerceptionLerp(); // shared by Flinch/Explosion cases below
		
		const float weaponLerp = WeightScaling::GetWeaponWeightLerp();
		const float armLerp = WeightScaling::GetArmArmorWeightLerp();
		const float totalLerp = WeightScaling::GetTotalArmorWeightLerp();

		switch (a_type) {
		case InertiaUpdate::SpringType::kADS:
		case InertiaUpdate::SpringType::kADS_Rot:
		{
			// Ground-truth isolation: while any Scaling simulate toggle is on, every other factor reads neutral (0, or 1 for
			// fatigueFactor/armCond). Stacked toggles combine. See ARCHITECTURE.md#ADSTransitions.
			using namespace TransitionTuning::ADS;
			const bool anyScalingSim = kSimWeaponWeightPenalty || kSimArmWeightPenalty || kSimFatiguePenalty ||
				kSimStrBonus || kSimMoveSpeedPenalty || kSimCrouchBonus || kSimPowerArmorBonus ||
				kSimArmConditionPenalty || kSimCombatPressurePenalty;

			const float weaponLerpEff  = SimIsolation::Lerp(kSimWeaponWeightPenalty, anyScalingSim, weaponLerp);
			const float armLerpEff     = SimIsolation::Lerp(kSimArmWeightPenalty, anyScalingSim, armLerp);
			const float strLerpEff     = SimIsolation::Lerp(kSimStrBonus, anyScalingSim, strLerp);
			const float fatigueFactorEff    = SimIsolation::Factor(kSimFatiguePenalty, anyScalingSim, fatigueFactor);
			const float armCondEff     = SimIsolation::Factor(kSimArmConditionPenalty, anyScalingSim, armCond);
			const float speedFactor    = SimIsolation::Lerp(kSimMoveSpeedPenalty, anyScalingSim, MovementScaling::GetSpeedFactor());
			const float crouchBlend    = SimIsolation::Lerp(kSimCrouchBonus, anyScalingSim, MovementScaling::GetCrouchBlend());
			const bool  inPowerArmor   = kSimPowerArmorBonus     || (!anyScalingSim && SpecialScaling::IsInPowerArmor());
			const float combatPressure = SimIsolation::Lerp(kSimCombatPressurePenalty, anyScalingSim, Flinch::GetCombatPressure());

			const float weaponCurve = std::pow(weaponLerpEff, kWeaponWeightCurveExp);
			float weightMult = (1.0f - kWeightPenaltyFrac * weaponCurve) * Lerp(1.0f, 1.0f - kArmWeightPenaltyFrac, armLerpEff);
			float statMult = 1.0f + (kStrBonusFrac * strLerpEff);
			float fatigueMult = 1.0f - kFatiguePenaltyFrac * (1.0f - fatigueFactorEff);
			float armCondMult = 1.0f - kArmConditionPenaltyFrac * (1.0f - armCondEff);
			float moveMult = MathUtils::LinearPenaltyKMult(speedFactor, kMoveSpeedPenaltyFrac);
			float crouchMult = 1.0f + kCrouchBonusFrac * crouchBlend;
			float combatPressureMult = MathUtils::LinearPenaltyKMult(combatPressure, kCombatPressurePenaltyFrac);
			float powerArmorMult = inPowerArmor ? (1.0f + kPowerArmorBonusFrac) : 1.0f;
			return weightMult * statMult * fatigueMult * armCondMult
			     * moveMult * crouchMult * combatPressureMult * powerArmorMult;
		}

		case InertiaUpdate::SpringType::kStance:
		case InertiaUpdate::SpringType::kStance_Rot:
		{
			// Ground-truth isolation, same shape as ADS's. No kWeaponWeightCurveExp here (an erroneous carry-over, removed);
			// weaponLerpEff is linear. See ARCHITECTURE.md#StanceTransitions.
			using namespace TransitionTuning::Stance;
			const bool anyScalingSim = kSimWeaponWeightPenalty || kSimFullArmorWeightPenalty ||
				kSimFatiguePenalty || kSimAgiBonus || kSimMoveSpeedPenalty || kSimPowerArmorBonus ||
				kSimLegConditionPenalty || kSimCombatPressurePenalty;

			const float weaponLerpEff  = SimIsolation::Lerp(kSimWeaponWeightPenalty, anyScalingSim, weaponLerp);
			const float totalLerpEff   = SimIsolation::Lerp(kSimFullArmorWeightPenalty, anyScalingSim, totalLerp);
			const float agiLerpEff     = SimIsolation::Lerp(kSimAgiBonus, anyScalingSim, agiLerp);
			const float fatigueFactorEff    = SimIsolation::Factor(kSimFatiguePenalty, anyScalingSim, fatigueFactor);
			const float legCondEff     = SimIsolation::Factor(kSimLegConditionPenalty, anyScalingSim, legCond);
			const float speedFactorEff = SimIsolation::Lerp(kSimMoveSpeedPenalty, anyScalingSim, MovementScaling::GetSpeedFactor());
			const bool  inPowerArmorEff = kSimPowerArmorBonus || (!anyScalingSim && SpecialScaling::IsInPowerArmor());
			const float combatPressureEff = SimIsolation::Lerp(kSimCombatPressurePenalty, anyScalingSim, Flinch::GetCombatPressure());

			float weightMult = (1.0f - kWeightPenaltyFrac * weaponLerpEff) * Lerp(1.0f, 1.0f - kFullArmorWeightPenaltyFrac, totalLerpEff);
			float statMult = 1.0f + (kAgiBonusFrac * agiLerpEff);
			float fatigueMult = 1.0f - kFatiguePenaltyFrac * (1.0f - fatigueFactorEff);
			float legCondMult = 1.0f - kLegConditionPenaltyFrac * (1.0f - legCondEff);
			float moveMult = MathUtils::LinearPenaltyKMult(speedFactorEff, kMovePenaltyFrac);
			float powerArmorMult = inPowerArmorEff ? (1.0f + kPowerArmorBonusFrac) : 1.0f;
			float combatPressureMult = MathUtils::LinearPenaltyKMult(combatPressureEff, kCombatPressurePenaltyFrac);
			return weightMult * statMult * fatigueMult * legCondMult * moveMult * powerArmorMult * combatPressureMult;
		}

		case InertiaUpdate::SpringType::kRecoil_Rot:
		case InertiaUpdate::SpringType::kRecoil_Trans:
			return ProcRecoil::GetStiffnessMults().Total(); // isolation lives with the tunables

		case InertiaUpdate::SpringType::kFlinch_Rot:
		case InertiaUpdate::SpringType::kFlinch_Trans:
		{
			// Ground-truth isolation, same shape as ADS's — see ARCHITECTURE.md#Flinch.
			const bool anyScalingSim = Flinch::kSimFlinchWeightPenalty || Flinch::kSimFlinchArmArmorWeightPenalty ||
				Flinch::kSimFlinchFatiguePenalty || Flinch::kSimFlinchPerceptionBonus || Flinch::kSimFlinchMovePenalty ||
				Flinch::kSimFlinchCrouchBonus || Flinch::kSimFlinchPowerArmorBonus || Flinch::kSimFlinchArmConditionPenalty;

			const float weaponLerpEff  = SimIsolation::Lerp(Flinch::kSimFlinchWeightPenalty, anyScalingSim, weaponLerp);
			const float armLerpEff     = SimIsolation::Lerp(Flinch::kSimFlinchArmArmorWeightPenalty, anyScalingSim, armLerp);
			const float perLerpEff     = SimIsolation::Lerp(Flinch::kSimFlinchPerceptionBonus, anyScalingSim, perLerp);
			const float fatigueFactorEff = SimIsolation::Factor(Flinch::kSimFlinchFatiguePenalty, anyScalingSim, fatigueFactor);
			const float armCondEff     = SimIsolation::Factor(Flinch::kSimFlinchArmConditionPenalty, anyScalingSim, armCond);
			const float speedFactor    = SimIsolation::Lerp(Flinch::kSimFlinchMovePenalty, anyScalingSim, MovementScaling::GetSpeedFactor());
			const float crouchBlend    = SimIsolation::Lerp(Flinch::kSimFlinchCrouchBonus, anyScalingSim, MovementScaling::GetCrouchBlend());
			const bool  inPowerArmor   = Flinch::kSimFlinchPowerArmorBonus  || (!anyScalingSim && SpecialScaling::IsInPowerArmor());

			const float flinchWeaponCurve = std::pow(weaponLerpEff, Flinch::kWeaponWeightCurveExp);
			float weightMult = (1.0f - Flinch::kFlinch_WeightPenaltyFrac * flinchWeaponCurve)
			                 * Lerp(1.0f, 1.0f - Flinch::kFlinch_ArmArmorWeightPenaltyFrac, armLerpEff);
			float perceptionMult = 1.0f + Flinch::kFlinch_PerceptionBonusFrac_Max * perLerpEff;
			float armCondMult = 1.0f - Flinch::kFlinch_ArmConditionPenaltyFrac * (1.0f - armCondEff);
			float fatigueMult = 1.0f - Flinch::kFlinch_FatiguePenaltyFrac * (1.0f - fatigueFactorEff);
			float moveMult = MathUtils::LinearPenaltyKMult(speedFactor, Flinch::kFlinch_MovePenaltyFrac);
			float crouchMult = 1.0f + Flinch::kFlinch_CrouchBonusFrac * crouchBlend;
			float powerArmorMult = inPowerArmor ? (1.0f + Flinch::kFlinch_PowerArmorBonusFrac) : 1.0f;
			return weightMult * perceptionMult * armCondMult * fatigueMult * moveMult * crouchMult * powerArmorMult;
		}

		case InertiaUpdate::SpringType::kExplosion_Rot:
		case InertiaUpdate::SpringType::kExplosion_Trans:
		{
			// Ground-truth isolation, same shape as Flinch's above — see ARCHITECTURE.md#Flinch.
			const bool anyScalingSim = Flinch::kSimExplosionWeightPenalty || Flinch::kSimExplosionArmArmorWeightPenalty ||
				Flinch::kSimExplosionFatiguePenalty || Flinch::kSimExplosionPerceptionBonus || Flinch::kSimExplosionMovePenalty ||
				Flinch::kSimExplosionCrouchBonus || Flinch::kSimExplosionPowerArmorBonus || Flinch::kSimExplosionArmConditionPenalty;

			const float weaponLerpEff  = SimIsolation::Lerp(Flinch::kSimExplosionWeightPenalty, anyScalingSim, weaponLerp);
			const float armLerpEff     = SimIsolation::Lerp(Flinch::kSimExplosionArmArmorWeightPenalty, anyScalingSim, armLerp);
			const float perLerpEff     = SimIsolation::Lerp(Flinch::kSimExplosionPerceptionBonus, anyScalingSim, perLerp);
			const float fatigueFactorEff = SimIsolation::Factor(Flinch::kSimExplosionFatiguePenalty, anyScalingSim, fatigueFactor);
			const float armCondEff     = SimIsolation::Factor(Flinch::kSimExplosionArmConditionPenalty, anyScalingSim, armCond);
			const float speedFactor    = SimIsolation::Lerp(Flinch::kSimExplosionMovePenalty, anyScalingSim, MovementScaling::GetSpeedFactor());
			const float crouchBlend    = SimIsolation::Lerp(Flinch::kSimExplosionCrouchBonus, anyScalingSim, MovementScaling::GetCrouchBlend());
			const bool  inPowerArmor   = Flinch::kSimExplosionPowerArmorBonus  || (!anyScalingSim && SpecialScaling::IsInPowerArmor());

			const float explosionWeaponCurve = std::pow(weaponLerpEff, Flinch::kWeaponWeightCurveExp);
			float weightMult = (1.0f - Flinch::kExplosion_WeightPenaltyFrac * explosionWeaponCurve)
			                 * Lerp(1.0f, 1.0f - Flinch::kExplosion_ArmArmorWeightPenaltyFrac, armLerpEff);
			float perceptionMult = 1.0f + Flinch::kExplosion_PerceptionBonusFrac_Max * perLerpEff;
			float armCondMult = 1.0f - Flinch::kExplosion_ArmConditionPenaltyFrac * (1.0f - armCondEff);
			float fatigueMult = 1.0f - Flinch::kExplosion_FatiguePenaltyFrac * (1.0f - fatigueFactorEff);
			float moveMult = MathUtils::LinearPenaltyKMult(speedFactor, Flinch::kExplosion_MovePenaltyFrac);
			float crouchMult = 1.0f + Flinch::kExplosion_CrouchBonusFrac * crouchBlend;
			float powerArmorMult = inPowerArmor ? (1.0f + Flinch::kExplosion_PowerArmorBonusFrac) : 1.0f;
			return weightMult * perceptionMult * armCondMult * fatigueMult * moveMult * crouchMult * powerArmorMult;
		}

		default:
			return 1.0f;
		}
	}

	static RE::NiPoint3 s_proceduralSwayTrans{ 0.f, 0.f, 0.f };
	static RE::NiMatrix3 s_proceduralSwayRot;
	static RE::NiPoint3  s_translationOscillatorTrans{ 0.f, 0.f, 0.f };
	static RE::NiMatrix3 s_translationOscillatorRot;
	static RE::NiPoint3  s_instabilityOscTrans{ 0.f, 0.f, 0.f };
	static RE::NiMatrix3 s_instabilityOscRot;
	static RE::NiMatrix3 s_fidgetBlipRot;

	void ResolveSpring(InertiaUpdate::SpringType type, SpringState*& stateOut, InertiaUpdate::SpringParams*& paramsOut)
	{
		switch (type)
		{
		case InertiaUpdate::SpringType::kADS:
			stateOut = &s_adsState;
			paramsOut = &s_adsParams;
			break;
		case InertiaUpdate::SpringType::kADS_Rot:
			stateOut = &s_adsRotState;
			paramsOut = &s_adsRotParams;
			break;
		case InertiaUpdate::SpringType::kRecoil_Rot:
			stateOut = &s_recoilRotState;
			paramsOut = &s_recoilRotParams;
			break;
		case InertiaUpdate::SpringType::kRecoil_Trans:
			stateOut = &s_recoilTransState;
			paramsOut = &s_recoilTransParams;
			break;
		case InertiaUpdate::SpringType::kStance:
			stateOut = &s_stanceState;
			paramsOut = &s_stanceParams;
			break;
		case InertiaUpdate::SpringType::kStance_Rot:
			stateOut = &s_stanceRotState;
			paramsOut = &s_stanceRotParams;
			break;
		case InertiaUpdate::SpringType::kFlinch_Rot:
			stateOut = &s_flinchRotState;
			paramsOut = &s_flinchRotParams;
			break;
		case InertiaUpdate::SpringType::kFlinch_Trans:
			stateOut = &s_flinchTransState;
			paramsOut = &s_flinchTransParams;
			break;
		case InertiaUpdate::SpringType::kExplosion_Rot:
			stateOut = &s_explosionRotState;
			paramsOut = &s_explosionRotParams;
			break;
		case InertiaUpdate::SpringType::kExplosion_Trans:
			stateOut = &s_explosionTransState;
			paramsOut = &s_explosionTransParams;
			break;
		default:
			stateOut = nullptr;
			paramsOut = nullptr;
			break;
		}
	}

	void IntegrateStep(SpringState& st, float effectiveK, float effectiveC, float maxOffset, float maxSpeed, float dragCoeff, float stepDt)
	{
		MathUtils::SpringVelocityStep(st.offset, st.velocity, effectiveK, effectiveC, stepDt, dragCoeff);
		st.velocity = MathUtils::ClampLen(st.velocity, maxSpeed);

		MathUtils::SpringPositionStep(st.offset, st.velocity, stepDt);
		st.offset = MathUtils::ClampLen(st.offset, maxOffset);
	}

	void TickSpring(SpringState& st, const InertiaUpdate::SpringParams& params, float kScale, float dtClamped)
	{
		if (&st == &s_stanceState || &st == &s_stanceRotState) return; // updated via UpdateStanceFollower

		if (st.hasPending) {
			st.velocity.x += st.pendingImpulse.x;
			st.velocity.y += st.pendingImpulse.y;
			st.velocity.z += st.pendingImpulse.z;
			st.velocity = MathUtils::ClampLen(st.velocity, params.maxSpeed);
			st.pendingImpulse = { 0.f, 0.f, 0.f };
			st.hasPending = false;
		}

		if (st.IsIdle()) return;

		const float effectiveK = params.stiffness * kScale;
		const float effectiveC = 2.0f * params.dampingMult * std::sqrt(effectiveK);
		const float dragCoeff = 0.0f;

		MathUtils::ExecuteSubsteps(dtClamped, [&](float stepDt) {
			IntegrateStep(st, effectiveK, effectiveC, params.maxOffset, params.maxSpeed, dragCoeff, stepDt);
		});
	}

	inline float GetEngineDeltaTime() {
		static REL::Relocation<float*> s_deltaTime(REL::ID(1013228));
		return *s_deltaTime;
	}

	// Set from the menu thread, consumed on the game thread at the top of DoUpdate.
	std::atomic<bool> s_fullResetRequested{ false };

	// Written before a menu-requested reset, so it captures the state the player is seeing.
	void LogSnapshot()
	{
		using PoseGuard::Format;
		F4SE::log::info("[Snapshot] begin v{}.{}.{} dt={}", Plugin::Version[0], Plugin::Version[1], Plugin::Version[2],
			GetEngineDeltaTime());
		F4SE::log::info("[Snapshot] weaponDrawn={} melee={} ads={} incapacitated={} pipboy={} cqb={} sprint={} reloadHold={}",
			AnimEventHook::IsWeaponDrawn(), AnimEventHook::IsMeleeEquipped(), RaiseSuppression::IsADSActive(),
			AnimEventHook::IsIncapacitated(), s_pipboyActive, CQBAiming::IsActive(), SprintTransition::IsTracking(),
			ReloadADSHold::IsActive());
		if (const auto* cam = RE::PlayerCamera::GetSingleton()) {
			F4SE::log::info("[Snapshot] fovAdjust current={} target={} adjustFOV={} cameraState={}",
				cam->fovAdjustCurrent, cam->fovAdjustTarget, cam->adjustFOV,
				cam->currentState ? static_cast<int>(cam->currentState->id.get()) : -1);
		}

		const std::pair<const char*, const SpringState*> springs[] = {
			{ "ads", &s_adsState }, { "adsRot", &s_adsRotState }, { "recoilRot", &s_recoilRotState },
			{ "recoilTrans", &s_recoilTransState }, { "stance", &s_stanceState }, { "stanceRot", &s_stanceRotState },
			{ "sprint", &s_sprintState }, { "sprintRot", &s_sprintRotState }, { "reloadHold", &s_reloadHoldState },
			{ "reloadHoldRot", &s_reloadHoldRotState }, { "flinchRot", &s_flinchRotState },
			{ "flinchTrans", &s_flinchTransState }, { "explosionRot", &s_explosionRotState },
			{ "explosionTrans", &s_explosionTransState },
		};
		for (const auto& [name, state] : springs) {
			F4SE::log::info("[Snapshot] spring {} offset={} velocity={}", name, Format(state->offset), Format(state->velocity));
		}

		F4SE::log::info("[Snapshot] sway={} instability={} oscillator={} pipboyFader={:.3f}", Format(s_proceduralSwayTrans),
			Format(s_instabilityOscTrans), Format(s_translationOscillatorTrans), s_pipboyFader);
		CameraHooks::LogPoseSnapshot();
		F4SE::log::info("[Snapshot] end");
	}

	void PerformFullReset()
	{
		InertiaUpdate::ResetSpring(); // includes the stance spring, unlike ResetWeaponSprings
		ReloadADSHold::Reset();
		CQBAiming::Reset();
		SprintTransition::Reset();
		SprintSpeedModulation::Reset();
		ProximityBrace::Reset();
		WeaponDrift::Reset();
		LeanPositioning::Reset();
		ProcRecoil::ResetAccumulation();
		CameraHooks::ResetTrackingState();
		FireDeviationHook::Reset();
		WeightScaling::ForceRefresh();
		AttachmentScaling::ForceRefresh();
		F4SE::log::info("InertiaUpdate: full mod reset performed");
	}

	// Hands everything the mod holds in the game back to vanilla. See ARCHITECTURE.md#Misc.
	void ShutDownSystems()
	{
		Misc::ClearSimulateToggles();
		if (RelaxedLower::IsActive()) {
			RelaxedLower::Toggle(); // raises the weapon
		}
		ClipSpeed::Shutdown();
		FovSmoothing::Release(); // before the reset, which re-seeds its target from the camera
		FatigueSystem::Release();
		LoweringBlock::Restore();
		PerformFullReset();
		VignetteOverlay::UpdateAlpha(0.0f);
		F4SE::log::info("InertiaUpdate: mod disabled");
	}

	void DoUpdate()
	{
		if (s_fullResetRequested.exchange(false)) {
			if (PoseGuard::ConsumeSnapshotRequest()) {
				LogSnapshot();
			}
			PerformFullReset();
		}

		static bool s_wasEnabled = true;
		const bool enabled = Misc::kModEnabled;
		if (enabled != s_wasEnabled) {
			s_wasEnabled = enabled;
			if (enabled) {
				PerformFullReset();
			} else {
				ShutDownSystems();
			}
		}
		if (!enabled) return;

		const float dt = GetEngineDeltaTime();

		const float dtClamped = std::clamp(dt, 0.001f, 0.1f);

		LimbPainOverride::Tick(); // before any consumer of FatigueSystem's arm/leg getters (ClipSpeed is earliest)
		ClipSpeed::Tick(dtClamped);
		ReloadADSHold::TickSimulation(dtClamped);

		auto* player = RE::PlayerCharacter::GetSingleton();

		UpdatePipboyFader();

		// Safety net for engine-driven sheathes that bypass weaponSheathe.
		if (!s_pipboyActive && player &&
			player->weaponState == RE::WEAPON_STATE::kSheathed &&
			AnimEventHook::IsWeaponDrawn()) {
			FatigueSystem::SetADS(false);
			RaiseSuppression::SetADS(false);
			InertiaUpdate::ResetWeaponSprings();
			AnimEventHook::SetWeaponDrawn(false);
			WeightScaling::ForceRefresh();
			AttachmentScaling::ForceRefresh();
		}

		AnimEventHook::TickStuckADSWatchdog(dtClamped);

		WeightScaling::Tick();
		AttachmentScaling::Tick();
		SpecialScaling::Update();
		MovementScaling::Tick(player, dtClamped);

		FatigueSystem::Tick(dtClamped);

		WetShiver::Tick(dtClamped); // camera-independent; after SpecialScaling::Update() for fresh PA/Endurance

		const auto* playerCam = RE::PlayerCamera::GetSingleton();
		if (playerCam && playerCam->currentState &&
			playerCam->currentState->id == RE::CameraStates::kFirstPerson) {

			// Simulate toggles (via kSimHoldAim) bypass kEnabled, like AdrenalineJitter, so motion previews with the feature off.
			// Otherwise pin the offset at zero so a displaced spring settles instead of freezing.
			if (TransitionTuning::ADS::kEnabled.value || TransitionTuning::ADS::kSimHoldAim.value) {
				TickSpring(s_adsState, s_adsParams, GetEffectiveKScale(InertiaUpdate::SpringType::kADS), dtClamped);
				TickSpring(s_adsRotState, s_adsRotParams, GetEffectiveKScale(InertiaUpdate::SpringType::kADS_Rot), dtClamped);
			} else {
				s_adsState.Reset();
				s_adsRotState.Reset();
			}
			TickSpring(s_recoilRotState, s_recoilRotParams, GetEffectiveKScale(InertiaUpdate::SpringType::kRecoil_Rot), dtClamped);
			TickSpring(s_recoilTransState, s_recoilTransParams, GetEffectiveKScale(InertiaUpdate::SpringType::kRecoil_Trans), dtClamped);
			TickSpring(s_flinchRotState, s_flinchRotParams, GetEffectiveKScale(InertiaUpdate::SpringType::kFlinch_Rot), dtClamped);
			TickSpring(s_flinchTransState, s_flinchTransParams, GetEffectiveKScale(InertiaUpdate::SpringType::kFlinch_Trans), dtClamped);
			TickSpring(s_explosionRotState, s_explosionRotParams, GetEffectiveKScale(InertiaUpdate::SpringType::kExplosion_Rot), dtClamped);
			TickSpring(s_explosionTransState, s_explosionTransParams, GetEffectiveKScale(InertiaUpdate::SpringType::kExplosion_Trans), dtClamped);

			AdrenalineJitter::Tick(dtClamped);
			StrafeRoll::Tick(dtClamped);
			Flinch::Tick(dtClamped);

			// Ticked unconditionally (active for melee too) — ADS fades just settle to hip-fire amplitude unarmed.
			WeaponDrift::Tick(dtClamped, s_translationOscillatorTrans, s_translationOscillatorRot);
			LeanPositioning::Tick(dtClamped);
			LookInertia::Tick(dtClamped);

			if (!AnimEventHook::IsMeleeEquipped()) {
				RaiseSuppression::Tick(dtClamped);
				FatigueOscillator::Tick(dtClamped, s_proceduralSwayTrans, s_proceduralSwayRot);
				InstabilityLayer::Tick(dtClamped);
				InstabilityLayer::GetOscillationTransform(s_instabilityOscTrans, s_instabilityOscRot);
				Fidgets::Tick(dtClamped);
				Fidgets::GetBlipRotation(s_fidgetBlipRot);
				SpeedLower::Tick(dtClamped);
				WaterRaise::Tick(dtClamped);
				PitchLeveling::Tick(dtClamped);
				CrouchLower::Tick(dtClamped);
				CQBAiming::Tick(dtClamped);
				RelaxedLower::Tick(dtClamped);
				ProximityLower::Tick(dtClamped);
				ProximityBrace::Tick(dtClamped);
				LoweringBlock::Tick(dtClamped);
				ProcRecoil::Tick(dtClamped);
				JumpImpulse::Tick(dtClamped);
			}
		}
	}

	class InertiaUpdateHandler : public RE::PlayerInputHandler
	{
	public:
		explicit InertiaUpdateHandler(RE::PlayerControlsData& a_data) :
			RE::PlayerInputHandler(a_data)
		{
		}

		bool ShouldHandleEvent(const RE::InputEvent* a_event) override
		{
			if (a_event->eventType != RE::INPUT_EVENT_TYPE::kButton) {
				return false;
			}
			const auto* buttonEvent = static_cast<const RE::ButtonEvent*>(a_event);

			// Hotkeys are keyboard or mouse-button codes, -1 = unbound; HotkeyBinding never matches -1 (some synthetic
			// events use it). See ARCHITECTURE.md#CQBAiming.
			return HotkeyBinding::MatchesEvent(buttonEvent, RelaxedLower::kHotkeyCode) ||
			       HotkeyBinding::MatchesEvent(buttonEvent, CQBAiming::kHotkeyCode);
		}

		void HandleEvent(const RE::ButtonEvent* a_event) override
		{
			if (!Misc::kModEnabled || !a_event->JustPressed()) {
				return;
			}

			const bool isCQBHotkeyEvent = HotkeyBinding::MatchesEvent(a_event, CQBAiming::kHotkeyCode);
			if (isCQBHotkeyEvent) {
				// Logs the mouse idCode numbering (0=Left, 1=Right, 2=Middle, 3=X1, 4=X2; inferred from MagnaScopes) so a silent mouse
				// hotkey is diagnosable from the F4SE log. See ARCHITECTURE.md#CQBAiming.
				if (a_event->device == RE::INPUT_DEVICE::kMouse) {
					F4SE::log::debug("CQBAiming: mouse hotkey fired, idCode={}", a_event->idCode);
				}
				// Modifier check reads live physical state (GetAsyncKeyState); see CQBAiming::IsModifierHeld.
				if (CQBAiming::IsModifierHeld()) {
					CQBAiming::Toggle();
				}
				return;
			}

			// Only RelaxedLower's own hotkey can reach here now (ShouldHandleEvent filters to the two).
			if (!HotkeyBinding::MatchesEvent(a_event, RelaxedLower::kHotkeyCode) ||
				!HotkeyBinding::IsModifierHeld(RelaxedLower::kHotkeyModifierCode)) {
				return;
			}
			const bool wouldGunDown = !RelaxedLower::IsActive();
			if (wouldGunDown && WaterRaise::GetRaiseFactor() > WaterRaise::kInputBlockThreshold) {
				return;  // WaterRaise dominance: refuse to manually lower the weapon into water
			}
			RelaxedLower::Toggle();
		}

		void PerFrameUpdate() override { DoUpdate(); }
	};

	// Intentional leak: persists for the lifetime of the application.
	static InertiaUpdateHandler* s_handler{ nullptr };
}

// Public API

void InertiaUpdate::Install()
{
	if (s_handler) return;

	auto* pc = RE::PlayerControls::GetSingleton();
	if (!pc) return;

	s_adsState.Reset();
	s_adsRotState.Reset();
	s_recoilRotState.Reset();
	s_recoilTransState.Reset();
	s_stanceState.Reset();
	s_stanceRotState.Reset();
	s_sprintState.Reset();
	s_sprintRotState.Reset();
	s_reloadHoldState.Reset();
	s_reloadHoldRotState.Reset();
	s_flinchRotState.Reset();
	s_flinchTransState.Reset();
	s_explosionRotState.Reset();
	s_explosionTransState.Reset();

	s_proceduralSwayRot.MakeIdentity();
	s_instabilityOscRot.MakeIdentity();
	s_fidgetBlipRot.MakeIdentity();

	s_handler = new InertiaUpdateHandler(pc->data);
	pc->RegisterHandler(s_handler);
}

void InertiaUpdate::SetSpringParams(SpringType type, const SpringParams& params)
{
	SpringState* st = nullptr;
	SpringParams* pm = nullptr;
	ResolveSpring(type, st, pm);
	if (pm) *pm = params;
}

InertiaUpdate::SpringParams InertiaUpdate::GetSpringParams(SpringType type)
{
	SpringState* st = nullptr;
	SpringParams* pm = nullptr;
	ResolveSpring(type, st, pm);
	return pm ? *pm : SpringParams{};
}

void InertiaUpdate::ApplyImpulse(float x, float y, float z, SpringType type)
{
	SpringState* st = nullptr;
	SpringParams* pm = nullptr;
	ResolveSpring(type, st, pm);

	// Recoil/Flinch/Explosion — the only SpringTypes ApplyImpulse is ever called with — apply
	// their own weight/SPECIAL/crouch scaling before calling here.
	st->velocity.x += x;
	st->velocity.y += y;
	st->velocity.z += z;
	st->velocity = MathUtils::ClampLen(st->velocity, pm->maxSpeed);
}

void InertiaUpdate::UpdateStanceFollower(const RE::NiPoint3& a_transDelta, const RE::NiPoint3& a_rotDelta, float a_dt, RE::NiPoint3& a_outTrans, RE::NiPoint3& a_outRot)
{
	UpdatePipboyFader();
	const float dtClamped = std::clamp(a_dt, 0.001f, 0.1f);

	// kEnabled gate, bypassed by Hold Crouch like ADS::kEnabled. Pinned at zero, not skipped, so a displaced spring
	// settles. See ARCHITECTURE.md#StanceTransitions.
	if (!TransitionTuning::Stance::kEnabled.value && !TransitionTuning::Stance::kSimHoldCrouch.value) {
		s_stanceState.Reset();
		s_stanceRotState.Reset();
		a_outTrans = { 0.f, 0.f, 0.f };
		a_outRot   = { 0.f, 0.f, 0.f };
		return;
	}

	// Caller is responsible for a_transDelta/a_rotDelta being stance-only.
	s_stanceState.offset.x -= a_transDelta.x;
	s_stanceState.offset.y -= a_transDelta.y;
	s_stanceState.offset.z -= a_transDelta.z;
	s_stanceState.offset = MathUtils::ClampLen(s_stanceState.offset, s_stanceParams.maxOffset);

	s_stanceRotState.offset.x -= a_rotDelta.x;
	s_stanceRotState.offset.y -= a_rotDelta.y;
	s_stanceRotState.offset.z -= a_rotDelta.z;
	s_stanceRotState.offset = MathUtils::ClampLen(s_stanceRotState.offset, s_stanceRotParams.maxOffset);

	const float kScale = GetEffectiveKScale(InertiaUpdate::SpringType::kStance);

	const float effectiveK = s_stanceParams.stiffness * kScale;
	const float effectiveC = 2.0f * s_stanceParams.dampingMult * std::sqrt(effectiveK);

	const float effectiveKRot = s_stanceRotParams.stiffness * kScale;
	const float effectiveCRot = 2.0f * s_stanceRotParams.dampingMult * std::sqrt(effectiveKRot);

	MathUtils::ExecuteSubsteps(dtClamped, [&](float stepDt) {
		IntegrateStep(s_stanceState, effectiveK, effectiveC, s_stanceParams.maxOffset, s_stanceParams.maxSpeed, 0.0f, stepDt);
		IntegrateStep(s_stanceRotState, effectiveKRot, effectiveCRot, s_stanceRotParams.maxOffset, s_stanceRotParams.maxSpeed, 0.0f, stepDt);
	});

	a_outTrans = {
		s_stanceState.offset.x * s_pipboyFader,
		s_stanceState.offset.y * s_pipboyFader,
		s_stanceState.offset.z * s_pipboyFader
	};
	a_outRot = {
		s_stanceRotState.offset.x * s_pipboyFader,
		s_stanceRotState.offset.y * s_pipboyFader,
		s_stanceRotState.offset.z * s_pipboyFader
	};
}

void InertiaUpdate::ResetStanceFollower()
{
	s_stanceState.Reset();
	s_stanceRotState.Reset();
}

void InertiaUpdate::SetSprintOffset(const RE::NiPoint3& a_transOffset, const RE::NiPoint3& a_rotOffset)
{
	s_sprintState.offset      = a_transOffset;
	s_sprintRotState.offset   = a_rotOffset;
	s_sprintState.velocity    = { 0.f, 0.f, 0.f };
	s_sprintRotState.velocity = { 0.f, 0.f, 0.f };
}

void InertiaUpdate::ResetSprintFollower()
{
	s_sprintState.Reset();
	s_sprintRotState.Reset();
}

void InertiaUpdate::GetSprintFollowerState(RE::NiPoint3& a_transOffset, RE::NiPoint3& a_rotOffset,
	RE::NiPoint3& a_transVel, RE::NiPoint3& a_rotVel)
{
	a_transOffset = s_sprintState.offset;
	a_rotOffset   = s_sprintRotState.offset;
	a_transVel    = s_sprintState.velocity;
	a_rotVel      = s_sprintRotState.velocity;
}

void InertiaUpdate::GetSprintRotation(RE::NiMatrix3& a_out)
{
	UpdatePipboyFader();
	a_out = MathUtils::GetCameraRotationMatrix(
		s_sprintRotState.offset.x * s_pipboyFader,
		s_sprintRotState.offset.y * s_pipboyFader,
		s_sprintRotState.offset.z * s_pipboyFader);
}

void InertiaUpdate::SetReloadHoldOffset(const RE::NiPoint3& a_transOffset, const RE::NiPoint3& a_rotOffset)
{
	s_reloadHoldState.offset      = a_transOffset;
	s_reloadHoldRotState.offset   = a_rotOffset;
	s_reloadHoldState.velocity    = { 0.f, 0.f, 0.f };
	s_reloadHoldRotState.velocity = { 0.f, 0.f, 0.f };
}

void InertiaUpdate::ResetReloadHoldFollower()
{
	s_reloadHoldState.Reset();
	s_reloadHoldRotState.Reset();
}

void InertiaUpdate::GetReloadHoldFollowerState(RE::NiPoint3& a_transOffset, RE::NiPoint3& a_rotOffset,
	RE::NiPoint3& a_transVel, RE::NiPoint3& a_rotVel)
{
	a_transOffset = s_reloadHoldState.offset;
	a_rotOffset   = s_reloadHoldRotState.offset;
	a_transVel    = s_reloadHoldState.velocity;
	a_rotVel      = s_reloadHoldRotState.velocity;
}

void InertiaUpdate::GetReloadHoldRotation(RE::NiMatrix3& a_out)
{
	UpdatePipboyFader();
	a_out = MathUtils::GetCameraRotationMatrix(
		s_reloadHoldRotState.offset.x * s_pipboyFader,
		s_reloadHoldRotState.offset.y * s_pipboyFader,
		s_reloadHoldRotState.offset.z * s_pipboyFader);
}

void InertiaUpdate::GetProceduralTransform(RE::NiPoint3& a_translate, RE::NiMatrix3& a_rotate)
{
	UpdatePipboyFader();
	// kRecoil_Rot is handled in ComputeOrbitedRotationNoJitter — only Trans (auto-fire kick) here.
	RE::NiPoint3 combined = {
		s_recoilTransState.offset.x + s_flinchTransState.offset.x + s_explosionTransState.offset.x,
		s_recoilTransState.offset.y + s_flinchTransState.offset.y + s_explosionTransState.offset.y,
		s_recoilTransState.offset.z + s_flinchTransState.offset.z + s_explosionTransState.offset.z
	};

	// Rotation out-params below discarded into dummyRot — GetOrbitedRotation recomputes them via
	// the same idempotent calls. See ARCHITECTURE.md#InertiaUpdate.
	RE::NiMatrix3 dummyRot;
	dummyRot.MakeIdentity();

	RE::NiPoint3 lowerTrans = { 0.f, 0.f, 0.f };
	SpeedLower::GetNodeContribution(lowerTrans, dummyRot);

	RE::NiPoint3 crouchTrans = { 0.f, 0.f, 0.f };
	CrouchLower::GetNodeContribution(crouchTrans, dummyRot);

	RE::NiPoint3 strafeTrans = { 0.f, 0.f, 0.f };
	RE::NiMatrix3 strafeLegacyRot;
	strafeLegacyRot.MakeIdentity();
	StrafeRoll::GetNodeContribution(strafeTrans, dummyRot, strafeLegacyRot);

	RE::NiPoint3 proximityTrans = { 0.0f, 0.0f, 0.0f };
	ProximityLower::GetNodeContribution(proximityTrans, dummyRot);

	RE::NiPoint3 relaxedTrans = { 0.0f, 0.0f, 0.0f };
	RE::NiMatrix3 relaxedRot;
	relaxedRot.MakeIdentity();
	RelaxedLower::GetNodeContribution(relaxedTrans, relaxedRot);

	RE::NiPoint3 jumpTrans = { 0.0f, 0.0f, 0.0f };
	JumpImpulse::GetNodeContribution(jumpTrans, dummyRot);

	RE::NiPoint3 leanTrans = { 0.0f, 0.0f, 0.0f };
	LeanPositioning::GetNodeContribution(leanTrans, dummyRot);

	RE::NiPoint3 lookInertiaTrans = { 0.0f, 0.0f, 0.0f };
	LookInertia::GetNodeContribution(lookInertiaTrans, dummyRot);

	RE::NiPoint3 waterRaiseTrans = { 0.0f, 0.0f, 0.0f };
	WaterRaise::GetNodeContribution(waterRaiseTrans, dummyRot);

	// CQB's rotation lives in CameraHooks.cpp's HookedMove1stPersonToOrigin instead.
	RE::NiPoint3 cqbTrans = { 0.0f, 0.0f, 0.0f };
	CQBAiming::GetNodeContribution(cqbTrans, dummyRot);

	lowerTrans.x += crouchTrans.x + strafeTrans.x + proximityTrans.x + jumpTrans.x + leanTrans.x + lookInertiaTrans.x;
	lowerTrans.y += crouchTrans.y + strafeTrans.y + proximityTrans.y + jumpTrans.y + leanTrans.y + lookInertiaTrans.y;
	lowerTrans.z += crouchTrans.z + strafeTrans.z + proximityTrans.z + jumpTrans.z + leanTrans.z + lookInertiaTrans.z;

	RE::NiPoint3  jitterTrans;
	AdrenalineJitter::GetContribution(jitterTrans, dummyRot); // rotate orbits — GetOrbitedRotation

	a_translate = {
		(combined.x + s_proceduralSwayTrans.x + s_instabilityOscTrans.x + lowerTrans.x + jitterTrans.x) * s_pipboyFader,
		(combined.y + s_proceduralSwayTrans.y + s_instabilityOscTrans.y + lowerTrans.y + jitterTrans.y) * s_pipboyFader,
		(combined.z + s_proceduralSwayTrans.z + s_instabilityOscTrans.z + lowerTrans.z + jitterTrans.z) * s_pipboyFader
	};

	a_translate.z = std::min(a_translate.z, kMaxUpwardZ);

	// Sprint/reload-hold/CQB/WaterRaise added AFTER the clamp — deliberate stance offsets, not
	// spring artifacts the clamp is meant to catch.
	a_translate.x += s_sprintState.offset.x * s_pipboyFader;
	a_translate.y += s_sprintState.offset.y * s_pipboyFader;
	a_translate.z += s_sprintState.offset.z * s_pipboyFader;

	a_translate.x += s_reloadHoldState.offset.x * s_pipboyFader;
	a_translate.y += s_reloadHoldState.offset.y * s_pipboyFader;
	a_translate.z += s_reloadHoldState.offset.z * s_pipboyFader;

	a_translate.x += cqbTrans.x * s_pipboyFader;
	a_translate.y += cqbTrans.y * s_pipboyFader;
	a_translate.z += cqbTrans.z * s_pipboyFader;

	a_translate.x += waterRaiseTrans.x * s_pipboyFader;
	a_translate.y += waterRaiseTrans.y * s_pipboyFader;
	a_translate.z += waterRaiseTrans.z * s_pipboyFader;

	// Last, so its Z bypasses the upward-Z clamp.
	a_translate.x += s_translationOscillatorTrans.x * s_pipboyFader;
	a_translate.y += s_translationOscillatorTrans.y * s_pipboyFader;
	a_translate.z += s_translationOscillatorTrans.z * s_pipboyFader;

	// CQB translate deliberately NOT rotated by cqbRot here — see ARCHITECTURE.md#InertiaUpdate.

	// ADS uses AccumulateAnimationDelta's -= convention; RelaxedLower's is +cumulative, so negate
	// ADS to match.
	RE::NiMatrix3 adsRot = MathUtils::GetCameraRotationMatrix(
		-s_adsRotState.offset.x, -s_adsRotState.offset.y, -s_adsRotState.offset.z);

	// cqbRot deliberately NOT composed here — lives in CameraHooks.cpp's HookedMove1stPersonToOrigin
	// (origRotWithCqb); don't re-add it here without removing it there, or it double-counts.
	a_rotate = MathUtils::MatMul(strafeLegacyRot, MathUtils::MatMul(relaxedRot, adsRot));

	if (s_pipboyFader < 0.999f) {
		a_rotate.MakeIdentity();
	}
}

namespace
{
	// Every orbited source EXCEPT AdrenalineJitter (composed separately by GetOrbitedRotation) and
	// ADS rotation (legacy path). See ARCHITECTURE.md#InertiaUpdate.
	void ComputeOrbitedRotationNoJitter(RE::NiMatrix3& a_rotate)
	{
	// x=Pitch, y=Yaw, z=Roll (recoil doesn't use Roll). Trans (auto-fire kick) is in GetProceduralTransform.
	float recoilPitch = s_recoilRotState.offset.x * ProcRecoil::GetRotRadiansPerUnit();
	float recoilYaw   = s_recoilRotState.offset.y * ProcRecoil::GetRotRadiansPerUnit();
	RE::NiMatrix3 recoilRot = MathUtils::GetCameraRotationMatrix(0.f, recoilPitch, recoilYaw);

	float flinchRoll  = s_flinchRotState.offset.z * Flinch::GetFlinchRotRadiansPerUnit();
	float flinchPitch = s_flinchRotState.offset.x * Flinch::GetFlinchRotRadiansPerUnit();
	float flinchYaw   = s_flinchRotState.offset.y * Flinch::GetFlinchRotRadiansPerUnit();

	float explosionRoll  = s_explosionRotState.offset.z * Flinch::GetExplosionRotRadiansPerUnit();
	float explosionPitch = s_explosionRotState.offset.x * Flinch::GetExplosionRotRadiansPerUnit();
	float explosionYaw   = s_explosionRotState.offset.y * Flinch::GetExplosionRotRadiansPerUnit();

	RE::NiMatrix3 flinchExplosionRot = MathUtils::GetCameraRotationMatrix(
		flinchRoll + explosionRoll,
		flinchPitch + explosionPitch,
		flinchYaw + explosionYaw
	);

	const RE::NiMatrix3& swayRot  = s_proceduralSwayRot; // cached from Tick() in DoUpdate
	const RE::NiMatrix3& driftRot = s_translationOscillatorRot;
	const RE::NiMatrix3& instabilityOscRot = s_instabilityOscRot;
	const RE::NiMatrix3& fidgetBlipRot = s_fidgetBlipRot;

	RE::NiPoint3 dummyTrans; // rotate-only pass; matches GetProceduralTransform's translate-only pass

	RE::NiMatrix3 speedRot;
	speedRot.MakeIdentity();
	SpeedLower::GetNodeContribution(dummyTrans, speedRot);

	RE::NiMatrix3 crouchRot;
	crouchRot.MakeIdentity();
	CrouchLower::GetNodeContribution(dummyTrans, crouchRot);

	// Orbit-path share only (legacy share lives in GetProceduralTransform's a_rotate).
	RE::NiMatrix3 strafeRot;
	strafeRot.MakeIdentity();
	RE::NiMatrix3 strafeLegacyRotUnused;
	strafeLegacyRotUnused.MakeIdentity();
	StrafeRoll::GetNodeContribution(dummyTrans, strafeRot, strafeLegacyRotUnused);

	RE::NiMatrix3 proximityRot;
	proximityRot.MakeIdentity();
	ProximityLower::GetNodeContribution(dummyTrans, proximityRot);

	// RelaxedLower stays off the orbit path — see GetProceduralTransform's legacy a_rotate.

	RE::NiMatrix3 jumpRot;
	jumpRot.MakeIdentity();
	JumpImpulse::GetNodeContribution(dummyTrans, jumpRot);

	RE::NiMatrix3 leanRot;
	leanRot.MakeIdentity();
	LeanPositioning::GetNodeContribution(dummyTrans, leanRot);

	RE::NiPoint3  lookInertiaTrans; // unused — translate stays in the legacy path
	RE::NiMatrix3 lookInertiaRot;
	lookInertiaRot.MakeIdentity();
	LookInertia::GetNodeContribution(lookInertiaTrans, lookInertiaRot);

	RE::NiMatrix3 waterRaiseRot;
	waterRaiseRot.MakeIdentity();
	WaterRaise::GetNodeContribution(dummyTrans, waterRaiseRot);

	RE::NiMatrix3 pitchLevelRot;
	pitchLevelRot.MakeIdentity();
	PitchLeveling::GetNodeContribution(dummyTrans, pitchLevelRot);

	RE::NiMatrix3 lowerRot = MathUtils::MatMul(speedRot,
		MathUtils::MatMul(crouchRot,
		MathUtils::MatMul(strafeRot,
		MathUtils::MatMul(proximityRot,
		MathUtils::MatMul(jumpRot,
		MathUtils::MatMul(leanRot,
		MathUtils::MatMul(waterRaiseRot, pitchLevelRot)))))));

	// Motion terms left of lowerRot so pose offsets (e.g. crouch roll) never re-rotate their axes — see ARCHITECTURE.md#InertiaUpdate.
	a_rotate = MathUtils::MatMul(lookInertiaRot,
		MathUtils::MatMul(flinchExplosionRot,
		MathUtils::MatMul(recoilRot,
		MathUtils::MatMul(swayRot,
		MathUtils::MatMul(instabilityOscRot,
		MathUtils::MatMul(fidgetBlipRot,
		MathUtils::MatMul(driftRot, lowerRot)))))));

		if (s_pipboyFader < 0.999f) {
			a_rotate.MakeIdentity();
		}
	}
}

void InertiaUpdate::GetOrbitedRotation(RE::NiMatrix3& a_rotate)
{
	ComputeOrbitedRotationNoJitter(a_rotate);

	// Separate outermost factor (motion term, like look inertia) — lets GetTotalDeviation get a jitter-free
	// rotation by calling ComputeOrbitedRotationNoJitter directly instead of cancelling jitter back out.
	RE::NiPoint3  jitterTrans;
	RE::NiMatrix3 jitterRot;
	AdrenalineJitter::GetContribution(jitterTrans, jitterRot);
	a_rotate = MathUtils::MatMul(jitterRot, a_rotate);

	if (s_pipboyFader < 0.999f) {
		a_rotate.MakeIdentity();
	}
}

void InertiaUpdate::AccumulateAnimationDelta(const RE::NiPoint3& a_transDelta, const RE::NiPoint3& a_rotDelta, SpringType a_type)
{
	SpringState* st = nullptr;
	SpringParams* pm = nullptr;
	ResolveSpring(a_type, st, pm);

	SpringState* stRot = nullptr;
	SpringParams* pmRot = nullptr;
	
	if (a_type == SpringType::kADS) ResolveSpring(SpringType::kADS_Rot, stRot, pmRot);
	else if (a_type == SpringType::kStance) ResolveSpring(SpringType::kStance_Rot, stRot, pmRot);

	if (st) {
		st->offset.x -= a_transDelta.x;
		st->offset.y -= a_transDelta.y;
		st->offset.z -= a_transDelta.z;
		st->offset = MathUtils::ClampLen(st->offset, pm->maxOffset);
	}

	if (stRot) {
		stRot->offset.x -= a_rotDelta.x;
		stRot->offset.y -= a_rotDelta.y;
		stRot->offset.z -= a_rotDelta.z;
		stRot->offset = MathUtils::ClampLen(stRot->offset, pmRot->maxOffset);
	}
}

void InertiaUpdate::ResetSpring()
{
	s_adsState.Reset();
	s_adsRotState.Reset();
	s_recoilRotState.Reset();
	s_recoilTransState.Reset();
	s_stanceState.Reset();
	s_stanceRotState.Reset();
	s_sprintState.Reset();
	s_sprintRotState.Reset();
	s_reloadHoldState.Reset();
	s_reloadHoldRotState.Reset();
	s_flinchRotState.Reset();
	s_flinchTransState.Reset();
	s_explosionRotState.Reset();
	s_explosionTransState.Reset();

	s_proceduralSwayRot.MakeIdentity();
	s_instabilityOscRot.MakeIdentity();
	s_fidgetBlipRot.MakeIdentity();

	FatigueOscillator::Reset();
	InstabilityLayer::Reset();
	Fidgets::Reset();
	AdrenalineJitter::Reset();
	RaiseSuppression::Reset();
	SpeedLower::Reset();
	WaterRaise::Reset();
	PitchLeveling::Reset();
	CrouchLower::Reset();
	StrafeRoll::Reset();
	ProximityLower::Reset();
	RelaxedLower::Reset();
	JumpImpulse::Reset();
	LookInertia::Reset();
	FovSmoothing::Reset();
}

void InertiaUpdate::ResetWeaponSprings()
{
	s_adsState.Reset();
	s_adsRotState.Reset();
	s_recoilRotState.Reset();
	s_recoilTransState.Reset();
	s_sprintState.Reset();
	s_sprintRotState.Reset();
	s_reloadHoldState.Reset();
	s_reloadHoldRotState.Reset();
	s_flinchRotState.Reset();
	s_flinchTransState.Reset();
	s_explosionRotState.Reset();
	s_explosionTransState.Reset();

	s_proceduralSwayRot.MakeIdentity();
	s_instabilityOscRot.MakeIdentity();
	s_fidgetBlipRot.MakeIdentity();

	FatigueOscillator::Reset();
	InstabilityLayer::Reset();
	Fidgets::Reset();
	AdrenalineJitter::Reset();
	RaiseSuppression::Reset();
	SpeedLower::Reset();
	WaterRaise::Reset();
	PitchLeveling::Reset();
	CrouchLower::Reset();
	StrafeRoll::Reset();
	ProximityLower::Reset();
	RelaxedLower::Reset();
	JumpImpulse::Reset();
	LookInertia::Reset();
	FovSmoothing::Reset();
}

void InertiaUpdate::RequestFullReset()
{
	s_fullResetRequested.store(true);
}

void InertiaUpdate::SetPipboyActive(bool active)
{
	s_pipboyActive = active;
}

bool InertiaUpdate::IsPipboyActive()
{
	return s_pipboyActive;
}

float InertiaUpdate::GetPipboyFader()
{
	return s_pipboyFader;
}

void InertiaUpdate::GetADSSpringOffset(RE::NiPoint3& outTrans, RE::NiPoint3& outRot)
{
	outTrans = s_adsState.offset;
	outRot   = s_adsRotState.offset;
}

void InertiaUpdate::GetWeaponDriftContribution(RE::NiPoint3& outTrans, RE::NiMatrix3& outRot)
{
	outTrans = s_translationOscillatorTrans;
	outRot   = s_translationOscillatorRot;
}

void InertiaUpdate::GetFlinchContribution(RE::NiPoint3& outTrans, RE::NiPoint3& outRot)
{
	outTrans = s_flinchTransState.offset;
	outRot = {
		s_flinchRotState.offset.z * Flinch::GetFlinchRotRadiansPerUnit(), // roll
		s_flinchRotState.offset.x * Flinch::GetFlinchRotRadiansPerUnit(), // pitch
		s_flinchRotState.offset.y * Flinch::GetFlinchRotRadiansPerUnit()  // yaw
	};
}

void InertiaUpdate::GetFlinchExplosionContribution(RE::NiPoint3& outTrans, RE::NiPoint3& outRot)
{
	outTrans = s_explosionTransState.offset;
	outRot = {
		s_explosionRotState.offset.z * Flinch::GetExplosionRotRadiansPerUnit(), // roll
		s_explosionRotState.offset.x * Flinch::GetExplosionRotRadiansPerUnit(), // pitch
		s_explosionRotState.offset.y * Flinch::GetExplosionRotRadiansPerUnit()  // yaw
	};
}

void InertiaUpdate::SeedADSFollower(const RE::NiPoint3& a_transOffset, const RE::NiPoint3& a_rotOffset)
{
	s_adsState.offset   = a_transOffset;
	s_adsState.velocity = { 0.f, 0.f, 0.f };
	// Negated to match GetProceduralTransform's -s_adsRotState.offset convention.
	s_adsRotState.offset   = { -a_rotOffset.x, -a_rotOffset.y, -a_rotOffset.z };
	s_adsRotState.velocity = { 0.f, 0.f, 0.f };
}

float InertiaUpdate::GetADSKScale()
{
	return GetEffectiveKScale(SpringType::kADS);
}

#ifdef GUNSAREHEAVY_OVERLAY
	InertiaUpdate::SpringScaleData GetADSScaleData()
	{
		using namespace MathUtils;
		using namespace TransitionTuning::ADS;
		// Same ground-truth isolation as GetEffectiveKScale's ADS case — see
		// ARCHITECTURE.md#ADSTransitions.
		const bool anyScalingSim = kSimWeaponWeightPenalty || kSimArmWeightPenalty || kSimFatiguePenalty ||
			kSimStrBonus || kSimMoveSpeedPenalty || kSimCrouchBonus || kSimPowerArmorBonus ||
			kSimArmConditionPenalty || kSimCombatPressurePenalty;

		const float fatigueFactor = SimIsolation::Factor(kSimFatiguePenalty, anyScalingSim, FatigueSystem::GetControlFactor());
		const float armCond = SimIsolation::Factor(kSimArmConditionPenalty, anyScalingSim, FatigueSystem::GetArmConditionFactor());
		const float strLerp = SimIsolation::Lerp(kSimStrBonus, anyScalingSim, SpecialScaling::GetStrengthLerp());
		const float weaponLerp = SimIsolation::Lerp(kSimWeaponWeightPenalty, anyScalingSim, WeightScaling::GetWeaponWeightLerp());
		const float armLerp = SimIsolation::Lerp(kSimArmWeightPenalty, anyScalingSim, WeightScaling::GetArmArmorWeightLerp());
		const float weaponCurve = std::pow(weaponLerp, kWeaponWeightCurveExp);
		const float speedFactor = SimIsolation::Lerp(kSimMoveSpeedPenalty, anyScalingSim, MovementScaling::GetSpeedFactor());
		const float crouchBlend = SimIsolation::Lerp(kSimCrouchBonus, anyScalingSim, MovementScaling::GetCrouchBlend());
		const bool  inPowerArmor = kSimPowerArmorBonus || (!anyScalingSim && SpecialScaling::IsInPowerArmor());
		const float combatPressure = SimIsolation::Lerp(kSimCombatPressurePenalty, anyScalingSim, Flinch::GetCombatPressure());

		float weight = (1.0f - kWeightPenaltyFrac * weaponCurve) * Lerp(1.0f, 1.0f - kArmWeightPenaltyFrac, armLerp);
		float stat = 1.0f + (kStrBonusFrac * strLerp);
		float fatigue = 1.0f - kFatiguePenaltyFrac * (1.0f - fatigueFactor);
		float cond = 1.0f - kArmConditionPenaltyFrac * (1.0f - armCond);
		float move = MathUtils::LinearPenaltyKMult(speedFactor, kMoveSpeedPenaltyFrac);
		float crouch = 1.0f + kCrouchBonusFrac * crouchBlend;
		float pa = inPowerArmor ? (1.0f + kPowerArmorBonusFrac) : 1.0f;
		float combatPressureMult = MathUtils::LinearPenaltyKMult(combatPressure, kCombatPressurePenaltyFrac);

		return InertiaUpdate::SpringScaleData{
			.kScale = weight * stat * fatigue * cond * move * crouch * combatPressureMult * pa,
			.weightMult = weight,
			.statMult = stat,
			.fatigueMult = fatigue,
			.condMult = cond,
			.moveMult = move,
			.crouchMult = crouch,
			.paMult = pa,
			.combatPressureMult = combatPressureMult
		};
	}

	InertiaUpdate::SpringScaleData GetStanceScaleData()
	{
		using namespace MathUtils;
		using namespace TransitionTuning::Stance;
		const float fatigueFactor = FatigueSystem::GetControlFactor();
		const float legCond = FatigueSystem::GetLegConditionFactor();
		const float agiLerp = SpecialScaling::GetAgilityLerp();
		const float weaponLerp = WeightScaling::GetWeaponWeightLerp();
		const float totalLerp = WeightScaling::GetTotalArmorWeightLerp();

		const bool anyScalingSim = kSimWeaponWeightPenalty || kSimFullArmorWeightPenalty ||
			kSimFatiguePenalty || kSimAgiBonus || kSimMoveSpeedPenalty || kSimPowerArmorBonus ||
			kSimLegConditionPenalty || kSimCombatPressurePenalty;

		const float weaponLerpEff  = SimIsolation::Lerp(kSimWeaponWeightPenalty, anyScalingSim, weaponLerp);
		const float totalLerpEff   = SimIsolation::Lerp(kSimFullArmorWeightPenalty, anyScalingSim, totalLerp);
		const float agiLerpEff     = SimIsolation::Lerp(kSimAgiBonus, anyScalingSim, agiLerp);
		const float fatigueFactorEff    = SimIsolation::Factor(kSimFatiguePenalty, anyScalingSim, fatigueFactor);
		const float legCondEff     = SimIsolation::Factor(kSimLegConditionPenalty, anyScalingSim, legCond);
		const float speedFactorEff = SimIsolation::Lerp(kSimMoveSpeedPenalty, anyScalingSim, MovementScaling::GetSpeedFactor());
		const bool  inPowerArmorEff = kSimPowerArmorBonus || (!anyScalingSim && SpecialScaling::IsInPowerArmor());
		const float combatPressureEff = SimIsolation::Lerp(kSimCombatPressurePenalty, anyScalingSim, Flinch::GetCombatPressure());

		float weight = (1.0f - kWeightPenaltyFrac * weaponLerpEff) * Lerp(1.0f, 1.0f - kFullArmorWeightPenaltyFrac, totalLerpEff);
		float stat = 1.0f + (kAgiBonusFrac * agiLerpEff);
		float fatigue = 1.0f - kFatiguePenaltyFrac * (1.0f - fatigueFactorEff);
		float cond = 1.0f - kLegConditionPenaltyFrac * (1.0f - legCondEff);
		float move = MathUtils::LinearPenaltyKMult(speedFactorEff, kMovePenaltyFrac);
		float pa = inPowerArmorEff ? (1.0f + kPowerArmorBonusFrac) : 1.0f;
		float combatPressureMult = MathUtils::LinearPenaltyKMult(combatPressureEff, kCombatPressurePenaltyFrac);

		return InertiaUpdate::SpringScaleData{
			.kScale = weight * stat * fatigue * cond * move * pa * combatPressureMult,
			.weightMult = weight,
			.statMult = stat,
			.fatigueMult = fatigue,
			.condMult = cond,
			.moveMult = move,
			.paMult = pa,
			.combatPressureMult = combatPressureMult
		};
	}

InertiaUpdate::SpringScaleData GetRecoilScaleData()
{
	const auto m = ProcRecoil::GetStiffnessMults();
	return InertiaUpdate::SpringScaleData{
		.kScale = m.Total(),
		.weightMult = m.weight,
		.statMult = m.stat,
		.fatigueMult = m.fatigue,
		.condMult = m.cond,
		.moveMult = m.move,
		.crouchMult = m.crouch,
		.paMult = m.powerArmor,
		.combatPressureMult = m.combatPressure
	};
}

InertiaUpdate::SpringScaleData GetFlinchScaleData()
{
	using namespace MathUtils;
	const float fatigueFactor = FatigueSystem::GetControlFactor();
	const float armCond = FatigueSystem::GetArmConditionFactor();
	const float flinchWeaponCurve = std::pow(WeightScaling::GetWeaponWeightLerp(), Flinch::kWeaponWeightCurveExp);

	float weight = (1.0f - Flinch::kFlinch_WeightPenaltyFrac * flinchWeaponCurve)
	             * Lerp(1.0f, 1.0f - Flinch::kFlinch_ArmArmorWeightPenaltyFrac, WeightScaling::GetArmArmorWeightLerp());
	float perception = 1.0f + Flinch::kFlinch_PerceptionBonusFrac_Max * SpecialScaling::GetPerceptionLerp();
	float cond = 1.0f - Flinch::kFlinch_ArmConditionPenaltyFrac * (1.0f - armCond);
	float fatigue = 1.0f - Flinch::kFlinch_FatiguePenaltyFrac * (1.0f - fatigueFactor);
	float move = GetMovementKMult(Flinch::kFlinch_MovePenaltyFrac);
	float crouch = 1.0f + Flinch::kFlinch_CrouchBonusFrac * MovementScaling::GetCrouchBlend();
	float pa = SpecialScaling::IsInPowerArmor() ? (1.0f + Flinch::kFlinch_PowerArmorBonusFrac) : 1.0f;

	return InertiaUpdate::SpringScaleData{
		.kScale = weight * perception * cond * fatigue * move * crouch * pa,
		.weightMult = weight,
		.statMult = perception, // reused slot: Perception stiffness bonus for this spring type
		.fatigueMult = fatigue,
		.condMult = cond,
		.moveMult = move,
		.crouchMult = crouch,
		.paMult = pa
	};
}

InertiaUpdate::SpringScaleData GetExplosionScaleData()
{
	using namespace MathUtils;
	const float fatigueFactor = FatigueSystem::GetControlFactor();
	const float armCond = FatigueSystem::GetArmConditionFactor();
	const float explosionWeaponCurve = std::pow(WeightScaling::GetWeaponWeightLerp(), Flinch::kWeaponWeightCurveExp);

	float weight = (1.0f - Flinch::kExplosion_WeightPenaltyFrac * explosionWeaponCurve)
	             * Lerp(1.0f, 1.0f - Flinch::kExplosion_ArmArmorWeightPenaltyFrac, WeightScaling::GetArmArmorWeightLerp());
	float perception = 1.0f + Flinch::kExplosion_PerceptionBonusFrac_Max * SpecialScaling::GetPerceptionLerp();
	float cond = 1.0f - Flinch::kExplosion_ArmConditionPenaltyFrac * (1.0f - armCond);
	float fatigue = 1.0f - Flinch::kExplosion_FatiguePenaltyFrac * (1.0f - fatigueFactor);
	float move = GetMovementKMult(Flinch::kExplosion_MovePenaltyFrac);
	float crouch = 1.0f + Flinch::kExplosion_CrouchBonusFrac * MovementScaling::GetCrouchBlend();
	float pa = SpecialScaling::IsInPowerArmor() ? (1.0f + Flinch::kExplosion_PowerArmorBonusFrac) : 1.0f;

	return InertiaUpdate::SpringScaleData{
		.kScale = weight * perception * cond * fatigue * move * crouch * pa,
		.weightMult = weight,
		.statMult = perception, // reused slot: Perception stiffness bonus for this spring type
		.fatigueMult = fatigue,
		.condMult = cond,
		.moveMult = move,
		.crouchMult = crouch,
		.paMult = pa
	};
}

InertiaUpdate::DebugData InertiaUpdate::GetDebugData()
{
	return DebugData{
		.adsTrans = { s_adsState.offset, s_adsState.velocity, s_adsParams.stiffness, s_adsParams.dampingMult, s_adsParams.maxOffset },
		.adsRot = { s_adsRotState.offset, s_adsRotState.velocity, s_adsRotParams.stiffness, s_adsRotParams.dampingMult, s_adsRotParams.maxOffset },
		.stanceTrans = { s_stanceState.offset, s_stanceState.velocity, s_stanceParams.stiffness, s_stanceParams.dampingMult, s_stanceParams.maxOffset },
		.stanceRot = { s_stanceRotState.offset, s_stanceRotState.velocity, s_stanceRotParams.stiffness, s_stanceRotParams.dampingMult, s_stanceRotParams.maxOffset },
		.recoilRot = { s_recoilRotState.offset, s_recoilRotState.velocity, s_recoilRotParams.stiffness, s_recoilRotParams.dampingMult, s_recoilRotParams.maxOffset },
		.recoilTrans = { s_recoilTransState.offset, s_recoilTransState.velocity, s_recoilTransParams.stiffness, s_recoilTransParams.dampingMult, s_recoilTransParams.maxOffset },
		.adsScale = GetADSScaleData(),
		.stanceScale = GetStanceScaleData(),
		.recoilScale = GetRecoilScaleData(),
		.flinchScale = GetFlinchScaleData(),
		.explosionScale = GetExplosionScaleData()
	};
}

void InertiaUpdate::GetSpringState(SpringType type, RE::NiPoint3& outOffset, RE::NiPoint3& outVelocity, SpringParams& outParams)
{
	switch (type) {
	case SpringType::kADS:
		outOffset = s_adsState.offset;
		outVelocity = s_adsState.velocity;
		outParams = s_adsParams;
		break;
	case SpringType::kADS_Rot:
		outOffset = s_adsRotState.offset;
		outVelocity = s_adsRotState.velocity;
		outParams = s_adsRotParams;
		break;
	case SpringType::kRecoil_Rot:
		outOffset = s_recoilRotState.offset;
		outVelocity = s_recoilRotState.velocity;
		outParams = s_recoilRotParams;
		break;
	case SpringType::kRecoil_Trans:
		outOffset = s_recoilTransState.offset;
		outVelocity = s_recoilTransState.velocity;
		outParams = s_recoilTransParams;
		break;
	case SpringType::kStance:
		outOffset = s_stanceState.offset;
		outVelocity = s_stanceState.velocity;
		outParams = s_stanceParams;
		break;
	case SpringType::kStance_Rot:
		outOffset = s_stanceRotState.offset;
		outVelocity = s_stanceRotState.velocity;
		outParams = s_stanceRotParams;
		break;
	case SpringType::kFlinch_Rot:
		outOffset = s_flinchRotState.offset;
		outVelocity = s_flinchRotState.velocity;
		outParams = s_flinchRotParams;
		break;
	case SpringType::kFlinch_Trans:
		outOffset = s_flinchTransState.offset;
		outVelocity = s_flinchTransState.velocity;
		outParams = s_flinchTransParams;
		break;
	case SpringType::kExplosion_Rot:
		outOffset = s_explosionRotState.offset;
		outVelocity = s_explosionRotState.velocity;
		outParams = s_explosionRotParams;
		break;
	case SpringType::kExplosion_Trans:
		outOffset = s_explosionTransState.offset;
		outVelocity = s_explosionTransState.velocity;
		outParams = s_explosionTransParams;
		break;
	}
}
#endif

void InertiaUpdate::GetTotalDeviationMatrix(RE::NiMatrix3& outRotate)
{
	RE::NiPoint3 translate;
	RE::NiMatrix3 legacyRot;
	InertiaUpdate::GetProceduralTransform(translate, legacyRot);

	// Jitter-excluded (cosmetic, not barrel-pointing).
	RE::NiMatrix3 orbitedRot;
	ComputeOrbitedRotationNoJitter(orbitedRot);

	// Animation-driven barrel pose (sprint/relaxed-lower/etc) — direct pose measurement, no follower decay.
	float barRoll = 0.f, barPitch = 0.f, barYaw = 0.f;
	CameraHooks::GetBarrelPoseDeviation(barRoll, barPitch, barYaw);
	// Transposed: measured delta is neutral->current, bullet needs the opposite handedness.
	const RE::NiMatrix3 barrelPoseRot = MathUtils::MatTranspose(
		MathUtils::GetCameraRotationMatrix(barRoll, barPitch, barYaw));

	RE::NiMatrix3 sprintHold; // identity when not sprinting
	InertiaUpdate::GetSprintRotation(sprintHold);

	// sprint × legacy × orbited × other mods × barrelPose, mirroring CameraHooks' camera write — see ARCHITECTURE.md#InertiaUpdate.
	// Do NOT decompose into scalars added onto world xAngle/zAngle (breaks down near vertical
	// pitch) — callers compose via MathUtils::ComposeWorldAimAngles instead.
	outRotate = MathUtils::MatMul(sprintHold, MathUtils::MatMul(legacyRot, MathUtils::MatMul(orbitedRot,
		MathUtils::MatMul(CameraHooks::GetExternalCameraRotation(), barrelPoseRot))));
}
