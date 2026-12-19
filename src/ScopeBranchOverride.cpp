#include "pch.h"
#include "ScopeBranchOverride.h"
#include "ReloadADSHold.h"
#include "ClipSpeed.h"
#include "InputBlockHooks.h"
#include "RaiseSuppression.h"
#include "Misc.h"

namespace ScopeBranchOverride
{
	namespace
	{
		bool s_forcing = false;
		RE::NiPointer<RE::NiAVObject> s_normal;
		RE::NiPointer<RE::NiAVObject> s_aiming;

		RE::NiAVObject* Find(RE::NiNode* a_root, const char* a_name)
		{
			return a_root ? a_root->GetObjectByName(RE::BSFixedString{ a_name }) : nullptr;
		}

		// Engine sequences own the flags again; undo only what is still ours.
		void Release()
		{
			if (s_normal && s_normal->GetAppCulled())
				s_normal->SetAppCulled(false);
			if (s_aiming && !s_aiming->GetAppCulled())
				s_aiming->SetAppCulled(true);
			s_normal.reset();
			s_aiming.reset();
			s_forcing = false;
		}

		bool WantsAimingBranch()
		{
			if (!Misc::kUseBlackScopeFix)
				return false;
			if (ReloadADSHold::IsActive() || ReloadADSHold::IsLingering())
				return true;
			// Chamber clip drops the aiming sequence while the player is still aiming.
			return ClipSpeed::IsChamberActive() &&
				(RaiseSuppression::IsADSActive() || InputBlockHooks::IsADSButtonHeld());
		}
	}

	void Reset()
	{
		s_normal.reset();
		s_aiming.reset();
		s_forcing = false;
	}

	void Tick()
	{
		if (!WantsAimingBranch()) {
			if (s_forcing)
				Release();
			return;
		}

		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* root = player ? player->firstPerson3D.get() : nullptr;
		auto* normal = Find(root, "ScopeNormal");
		auto* aiming = Find(root, "ScopeAiming");
		if (!normal || !aiming) {
			// Weapon without an authored hip/ADS scope pair: nothing to swap.
			if (s_forcing)
				Release();
			return;
		}

		if (!s_forcing || s_normal.get() != normal || s_aiming.get() != aiming) {
			s_normal.reset(normal);
			s_aiming.reset(aiming);
			s_forcing = true;
		}

		if (!normal->GetAppCulled())
			normal->SetAppCulled(true);
		if (aiming->GetAppCulled())
			aiming->SetAppCulled(false);
	}
}
