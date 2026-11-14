#pragma once

// Magazine/reserve ammo helpers shared by ClipSpeed's Chambering simulation and ADS Reloading's
// simulated reload. See ARCHITECTURE.md#ClipSpeed for why SetCurrentAmmoCount isn't a raw write.
namespace AmmoUtils
{
	// Not vendored in CommonLibF4; resolved via REL::ID (confirmed in Ghidra). SetCurrentAmmoCount isn't a raw write:
	// raising it pulls rounds from inventory into the magazine, lowering it drops them. To restore rounds, give them to inventory first.
	inline std::uint32_t GetCurrentAmmoCount(RE::AIProcess* a_process, RE::BGSEquipIndex a_equipIndex)
	{
		using func_t = std::uint32_t(*)(RE::AIProcess*, RE::BGSEquipIndex);
		REL::Relocation<func_t> func{ REL::ID(184463) };
		return func(a_process, a_equipIndex);
	}

	inline void SetCurrentAmmoCount(RE::AIProcess* a_process, RE::BGSEquipIndex a_equipIndex, std::uint32_t a_count)
	{
		using func_t = void(*)(RE::AIProcess*, RE::BGSEquipIndex, std::uint32_t);
		REL::Relocation<func_t> func{ REL::ID(940905) };
		func(a_process, a_equipIndex, a_count);
	}

	// Same equippedItems lookup pattern as AttachmentScaling.cpp.
	inline bool FindEquippedWeapon(RE::PlayerCharacter* a_player, RE::BGSObjectInstance& a_outItem, RE::BGSEquipIndex& a_outIndex)
	{
		if (!a_player || !a_player->currentProcess || !a_player->currentProcess->middleHigh) {
			return false;
		}
		for (const auto& equip : a_player->currentProcess->middleHigh->equippedItems) {
			if (equip.item.object && equip.item.object->IsWeapon()) {
				a_outItem = equip.item;
				a_outIndex = equip.equipIndex;
				return true;
			}
		}
		return false;
	}

	// OMOD-modified capacity if the weapon has instance data, else the base weapon's. a_item must
	// come from FindEquippedWeapon.
	inline std::uint32_t GetMagazineCapacity(const RE::BGSObjectInstance& a_item)
	{
		auto* weapon = static_cast<RE::TESObjectWEAP*>(a_item.object);
		auto* instData = static_cast<RE::TESObjectWEAP::InstanceData*>(a_item.instanceData.get());
		return instData ? instData->ammoCapacity : weapon->weaponData.ammoCapacity;
	}

	// Rounds of a_ammo in the player's inventory (loaded rounds live in the magazine, not here).
	inline std::uint32_t GetReserveCount(RE::PlayerCharacter* a_player, const RE::TESBoundObject* a_ammo)
	{
		if (!a_player || !a_player->inventoryList || !a_ammo) {
			return 0;
		}
		std::uint32_t total = 0;
		for (auto& item : a_player->inventoryList->data) {
			if (item.object == a_ammo) {
				total += item.GetCount();
			}
		}
		return total;
	}

	inline void GiveAmmo(RE::PlayerCharacter* a_player, RE::TESBoundObject* a_ammo, std::int32_t a_count)
	{
		if (a_player && a_ammo && a_count > 0) {
			a_player->AddObjectToContainer(a_ammo, RE::BSTSmartPointer<RE::ExtraDataList>{}, a_count, nullptr, static_cast<RE::ITEM_REMOVE_REASON>(0));
		}
	}
}
