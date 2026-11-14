#pragma once

#include "TunableRegistry.h"
#include "WetShiver.h"

// Misc — a small "Miscellaneous" menu page for functionality that isn't specific to any one
// gameplay feature. See ARCHITECTURE.md#Misc.

namespace Misc
{
	// Generic sweep over the whole registry: turns off every transient bool via setNumeric() (so onChanged side effects
	// still fire), then dries off Wet Shiver, whose simulations leave real build-up in the save.
	inline TunableRegistry::GAHActionButton kDisableAllSimToggles{{
		.section = "Miscellaneous", .group = "", .key = "DisableAllSimToggles",
		.label = "Disable All Simulation Toggles",
		.description = "Turns off every simulate/test toggle across every feature, so a preview "
			"toggle can't accidentally carry into normal play. Also resets Wet Shiver's rain and "
			"water build-up, so the mod is ready for gameplay.",
		.invoke = [] {
			for (const auto& entry : TunableRegistry::Registry::Get().All()) {
				if (entry.transient && entry.kind == TunableRegistry::Kind::kBool &&
					entry.getNumeric && entry.getNumeric() != 0.0f) {
					entry.setNumeric(0.0f);
				}
			}
			WetShiver::DryOff();
		},
	}};
}
