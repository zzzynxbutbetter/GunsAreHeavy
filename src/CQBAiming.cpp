#include "pch.h"
#include <Windows.h> // GetAsyncKeyState — see IsModifierHeld
#include "CQBAiming.h"
#include "HotkeyBinding.h"
#include "RaiseSuppression.h"
#include "ReloadADSHold.h"
#include "WaterRaise.h"
#include "InputBlockHooks.h"
#include "MathUtils.h"
#include "CameraHooks.h"
#include "WeightScaling.h"
#include "SpecialScaling.h"
#include "FatigueSystem.h"
#include "MovementScaling.h"
#include "Flinch.h"

namespace
{
	using namespace CQBAiming;

	static bool  s_desiredOn  = false; // player's toggle intent, independent of the gate
	static bool  s_remember   = kRememberDefault; // survives a gate-loss (e.g. ADS reload) when true
	static float s_factor     = 0.f;   // 0..1 pose-blend factor
	static float s_velocity   = 0.f;

	// ---- Anchor-swap / depth-cancellation compensation (camComp) ----
	// See ARCHITECTURE.md#CQBAiming for the freeze architecture and the reverted designs.
	static RE::NiPoint3 s_hipfireCamPos{ 0.f, 0.f, 0.f };
	static bool         s_hipfireCamValid = false;
	static RE::NiPoint3 s_camCompScreen{ 0.f, 0.f, 0.f }; // live during the blend window, then held
	static bool         s_campCompFrozen = false;
	static float        s_campCompBlendTimer = 0.f;
	static constexpr float kCamCompBlendWindowSec = 0.3f; // matches the pose-factor spring's rough settle time
	static bool         s_wasADSActiveForBlend = false; // edge-detects a_isADSActive, not CQBAiming::IsActive()

	// Screen convention: x=right/lateral, y=forward/depth, z=up. Unlike ReloadADSHold's version, no
	// RemoveDepthComponent step — CQB cancels the depth axis too.
	RE::NiPoint3 ProjectDispToScreen(const RE::NiPoint3& a_worldDisp, const RE::NiMatrix3& a_camRenderRot)
	{
		const RE::NiPoint3 game = MathUtils::VecMatMul(a_worldDisp, MathUtils::MatTranspose(a_camRenderRot));
		return { game.z, game.x, game.y };
	}

	// Hipfire baseline is only trusted once this has held past kCamCompHipfireSettleSec — see
	// ARCHITECTURE.md#CQBAiming (a short frame-count gate caused a jolt on ADS exit).
	static float s_notADSTimer = 0.f;
	static constexpr float kCamCompHipfireSettleSec = 0.3f;

	// ---- Scope IMAD suppression (night vision etc.) ----
	// Scales the active "zd_" zoom-data IMAD's strength with the CQB pose blend; held at 0 and removed on ADS exit.
	// See ARCHITECTURE.md#CQBAiming.
	static std::uintptr_t s_scaledInst   = 0;
	static float          s_origStrength = 1.f;
	static bool           s_heldZero     = false; // CQB on when first seen, or fully engaged since
	static bool           s_wroteStrength = false;
	static bool           s_killed        = false; // exit-time removal already issued for this instance
	static RE::TESImageSpaceModifier* s_pendingKill = nullptr;

