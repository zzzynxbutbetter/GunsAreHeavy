#include "pch.h"
#include "ViewmodelDoF.h"
#include "RaiseSuppression.h"
#include "CameraHooks.h"
#include "Flinch.h"
#include "SharedTuning.h"

namespace
{
	using namespace ViewmodelDoF;  // tuning constants now live in ViewmodelDoF.h

	static RE::TESImageSpaceModifier* s_viewmodelDoFImod              = nullptr;
	static RE::TESImageSpaceModifier* s_viewmodelADSDofImod           = nullptr;
	static RE::TESImageSpaceModifier* s_viewmodelPersistentADSDofImod = nullptr;

	static float s_adsElapsed   = 0.0f;
	static float s_reapplyAccum = 0.0f;
	static bool  s_adsActive    = false;
	static float s_dofBlendIn   = 1.0f;  // 0 while suppressive fire IMOD active, 1 otherwise; gates all DoF apply calls
	static float s_lastAppliedPersistentStrength = 0.0f; // last strength actually written to the persistent ADS imod — see DebugData::lastAppliedStrength

	using ApplyIMOD_t = void(*)(RE::TESImageSpaceModifier*, float, RE::NiAVObject*);
	static REL::Relocation<ApplyIMOD_t> s_applyIMOD{ REL::ID(179769) };
}

namespace ViewmodelDoF
{
	void Initialize()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!dh) return;

		RE::TESFile* foundFile = nullptr;
		bool isSmall = false;

		// Iterate through smallFiles first (for ESL-flagged ESPs)
		for (auto* file : dh->compiledFileCollection.smallFiles) {
			if (file && _stricmp(file->GetFilename().data(), "GunsAreHeavy.esp") == 0) {
				foundFile = file;
				isSmall = true;
				break;
			}
		}

		// Fallback to standard files if not found in smallFiles
		if (!foundFile) {
			for (auto* file : dh->compiledFileCollection.files) {
				if (file && _stricmp(file->GetFilename().data(), "GunsAreHeavy.esp") == 0) {
					foundFile = file;
					isSmall = false;
					break;
				}
			}
		}

		if (foundFile) {
			std::uint32_t fullID_hip = 0;
			std::uint32_t fullID_ads  = 0;
		std::uint32_t fullID_persistent = 0;
			if (isSmall) {
				const auto compileIndex = std::uint32_t(foundFile->GetSmallFileCompileIndex()) << 12;
				fullID_hip        = 0xFE000000 | compileIndex | 0x004; // ViewmodelDoFImod
				fullID_ads        = 0xFE000000 | compileIndex | 0x005; // ViewmodelADSDofImod
				fullID_persistent = 0xFE000000 | compileIndex | 0x006; // ViewmodelPersistentADSDofImod
			} else {
				const auto compileIndex = std::uint32_t(foundFile->GetCompileIndex()) << 24;
				fullID_hip        = compileIndex | 0x004;
				fullID_ads        = compileIndex | 0x005;
				fullID_persistent = compileIndex | 0x006;
			}
			s_viewmodelDoFImod              = static_cast<RE::TESImageSpaceModifier*>(RE::TESForm::GetFormByID(fullID_hip));
			s_viewmodelADSDofImod           = static_cast<RE::TESImageSpaceModifier*>(RE::TESForm::GetFormByID(fullID_ads));
			s_viewmodelPersistentADSDofImod = static_cast<RE::TESImageSpaceModifier*>(RE::TESForm::GetFormByID(fullID_persistent));
		}

		auto logFormResult = [](RE::TESImageSpaceModifier* a_form, const char* a_edid, std::uint32_t a_localID) {
			if (a_form) {
				F4SE::log::info("[ViewmodelDoF] Resolved {} from GunsAreHeavy.esp: FormID={:08X}", a_edid, a_form->formID);
			} else {
				F4SE::log::warn("[ViewmodelDoF] {} (GunsAreHeavy.esp:0x{:X}) not found!", a_edid, a_localID);
			}
		};

		logFormResult(s_viewmodelDoFImod,              "ViewmodelDoFImod",              0x004);
		logFormResult(s_viewmodelADSDofImod,           "ViewmodelADSDofImod",           0x005);
		logFormResult(s_viewmodelPersistentADSDofImod, "ViewmodelPersistentADSDofImod", 0x006);
	}

	void OnFire()
	{
		if (!kEnabled) return;

		auto* playerCam = RE::PlayerCamera::GetSingleton();
		if (playerCam && playerCam->currentState && playerCam->currentState->id == RE::CameraStates::kFirstPerson) {
			bool isADS = RaiseSuppression::IsADSActive();
			if (isADS) {
				float s_ads = std::clamp(kADSFireStrength, 0.0f, 0.5f) * s_dofBlendIn;
				if (s_viewmodelADSDofImod && s_ads > 0.0f) {
					s_applyIMOD(s_viewmodelADSDofImod, s_ads, nullptr);
				}
			} else {
				float s_hip = std::clamp(kHipfireBlurStrength, 0.0f, 0.5f) * s_dofBlendIn;
				if (s_viewmodelDoFImod && s_hip > 0.0f) {
					s_applyIMOD(s_viewmodelDoFImod, s_hip, nullptr);
				}
			}
		}
	}

	void OnADSEnter()
	{
		if (!kEnabled) return;

		if constexpr (kFocusOnADSEntry) {
			float s_focus = std::clamp(kADSFocusStrength, 0.0f, 0.5f) * s_dofBlendIn;
			if (s_viewmodelADSDofImod && s_focus > 0.0f)
				s_applyIMOD(s_viewmodelADSDofImod, s_focus, nullptr);
		}

		if constexpr (!kPersistentADSDoF) return;
		s_adsActive    = true;
		s_adsElapsed   = 0.0f;
		s_reapplyAccum = 0.0f;
	}

	void OnADSExit()
	{
		s_adsActive    = false;
		s_adsElapsed   = 0.0f;
		s_reapplyAccum = 0.0f;
		s_lastAppliedPersistentStrength = 0.0f;
	}

	void Tick(float dt)
	{
		if (!kEnabled) return;
		if constexpr (!kPersistentADSDoF) return;

		s_dofBlendIn = (Flinch::GetVignetteLevel() > 0.0f) ? 0.0f : 1.0f;

		if (!s_adsActive) return;

		auto* playerCam = RE::PlayerCamera::GetSingleton();
		if (!playerCam || !playerCam->currentState ||
			playerCam->currentState->id != RE::CameraStates::kFirstPerson) return;

		s_adsElapsed += dt;

		const float mag = std::max(CameraHooks::GetCurrentZoomMagnification(), 1.0f);
		const float zoomBlend = std::clamp(
			(mag - 1.0f) / (SharedTuning::kMaxZoomMagnification - 1.0f), 0.0f, 1.0f);
		const float targetStrength = kADSMaxStrength * zoomBlend;

		float strength;
		if (s_adsElapsed < kRampDuration) {
			// Ramp phase: apply every frame with linearly increasing strength.
			strength = (s_adsElapsed / kRampDuration) * targetStrength;
		} else {
			// Steady phase: re-apply periodically to hold initial conditions.
			s_reapplyAccum += dt;
			if (s_reapplyAccum < kReapplyInterval) return;
			s_reapplyAccum = 0.0f;
			strength = targetStrength;
		}

		strength *= s_dofBlendIn;
		if (s_viewmodelPersistentADSDofImod && strength > 0.0f) {
			s_applyIMOD(s_viewmodelPersistentADSDofImod, strength, nullptr);
			s_lastAppliedPersistentStrength = strength;
		}
	}

