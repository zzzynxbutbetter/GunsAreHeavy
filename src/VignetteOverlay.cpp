#include "pch.h"
#include "VignetteOverlay.h"
#include "Flinch.h"

namespace
{
	static RE::NiPointer<RE::BSShaderProperty> s_shaderProp;
	static RE::NiAVObject*       s_lastRoot   = nullptr;
	static constexpr const char* kVigNodeName = "AnimInertia_Vignette";

	static RE::BGSReferenceEffect* s_vignetteRfct     = nullptr;
	static bool                    s_played           = false;
	static float                   s_lastAppliedAlpha = 0.f;
	static bool                    s_nodeLookupFailed = false;

	// ReferenceEffect::InstantiateTransientHitEffect<BGSArtObject/TESEffectShader, ...> —
	// the two functions VisualEffect.Play() dispatches to depending on whether the RFCT
	// form carries an art object or an effect shader (BGSReferenceEffect::Data, TESForms.h).
	// Args mirror the decompiled dispatcher exactly: target, art/shader, duration,
	// facingTarget, useCameraController (data.flags bit1), cameraCtrlFlag (data.flags
	// bit2), attachNode (always null here), initFlag (always false here).
	using InstantiateArt_t    = void*(*)(RE::TESObjectREFR*, RE::BGSArtObject*, float, RE::TESObjectREFR*, bool, bool, RE::NiAVObject*, bool);
	using InstantiateShader_t = void*(*)(RE::TESObjectREFR*, RE::TESEffectShader*, float, RE::TESObjectREFR*, bool, bool, RE::NiAVObject*, bool);
	static REL::Relocation<InstantiateArt_t>    s_instantiateArt{ REL::ID(357908) };
	static REL::Relocation<InstantiateShader_t> s_instantiateShader{ REL::ID(652173) };

	// ProcessLists::FinishModelEffect/FinishShaderEffect — what VisualEffect.Stop() calls.
	// ProcessLists has no CommonLibF4 layout; treated as an opaque "this" pointer that's
	// only ever passed through, never dereferenced by us.
	using FinishModelEffect_t  = void(*)(std::uintptr_t, RE::TESObjectREFR*, RE::BGSArtObject*);
	using FinishShaderEffect_t = void(*)(std::uintptr_t, RE::TESObjectREFR*, RE::TESEffectShader*);
	static REL::Relocation<FinishModelEffect_t>  s_finishModelEffect{ REL::ID(618000) };
	static REL::Relocation<FinishShaderEffect_t> s_finishShaderEffect{ REL::ID(631860) };
	static REL::Relocation<std::uintptr_t*>      s_processLists{ REL::ID(1569706) };

	RE::BSShaderProperty* FindShaderProp(RE::NiNode* a_node)
	{
		for (auto& childPtr : a_node->children) {
			auto* child = childPtr.get();
			if (!child) continue;

			if (child->IsGeometry()) {
				// NiAVObject (0x120) + BSBound (0x10) = 0x130. Skin instance at 0x130 is
				// null for a static screen quad, so the shader property lands at 0x138.
				for (auto offset : { 0x130u, 0x138u, 0x140u }) {
					auto rawPtr = *reinterpret_cast<std::uintptr_t*>(
						reinterpret_cast<std::uint8_t*>(child) + offset);
					if (rawPtr < 0x10000u) continue;
					auto* prop = reinterpret_cast<RE::BSShaderProperty*>(rawPtr);
					const auto* rtti = prop->GetRTTI();
					if (rtti && rtti->name && std::strstr(rtti->name, "ShaderProperty"))
						return prop;
				}
			}

			if (auto* node = child->IsNode())
				if (auto* found = FindShaderProp(node))
					return found;
		}
		return nullptr;
	}

	// Native equivalent of VignetteControl.psc's VignetteVFX.Play(player, -1.0, None).
	// No-ops (and is retried by the next UpdateAlpha() call) if the player has no 3D yet —
	// this mirrors the decompiled mem_VisualEffect_Play dispatcher's own gate exactly, so
	// there's no guessing about when it's safe to fire.
	void Play()
	{
		if (!s_vignetteRfct || s_played) return;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || !player->Get3D()) return;

		const auto& data = s_vignetteRfct->data;
		const bool useCameraController = (data.flags >> 1) & 1u;
		const bool cameraCtrlFlag      = (data.flags >> 2) & 1u;

		if (data.artObject) {
			s_instantiateArt(player, data.artObject, -1.0f, nullptr, useCameraController, cameraCtrlFlag, nullptr, false);
			s_played = true;
		} else if (data.effectShader) {
			s_instantiateShader(player, data.effectShader, -1.0f, nullptr, useCameraController, cameraCtrlFlag, nullptr, false);
			s_played = true;
		}