	bool ScaleZoomImodStrength(std::uintptr_t a_inst, float a_blendScale, bool a_desired, bool a_restoring)
	{
		__try {
			const char* e = nullptr;
			auto* imod = *reinterpret_cast<RE::TESImageSpaceModifier**>(a_inst + 0x28);
			if (imod) e = imod->GetFormEditorID();
			if (!e || _strnicmp(e, "zd_", 3) != 0) return false;
			auto& strength = *reinterpret_cast<float*>(a_inst + 0x10);
			if (a_inst != s_scaledInst) {
				s_scaledInst    = a_inst;
				s_origStrength  = strength;
				s_heldZero      = a_desired;
				s_wroteStrength = false;
				s_killed        = false;
			}
			const bool adsUp = RaiseSuppression::IsADSActive();
			if (a_desired && (a_blendScale <= 0.001f || !adsUp)) s_heldZero = true; // engaged, or ADS exiting with CQB on: stay at 0
			else if (!a_desired && adsUp) s_heldZero = false;           // released in ADS: fade back in with the pose
			if (s_heldZero && !adsUp && !s_killed) { // invisible anyway; skip the IMAD's visible end animation
				s_pendingKill = imod;
				s_killed      = true;
			}
			if (!a_restoring) {
				strength = s_origStrength * ((s_heldZero && (a_desired || !adsUp)) ? 0.f : a_blendScale);
				s_wroteStrength = true;
			} else if (s_wroteStrength) {
				strength = s_origStrength;
				s_wroteStrength = false;
				s_heldZero      = false;
			}
			return true;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}

	// a_blendScale = 1 - pose factor. Restores (and stops writing) once CQB is off and the blend is back to 1.
	void UpdateScopeImod(float a_blendScale, bool a_desired)
	{
		static REL::Relocation<std::uintptr_t*> imodManager{ REL::ID(1194835) };
		if (!*imodManager) return;
		const bool restoring = a_blendScale >= 1.f && !a_desired && !(s_heldZero && !RaiseSuppression::IsADSActive());

		// Manager list: head node at manager+0xA0, node = { instance, next }.
		bool found = false;
		auto node = *imodManager + 0xA0;
		for (int n = 0; node && n < 32; ++n, node = *reinterpret_cast<std::uintptr_t*>(node + 8)) {
			const auto inst = *reinterpret_cast<std::uintptr_t*>(node);
			if (inst && ScaleZoomImodStrength(inst, a_blendScale, a_desired, restoring)) found = true;
		}
		if (s_pendingKill) {
			static REL::Relocation<void (*)(RE::TESImageSpaceModifier*)> stopByForm{ REL::ID(217873) };
			stopByForm(s_pendingKill);
			s_pendingKill = nullptr;
			return; // list changed; next tick re-registers/cleans up
		}
		if (!found) {
			s_scaledInst    = 0;
			s_heldZero      = false;
			s_wroteStrength = false;
		}
	}

	bool ComputeAvailable()
	{
		return RaiseSuppression::IsADSActive()
			&& !ReloadADSHold::IsActive()
			&& WaterRaise::GetRaiseFactor() <= WaterRaise::kInputBlockThreshold;
	}

	// Shared by Tick() and GetDebugData() — CQB has only one spring state, unlike RelaxedLower's
	// lower/raise/fast-raise branches.
	struct SpringKBreakdown
	{
		float effectiveK = 0.f;
		float weightMult = 1.f, statMult = 1.f, fatigueMult = 1.f, armCondMult = 1.f,
		      moveMult = 1.f, crouchMult = 1.f, combatPressureMult = 1.f, powerArmorMult = 1.f;
	};

	// Ground-truth isolation: while any Scaling simulate toggle is on, every other term reads neutral.
	// See ARCHITECTURE.md#CQBAiming.
	SpringKBreakdown ComputeEffectiveSpringK(float a_baseK)
	{
		const bool simWeapon         = kSimWeightPenalty;
		const bool simArmArmor       = kSimArmArmorWeightPenalty;
		const bool simFatigue        = kSimFatiguePenalty;
		const bool simStr            = kSimStrBonus;
		const bool simMove           = kSimMovePenalty;
		const bool simCrouch         = kSimCrouchBonus;
		const bool simPowerArmor     = kSimPowerArmorBonus;
		const bool simArmCond        = kSimArmConditionPenalty;
		const bool simCombatPressure = kSimCombatPressurePenalty;
		const bool anySim = simWeapon || simArmArmor || simFatigue || simStr || simMove ||
			simCrouch || simPowerArmor || simArmCond || simCombatPressure;

		const float weaponLerp = simWeapon ? 1.0f : (anySim ? 0.0f : WeightScaling::GetWeaponWeightLerp());
		const float armLerp    = simArmArmor ? 1.0f : (anySim ? 0.0f : WeightScaling::GetArmArmorWeightLerp());
		const float strLerp    = simStr ? 1.0f : (anySim ? 0.0f : SpecialScaling::GetStrengthLerp());
		// fatigueFactor/armCond read as "1.0 = full/no penalty" — force 0.0 to simulate 0 AP / fully
		// crippled, or 1.0 (the neutral/no-penalty value) while some OTHER term is being isolated.
		const float fatigueFactor = simFatigue ? 0.0f : (anySim ? 1.0f : FatigueSystem::GetControlFactor());
		const float armCond  = simArmCond ? 0.0f : (anySim ? 1.0f : FatigueSystem::GetArmConditionFactor());
		const float speedFactor    = simMove ? 1.0f : (anySim ? 0.0f : MovementScaling::GetSpeedFactor());
		const float crouchBlend    = simCrouch ? 1.0f : (anySim ? 0.0f : MovementScaling::GetCrouchBlend());
		const float combatPressure = simCombatPressure ? 1.0f : (anySim ? 0.0f : Flinch::GetCombatPressure());
		const bool  powerArmorActive = simPowerArmor ? true : (anySim ? false : SpecialScaling::IsInPowerArmor());

		SpringKBreakdown b{};
		b.weightMult        = (1.0f - kWeightPenaltyFrac * weaponLerp) * (1.0f - kArmArmorWeightPenaltyFrac * armLerp);
		b.statMult          = 1.0f + kStrBonusFrac * strLerp;
		b.fatigueMult       = 1.0f - kFatiguePenaltyFrac * (1.0f - fatigueFactor);
		b.armCondMult       = 1.0f - kArmConditionPenaltyFrac * (1.0f - armCond);
		b.moveMult          = MathUtils::LinearPenaltyKMult(speedFactor, kMovePenaltyFrac);
		b.crouchMult        = 1.0f + kCrouchBonusFrac * crouchBlend;
		b.combatPressureMult = MathUtils::LinearPenaltyKMult(combatPressure, kCombatPressurePenaltyFrac);
		b.powerArmorMult    = powerArmorActive ? (1.0f + kPowerArmorBonusFrac) : 1.0f;
		b.effectiveK = a_baseK * b.weightMult * b.statMult * b.fatigueMult * b.armCondMult
		             * b.moveMult * b.crouchMult * b.combatPressureMult * b.powerArmorMult;
		return b;
	}
}

namespace CQBAiming
{
	void Install()
	{
		Reset();
	}

