#pragma once

namespace AnimEventHook
{
	// Hooks BSTEventSink<BSAnimationGraphEvent>::ProcessEvent on the PlayerCharacter.
	// Idempotent — safe to call on every kGameLoaded.
	// Must be called after the PlayerCharacter singleton is valid (i.e. on kGameLoaded).
	void Install();

	bool IsWeaponDrawn();
	void SetWeaponDrawn(bool a_drawn);

	bool IsMeleeEquipped();
	bool IsReloading();
	void SetReloading(bool a_reloading);

	// True while the engine has seized camera control (e.g. creature grab/sting skill moves).
	bool IsIncapacitated();

	// Called from CameraHooks.cpp when ReloadADSHold::Update() detects the player releasing ADS
	// input mid-reload — runs the same ADS-off unwind as a normal sightedStateExit.
	void OnReloadHoldPlayerReleased();
	void TickStuckADSWatchdog(float a_dt);
}
