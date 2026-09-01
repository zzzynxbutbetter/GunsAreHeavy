#pragma once

// LimbPainOverride — masks arm/leg condition scaling while MAIM Redux's Effect_Painkillers is
// active (also applied by the POTOWAMP MAIM patch — same effect, one check covers both).

namespace LimbPainOverride
{
	// Master enable switch. When false, IsActive() always reads false.
	inline bool kEnabled = true;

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