	void Tick(float dt)
	{
		if (!kEnabled) {
			UpdateScopeImod(1.f, false);
			return;
		}

		const bool available = ComputeAvailable();
		const float target = (s_desiredOn && available) ? 1.0f : 0.0f;

		const float effectiveK = ComputeEffectiveSpringK(kSpringK).effectiveK;
		const float c = MathUtils::CriticalDamping(effectiveK, kDampingRatio);
		MathUtils::ExecuteSubsteps(dt, [&](float stepDt) {
			const float accel = effectiveK * (target - s_factor) - c * s_velocity;
			s_velocity += accel * stepDt;
			s_factor += s_velocity * stepDt;
		});

		s_factor = std::clamp(s_factor, 0.0f, 1.0f);
		UpdateScopeImod(1.0f - s_factor, s_desiredOn);
	}

	void Reset()
	{
		s_desiredOn = false;
		s_factor    = 0.f;
		s_velocity  = 0.f;

		s_hipfireCamValid = false;
		s_notADSTimer     = 0.f;
		s_camCompScreen      = { 0.f, 0.f, 0.f };
		s_campCompFrozen     = false;
		s_campCompBlendTimer = 0.f;
		s_wasADSActiveForBlend = false;
	}

	void Toggle()
	{
		if (!kEnabled) return;

		if (ComputeAvailable()) {
			s_desiredOn = !s_desiredOn;
		}
	}

	// Menu simulate toggle: sets the pose state directly (unlike Toggle()'s flip). Turning on auto-enters ADS with a
	// one-shot press if needed; turning off leaves ADS alone. See kSimTogglePose.
	void SetSimulatedActive(bool a_active)
	{
		if (!kEnabled) return;

		if (a_active) {
			if (!ComputeAvailable()) {
				InputBlockHooks::RequestSyntheticADSPress();
			}
			s_desiredOn = true;
		} else {
			s_desiredOn = false;
		}
	}

	void OnADSEnter()
	{
		if (!kEnabled) return;

		if (!s_remember) {
			s_desiredOn = false;
		}
	}

	bool IsMouseHotkey()
	{
		return HotkeyBinding::IsMouse(kHotkeyCode);
	}

	std::int32_t GetMouseHotkeyIndex()
	{
		return HotkeyBinding::MouseIndex(kHotkeyCode);
	}

	// GetAsyncKeyState reads physical key state, so it doesn't matter whether the modifier went down before or after
	// the hotkey, and no event state machine is needed. See ARCHITECTURE.md#CQBAiming.
	bool IsModifierHeld()
	{
		return HotkeyBinding::IsModifierHeld(kHotkeyModifierCode);
	}

	void SetRemember(bool enabled) { s_remember = enabled; }
	bool GetRemember() { return s_remember; }

	bool IsActive()
	{
		return kEnabled && s_desiredOn && ComputeAvailable();
	}

