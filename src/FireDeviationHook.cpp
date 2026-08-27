#include "pch.h"
#include "FireDeviationHook.h"
#include "AnimEventHook.h"
#include "FatigueOscillator.h"
#include "SpeedLower.h"
#include <MinHook.h>
#include "ProcRecoil.h"
#include "InertiaUpdate.h"
#include "RaiseSuppression.h"
#include "AdrenalineJitter.h"
#include "CameraHooks.h"
#include "ViewmodelDoF.h"
#include "MathUtils.h"

// ============================================================
//  FireDeviationHook
//
//  Hooks the engine's projectile-launch function (REL::ID 0x16292E, confirmed
//  via Commonwealth Ballistics reverse engineering) and rotates xAngle / zAngle
//  in ProjectileLaunchData before the call.  The Havok physics body is
//  initialised from those fields inside the launch function, so this guarantees
//  the bullet's actual travel direction matches the visual sway.
//
//  Why MinHook:
//  Both F4SE's write_branch<5> and DetourXS copy displaced prologue bytes into
//  a trampoline verbatim.  The launch function's prologue contains a RIP-relative
//  instruction — when those bytes run from the trampoline's different address,
//  the relative displacement resolves to the wrong memory location and crashes.
//  MinHook's trampoline builder disassembles each displaced instruction and
//  rewrites RIP-relative operands with corrected displacements for the new
//  location, making the call-back safe.
//
//  Launch function signature (confirmed from ProjectileLaunchData header):
//      RE::ObjectRefHandle  fn(RE::ProjectileLaunchData*)
//
//  ProjectileLaunchData layout (RE/Bethesda/Projectiles.h):
//      +0x20  TESObjectREFR*  shooter   (raw ptr — compare to PlayerCharacter)
//      +0x4C  float           zAngle    (yaw,   left/right)
//      +0x50  float           xAngle    (pitch, up/down)
// ============================================================

namespace
{
	using LaunchFn_t = RE::ObjectRefHandle (*)(RE::ProjectileLaunchData*);

	static LaunchFn_t  s_origLaunch{ nullptr };
	static bool        s_hooked{ false };

	static std::uint64_t s_lastFireFrame{ UINT64_MAX };
	static RE::NiMatrix3 s_cachedDeviationRotate;
	static RE::NiPoint3  s_shotCameraPos{ FLT_MAX, FLT_MAX, FLT_MAX };

#ifdef GUNSAREHEAVY_OVERLAY
	static FireDeviationHook::ShotDebugData s_lastShotDebug;
#endif

