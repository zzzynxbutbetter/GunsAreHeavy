#pragma once

// Player weapon lookups shared by the lowering, attachment, ammo and input systems.
namespace WeaponUtils
{
	// First equipped item that is a weapon, or null (no process data, or nothing drawn).
	inline const RE::EquippedItem* FindEquippedWeapon(RE::PlayerCharacter* a_player)
	{
		if (!a_player || !a_player->currentProcess || !a_player->currentProcess->middleHigh) {
			return nullptr;
		}
		for (const auto& equip : a_player->currentProcess->middleHigh->equippedItems) {
			if (equip.item.object && equip.item.object->IsWeapon()) {
				return &equip;
			}
		}
		return nullptr;
	}

	// Engine-side aim state: gunState reads 6 or 8 while aiming. It flips at the START of the ADS transition, and
	// churns through other codes mid-reload; see ARCHITECTURE.md#AnimEventHook.
	inline bool IsEngineAiming(const RE::PlayerCharacter* a_player)
	{
		return a_player && (a_player->gunState == 6 || a_player->gunState == 8);
	}

	// See ARCHITECTURE.md#PistolPoseOverride.
	inline RE::BGSKeyword* GetPistolKeyword()
	{
		static auto* kwd = RE::TESForm::GetFormByID<RE::BGSKeyword>(0x0001F948);
		return kwd;
	}

	// OMOD-aware: checks the instance data's keywords as well as the base weapon's.
	inline bool IsPistolEquipped()
	{
		auto* kywd = GetPistolKeyword();
		if (!kywd) return false;

		const auto* equip = FindEquippedWeapon(RE::PlayerCharacter::GetSingleton());
		if (!equip) return false;

		auto* weapon   = static_cast<RE::TESObjectWEAP*>(equip->item.object);
		auto* instData = static_cast<RE::TESObjectWEAP::InstanceData*>(equip->item.instanceData.get());
		return weapon->HasKeyword(kywd, instData);
	}
}
