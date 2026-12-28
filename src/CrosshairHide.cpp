#include "pch.h"
#include "Misc.h"
#include "CrosshairHide.h"
#include "ReloadADSHold.h"
#include <MinHook.h>

namespace CrosshairHide
{
	namespace
	{
		using UpdateAlpha_t = void (*)(void*);
		UpdateAlpha_t s_orig{ nullptr };
		bool          s_hooked{ false };

		// The engine reads this global (the crosshair alpha setting) inside UpdateCrosshairAlpha.
		float* AlphaSetting()
		{
			static REL::Relocation<float*> alpha{ REL::ID(314013) };
			return alpha.get();
		}

		void HookedUpdateAlpha(void* a_hud)
		{
			if (Misc::kModEnabled && (ReloadADSHold::IsActive() || ReloadADSHold::IsLingering())) {
				auto* alpha = AlphaSetting();
				const float saved = *alpha;
				*alpha = 0.f;
				s_orig(a_hud);
				*alpha = saved;
				return;
			}
			s_orig(a_hud);
		}
	}

	void Install()
	{
		if (s_hooked) return;

		constexpr REL::ID kUpdateCrosshairAlphaID{ 807159 };
		REL::Relocation<UpdateAlpha_t> fn{ kUpdateCrosshairAlphaID };
		const auto addr = fn.address();

		const MH_STATUS initStatus = MH_Initialize();
		if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
			F4SE::log::error("CrosshairHide::Install - MH_Initialize failed ({})", MH_StatusToString(initStatus));
			return;
		}
		if (const auto st = MH_CreateHook(reinterpret_cast<LPVOID>(addr), reinterpret_cast<LPVOID>(HookedUpdateAlpha),
				reinterpret_cast<LPVOID*>(&s_orig)); st != MH_OK) {
			F4SE::log::error("CrosshairHide::Install - MH_CreateHook failed ({})", MH_StatusToString(st));
			return;
		}
		if (const auto st = MH_EnableHook(reinterpret_cast<LPVOID>(addr)); st != MH_OK) {
			F4SE::log::error("CrosshairHide::Install - MH_EnableHook failed ({})", MH_StatusToString(st));
			return;
		}
		s_hooked = true;
		F4SE::log::info("CrosshairHide::Install - ready");
	}
}
