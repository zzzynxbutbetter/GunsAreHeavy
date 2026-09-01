#pragma once

namespace InputBlockHooks
{
	void Install();

	// Raw "SecondaryAttack" held state, decoupled from anim-graph sightedState events — see ARCHITECTURE.md#InputBlockHooks.
	bool IsADSButtonHeld();

	// One-shot: injects a synthetic "SecondaryAttack" press next frame. See ARCHITECTURE.md#InputBlockHooks.
	void RequestSyntheticADSPress();
}
