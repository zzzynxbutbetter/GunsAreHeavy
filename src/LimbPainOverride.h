#pragma once

#include "TunableRegistry.h"

// LimbPainOverride — masks arm/leg condition scaling while MAIM Redux's Effect_Painkillers is
// active (also applied by the POTOWAMP MAIM patch — same effect, one check covers both).

namespace LimbPainOverride
{
	// Forward-declared for kEnabled's isEnabled; true once Install() resolves Effect_Painkillers from MAIM.esp.
	// See ARCHITECTURE.md#LimbPainOverride.
	[[nodiscard]] bool IsMaimPresent();

	// Master switch, on the shared Miscellaneous page and deliberately not keyed "Enabled" (that would gray out the
	// whole page). Grayed out when MAIM isn't loaded. See ARCHITECTURE.md#LimbPainOverride.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Miscellaneous", .group = "", .key = "LimbPainOverrideEnabled",
		.label = "Painkillers (MAIM) Suppress Limb Condition Scaling",
		.description = "Whether Painkiller items from MAIM Redux should suppress arm/leg "
			"condition scaling for as long as the painkiller effect is active",
		.defaultValue = true,
		.isEnabled = [] { return IsMaimPresent(); },
	}};

	void Install();

	// Call once per frame from InertiaUpdate::DoUpdate(), before any FatigueSystem condition-factor consumer.
	void Tick();

	// True while the player has Effect_Painkillers active. FatigueSystem's condition getters
	// return 1.0 (full health) whenever this is true, instead of reading the limb-condition AVs.
	[[nodiscard]] bool IsActive();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool formResolved = false; // GAH_PainkillerActive successfully resolved from GunsAreHeavy.esp
		bool active = false;       // cached painkiller-active state (same value IsActive() returns)
	};

	DebugData GetDebugData();
#endif
}
