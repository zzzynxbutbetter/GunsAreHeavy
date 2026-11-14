#include "pch.h"
#include "LimbPainOverride.h"
#include "SharedTuning.h"

namespace
{
	static RE::EffectSetting* s_painkillerEffect = nullptr;

	static bool s_active = false;
	static int  s_frameCounter = 0;

	// The function Actor.HasMagicEffect() calls into (confirmed via Ghidra); RE::Actor publicly
	// inherits RE::MagicTarget at +0x110, so a plain static_cast<MagicTarget*> suffices.
	using HasEffect_t = bool(*)(RE::MagicTarget*, RE::EffectSetting*);
	static REL::Relocation<HasEffect_t> s_hasEffect{ REL::ID(668117) };
}

namespace LimbPainOverride
{
	void Install()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!dh) return;

		RE::TESFile* foundFile = nullptr;
		bool isSmall = false;

		// Iterate through smallFiles first (for ESL-flagged ESPs)
		for (auto* file : dh->compiledFileCollection.smallFiles) {
			if (file && _stricmp(file->GetFilename().data(), "MAIM.esp") == 0) {
				foundFile = file;
				isSmall = true;
				break;
			}
		}

		// Fallback to standard files if not found in smallFiles
		if (!foundFile) {
			for (auto* file : dh->compiledFileCollection.files) {
				if (file && _stricmp(file->GetFilename().data(), "MAIM.esp") == 0) {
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
				fullID = 0xFE000000 | compileIndex | 0xA7; // Effect_Painkillers
			} else {
				const auto compileIndex = std::uint32_t(foundFile->GetCompileIndex()) << 24;
				fullID = compileIndex | 0xA7;
			}
			s_painkillerEffect = static_cast<RE::EffectSetting*>(RE::TESForm::GetFormByID(fullID));
		}

		if (!s_painkillerEffect) {
			F4SE::log::warn("LimbPainOverride::Install - Effect_Painkillers (MAIM.esp:0xA7) not found!");
			kEnabled.SetNotice(TunableRegistry::Severity::kWarning, "MAIM is not in your load order");
		} else {
			kEnabled.ClearNotice();
		}
		F4SE::log::info("LimbPainOverride::Install - ready");

		s_active = false;
		s_frameCounter = 0;
	}

	bool IsMaimPresent()
	{
		return s_painkillerEffect != nullptr;
	}

	void Tick()
	{
		if (!kEnabled || !s_painkillerEffect) {
			s_active = false;
			return;
		}

		if (++s_frameCounter < SharedTuning::kStatCacheFrames) return;
		s_frameCounter = 0;

		auto* player = RE::PlayerCharacter::GetSingleton();
		s_active = player && s_hasEffect(static_cast<RE::MagicTarget*>(player), s_painkillerEffect);
	}

	bool IsActive()
	{
		return kEnabled && s_active;
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		return DebugData{
			.formResolved = s_painkillerEffect != nullptr,
			.active = IsActive()
		};
	}
#endif
}
