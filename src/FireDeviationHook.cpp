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
#include "Fidgets.h"
#include "CameraHooks.h"
#include "ViewmodelDoFShader.h"
#include "MathUtils.h"
#include "Misc.h"

// MinHook on RE::ObjectRefHandle fn(ProjectileLaunchData*) at REL::ID 0x16292E (RIP-relative prologue). Fields:
// +0x20 shooter, +0x4C zAngle (yaw), +0x50 xAngle (pitch).

namespace
{
	using LaunchFn_t = RE::ObjectRefHandle (*)(RE::ProjectileLaunchData*);

	static LaunchFn_t  s_origLaunch{ nullptr };
	static bool        s_hooked{ false };

	static std::uint64_t s_lastFireFrame{ UINT64_MAX };
	static RE::NiMatrix3 s_cachedDeviationRotate;
	static RE::NiPoint3  s_shotCameraPos{ FLT_MAX, FLT_MAX, FLT_MAX };

	// See FireDeviationHook::GetFireCount's own comment.
	static std::uint64_t s_fireCount{ 0 };

#ifdef GUNSAREHEAVY_OVERLAY
	static FireDeviationHook::ShotDebugData s_lastShotDebug;
#endif

	RE::ObjectRefHandle HookedLaunch(RE::ProjectileLaunchData* a_data)
	{
		if (Misc::kModEnabled && a_data && a_data->shooter) {
			auto* player = RE::PlayerCharacter::GetSingleton();

			if (player && a_data->shooter == static_cast<RE::TESObjectREFR*>(player)) {

				if (AnimEventHook::IsMeleeEquipped()) {
					return s_origLaunch(a_data);
				}

				auto* weap = a_data->fromWeapon.object ? a_data->fromWeapon.object->As<RE::TESObjectWEAP>() : nullptr;

				// Thrown grenades/mines use this same launch function but must land where aimed.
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

				// Confirms a real ranged shot launched, whatever triggered it (see GetFireCount). Placed before the first-person gate,
				// which guards only the deviation work.
				++s_fireCount;

				// First-person only — third person uses the engine's own accuracy system.
				const auto* playerCam = RE::PlayerCamera::GetSingleton();
				if (!playerCam || !playerCam->currentState ||
					playerCam->currentState->id != RE::CameraStates::kFirstPerson) {
					return s_origLaunch(a_data);
				}

				// Per-shot effects run once per frame, since a shotgun's pellets all fire in the same frame. The first pellet's origin
				// is the shared base so spread-origin shotguns don't diverge. See ARCHITECTURE.md#FireDeviationHook.
				const std::uint64_t curFrame = CameraHooks::GetFrameCounter();
				if (curFrame != s_lastFireFrame) {
					s_lastFireFrame = curFrame;
					s_shotCameraPos = a_data->origin;

					ProcRecoil::Fire();
					RaiseSuppression::OnFire();   // must run before GetTotalDeviationMatrix below
					AdrenalineJitter::OnFire();
					Fidgets::OnFire();
					ViewmodelDoFShader::OnFire();
					InertiaUpdate::GetTotalDeviationMatrix(s_cachedDeviationRotate);
				}

				// Recoil and the other per-shot effects above still apply; only the launch itself stays vanilla.
				if (!Misc::kPhysicalizedBallistics) {
					return s_origLaunch(a_data);
				}

				// Absolute SET (not +=) so all pellets land at the same muzzle position.
				const RE::NiPoint3 muzCamRel = CameraHooks::GetMuzzleCamRelRenderPos();
				if (muzCamRel.x != FLT_MAX && s_shotCameraPos.x != FLT_MAX) {
					a_data->origin.x = s_shotCameraPos.x + muzCamRel.x;
					a_data->origin.y = s_shotCameraPos.y + muzCamRel.y;
					a_data->origin.z = s_shotCameraPos.z + muzCamRel.z;
					a_data->useOrigin = true;
				}

				// Composed against this pellet's own base angles via ComposeWorldAimAngles (not a
				// naive add) so each pellet's spread angle composes correctly.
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
				}

				// Neutralize the engine's own random spread — redundant with our physicalized sway.
				// Multi-projectile weapons (shotguns, Two-Shot) are exempt to preserve pellet scatter.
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

		return s_origLaunch(a_data);
	}
}

#ifdef GUNSAREHEAVY_OVERLAY
FireDeviationHook::ShotDebugData FireDeviationHook::GetLastShotDebug()
{
	return s_lastShotDebug;
}
#endif

void FireDeviationHook::Reset()
{
	s_lastFireFrame = UINT64_MAX;
	s_cachedDeviationRotate.MakeIdentity();
	s_shotCameraPos = { FLT_MAX, FLT_MAX, FLT_MAX };
}

std::uint64_t FireDeviationHook::GetFireCount()
{
	return s_fireCount;
}

void FireDeviationHook::Install()
{
	if (s_hooked) {
		F4SE::log::info("FireDeviationHook::Install - already installed, skipping");
		return;
	}

	constexpr REL::ID kLaunchID{ 0x16292E };
	REL::Relocation<LaunchFn_t> launchFn{ kLaunchID };

	const auto fnAddr = launchFn.address();

	const MH_STATUS initStatus = MH_Initialize();
	if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
		F4SE::log::error(
			"FireDeviationHook::Install - MH_Initialize failed ({}); deviation will not function",
			MH_StatusToString(initStatus));
		return;
	}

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

	F4SE::log::info("FireDeviationHook::Install - ready");
}

