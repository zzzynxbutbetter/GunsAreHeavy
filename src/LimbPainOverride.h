#pragma once

// ============================================================
//  LimbPainOverride — masks arm/leg condition scaling while the player
//  is on painkillers (MAIM Redux's Effect_Painkillers, local ID 0x0A7 in
//  MAIM.esp; POTOWAMP - MAIM Patch.esp applies the same effect, so a
//  single check covers both).
//
//  Detection calls RE::MagicTarget::HasEffect(EffectSetting*) directly
//  (REL::ID 668117) — the exact engine function Actor.HasMagicEffect()
//  itself calls into — against the player, on the same cache cadence
//  SpecialScaling uses. No Papyrus bridge or Global required.
// ============================================================

namespace LimbPainOverride
{
	// Master enable switch for this feature. When false, IsActive() always reads false —
	// arm/leg condition scaling behaves exactly as if painkillers were never active.
	inline bool kEnabled = true;

	// Resolves GAH_PainkillerActive from GunsAreHeavy.esp. Call once on kGameLoaded.
	void Install();

	// Refreshes the cached painkiller state from the Global (SharedTuning::kStatCacheFrames
	// cadence). Call once per frame from InertiaUpdate::DoUpdate(), before any consumer of
	// FatigueSystem::GetArmConditionFactor()/GetLegConditionFactor() runs this frame.
	void Tick();

	// True while the player has MAIM Redux's Effect_Painkillers active (via either MAIM
	// Redux or the POTOWAMP MAIM patch). FatigueSystem's condition getters return 1.0
	// (full health) whenever this is true, rather than reading the limb-condition AVs.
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