#ifdef GUNSAREHEAVY_OVERLAY
	ViewmodelDoF::DebugData ViewmodelDoF::GetDebugData()
	{
		DebugData dd;
		dd.hipfireBlurStrength = kHipfireBlurStrength;
		dd.adsFireStrength = kADSFireStrength;
		dd.adsFocusStrength = kADSFocusStrength;
		dd.adsMaxStrength = kADSMaxStrength;
		dd.persistentADSDoF = kPersistentADSDoF;
		dd.focusOnADSEntry = kFocusOnADSEntry;
		dd.rampDuration = kRampDuration;
		dd.reapplyInterval = kReapplyInterval;

		dd.adsElapsed = s_adsElapsed;
		dd.reapplyAccum = s_reapplyAccum;
		dd.adsActive = s_adsActive;
		dd.dofBlendIn = s_dofBlendIn;

		dd.hipfireImodResolved = (s_viewmodelDoFImod != nullptr);
		dd.adsImodResolved = (s_viewmodelADSDofImod != nullptr);
		dd.persistentImodResolved = (s_viewmodelPersistentADSDofImod != nullptr);

		dd.currentZoom = (std::max)(CameraHooks::GetCurrentZoomMagnification(), 1.0f);
		const float dbgZoomBlend = (std::clamp)(
			(dd.currentZoom - 1.0f) / (SharedTuning::kMaxZoomMagnification - 1.0f), 0.0f, 1.0f);
		dd.targetStrength = kADSMaxStrength * dbgZoomBlend;

		dd.lastAppliedStrength = s_lastAppliedPersistentStrength;

		return dd;
	}
#endif
}