	RE::ObjectRefHandle HookedLaunch(RE::ProjectileLaunchData* a_data)
	{
		if (a_data && a_data->shooter) {
			auto* player = RE::PlayerCharacter::GetSingleton();

			if (player && a_data->shooter == static_cast<RE::TESObjectREFR*>(player)) {

				if (AnimEventHook::IsMeleeEquipped()) {
					return s_origLaunch(a_data);
				}

				// Capture the weapon reference to identify shotgun/pellet count later.
				auto* weap = a_data->fromWeapon.object ? a_data->fromWeapon.object->As<RE::TESObjectWEAP>() : nullptr;

				// Grenades/mines are thrown via this same launch function, but must not
				// receive sway/recoil deviation — the player expects thrown grenades to
				// land where aimed. fromWeapon reflects the actual form used for this
				// launch, independent of the (stale, draw/sheathe-driven) melee cache.
				if (weap) {
					static auto* dobj = RE::BGSDefaultObjectManager::GetSingleton();
					if (dobj) {
						static auto* grenadeKW = dobj->GetDefaultObject<RE::BGSKeyword>(RE::DEFAULT_OBJECT::kGrenadeItemKeyword);
						static auto* mineKW = dobj->GetDefaultObject<RE::BGSKeyword>(RE::DEFAULT_OBJECT::kMineItemKeyword);
						if ((grenadeKW && weap->HasKeyword(grenadeKW, nullptr)) ||
							(mineKW && weap->HasKeyword(mineKW, nullptr))) {
							return s_origLaunch(a_data);
						}
					}
				}

				// Fire deviation is a first-person-only effect — the game engine already
				// handles bullet spread in third person via its own accuracy system.
				const auto* playerCam = RE::PlayerCamera::GetSingleton();
				if (!playerCam || !playerCam->currentState ||
					playerCam->currentState->id != RE::CameraStates::kFirstPerson) {
					return s_origLaunch(a_data);
				}

				// Gate per-shot effects to once per HookedRunActorUpdates call.
				// All pellets from one shotgun blast fire within the same call, so
				// s_frameCounter is identical for all of them.  On the first pellet
				// we also snapshot a_data->origin (the camera world position), which
				// is then used as an absolute base for every pellet's muzzle origin.
				// This prevents missile-type multi-pellet weapons (e.g. Munitions
				// Ballistics shotguns) from diverging: the engine places each missile
				// pellet at a physically-spread origin before calling us, so a naive
				// += would give every pellet a different final position (candy-cane).
				const std::uint64_t curFrame = CameraHooks::GetFrameCounter();
				if (curFrame != s_lastFireFrame) {
					s_lastFireFrame = curFrame;
					s_shotCameraPos = a_data->origin;  // camera-world pos from first pellet

					// 1. Trigger the visual/physical recoil impulse
					ProcRecoil::Fire();

					// 2. Trigger speed-lower fast raise — must happen before reading
					//    GetTotalDeviation() so the deviation reflects the pre-raise value.
					RaiseSuppression::OnFire();

					// 3. Trigger adrenaline jitter suppression
					AdrenalineJitter::OnFire();

					// 4. Trigger viewmodel Depth of Field IMOD
					ViewmodelDoF::OnFire();

					// 4. Snapshot combined deviation from ALL systems (sway, lower, recoil) as a
					//    camera-relative rotation matrix — composed per-pellet below via
					//    MathUtils::ComposeWorldAimAngles, since each pellet may have its own
					//    slightly different base aim (shotgun spread) and naively adding decomposed
					//    angles breaks down near vertical camera pitch (see ComposeWorldAimAngles).
					InertiaUpdate::GetTotalDeviationMatrix(s_cachedDeviationRotate);
				}

				// Move bullet origin from camera to actual muzzle world position.
				// Use an absolute SET (not +=) so that all pellets land at the same
				// muzzle position regardless of per-pellet engine origin spread.
				const RE::NiPoint3 muzCamRel = CameraHooks::GetMuzzleCamRelRenderPos();
				if (muzCamRel.x != FLT_MAX && s_shotCameraPos.x != FLT_MAX) {
					a_data->origin.x = s_shotCameraPos.x + muzCamRel.x;
					a_data->origin.y = s_shotCameraPos.y + muzCamRel.y;
					a_data->origin.z = s_shotCameraPos.z + muzCamRel.z;
					a_data->useOrigin = true;
				}

				// 5. Apply snapshotted deviation to bullet trajectory. Composed against THIS
				// pellet's own base xAngle/zAngle (not just added blindly) so multi-pellet spread
				// angles each get a correctly-composed result, not just a shared delta.
				float devRollForDebug = 0.f, devPitchForDebug = 0.f;
				{
					const float baseXAngle = a_data->xAngle;
					const float baseZAngle = a_data->zAngle;
					float newXAngle = baseXAngle, newZAngle = baseZAngle;
					MathUtils::ComposeWorldAimAngles(baseXAngle, baseZAngle, s_cachedDeviationRotate, newXAngle, newZAngle);
					a_data->xAngle = newXAngle;
					a_data->zAngle = newZAngle;
					devRollForDebug  = newXAngle - baseXAngle;
					devPitchForDebug = newZAngle - baseZAngle;

					F4SE::log::trace(
						"[FDH] deviated xAngle {:.4f}->{:.4f} zAngle {:.4f}->{:.4f}",
						baseXAngle, newXAngle, baseZAngle, newZAngle);
				}

				// 6. Neutralize the engine's artificial weapon inaccuracy (spread) in 1st person.
				// Since GunsAreHeavy physicalizes weapon sway and recoil, the engine's
				// randomized spread is redundant/undesired. Multi-projectile weapons
				// (shotguns, Two-Shot) are bypassed to preserve pellet scatter.
				bool isMultiProjectile = false;
				if (weap) {
					if (auto* instData = a_data->fromWeapon.instanceData ? static_cast<RE::TESObjectWEAP::InstanceData*>(a_data->fromWeapon.instanceData.get()) : nullptr) {
						if (instData->rangedData && instData->rangedData->numProjectiles > 1) {
							isMultiProjectile = true;
						}
					} else if (weap->weaponData.rangedData && weap->weaponData.rangedData->numProjectiles > 1) {
						isMultiProjectile = true;
					}
				}
				if (!isMultiProjectile) {
					a_data->coneOfFireRadiusMult = 0.0f;
				}

#ifdef GUNSAREHEAVY_OVERLAY
				{
					FireDeviationHook::ShotDebugData d;
					d.cameraPosAtShot = s_shotCameraPos;
					d.muzCamRelAtShot = muzCamRel;
					d.finalOrigin     = a_data->origin;
					d.devRoll         = devRollForDebug;
					d.devPitch        = devPitchForDebug;
					d.valid           = true;
					s_lastShotDebug   = d;
				}
#endif
			}
		}

		// s_origLaunch is MinHook's RIP-relative-aware trampoline.
		return s_origLaunch(a_data);
	}
}

