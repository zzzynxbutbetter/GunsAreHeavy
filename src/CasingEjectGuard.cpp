#include "pch.h"
#include "CasingEjectGuard.h"
#include "ClipSpeed.h"
#include <MinHook.h>

// TESObjectWEAP::EjectShellCasing(TESObjectREFR*, BGSObjectInstanceT<TESObjectWEAP>*, uint32_t).
// See ARCHITECTURE.md#ClipSpeed.
namespace
{
	using EjectShellCasing_t = void (*)(RE::TESObjectREFR*, RE::BGSObjectInstanceT<RE::TESObjectWEAP>*, std::uint32_t);

	EjectShellCasing_t s_origEject{ nullptr };
	bool s_hooked{ false };

	void HookedEjectShellCasing(RE::TESObjectREFR* a_shooter, RE::BGSObjectInstanceT<RE::TESObjectWEAP>* a_weapon, std::uint32_t a_equipIndex)
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		const bool isPlayer = player && a_shooter == static_cast<RE::TESObjectREFR*>(player);
		if (isPlayer && ClipSpeed::ShouldSuppressCasingEject()) {
			return;
		}
		s_origEject(a_shooter, a_weapon, a_equipIndex);
	}
}

void CasingEjectGuard::Install()
{
	if (s_hooked) {
		F4SE::log::info("CasingEjectGuard::Install - already installed, skipping");
		return;
	}

	constexpr REL::ID kEjectShellCasingID{ 1578899 };
	REL::Relocation<EjectShellCasing_t> ejectFn{ kEjectShellCasingID };
	const auto fnAddr = ejectFn.address();

	const MH_STATUS initStatus = MH_Initialize();
	if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
		F4SE::log::error(
			"CasingEjectGuard::Install - MH_Initialize failed ({}); duplicate-casing guard will not function",
			MH_StatusToString(initStatus));
		return;
	}

	const MH_STATUS createStatus = MH_CreateHook(
		reinterpret_cast<LPVOID>(fnAddr),
		reinterpret_cast<LPVOID>(HookedEjectShellCasing),
		reinterpret_cast<LPVOID*>(&s_origEject));

	if (createStatus != MH_OK) {
		F4SE::log::error(
			"CasingEjectGuard::Install - MH_CreateHook failed ({}); duplicate-casing guard will not function",
			MH_StatusToString(createStatus));
		return;
	}

	const MH_STATUS enableStatus = MH_EnableHook(reinterpret_cast<LPVOID>(fnAddr));
	if (enableStatus != MH_OK) {
		F4SE::log::error(
			"CasingEjectGuard::Install - MH_EnableHook failed ({}); duplicate-casing guard will not function",
			MH_StatusToString(enableStatus));
		return;
	}

	s_hooked = true;

	F4SE::log::info("CasingEjectGuard::Install - ready");
}
