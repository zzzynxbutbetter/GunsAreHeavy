#include "pch.h"
#include "Plugin.h"
#include "AnimEventHook.h"
#include "InertiaUpdate.h"
#include "FatigueSystem.h"
#include "FatigueOscillator.h"
#include "InstabilityLayer.h"
#include "WeightScaling.h"
#include "AttachmentScaling.h"
#include "FireDeviationHook.h"
#include "CasingEjectGuard.h"
#include "ProcRecoil.h"
#include "SpeedLower.h"
#include "CameraHooks.h"
#include "SpecialScaling.h"
#include "SprintSpeedModulation.h"
#include "CrouchLower.h"
#include "WaterRaise.h"
#include "PitchLeveling.h"
#include "RaiseSuppression.h"
#include "StrafeRoll.h"
#include "LoweringBlock.h"
#include "InputBlockHooks.h"
#include "ProximityLower.h"
#include "RelaxedLower.h"
#include "Flinch.h"
#include "VignetteOverlay.h"
#include "FidgetSound.h"
#include "AdrenalineJitter.h"
#include "ProximityBrace.h"
#include "LimbPainOverride.h"
#include "WeaponDrift.h"
#include "JumpImpulse.h"
#include "LeanPositioning.h"
#include "LookInertia.h"
#include "WetShiver.h"
#include "ReloadADSHold.h"
#include "DebugOverlay.h"
#include "ViewmodelDoFShader.h"


// ============================================================
//  F4SE message listener
// ============================================================

namespace
{
	void OnF4SEMessage(F4SE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {

			// kPreLoadGame fires right before a save begins loading.
			// The current session's 3D world is still live at this point — tear
			// down any injected inertia node before the scene is destroyed.
		case F4SE::MessagingInterface::kPreLoadGame:
			VignetteOverlay::Invalidate();
			WetShiver::SetWorldReady(false);  // suppress the acoustic-space scan during teardown/load
			break;

			// kGameLoaded fires after the new save is fully loaded and 3D is ready.
			// PlayerCharacter singleton is valid here — install the anim event hook.
			// firstPerson3D is almost always null (weapon not yet drawn), so the
			// node scan is mostly for completeness; the hook is the real work.
		case F4SE::MessagingInterface::kGameLoaded:
			F4SE::log::info("{} v{}.{}.{} - kGameLoaded",
				Plugin::Name,
				Plugin::Version[0],
				Plugin::Version[1],
				Plugin::Version[2]);
			SpecialScaling::Install();
			CameraHooks::Install();
			SprintSpeedModulation::Install();
			AnimEventHook::Install();
			ReloadADSHold::Install();
			InertiaUpdate::Install();
			FatigueSystem::Install();
			FatigueOscillator::Install();
			InstabilityLayer::Install();
			WeaponDrift::Install();
			WeightScaling::Install();
			AttachmentScaling::Install();
			FireDeviationHook::Install();
			CasingEjectGuard::Install();
			ProcRecoil::Install();
			SpeedLower::Install();
			WaterRaise::Install();
			PitchLeveling::Install();
			CrouchLower::Install();
			RaiseSuppression::Install();
			StrafeRoll::Install();
			LoweringBlock::Install();
			InputBlockHooks::Install();
			ProximityLower::Install();
			RelaxedLower::Install();
			Flinch::Install();
			VignetteOverlay::Install();
			LimbPainOverride::Install();
			FidgetSound::Install();
			AdrenalineJitter::Install();
			ProximityBrace::Install();
			JumpImpulse::Install();
			LeanPositioning::Install();
			LookInertia::Install();
			WetShiver::Install();
			WetShiver::SetWorldReady(true);
			break;

		case F4SE::MessagingInterface::kPostLoadGame:
			VignetteOverlay::Invalidate();
			WetShiver::SetWorldReady(true);  // world fully loaded — safe to scan again (after settle)
			break;

		case F4SE::MessagingInterface::kNewGame:
			WetShiver::SetWorldReady(true);
			break;

		default:
			break;
		}
	}
}

// ============================================================
//  Plugin entry point
// ============================================================

// F4SE 0.6.23 (pre-NG) uses F4SEPlugin_Query + F4SEPlugin_Load.
// Both must be exported with C linkage and __cdecl (F4SEAPI) calling convention.

extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Query(
	const F4SE::QueryInterface* a_f4se,
	F4SE::PluginInfo* a_info)
{
	a_info->infoVersion = F4SE::PluginInfo::kVersion;
	a_info->name = Plugin::Name.data();
	a_info->version = 1;

#ifdef GUNSAREHEAVY_OVERLAY
	F4SE::AllocTrampoline(14);
	DebugOverlay::Install();
	// Also installs the Render_PreUI hook driving RenderFrame() — needed in both build types even
	// though DebugOverlay owns device-creation here (see ViewmodelDoFShader.h).
	ViewmodelDoFShader::Install();
#else
	F4SE::AllocTrampoline(14);
	ViewmodelDoFShader::Install();
#endif

	return true;
}

extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Load(
	const F4SE::LoadInterface* a_f4se)
{
	F4SE::Init(a_f4se);

	// Set up file logging to Documents\My Games\Fallout4\F4SE\GunsAreHeavy.log
	if (const auto path = F4SE::log::log_directory()) {
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(
			(*path / Plugin::Name).replace_extension(".log").string(), true);
		auto logger = std::make_shared<spdlog::logger>("global", std::move(sink));
		logger->set_level(spdlog::level::trace);
		logger->flush_on(spdlog::level::trace);
		spdlog::set_default_logger(std::move(logger));
	}

	F4SE::log::info("{} v{}.{}.{} loading",
		Plugin::Name,
		Plugin::Version[0],
		Plugin::Version[1],
		Plugin::Version[2]);

	const auto* messaging = F4SE::GetMessagingInterface();
	if (!messaging) {
		F4SE::log::error("Failed to obtain F4SE MessagingInterface - plugin will not function");
		return false;
	}

	messaging->RegisterListener(OnF4SEMessage);

	// Register WetShiver co-save callbacks now (during load) so the rain cool-down persists across
	// save/load and cell transitions. Must happen before any save is loaded.
	WetShiver::InitSerialization(F4SE::GetSerializationInterface());

	F4SE::log::info("{} loaded successfully", Plugin::Name);
	return true;
}