#ifdef GUNSAREHEAVY_OVERLAY
FireDeviationHook::ShotDebugData FireDeviationHook::GetLastShotDebug()
{
	return s_lastShotDebug;
}
#endif

void FireDeviationHook::Install()
{
	if (s_hooked) {
		F4SE::log::info("FireDeviationHook::Install - already installed, skipping");
		return;
	}

	constexpr REL::ID kLaunchID{ 0x16292E };
	REL::Relocation<LaunchFn_t> launchFn{ kLaunchID };

	const auto fnAddr = launchFn.address();
	F4SE::log::info(
		"FireDeviationHook: launch fn offset={:X} addr={:016X}",
		kLaunchID.offset(), fnAddr);

	// MH_Initialize is safe to call multiple times.
	const MH_STATUS initStatus = MH_Initialize();
	if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
		F4SE::log::error(
			"FireDeviationHook::Install - MH_Initialize failed ({}); deviation will not function",
			MH_StatusToString(initStatus));
		return;
	}

	// MH_CreateHook patches the function entry and builds a trampoline that
	// rewrites any RIP-relative instructions displaced into it.
	const MH_STATUS createStatus = MH_CreateHook(
		reinterpret_cast<LPVOID>(fnAddr),
		reinterpret_cast<LPVOID>(HookedLaunch),
		reinterpret_cast<LPVOID*>(&s_origLaunch));

	if (createStatus != MH_OK) {
		F4SE::log::error(
			"FireDeviationHook::Install - MH_CreateHook failed ({}); deviation will not function",
			MH_StatusToString(createStatus));
		return;
	}

	const MH_STATUS enableStatus = MH_EnableHook(reinterpret_cast<LPVOID>(fnAddr));
	if (enableStatus != MH_OK) {
		F4SE::log::error(
			"FireDeviationHook::Install - MH_EnableHook failed ({}); deviation will not function",
			MH_StatusToString(enableStatus));
		return;
	}

	s_hooked = true;

	F4SE::log::info(
		"FireDeviationHook::Install - hooked Projectile launch via MinHook "
		"(REL::ID 0x{:X} addr={:016X} trampoline={:016X})",
		std::uint32_t{ 0x16292E },
		fnAddr,
		reinterpret_cast<std::uintptr_t>(s_origLaunch));
}

