#pragma once

namespace FireDeviationHook
{
	// Hooks the engine's projectile launch (REL::ID 0x16292E) and rotates xAngle/zAngle before the call, so the Havok
	// body matches the visual sway.
	void Install();

	// Clears the per-shot cache (last fire frame, deviation matrix, shot camera position).
	void Reset();

	// Monotonic count of confirmed player ranged shots (not melee/grenades/mines), bumped in the launch hook however the
	// shot was triggered. ClipSpeed snapshots it to confirm a synthetic shot fired (see ARCHITECTURE.md#ClipSpeed).
	std::uint64_t GetFireCount();

#ifdef GUNSAREHEAVY_OVERLAY
	struct ShotDebugData {
		RE::NiPoint3 cameraPosAtShot;
		RE::NiPoint3 muzCamRelAtShot;
		RE::NiPoint3 finalOrigin;
		float        devRoll  = 0.f;
		float        devPitch = 0.f;
		bool         valid    = false;
	};
	ShotDebugData GetLastShotDebug();
#endif
}
