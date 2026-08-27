#pragma once

namespace FireDeviationHook
{
	// Hooks the engine's Projectile launch function (REL::ID 0x16292E, confirmed via
	// Commonwealth Ballistics reverse engineering) and rotates xAngle / zAngle in the
	// ProjectileLaunchData before the call.  Because the Havok physics body is
	// initialised from those fields inside the launch function, this guarantees the
	// bullet's actual travel direction matches the visual sway — unlike the previous
	// approach of modifying Projectile::movementDirection / velocity after
	// AddInitialVelocity, which only affected NiNode bookkeeping fields.
	void Install();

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