	bool IsAvailable()
	{
		return kEnabled && ComputeAvailable();
	}

	float GetFactor() { return kEnabled ? s_factor : 0.f; }

	void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outRotate)
	{
		if (!kEnabled) {
			outTranslate = { 0.f, 0.f, 0.f };
			outRotate.MakeIdentity();
			return;
		}

		const float f = s_factor;

		// s_camCompScreen is a frozen screen-space value in this translate's convention, so a plain add works.
		// See ARCHITECTURE.md#CQBAiming.
		outTranslate = {
			kTranslateX * f + s_camCompScreen.x * f,
			kTranslateY * f + s_camCompScreen.y * f,
			kTranslateZ * f + s_camCompScreen.z * f
		};

		// Roll/pitch/yaw are read fresh from their tunables (degrees) every frame, not cached in
		// s_params — see CQBAiming.h's Params comment.
		outRotate = MathUtils::GetCameraRotationMatrix(
			MathUtils::DegToRad(kPoseRollAngleDeg) * f,
			MathUtils::DegToRad(kPosePitchAngleDeg) * f,
			MathUtils::DegToRad(kPoseYawAngleDeg) * f
		);
	}

	void UpdateCamComp(const RE::NiPoint3& a_camStanceFreeWorld, const RE::NiMatrix3& a_camRenderRot, bool a_isADSActive, float a_dt)
	{
		if (!kEnabled) {
			s_camCompScreen = { 0.f, 0.f, 0.f };
			return;
		}

		const bool stanceTransitionNow = CameraHooks::IsStanceTransitionActive();

		if (a_isADSActive) {
			s_notADSTimer = 0.f;
		} else {
			s_notADSTimer += a_dt;
			if (s_notADSTimer >= kCamCompHipfireSettleSec) {
				s_hipfireCamPos   = a_camStanceFreeWorld;
				s_hipfireCamValid = true;
			}
		}

		// Blend window re-arms on the not-ADS -> ADS edge only, never on CQB's own toggle — see
		// ARCHITECTURE.md#CQBAiming.
		if (a_isADSActive && !s_wasADSActiveForBlend) {
			s_campCompFrozen     = false;
			s_campCompBlendTimer = 0.f;
		}
		s_wasADSActiveForBlend = a_isADSActive;

		// Gated on a_isADSActive, not IsActive(): tracking runs for the whole ADS hold. A stance transition while tracking
		// commits immediately (pause/resume gave a ~41-unit jump). See ARCHITECTURE.md#CQBAiming.
		if (a_isADSActive && s_hipfireCamValid && !s_campCompFrozen) {
			if (stanceTransitionNow) {
				s_campCompFrozen = true;
			} else {
				const RE::NiPoint3 disp = {
					a_camStanceFreeWorld.x - s_hipfireCamPos.x,
					a_camStanceFreeWorld.y - s_hipfireCamPos.y,
					a_camStanceFreeWorld.z - s_hipfireCamPos.z
				};
				// Negated — must cancel the measured drift, not double it. See ARCHITECTURE.md#CQBAiming.
				const RE::NiPoint3 dispScreen = ProjectDispToScreen(disp, a_camRenderRot);
				s_camCompScreen = { -dispScreen.x, -dispScreen.y, -dispScreen.z };

				s_campCompBlendTimer += a_dt;
				if (s_campCompBlendTimer >= kCamCompBlendWindowSec) {
					s_campCompFrozen = true;
				}
			}
		}
		// else: s_camCompScreen holds whatever it was last set to (zero, or the frozen value).
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		const SpringKBreakdown b = ComputeEffectiveSpringK(kSpringK);
		const float c = MathUtils::CriticalDamping(b.effectiveK, kDampingRatio);

		return DebugData{
			.active     = IsActive(),
			.available  = ComputeAvailable(),
			.desiredOn  = s_desiredOn,
			.remember   = s_remember,
			.factor     = s_factor,
			.velocity   = s_velocity,
			.stiffnessK = b.effectiveK,
			.dampingC   = c,
			.camCompScreen = s_camCompScreen,
			.weightMult = b.weightMult,
			.statMult = b.statMult,
			.fatigueMult = b.fatigueMult,
			.armCondMult = b.armCondMult,
			.moveMult = b.moveMult,
			.crouchMult = b.crouchMult,
			.combatPressureMult = b.combatPressureMult,
			.powerArmorMult = b.powerArmorMult
		};
	}
#endif
}
