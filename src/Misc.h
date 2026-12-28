#pragma once

#include "TunableRegistry.h"
#include "WetShiver.h"
#include "InertiaUpdate.h"
#include "PoseGuard.h"

// Misc — a small "Miscellaneous" menu page for functionality that isn't specific to any one
// gameplay feature. See ARCHITECTURE.md#Misc.

namespace Misc
{
	// Mod-wide off switch. Keyed "ModEnabled", not "Enabled", which would gray out the rest of this page.
	// See ARCHITECTURE.md#Misc.
	inline TunableRegistry::GAHTunable<bool> kModEnabled{{
		.section = "Miscellaneous", .group = "General", .key = "ModEnabled",
		.label = "Enabled",
		.description = "Turns every GunsAreHeavy system on or off. While off the game handles weapons as "
			"if the mod were not installed; your settings are kept.",
		.defaultValue = true,
	}};

	// See ARCHITECTURE.md#FireDeviationHook.
	inline TunableRegistry::GAHTunable<bool> kPhysicalizedBallistics{{
		.section = "Miscellaneous", .group = "Ballistics", .key = "PhysicalizedBallisticsEnabled",
		.label = "Enabled",
		.description = "Bullets leave the muzzle and go where the barrel points. Off uses the game's own "
			"aiming and spread; recoil and weapon motion are unaffected.",
		.defaultValue = true,
	}};

	// See ARCHITECTURE.md#ScopeBranchOverride.
	inline TunableRegistry::GAHTunable<bool> kUseBlackScopeFix{{
		.section = "Miscellaneous", .group = "Visual Fixes", .key = "UseBlackScopeFix",
		.label = "Use Black Scope Fix",
		.description = "Keeps a scope's aiming model showing during ADS reloads and chambering, instead of "
			"the black hip-fire lens the game switches to. Can look a bit janky on certain weapons, "
			"but is generally better than the black lens.",
		.defaultValue = true,
	}};

	// See ARCHITECTURE.md#FireDeviationHook.
	inline TunableRegistry::GAHTunable<bool> kMuzzleOriginInADS{{
		.section = "Miscellaneous", .group = "Ballistics", .key = "MuzzleOriginInADS",
		.label = "Fire From Muzzle in ADS",
		.description = "Bullets keep leaving the muzzle while aiming down sights, instead of moving back to the camera. "
			"Off by default: the camera origin keeps shots on the sights and avoids hitting the ground or nearby "
			"cover when the barrel is lower than the eye.",
		.defaultValue = false,
		.isEnabled = [] { return kPhysicalizedBallistics.value; },
	}};

	// Turns off every transient bool via setNumeric(), so onChanged side effects still fire.
	inline void ClearSimulateToggles()
	{
		for (const auto& entry : TunableRegistry::Registry::Get().All()) {
			if (entry.transient && entry.kind == TunableRegistry::Kind::kBool &&
				entry.getNumeric && entry.getNumeric() != 0.0f) {
				entry.setNumeric(0.0f);
			}
		}
	}

	// Generic sweep over the whole registry: turns off every transient bool via setNumeric() (so onChanged side effects
	// still fire), then dries off Wet Shiver, whose simulations leave real build-up in the save.
	inline TunableRegistry::GAHActionButton kDisableAllSimToggles{{
		.section = "Miscellaneous", .group = "", .key = "DisableAllSimToggles",
		.label = "Disable All Simulation Toggles",
		.description = "Turns off every simulate/test toggle across every feature, so a preview "
			"toggle can't accidentally carry into normal play. Also resets Wet Shiver's rain and "
			"water build-up, so the mod is ready for gameplay.",
		.invoke = [] {
			ClearSimulateToggles();
			WetShiver::DryOff();
		},
	}};

	// Clears all runtime state; tunables are left alone. Recovery for a corrupted fire deviation angle that
	// sheathing and redrawing doesn't clear.
	inline TunableRegistry::GAHActionButton kResetModSystems{{
		.section = "Miscellaneous", .group = "", .key = "ResetModSystems",
		.label = "Reset Mod Systems",
		.description = "Resets every system's runtime state (springs, followers, cached poses, fire deviation) "
			"without touching your settings. Use it if bullets stop landing where the weapon points and "
			"sheathing and redrawing doesn't fix it.",
		.invoke = [] {
			PoseGuard::RequestSnapshot();
			InertiaUpdate::RequestFullReset();
		},
	}};
}
