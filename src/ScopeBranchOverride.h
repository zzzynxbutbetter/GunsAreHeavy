#pragma once

// Forces a scope's ADS branch (ScopeAiming) visible and its hip branch (ScopeNormal) hidden while
// ReloadADSHold simulates ADS. See ARCHITECTURE.md#ScopeBranchOverride.
namespace ScopeBranchOverride
{
	// Call once per frame after the engine's animation update, before the viewmodel is culled.
	void Tick();

	// Drop any forced state without restoring (skeleton rebuild / weapon swap invalidates the nodes).
	void Reset();
}
