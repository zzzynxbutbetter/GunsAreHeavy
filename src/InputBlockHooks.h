#pragma once

namespace InputBlockHooks
{
	void Install();

	// True while the "SecondaryAttack" (ADS) control's raw input value is nonzero. Updated
	// unconditionally every frame the input queue is processed, independent of the
	// proxActive/waterBlockActive blocking logic below. Decoupled from the animation-graph's
	// sightedState events so it stays reliable even mid-reload, once those events are spent
	// (see ReloadADSHold) — also transparently covers third-party tap-to-toggle ADS mods that
	// synthesize a held input rather than firing a discrete event.
	bool IsADSButtonHeld();

	// One-shot: inject a synthetic "SecondaryAttack" press into the next processed input frame
	// (no-op if a real SecondaryAttack event is already present that frame — vanilla/hold-ADS
	// already has that case covered). For toggle-aim input mods, the physical ADS button is
	// never actually held, so vanilla's own post-reload "should I resume aiming" check never
	// sees a reason to fire a fresh sightedStateEnter the way it does for real hold-ADS players
	// (whose continuously-held button provides that signal for free). ReloadADSHold calls this
	// right before handing off its simulated hold, to nudge the real engine into resuming ADS on
	// its own instead of the player silently dropping out of aim at reload completion.
	//
	// Uses a hand-constructed RE::ButtonEvent (novtable — see HookedPerformInputProcessing's
	// FillSyntheticSecondaryAttackEvent for the construction rules that must be followed exactly:
	// build in place, patch the vtable in place, use immediately, NEVER pass through a
	// return-by-value or assignment — a prior refactor that did exactly that silently discarded
	// the manually-patched vtable pointer and caused a reproducible CTD). The original
	// build-in-place/patch-in-place/use-immediately version of this technique (WaterRaise's
	// synthetic release, first implementation) proved reliable in-game; this mirrors that exact
	// pattern for the press case.
	void RequestSyntheticADSPress();
}