		if (s_played)
			spdlog::info("[VignetteOverlay] Native Play() fired for GAH_VignetteRfct");
	}

	// Native equivalent of VignetteVFX.Stop(player).
	void Stop()
	{
		if (!s_played || !s_vignetteRfct) return;

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (player) {
			const auto& data = s_vignetteRfct->data;
			const auto processListsThis = *s_processLists;
			if (data.artObject) {
				s_finishModelEffect(processListsThis, player, data.artObject);
			} else if (data.effectShader) {
				s_finishShaderEffect(processListsThis, player, data.effectShader);
			}
		}

		s_played = false;
	}
}

void VignetteOverlay::Install()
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
		std::uint32_t fullID = 0;
		if (isSmall) {
			const auto compileIndex = std::uint32_t(foundFile->GetSmallFileCompileIndex()) << 12;
			fullID = 0xFE000000 | compileIndex | 0x002; // GAH_VignetteRfct
		} else {
			const auto compileIndex = std::uint32_t(foundFile->GetCompileIndex()) << 24;
			fullID = compileIndex | 0x002;
		}
		s_vignetteRfct = static_cast<RE::BGSReferenceEffect*>(RE::TESForm::GetFormByID(fullID));
	}

	if (s_vignetteRfct) {
		F4SE::log::info("[VignetteOverlay] Resolved GAH_VignetteRfct from GunsAreHeavy.esp: FormID={:08X}",
			s_vignetteRfct->formID);
	} else {
		F4SE::log::warn("[VignetteOverlay] GAH_VignetteRfct (GunsAreHeavy.esp:0x002) not found!");
	}
}

void VignetteOverlay::Invalidate()
{
	if (s_played)
		Stop();

	s_shaderProp.reset();
	s_lastRoot = nullptr;
	s_nodeLookupFailed = false;
}

void VignetteOverlay::UpdateAlpha(float a_level)
{
#ifdef GUNSAREHEAVY_OVERLAY
	if (kDebugForceMaxVisible)
		a_level = Flinch::kFlinchVignetteMaxLevel;
#endif

	if (!s_played)
		Play();

	auto* player = RE::PlayerCharacter::GetSingleton();
	if (!player) return;

	auto* root = player->firstPerson3D.get();
	if (!root) return;

	if (root != s_lastRoot) {
		s_shaderProp.reset();
		s_lastRoot = root;
	}

	if (!s_shaderProp) {
		if (a_level <= 0.0f)
			return;
		if (auto* obj = root->GetObjectByName(RE::BSFixedString{ kVigNodeName })) {
			if (auto* vigNode = obj->IsNode()) {
				s_shaderProp.reset(FindShaderProp(vigNode));
				if (s_shaderProp) {
					s_nodeLookupFailed = false;
					spdlog::info("[VignetteOverlay] Cached shader property: {}",
						s_shaderProp->GetRTTI() ? s_shaderProp->GetRTTI()->name : "?");
				}
			}
		}
		if (!s_shaderProp) {
			// Node absent: either Play() hasn't attached it yet this session, or (if s_played is
			// already true) the lookup genuinely failed — the latter is the concrete mechanism
			// behind a vignette that stays invisible despite a nonzero alpha budget.
			if (s_played && !s_nodeLookupFailed) {
				s_nodeLookupFailed = true;
				spdlog::warn("[VignetteOverlay] Node '{}' not found under firstPerson3D despite Play() having fired",
					kVigNodeName);
			}
			return;
		}
	}

	// Deliberately does NOT reset s_shaderProp when alpha decays to 0 — the underlying node is
	// a persistent, Play()-once overlay that never leaves the tree during normal play, so
	// dropping the cache here just forces an unnecessary node-tree re-walk on the next
	// re-trigger (confirmed source of a brief vignette dropout around rapid alpha cycling,
	// e.g. ADS exit). Only root != s_lastRoot (above) or Invalidate() should ever re-acquire it.
	const float raw   = a_level / Flinch::kFlinchVignetteMaxLevel;
	const float alpha = std::max(raw, 0.f) * kVignetteOverdriveGain;
	s_shaderProp->SetMaterialAlpha(alpha);
	s_lastAppliedAlpha = alpha;
}

#ifdef GUNSAREHEAVY_OVERLAY
VignetteOverlay::DebugData VignetteOverlay::GetDebugData()
{
	return DebugData{
		.rfctResolved     = s_vignetteRfct != nullptr,
		.played           = s_played,
		.shaderPropCached = s_shaderProp != nullptr,
		.lastAppliedAlpha = s_lastAppliedAlpha,
		.nodeLookupFailed = s_nodeLookupFailed
	};
}
#endif
