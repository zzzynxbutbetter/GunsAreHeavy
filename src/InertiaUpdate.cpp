#include "pch.h"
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
#include "ViewmodelDoF.h"
#include "WeaponDrift.h"
#include "JumpImpulse.h"
#include "LeanPositioning.h"
#include "LookInertia.h"
#include "WetShiver.h"
#include "FovSmoothing.h"
#include "WaterRaise.h"
#include "PitchLeveling.h"
#include "InstabilityLayer.h"

// ============================================================
//  Internal types and state
// ============================================================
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

	// Direct-assignment offset storage only — SprintTransition computes the easing itself (sigmoid
	// curve) and writes the result via SetSprintOffset, so there's no SpringParams/K/damping config
	// for this channel (removed — it was never read by anything).
	static SpringState             s_sprintState;
	static SpringState             s_sprintRotState;
	static float                   s_sprintTimer = 0.f;

	// Direct-assignment offset storage only — ReloadADSHold computes the easing itself (plateau/
	// decay curve) and writes the result via SetReloadHoldOffset; same rationale as Sprint above.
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

	// Explosion Reactions Compatibility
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
								F4SE::log::info("InertiaUpdate — Found Explosion Reactions Quest: {} ({:08X})", q->GetFormEditorID(), q->formID);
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

	// Safeguard ceiling caps to prevent stock clipping through the camera
	static constexpr float kMaxUpwardZ = 1.0f;       // Maximum vertical translation in game units

	// ---- Per-Channel Tuning Matrix ----
	// The per-channel K-scale fracs now live with their owning feature/section:
	//   ADS, Stance -> TransitionTuning::ADS / TransitionTuning::Stance
	//   Recoil      -> ProcRecoil
	//   Flinch/Expl -> Flinch
	// InertiaUpdate is the consumer only; each case below reads them + its own weapon curve exponent.

	float GetMovementKMult(float a_penaltyFrac) {
		return MathUtils::LinearPenaltyKMult(MovementScaling::GetSpeedFactor(), a_penaltyFrac);
	}


	float GetEffectiveKScale(InertiaUpdate::SpringType a_type) {
		using namespace MathUtils;

		const float fK = FatigueSystem::GetControlFactor(); // Standard fatigue (for recoil)
		const float fKSpring = FatigueSystem::GetSpringControlFactor(); // Aggressive fatigue (for transitions)
		const float armCond = FatigueSystem::GetArmConditionFactor();
		const float legCond = FatigueSystem::GetLegConditionFactor();
		
		const float strLerp = SpecialScaling::GetStrengthLerp();
		const float agiLerp = SpecialScaling::GetAgilityLerp();
		
		const float weaponLerp = WeightScaling::GetWeaponWeightLerp();
		const float armLerp = WeightScaling::GetArmArmorWeightLerp();
		const float totalLerp = WeightScaling::GetTotalArmorWeightLerp();

		switch (a_type) {
		case InertiaUpdate::SpringType::kADS:
		case InertiaUpdate::SpringType::kADS_Rot:
		{
			const float weaponCurve = std::pow(weaponLerp, TransitionTuning::ADS::kWeaponWeightCurveExp);
			float weightMult = (1.0f - TransitionTuning::ADS::kWeightPenaltyFrac * weaponCurve) * Lerp(1.0f, 0.6f, armLerp);
			float statMult = 1.0f + (TransitionTuning::ADS::kStrBonusFrac * strLerp);
			float fatigueMult = 1.0f - TransitionTuning::ADS::kFatiguePenaltyFrac * (1.0f - fKSpring);
			float armCondMult = 1.0f - TransitionTuning::ADS::kArmConditionPenaltyFrac * (1.0f - armCond);
			return weightMult * statMult * fatigueMult * armCondMult;
		}

		case InertiaUpdate::SpringType::kStance:
		case InertiaUpdate::SpringType::kStance_Rot:
		{
			const float weaponCurve = std::pow(weaponLerp, TransitionTuning::Stance::kWeaponWeightCurveExp);
			float weightMult = (1.0f - TransitionTuning::Stance::kWeightPenaltyFrac * weaponCurve) * Lerp(1.0f, 0.6f, totalLerp);
			float statMult = 1.0f + (TransitionTuning::Stance::kAgiBonusFrac * agiLerp);
			float fatigueMult = 1.0f - TransitionTuning::Stance::kFatiguePenaltyFrac * (1.0f - fKSpring);
			float legCondMult = 1.0f - TransitionTuning::Stance::kLegConditionPenaltyFrac * (1.0f - legCond);
			return weightMult * statMult * fatigueMult * legCondMult * GetMovementKMult(TransitionTuning::Stance::kMovePenaltyFrac);
		}

		case InertiaUpdate::SpringType::kRecoil_Rot:
		case InertiaUpdate::SpringType::kRecoil_Trans:
		{
			const float recoilWeaponCurve = std::pow(weaponLerp, ProcRecoil::kWeaponWeightCurveExp);
			float weightMult = (1.0f - ProcRecoil::kRecoil_WeightPenaltyFrac * recoilWeaponCurve) * Lerp(1.0f, 0.6f, armLerp);
			float statMult = 1.0f + (ProcRecoil::kRecoil_StrBonusFrac * strLerp);
			float fatigueMult = 1.0f - ProcRecoil::kRecoil_FatiguePenaltyFrac * (1.0f - fK); // Recoil stays snappier
			float armCondMult = 1.0f - ProcRecoil::kRecoil_ArmConditionPenaltyFrac * (1.0f - armCond);
			float moveMult = GetMovementKMult(ProcRecoil::kRecoil_MovePenaltyFrac);
			float crouchMult = 1.0f + ProcRecoil::kRecoil_CrouchBonusFrac * MovementScaling::GetCrouchBlend();
			float combatPressureMult = MathUtils::LinearPenaltyKMult(Flinch::GetCombatPressure(), ProcRecoil::kRecoil_CombatPressurePenaltyFrac);
			float powerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f + ProcRecoil::kRecoil_PowerArmorBonusFrac) : 1.0f;
			return weightMult * statMult * fatigueMult * armCondMult * moveMult * crouchMult * combatPressureMult * powerArmorMult;
		}

		case InertiaUpdate::SpringType::kFlinch_Rot:
		case InertiaUpdate::SpringType::kFlinch_Trans:
		{
			const float flinchWeaponCurve = std::pow(weaponLerp, Flinch::kWeaponWeightCurveExp);
			float weightMult = 1.0f - Flinch::kFlinch_WeightPenaltyFrac * flinchWeaponCurve;
			float armCondMult = 1.0f - Flinch::kFlinch_ArmConditionPenaltyFrac * (1.0f - armCond);
			float fatigueMult = 1.0f - Flinch::kFlinch_FatiguePenaltyFrac * (1.0f - fKSpring);
			float moveMult = GetMovementKMult(Flinch::kFlinch_MovePenaltyFrac);
			float crouchMult = 1.0f + Flinch::kFlinch_CrouchBonusFrac * MovementScaling::GetCrouchBlend();
			float powerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f + Flinch::kFlinch_PowerArmorBonusFrac) : 1.0f;
			return weightMult * armCondMult * fatigueMult * moveMult * crouchMult * powerArmorMult;
		}

		case InertiaUpdate::SpringType::kExplosion_Rot:
		case InertiaUpdate::SpringType::kExplosion_Trans:
		{
			const float explosionWeaponCurve = std::pow(weaponLerp, Flinch::kWeaponWeightCurveExp);
			float weightMult = 1.0f - Flinch::kExplosion_WeightPenaltyFrac * explosionWeaponCurve;
			float armCondMult = 1.0f - Flinch::kExplosion_ArmConditionPenaltyFrac * (1.0f - armCond);
			float fatigueMult = 1.0f - Flinch::kExplosion_FatiguePenaltyFrac * (1.0f - fKSpring);
			float moveMult = GetMovementKMult(Flinch::kExplosion_MovePenaltyFrac);
			float crouchMult = 1.0f + Flinch::kExplosion_CrouchBonusFrac * MovementScaling::GetCrouchBlend();
			float powerArmorMult = SpecialScaling::IsInPowerArmor() ? (1.0f + Flinch::kExplosion_PowerArmorBonusFrac) : 1.0f;
			return weightMult * armCondMult * fatigueMult * moveMult * crouchMult * powerArmorMult;
		}

		default:
			return 1.0f;
		}
	}

	using Clock = std::chrono::steady_clock;
	static Clock::time_point s_lastTick{};

	static RE::NiPoint3 s_proceduralSwayTrans{ 0.f, 0.f, 0.f };
	static RE::NiMatrix3 s_proceduralSwayRot;
	static RE::NiPoint3  s_translationOscillatorTrans{ 0.f, 0.f, 0.f };
	static RE::NiMatrix3 s_translationOscillatorRot;
	// InstabilityLayer's oscillation output — cached each frame from its own Tick() call (same
	// convention as s_proceduralSwayTrans/Rot above). An earlier "stutter" sub-feature (a fast,
	// heavily-overdamped spring channel) was tried and removed after testing — InstabilityLayer is
	// oscillation-only now.
	static RE::NiPoint3  s_instabilityOscTrans{ 0.f, 0.f, 0.f };
	static RE::NiMatrix3 s_instabilityOscRot;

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
			F4SE::log::error("InertiaUpdate::ResolveSpring - Invalid spring type!");
			stateOut = nullptr;
			paramsOut = nullptr;
			break;
		}
	}

	void IntegrateStep(SpringState& st, float effectiveK, float effectiveC, float maxOffset, float maxSpeed, float dragCoeff, float stepDt)
	{
		// Basic spring-damper: acceleration = Force_spring - Force_damping
		float ax = -effectiveK * st.offset.x - effectiveC * st.velocity.x;
		float ay = -effectiveK * st.offset.y - effectiveC * st.velocity.y;
		float az = -effectiveK * st.offset.z - effectiveC * st.velocity.z;

		// Viscous Drag: resistance grows with the square of velocity (v * |v|)
		// This creates a 'thick fluid' feel that naturally limits high-speed snaps.
		if (dragCoeff > 0.0f) {
			ax -= dragCoeff * st.velocity.x * std::abs(st.velocity.x);
			ay -= dragCoeff * st.velocity.y * std::abs(st.velocity.y);
			az -= dragCoeff * st.velocity.z * std::abs(st.velocity.z);
		}

		st.velocity.x += ax * stepDt;
		st.velocity.y += ay * stepDt;
		st.velocity.z += az * stepDt;
		st.velocity = MathUtils::ClampLen(st.velocity, maxSpeed);

		st.offset.x += st.velocity.x * stepDt;
		st.offset.y += st.velocity.y * stepDt;
		st.offset.z += st.velocity.z * stepDt;
		st.offset = MathUtils::ClampLen(st.offset, maxOffset);
	}

	void TickSpring(SpringState& st, const InertiaUpdate::SpringParams& params, float kScale, float dtClamped)
	{
		// Stance springs are updated via Follower logic in UpdateStanceFollower, skip here.
		if (&st == &s_stanceState || &st == &s_stanceRotState) return;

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

		// Viscous drag removed (previously only applied to Draw).
		const float dragCoeff = 0.0f;

		MathUtils::ExecuteSubsteps(dtClamped, [&](float stepDt) {
			IntegrateStep(st, effectiveK, effectiveC, params.maxOffset, params.maxSpeed, dragCoeff, stepDt);
		});
	}

	inline float GetEngineDeltaTime() {
		static REL::Relocation<float*> s_deltaTime(REL::ID(1013228));
		return *s_deltaTime;
	}

	void DoUpdate()
	{
		const float dt = GetEngineDeltaTime();

		const float dtClamped = std::clamp(dt, 0.001f, 0.1f);

		// Refreshed before any consumer of FatigueSystem's arm/leg condition getters runs
		// this frame (ClipSpeed below is the earliest).
		LimbPainOverride::Tick();

		// Frame-by-frame weapon draw speed (Havok hkbClipGenerator::playbackSpeed).
		ClipSpeed::Tick(dtClamped);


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

		WeightScaling::Tick();
		AttachmentScaling::Tick();
		SpecialScaling::Update();
		MovementScaling::Tick(player, dtClamped);

		FatigueSystem::Tick(dtClamped);

		// Environmental shiver — camera-independent so accumulation/cool-down keep advancing in
		// third person. Placed after SpecialScaling::Update() so IsInPowerArmor()/Endurance are fresh.
		WetShiver::Tick(dtClamped);

		// Viewmodel systems only run in first-person; skip entirely in third-person.
		const auto* playerCam = RE::PlayerCamera::GetSingleton();
		if (playerCam && playerCam->currentState &&
			playerCam->currentState->id == RE::CameraStates::kFirstPerson) {

			TickSpring(s_adsState, s_adsParams, GetEffectiveKScale(InertiaUpdate::SpringType::kADS), dtClamped);
			TickSpring(s_adsRotState, s_adsRotParams, GetEffectiveKScale(InertiaUpdate::SpringType::kADS_Rot), dtClamped);
			TickSpring(s_recoilRotState, s_recoilRotParams, GetEffectiveKScale(InertiaUpdate::SpringType::kRecoil_Rot), dtClamped);
			TickSpring(s_recoilTransState, s_recoilTransParams, GetEffectiveKScale(InertiaUpdate::SpringType::kRecoil_Trans), dtClamped);
			TickSpring(s_flinchRotState, s_flinchRotParams, GetEffectiveKScale(InertiaUpdate::SpringType::kFlinch_Rot), dtClamped);
			TickSpring(s_flinchTransState, s_flinchTransParams, GetEffectiveKScale(InertiaUpdate::SpringType::kFlinch_Trans), dtClamped);
			TickSpring(s_explosionRotState, s_explosionRotParams, GetEffectiveKScale(InertiaUpdate::SpringType::kExplosion_Rot), dtClamped);
			TickSpring(s_explosionTransState, s_explosionTransParams, GetEffectiveKScale(InertiaUpdate::SpringType::kExplosion_Trans), dtClamped);

			AdrenalineJitter::Tick(dtClamped);
			StrafeRoll::Tick(dtClamped);
			Flinch::Tick(dtClamped);

			// LookInertia/LeanPositioning/WeaponDrift are camera-only effects with no ranged-only
			// dependency (their ADS fades just settle to hip-fire amplitude when unarmed/melee, same
			// as StrafeRoll above) — ticked unconditionally so they're active for melee weapons too.
			WeaponDrift::Tick(dtClamped, s_translationOscillatorTrans, s_translationOscillatorRot);
			LeanPositioning::Tick(dtClamped);
			LookInertia::Tick(dtClamped);

			if (!AnimEventHook::IsMeleeEquipped()) {
				RaiseSuppression::Tick(dtClamped);
				ViewmodelDoF::Tick(dtClamped);
				FatigueOscillator::Tick(dtClamped, s_proceduralSwayTrans, s_proceduralSwayRot);
				InstabilityLayer::Tick(dtClamped);
				InstabilityLayer::GetOscillationTransform(s_instabilityOscTrans, s_instabilityOscRot);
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
			if (a_event->eventType == RE::INPUT_EVENT_TYPE::kButton) {
				const auto* buttonEvent = static_cast<const RE::ButtonEvent*>(a_event);
				if (buttonEvent->device == RE::INPUT_DEVICE::kKeyboard &&
					(buttonEvent->idCode == static_cast<std::int32_t>(RelaxedLower::kHotkeyCode) ||
					 buttonEvent->idCode == static_cast<std::int32_t>(CQBAiming::kHotkeyCode))) {
					return true;
				}
			}
			return false;
		}

		void HandleEvent(const RE::ButtonEvent* a_event) override
		{
			if (!a_event->JustPressed()) {
				return;
			}

			if (a_event->idCode == static_cast<std::int32_t>(CQBAiming::kHotkeyCode)) {
				CQBAiming::Toggle();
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

// ============================================================
//  Public API
// ============================================================

void InertiaUpdate::Install()
{
	if (s_handler) return;

	auto* pc = RE::PlayerControls::GetSingleton();
	if (!pc) return;

	s_lastTick = Clock::now();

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

	// Recoil, flinch and explosion springs have their own weight/SPECIAL/crouch scaling applied
	// in their respective logic files before calling here — skip the generic recoil impulse scale for them.
	const bool applyAutoScale = (type != SpringType::kRecoil_Rot &&
								 type != SpringType::kRecoil_Trans &&
								 type != SpringType::kFlinch_Rot  &&
	                             type != SpringType::kFlinch_Trans &&
	                             type != SpringType::kExplosion_Rot &&
	                             type != SpringType::kExplosion_Trans);
	if (applyAutoScale) {
		const float scale = WeightScaling::GetImpulseScale();
		x *= scale;
		y *= scale;
		z *= scale;
	}

	st->velocity.x += x;
	st->velocity.y += y;
	st->velocity.z += z;
	st->velocity = MathUtils::ClampLen(st->velocity, pm->maxSpeed);
}

void InertiaUpdate::UpdateStanceFollower(const RE::NiPoint3& a_transDelta, const RE::NiPoint3& a_rotDelta, float a_dt, RE::NiPoint3& a_outTrans, RE::NiPoint3& a_outRot)
{
	UpdatePipboyFader();
	const float dtClamped = std::clamp(a_dt, 0.001f, 0.1f);

	// 1. Engine Negation: subtract this frame's stance-driven camera movement from the spring
	// offset, which holds the rendered camera where it was. The caller is responsible for the
	// delta being stance-only; anything else in it gets negated too.
	s_stanceState.offset.x -= a_transDelta.x;
	s_stanceState.offset.y -= a_transDelta.y;
	s_stanceState.offset.z -= a_transDelta.z;
	s_stanceState.offset = MathUtils::ClampLen(s_stanceState.offset, s_stanceParams.maxOffset);

	s_stanceRotState.offset.x -= a_rotDelta.x;
	s_stanceRotState.offset.y -= a_rotDelta.y;
	s_stanceRotState.offset.z -= a_rotDelta.z;
	s_stanceRotState.offset = MathUtils::ClampLen(s_stanceRotState.offset, s_stanceRotParams.maxOffset);

	// 2. Spring Integration — relaxes the offset back to zero, easing the camera into the stance.
	const float kScale = GetEffectiveKScale(InertiaUpdate::SpringType::kStance);

	const float effectiveK = s_stanceParams.stiffness * kScale;
	const float effectiveC = 2.0f * s_stanceParams.dampingMult * std::sqrt(effectiveK);

	const float effectiveKRot = s_stanceRotParams.stiffness * kScale;
	const float effectiveCRot = 2.0f * s_stanceRotParams.dampingMult * std::sqrt(effectiveKRot);

	MathUtils::ExecuteSubsteps(dtClamped, [&](float stepDt) {
		IntegrateStep(s_stanceState, effectiveK, effectiveC, s_stanceParams.maxOffset, s_stanceParams.maxSpeed, 0.0f, stepDt);
		IntegrateStep(s_stanceRotState, effectiveKRot, effectiveCRot, s_stanceRotParams.maxOffset, s_stanceRotParams.maxSpeed, 0.0f, stepDt);
	});

	// 3. Output with Pipboy fading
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
	s_sprintTimer = 0.f;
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
	// Offset is the negated accumulated weapon rotation in the camera/screen frame, so reconstructing
	// it gives the screen-space correction that restores the pre-sprint weapon orientation.
	// Stored as real euler radians (roll=x, pitch=y, yaw=z) matching GetCameraRotationMatrix.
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
	// Recoil rotation (kRecoil_Rot) is handled entirely in ComputeOrbitedRotationNoJitter — only
	// its separate translation channel (kRecoil_Trans, automatic-fire-only screen-space kick)
	// contributes here.
	RE::NiPoint3 combined = {
		s_recoilTransState.offset.x + s_flinchTransState.offset.x + s_explosionTransState.offset.x,
		s_recoilTransState.offset.y + s_flinchTransState.offset.y + s_explosionTransState.offset.y,
		s_recoilTransState.offset.z + s_flinchTransState.offset.z + s_explosionTransState.offset.z
	};

	// Every rotation source below orbits the real Weapon node instead of composing camera-local —
	// see InertiaUpdate::GetOrbitedRotation / MathUtils::OrbitAroundPivot. This function only
	// collects TRANSLATION contributions from them; each system's rotate out-param is discarded
	// into dummyRot (GetOrbitedRotation recomputes the real rotate values from the same, idempotent
	// GetNodeContribution calls).
	//
	// NOTE: sprint rotation, stance rotation, RelaxedLower rotation, and the ADS rotation smoother
	// stay on the legacy camera-local path instead. Sprint is pre-conjugated into the camera world
	// frame separately (see GetSprintRotation) for heading-independence reasons unrelated to the
	// orbit mechanism. Stance rotation drives the stance-proxy skeleton node (CameraHooks.cpp), not
	// the camera, so orbiting doesn't apply to it at all. RelaxedLower measures a live pose delta
	// (relPosScreen/relRotMatrix, same architecture as SprintTransition) and applies a tightly
	// coupled rotation+translation "hold, then release" illusion as ONE unit — splitting its
	// rotation onto the orbit path while its translation stayed on this legacy direct path broke
	// that coherence (confirmed in-game: translation smoothing stopped working once RelaxedLower's
	// rotation was moved onto the orbit path). The ADS smoother is the same kind of pose-delta
	// follower and belongs here for the same reason: on the orbit path its correction was applied
	// with inverted handedness, so instead of holding the weapon behind the animation it pushed it
	// ahead — an overshoot that was imperceptible on the small ready->ADS sweep but visibly swung
	// the viewmodel past its settled pose on the large GunDown->ADS sweep. Matches SprintTransition's
	// precedent for exclusion.
	//
	// StrafeRoll is a partial exception: it splits its roll angle between the orbit path (here,
	// discarded into dummyRot like the others) and this legacy path (strafeLegacyRot, below) by
	// an ADS-driven blend factor, rather than living fully on one side or the other. Rolling
	// around the weapon-node pivot displaces the camera laterally (see StrafeRoll.h's
	// GetNodeContribution comment) — invisible at hip-fire, but it drifts iron sights off-center
	// in ADS — so the blend eases toward 100% legacy (pure camera-local roll, no drift) only
	// while ADS is active, and eases back to the orbit-path look at hip-fire.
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

	// CQB Aiming: translate is added AFTER the upward-Z safeguard below alongside sprint-hold/
	// reload-hold/WaterRaise since it's a deliberate large stance offset, not a spring artifact the
	// clamp is meant to catch. Rotate is discarded here (dummyRot) — CQB's rotation now lives
	// entirely in CameraHooks.cpp's HookedMove1stPersonToOrigin (folded into the reference matrix
	// fed to OrbitAroundPivot) rather than this function's legacy a_rotate; see that call site.
	RE::NiPoint3 cqbTrans = { 0.0f, 0.0f, 0.0f };
	CQBAiming::GetNodeContribution(cqbTrans, dummyRot);

	lowerTrans.x += crouchTrans.x + strafeTrans.x + proximityTrans.x + jumpTrans.x + leanTrans.x + lookInertiaTrans.x;
	lowerTrans.y += crouchTrans.y + strafeTrans.y + proximityTrans.y + jumpTrans.y + leanTrans.y + lookInertiaTrans.y;
	lowerTrans.z += crouchTrans.z + strafeTrans.z + proximityTrans.z + jumpTrans.z + leanTrans.z + lookInertiaTrans.z;

	RE::NiPoint3  jitterTrans;
	AdrenalineJitter::GetContribution(jitterTrans, dummyRot); // rotate orbits — see GetOrbitedRotation

	a_translate = {
		(combined.x + s_proceduralSwayTrans.x + s_instabilityOscTrans.x + lowerTrans.x + jitterTrans.x) * s_pipboyFader,
		(combined.y + s_proceduralSwayTrans.y + s_instabilityOscTrans.y + lowerTrans.y + jitterTrans.y) * s_pipboyFader,
		(combined.z + s_proceduralSwayTrans.z + s_instabilityOscTrans.z + lowerTrans.z + jitterTrans.z) * s_pipboyFader
	};

	// Safeguard: clamp upward Z translation
	a_translate.z = std::min(a_translate.z, kMaxUpwardZ);

	// Sprint hold is added AFTER the upward-Z safeguard: holding the weapon at its pre-sprint pose
	// is a legitimate large upward (positive-Z) offset that the clamp would otherwise crush. It
	// reproduces the normal (non-sprinting) weapon position, so it carries no new clipping risk.
	a_translate.x += s_sprintState.offset.x * s_pipboyFader;
	a_translate.y += s_sprintState.offset.y * s_pipboyFader;
	a_translate.z += s_sprintState.offset.z * s_pipboyFader;

	// Reload-ADS-hold is added AFTER the upward-Z safeguard for the same reason sprint-hold is:
	// it's a deliberate large hold-toward-ADS offset, not a spring artifact.
	a_translate.x += s_reloadHoldState.offset.x * s_pipboyFader;
	a_translate.y += s_reloadHoldState.offset.y * s_pipboyFader;
	a_translate.z += s_reloadHoldState.offset.z * s_pipboyFader;

	// CQB Aiming is added AFTER the upward-Z safeguard for the same reason sprint-hold is: it's a
	// deliberate toggled stance offset, not a spring artifact the clamp is meant to catch.
	a_translate.x += cqbTrans.x * s_pipboyFader;
	a_translate.y += cqbTrans.y * s_pipboyFader;
	a_translate.z += cqbTrans.z * s_pipboyFader;

	// WaterRaise is added AFTER the upward-Z safeguard for the same reason sprint-hold is: it's a
	// deliberate large raise to keep the muzzle out of water, not a spring artifact the clamp is
	// meant to catch. X/Y aren't affected by the Z-only clamp either way.
	a_translate.x += waterRaiseTrans.x * s_pipboyFader;
	a_translate.y += waterRaiseTrans.y * s_pipboyFader;
	a_translate.z += waterRaiseTrans.z * s_pipboyFader;

	// Translation oscillator is added last so its Z bypasses the upward-Z clamp.
	a_translate.x += s_translationOscillatorTrans.x * s_pipboyFader;
	a_translate.y += s_translationOscillatorTrans.y * s_pipboyFader;
	a_translate.z += s_translationOscillatorTrans.z * s_pipboyFader;

	// CQB Aiming's translate is deliberately NOT rotated by cqbRot here — three attempts at that
	// (VecMatMul then MatVecMul, with and without an axis-convention permutation) were all
	// confirmed in-game to still be wrong, the last one producing a visible orbit/arc as roll was
	// adjusted. Root cause: this whole a_translate is projected into world space by CameraHooks via
	// s_origCamR (the camera's REAL, un-rolled current orientation) — pre-rotating the LOCAL vector
	// by cqbRot and then feeding it through that SAME UNCHANGED projection just compounds an extra
	// rotation on top of the mismatch instead of fixing it. The real fix is to change what
	// CameraHooks projects THROUGH (augment s_origCamR itself with cqbRot, the same "prepend
	// camera-local on top of the real view" pattern already used for Sprint's rotation), not to
	// pre-rotate the vector here where s_origCamR isn't even in scope — see CameraHooks.cpp's
	// HookedMove1stPersonToOrigin.

	// Rotation: RelaxedLower and the ADS rotation smoother both live here on the legacy camera-local
	// path (both are pose-delta followers — see the exclusion comment above). AdrenalineJitter and
	// the other procedural sources orbit the weapon pivot instead (see GetOrbitedRotation).
	//
	// The ADS offset is accumulated with the -= convention in AccumulateAnimationDelta, i.e.
	// offset = -(cumulative weapon rotation from the ADS baseline). RelaxedLower's known-correct
	// legacy convention is +cumulative, so feed the NEGATED offset into the same matrix builder to
	// match it exactly — this is the inverse (opposing) correction that holds the weapon behind the
	// animation and eases in, rather than the wrong-handed one that overshot on the orbit path.
	RE::NiMatrix3 adsRot = MathUtils::GetCameraRotationMatrix(
		-s_adsRotState.offset.x, -s_adsRotState.offset.y, -s_adsRotState.offset.z);

	// strafeLegacyRot carries StrafeRoll's ADS-blended legacy share (see the StrafeRoll note
	// above and StrafeRoll.h's GetNodeContribution comment) — identity at hip-fire, ramping to
	// the full roll as ADS settles in.
	//
	// cqbRot (CQB Aiming) is deliberately NOT composed here (unlike RelaxedLower/Sprint/Stance/the
	// ADS smoother, the rest of this "pose-delta follower" family). Two earlier placements were
	// tried and reverted: (1) composed here alongside the others — left LookInertia's lag (and
	// every other orbited system) computed entirely in the pre-CQB-tilt frame, so it visibly didn't
	// track CQB's tilt; (2) conjugating cqbRot around the orbited rotation in CameraHooks.cpp while
	// ALSO leaving it composed here — broke ordinary look-tracking, and on top of that double-counts
	// cqbRot (present in both places, not cancelling). CQB's rotation now lives ENTIRELY in
	// CameraHooks.cpp's HookedMove1stPersonToOrigin instead, folded into the reference matrix fed to
	// MathUtils::OrbitAroundPivot (origRotWithCqb) — see that call site for the current approach and
	// its rationale. Do not re-add cqbRot here without removing it there, or it will double-count.
	a_rotate = MathUtils::MatMul(strafeLegacyRot, MathUtils::MatMul(relaxedRot, adsRot));

	// Binary mask: when Pip-Boy / explosion / incapacitated suppression is active,
	// the procedural rotation is fully zeroed to identity — matching the translation
	// gate above. (s_pipboyFader is only ever 0.0 or 1.0, so the old per-element lerp
	// only ever produced identity here.)
	if (s_pipboyFader < 0.999f) {
		a_rotate.MakeIdentity();
	}
}

namespace
{
	// Composes every ORBITED rotation source EXCEPT AdrenalineJitter — InertiaUpdate::
	// GetOrbitedRotation composes jitter on top of this separately, and GetTotalDeviation calls
	// this directly to get a jitter-free bullet-aim rotation. Cancelling jitter back out
	// algebraically (right-multiply by its transpose) only works if it's the rightmost factor of
	// the whole product; computing the jitter-free base directly here avoids that fragility.
	void ComputeOrbitedRotationNoJitter(RE::NiMatrix3& a_rotate)
	{
		// ADS rotation smoothing is NOT composed here. It is a pose-delta follower (same kind as
		// RelaxedLower/Sprint/Stance) and lives on the legacy camera-local path in
		// GetProceduralTransform. It used to be on this orbit path, which produced a wrong-handed
		// overshoot on large GunDown->ADS transitions — see the exclusion note in GetProceduralTransform.

	// Recoil-derived rotation (kRecoil_Rot) — same spring-channel convention as
	// kFlinch_Rot/kExplosion_Rot below (x=Pitch, y=Yaw, z=Roll; recoil doesn't use Roll). Runs
	// on every shot regardless of fire mode; the separate kRecoil_Trans channel (automatic-fire
	// screen-space kick) is collected in GetProceduralTransform instead.
	float recoilPitch = s_recoilRotState.offset.x * ProcRecoil::kRotRadiansPerUnit;
	float recoilYaw   = s_recoilRotState.offset.y * ProcRecoil::kRotRadiansPerUnit;
	RE::NiMatrix3 recoilRot = MathUtils::GetCameraRotationMatrix(0.f, recoilPitch, recoilYaw);

	// Bullet near-miss flinch (small, tight response) — same formulas GetProceduralTransform
	// used before the split.
	float flinchRoll  = s_flinchRotState.offset.z * Flinch::kFlinchRotRadiansPerUnit;
	float flinchPitch = s_flinchRotState.offset.x * Flinch::kFlinchRotRadiansPerUnit;
	float flinchYaw   = s_flinchRotState.offset.y * Flinch::kFlinchRotRadiansPerUnit;

	// Explosion flinch (larger scale — blast waves produce dramatic camera displacement)
	float explosionRoll  = s_explosionRotState.offset.z * Flinch::kExplosionRotRadiansPerUnit;
	float explosionPitch = s_explosionRotState.offset.x * Flinch::kExplosionRotRadiansPerUnit;
	float explosionYaw   = s_explosionRotState.offset.y * Flinch::kExplosionRotRadiansPerUnit;

	RE::NiMatrix3 flinchExplosionRot = MathUtils::GetCameraRotationMatrix(
		flinchRoll + explosionRoll,
		flinchPitch + explosionPitch,
		flinchYaw + explosionYaw
	);

	// FatigueOscillator (breathing sway), WeaponDrift (idle drift), and InstabilityLayer's
	// oscillation rotations are cached each frame from their own Tick() calls (see DoUpdate) —
	// not recomputed here.
	const RE::NiMatrix3& swayRot  = s_proceduralSwayRot;
	const RE::NiMatrix3& driftRot = s_translationOscillatorRot;
	const RE::NiMatrix3& instabilityOscRot = s_instabilityOscRot;

	// Re-invoke every GetNodeContribution-style system for its ROTATE out-param (idempotent reads
	// of already-ticked state, same pattern as the original single-pass composition this replaced —
	// see GetProceduralTransform for the matching translate-only pass over the same calls).
	RE::NiPoint3 dummyTrans;

	RE::NiMatrix3 speedRot;
	speedRot.MakeIdentity();
	SpeedLower::GetNodeContribution(dummyTrans, speedRot);

	RE::NiMatrix3 crouchRot;
	crouchRot.MakeIdentity();
	CrouchLower::GetNodeContribution(dummyTrans, crouchRot);

	// strafeRot picks up only StrafeRoll's orbit-path share (ADS-blended down toward 0 as ADS
	// settles in — the legacy share lives in GetProceduralTransform's a_rotate instead, see the
	// exclusion comment there). strafeLegacyRotUnused is discarded here; this call still needs
	// to run every frame so StrafeRoll's spring state stays ticked/read consistently.
	RE::NiMatrix3 strafeRot;
	strafeRot.MakeIdentity();
	RE::NiMatrix3 strafeLegacyRotUnused;
	strafeLegacyRotUnused.MakeIdentity();
	StrafeRoll::GetNodeContribution(dummyTrans, strafeRot, strafeLegacyRotUnused);

	RE::NiMatrix3 proximityRot;
	proximityRot.MakeIdentity();
	ProximityLower::GetNodeContribution(dummyTrans, proximityRot);

	// RelaxedLower deliberately stays off the orbit path — see the exclusion comment in
	// GetProceduralTransform above; its rotation stays in that function's legacy a_rotate.

	RE::NiMatrix3 jumpRot;
	jumpRot.MakeIdentity();
	JumpImpulse::GetNodeContribution(dummyTrans, jumpRot);

	RE::NiMatrix3 leanRot;
	leanRot.MakeIdentity();
	LeanPositioning::GetNodeContribution(dummyTrans, leanRot);

	RE::NiPoint3  lookInertiaTrans; // unused here — LookInertia's translate stays in the legacy path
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

	a_rotate = MathUtils::MatMul(flinchExplosionRot,
		MathUtils::MatMul(recoilRot,
		MathUtils::MatMul(swayRot,
		MathUtils::MatMul(instabilityOscRot,
		MathUtils::MatMul(driftRot,
		MathUtils::MatMul(lowerRot, lookInertiaRot))))));

		if (s_pipboyFader < 0.999f) {
			a_rotate.MakeIdentity();
		}
	}
}

void InertiaUpdate::GetOrbitedRotation(RE::NiMatrix3& a_rotate)
{
	ComputeOrbitedRotationNoJitter(a_rotate);

	// AdrenalineJitter orbits the weapon pivot too (for visual correctness) but is applied as the
	// outermost/rightmost factor here specifically so GetTotalDeviation can get a jitter-free
	// rotation by calling ComputeOrbitedRotationNoJitter directly instead of needing to
	// algebraically cancel jitter back out of this result.
	RE::NiPoint3  jitterTrans;
	RE::NiMatrix3 jitterRot;
	AdrenalineJitter::GetContribution(jitterTrans, jitterRot);
	a_rotate = MathUtils::MatMul(a_rotate, jitterRot);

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

	FatigueOscillator::Reset();
	InstabilityLayer::Reset();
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

	FatigueOscillator::Reset();
	InstabilityLayer::Reset();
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
		s_flinchRotState.offset.z * Flinch::kFlinchRotRadiansPerUnit, // roll
		s_flinchRotState.offset.x * Flinch::kFlinchRotRadiansPerUnit, // pitch
		s_flinchRotState.offset.y * Flinch::kFlinchRotRadiansPerUnit  // yaw
	};
}

void InertiaUpdate::GetFlinchExplosionContribution(RE::NiPoint3& outTrans, RE::NiPoint3& outRot)
{
	// Same shape as GetFlinchContribution, but the Explosion channels (kExplosion_Trans/
	// kExplosion_Rot) — a separate spring pair from Flinch's, sharing only the same composited
	// matrix in ComputeOrbitedRotationNoJitter, converted with Flinch::kExplosionRotRadiansPerUnit
	// (a bigger degrees-per-unit than kFlinchRotRadiansPerUnit — explosions are a larger-scale kick)
	// instead of kFlinchRotRadiansPerUnit, same x=Pitch/y=Yaw/z=Roll axis convention.
	outTrans = s_explosionTransState.offset;
	outRot = {
		s_explosionRotState.offset.z * Flinch::kExplosionRotRadiansPerUnit, // roll
		s_explosionRotState.offset.x * Flinch::kExplosionRotRadiansPerUnit, // pitch
		s_explosionRotState.offset.y * Flinch::kExplosionRotRadiansPerUnit  // yaw
	};
}

void InertiaUpdate::SeedADSFollower(const RE::NiPoint3& a_transOffset, const RE::NiPoint3& a_rotOffset)
{
	// s_adsState.offset is read directly (see GetADSSpringOffset) with no extra negation, so this
	// reproduces the same translation the caller was already applying.
	s_adsState.offset   = a_transOffset;
	s_adsState.velocity = { 0.f, 0.f, 0.f };
	// GetProceduralTransform reads -s_adsRotState.offset (AccumulateAnimationDelta's -= convention),
	// so negate here to reproduce the same rotation the caller was already applying.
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
		const float fKSpring = FatigueSystem::GetSpringControlFactor();
		const float armCond = FatigueSystem::GetArmConditionFactor();
		const float strLerp = SpecialScaling::GetStrengthLerp();
		const float weaponCurve = std::pow(WeightScaling::GetWeaponWeightLerp(), TransitionTuning::ADS::kWeaponWeightCurveExp);
		const float armLerp = WeightScaling::GetArmArmorWeightLerp();

		float weight = (1.0f - TransitionTuning::ADS::kWeightPenaltyFrac * weaponCurve) * Lerp(1.0f, 0.6f, armLerp);
		float stat = 1.0f + (TransitionTuning::ADS::kStrBonusFrac * strLerp);
		float fatigue = 1.0f - TransitionTuning::ADS::kFatiguePenaltyFrac * (1.0f - fKSpring);
		float cond = 1.0f - TransitionTuning::ADS::kArmConditionPenaltyFrac * (1.0f - armCond);

		return InertiaUpdate::SpringScaleData{
			.kScale = weight * stat * fatigue * cond,
			.weightMult = weight,
			.statMult = stat,
			.fatigueMult = fatigue,
			.condMult = cond,
			.moveMult = 1.0f
		};
	}

	InertiaUpdate::SpringScaleData GetStanceScaleData()
	{
		using namespace MathUtils;
		const float fKSpring = FatigueSystem::GetSpringControlFactor();
		const float legCond = FatigueSystem::GetLegConditionFactor();
		const float agiLerp = SpecialScaling::GetAgilityLerp();
		const float weaponCurve = std::pow(WeightScaling::GetWeaponWeightLerp(), TransitionTuning::Stance::kWeaponWeightCurveExp);
		const float totalLerp = WeightScaling::GetTotalArmorWeightLerp();

		float weight = (1.0f - TransitionTuning::Stance::kWeightPenaltyFrac * weaponCurve) * Lerp(1.0f, 0.6f, totalLerp);
		float stat = 1.0f + (TransitionTuning::Stance::kAgiBonusFrac * agiLerp);
		float fatigue = 1.0f - TransitionTuning::Stance::kFatiguePenaltyFrac * (1.0f - fKSpring);
		float cond = 1.0f - TransitionTuning::Stance::kLegConditionPenaltyFrac * (1.0f - legCond);
		float move = GetMovementKMult(TransitionTuning::Stance::kMovePenaltyFrac);

		return InertiaUpdate::SpringScaleData{
			.kScale = weight * stat * fatigue * cond * move,
			.weightMult = weight,
			.statMult = stat,
			.fatigueMult = fatigue,
			.condMult = cond,
			.moveMult = move
		};
	}

InertiaUpdate::SpringScaleData GetRecoilScaleData()
{
	using namespace MathUtils;
	const float fK = FatigueSystem::GetControlFactor();
	const float armCond = FatigueSystem::GetArmConditionFactor();
	const float strLerp = SpecialScaling::GetStrengthLerp();
	const float weaponCurve = std::pow(WeightScaling::GetWeaponWeightLerp(), ProcRecoil::kWeaponWeightCurveExp);
	const float armLerp = WeightScaling::GetArmArmorWeightLerp();

	float weight = (1.0f - ProcRecoil::kRecoil_WeightPenaltyFrac * weaponCurve) * Lerp(1.0f, 0.6f, armLerp);
	float stat = 1.0f + (ProcRecoil::kRecoil_StrBonusFrac * strLerp);
	float fatigue = 1.0f - ProcRecoil::kRecoil_FatiguePenaltyFrac * (1.0f - fK);
	float cond = 1.0f - ProcRecoil::kRecoil_ArmConditionPenaltyFrac * (1.0f - armCond);
	float move = GetMovementKMult(ProcRecoil::kRecoil_MovePenaltyFrac);
	float crouch = 1.0f + ProcRecoil::kRecoil_CrouchBonusFrac * MovementScaling::GetCrouchBlend();
	float combatPressure = MathUtils::LinearPenaltyKMult(Flinch::GetCombatPressure(), ProcRecoil::kRecoil_CombatPressurePenaltyFrac);
	float pa = SpecialScaling::IsInPowerArmor() ? (1.0f + ProcRecoil::kRecoil_PowerArmorBonusFrac) : 1.0f;

	return InertiaUpdate::SpringScaleData{
		.kScale = weight * stat * fatigue * cond * move * crouch * combatPressure * pa,
		.weightMult = weight,
		.statMult = stat,
		.fatigueMult = fatigue,
		.condMult = cond,
		.moveMult = move,
		.crouchMult = crouch,
		.paMult = pa,
		.combatPressureMult = combatPressure
	};
}

InertiaUpdate::SpringScaleData GetFlinchScaleData()
{
	using namespace MathUtils;
	const float fKSpring = FatigueSystem::GetSpringControlFactor();
	const float armCond = FatigueSystem::GetArmConditionFactor();
	const float flinchWeaponCurve = std::pow(WeightScaling::GetWeaponWeightLerp(), Flinch::kWeaponWeightCurveExp);

	float weight = 1.0f - Flinch::kFlinch_WeightPenaltyFrac * flinchWeaponCurve;
	float cond = 1.0f - Flinch::kFlinch_ArmConditionPenaltyFrac * (1.0f - armCond);
	float fatigue = 1.0f - Flinch::kFlinch_FatiguePenaltyFrac * (1.0f - fKSpring);
	float move = GetMovementKMult(Flinch::kFlinch_MovePenaltyFrac);
	float crouch = 1.0f + Flinch::kFlinch_CrouchBonusFrac * MovementScaling::GetCrouchBlend();
	float pa = SpecialScaling::IsInPowerArmor() ? (1.0f + Flinch::kFlinch_PowerArmorBonusFrac) : 1.0f;

	return InertiaUpdate::SpringScaleData{
		.kScale = weight * cond * fatigue * move * crouch * pa,
		.weightMult = weight,
		.statMult = 1.0f,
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
	const float fKSpring = FatigueSystem::GetSpringControlFactor();
	const float armCond = FatigueSystem::GetArmConditionFactor();
	const float explosionWeaponCurve = std::pow(WeightScaling::GetWeaponWeightLerp(), Flinch::kWeaponWeightCurveExp);

	float weight = 1.0f - Flinch::kExplosion_WeightPenaltyFrac * explosionWeaponCurve;
	float cond = 1.0f - Flinch::kExplosion_ArmConditionPenaltyFrac * (1.0f - armCond);
	float fatigue = 1.0f - Flinch::kExplosion_FatiguePenaltyFrac * (1.0f - fKSpring);
	float move = GetMovementKMult(Flinch::kExplosion_MovePenaltyFrac);
	float crouch = 1.0f + Flinch::kExplosion_CrouchBonusFrac * MovementScaling::GetCrouchBlend();
	float pa = SpecialScaling::IsInPowerArmor() ? (1.0f + Flinch::kExplosion_PowerArmorBonusFrac) : 1.0f;

	return InertiaUpdate::SpringScaleData{
		.kScale = weight * cond * fatigue * move * crouch * pa,
		.weightMult = weight,
		.statMult = 1.0f,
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
	RE::NiMatrix3 rotate;
	GetProceduralTransform(translate, rotate);

	// CameraHooks composes the legacy rotate (above) first, then left-composes the orbited rotation
	// on top of THAT — see MathUtils::OrbitAroundPivot's derivation (it applies MatTranspose(rotDelta)
	// as the effective local-frame rotation, which works out to writing back
	// MatMul(rotDelta, campRotAfterLegacy) onto the engine's world.rotate). Match that same
	// effective delta here so the bullet aims where the visually-composited barrel actually ends
	// up pointing.
	// Jitter is cosmetic camera shake — it does not represent where the barrel is pointing, so use
	// the jitter-EXCLUDED orbited rotation directly (ComputeOrbitedRotationNoJitter) rather than
	// calling GetOrbitedRotation and algebraically cancelling jitter back out — that cancellation
	// only works if jitter is the rightmost factor of the whole product, which isn't guaranteed.
	RE::NiMatrix3 orbitedRot;
	ComputeOrbitedRotationNoJitter(orbitedRot);
	rotate = MathUtils::MatMul(orbitedRot, rotate);

	// Fold in the ANIMATION-driven barrel pose (sprint pose, relaxed-lower pose,
	// etc.). GetProceduralTransform's rotate only carries the mod's PROCEDURAL
	// rotations (WeaponDrift/StrafeRoll/JumpImpulse/ADS) — it does not know where
	// the game animation is actually pointing the weapon. CameraHooks measures the
	// live weapon-node orientation relative to a captured neutral "ready" pose and
	// exposes it as screen-frame euler (same convention as GetCameraRotationMatrix).
	// This is a direct pose measurement, so it stays offset for as long as the
	// weapon is held in that pose (no follower decay), and is identity when the
	// weapon is at its neutral ready pose.
	float barRoll = 0.f, barPitch = 0.f, barYaw = 0.f;
	CameraHooks::GetBarrelPoseDeviation(barRoll, barPitch, barYaw);
	// Transpose (= inverse rotation): the measured pose delta is neutral->current;
	// the bullet deviation needs the opposite handedness to aim where the barrel
	// points (validated in-game — the un-transposed form deviated the wrong way).
	RE::NiMatrix3 barrelPoseRot = MathUtils::MatTranspose(
		MathUtils::GetCameraRotationMatrix(barRoll, barPitch, barYaw));

	// The pose above is the RAW game-animation pose. For sprint the base-game
	// transition is snappy; the mod smooths it by holding the weapon via the render
	// camera (GetSprintRotation). The bullet must follow the SMOOTHED (visible)
	// weapon, i.e. the raw pose seen through that hold. Left-composing the hold makes
	// the deviation ≈0 during the full hold and ease out to the raw pose as the hold
	// releases (S ≈ rawPose while holding, so S·rawPose^T ≈ identity). Identity when
	// not sprinting, so relaxed-lower (already smooth via GunDown) is unaffected.
	RE::NiMatrix3 sprintHold;
	GetSprintRotation(sprintHold);
	barrelPoseRot = MathUtils::MatMul(sprintHold, barrelPoseRot);

	rotate = MathUtils::MatMul(barrelPoseRot, rotate);

	// Return the composed LOCAL (camera-relative, node-frame X=Fwd/Y=Up/Z=Right) deviation
	// matrix directly. Do NOT decompose this into two scalar angles and add them onto the
	// shot's world xAngle/zAngle — that additive shortcut is only a first-order approximation
	// valid near level aim; it diverges (yaw-only, worsening smoothly, independent of heading)
	// as the camera's pitch approaches vertical, since camera-relative yaw and world yaw stop
	// corresponding 1:1 near the poles. Callers must compose this matrix with the shot's actual
	// base world angles via MathUtils::ComposeWorldAimAngles instead.
	outRotate = rotate;
}
