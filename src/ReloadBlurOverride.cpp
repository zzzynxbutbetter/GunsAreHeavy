#include "pch.h"
#include <Windows.h> // EXCEPTION_EXECUTE_HANDLER
#include "ReloadBlurOverride.h"
#include "ReloadADSHold.h"

namespace ReloadBlurOverride
{
	namespace
	{
		bool           s_stoppedThisHold = false;
		bool           s_pluginLoaded = false;

		bool HasCinematicReloads(const RE::BSTArray<RE::TESFile*>& a_files)
		{
			for (auto* f : a_files)
				if (f && _strnicmp(f->GetFilename().data(), "Cinematic Reloads", 17) == 0)
					return true;
			return false;
		}

		// True if the instance's IMOD comes from Cinematic Reloads. Instance layout: +0x10 strength,
		// +0x28 TESImageSpaceModifier* (see CQBAiming.md).
		bool IsCinematicReloadsInstance(std::uintptr_t a_inst)
		{
			__try {
				auto* imod = *reinterpret_cast<RE::TESImageSpaceModifier**>(a_inst + 0x28);
				if (!imod) return false;
				auto* file = imod->GetFile(0);
				if (!file) return false;
				const char* name = file->filename;
				if (!name) return false;
				static const char kNeedle[] = "cinematic reloads";
				for (const char* p = name; *p; ++p) {
					int i = 0;
					while (kNeedle[i] && p[i] && (p[i] | 0x20) == kNeedle[i]) ++i;
					if (!kNeedle[i]) return true;
				}
				return false;
			} __except (EXCEPTION_EXECUTE_HANDLER) {
				return false;
			}
		}

		float* Strength(std::uintptr_t a_inst) { return reinterpret_cast<float*>(a_inst + 0x10); }
	}

	void Install()
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		s_pluginLoaded = dh && (HasCinematicReloads(dh->compiledFileCollection.files) ||
			HasCinematicReloads(dh->compiledFileCollection.smallFiles));
		F4SE::log::info("ReloadBlurOverride::Install - Cinematic Reloads {}",
			s_pluginLoaded ? "found; ADS reload blur will be cleared" : "not found; inactive");
	}

	void Tick()
	{
		if (!s_pluginLoaded) return;
		static REL::Relocation<std::uintptr_t*> imodManager{ REL::ID(1194835) };
		if (!*imodManager) return;

		const bool want = ReloadADSHold::IsActive() || ReloadADSHold::IsLingering();
		if (!want) {
			s_stoppedThisHold = false;
			return;
		}

		// The engine re-animates the instance's strength every frame, so writing it doesn't hold;
		// remove the instance instead (once per hold, after the walk since Stop unlinks nodes).
		RE::TESImageSpaceModifier* pending = nullptr;
		auto node = *imodManager + 0xA0;
		for (int n = 0; node && n < 32; ++n, node = *reinterpret_cast<std::uintptr_t*>(node + 8)) {
			const auto inst = *reinterpret_cast<std::uintptr_t*>(node);
			if (!inst || !IsCinematicReloadsInstance(inst)) continue;
			*Strength(inst) = 0.f; // hides it for the frame(s) before the stop takes effect
			if (!s_stoppedThisHold)
				pending = *reinterpret_cast<RE::TESImageSpaceModifier**>(inst + 0x28);
		}
		if (pending) {
			static REL::Relocation<void (*)(RE::TESImageSpaceModifier*)> stopByForm{ REL::ID(217873) };
			stopByForm(pending);
			s_stoppedThisHold = true;
		}
	}
}
