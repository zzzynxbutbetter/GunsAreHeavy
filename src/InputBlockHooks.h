#pragma once

namespace InputBlockHooks
{
	void Install();

	// Raw "SecondaryAttack" held state, decoupled from anim-graph sightedState events — see ARCHITECTURE.md#InputBlockHooks.
	bool IsADSButtonHeld();

	// One-shot: injects a synthetic "SecondaryAttack" press next frame. See ARCHITECTURE.md#InputBlockHooks.
	void RequestSyntheticADSPress();

	// Sustained hold, separate from RequestSyntheticADSPress()'s reload-resume machine. Level-triggered: re-asserts a press
	// every frame until Release. Thread-safe. See ARCHITECTURE.md#InputBlockHooks.
	void RequestSyntheticADSHoldPress();
	void RequestSyntheticADSHoldRelease();

	// One-shot: injects a synthetic Sneak release next frame. SneakHandler toggles only on the release edge with no held
	// state, so one event is a complete tap. Thread-safe. See ARCHITECTURE.md#StanceTransitions.
	void RequestSyntheticSneakToggle();

	// One-shot: injects a PrimaryAttack press next frame, then an automatic release. A trigger pull is a tap; PrimaryAttack
	// is a HeldStateHandler like ADS. Used by ClipSpeed's Chambering button. See ARCHITECTURE.md#ClipSpeed.
	void RequestSyntheticFirePress();

	// One-shot: injects a synthetic Jump press next frame. JumpHandler only jumps on a fresh press, so no release is needed.
	// See ARCHITECTURE.md#FatigueSystem.
	void RequestSyntheticJumpPress();

	// One-shot: injects a ReadyWeapon press next frame, then releases. The only vanilla lever that draws a holstered weapon;
	// call only while sheathed. See ARCHITECTURE.md#ClipSpeed for why EquipObject wasn't used.
	void RequestSyntheticReadyWeaponPress();
}
