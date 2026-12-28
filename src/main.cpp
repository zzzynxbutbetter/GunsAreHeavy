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
#include "Fidgets.h"
#include "AdrenalineJitter.h"
#include "ReloadBlurOverride.h"
#include "CrosshairHide.h"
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
#include "TunableRegistry.h"
#include "TransitionTuning.h"
#include "Misc.h"
#include "PoseGuard.h"
#include "F4SEMenuFrameworkIntegration.h"


// F4SE message listener

namespace
{
	void OnF4SEMessage(F4SE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {

			// kPreLoadGame fires just before a save loads, while the old 3D world is still live: tear down the injected inertia
			// node before the scene is destroyed.
		case F4SE::MessagingInterface::kPreLoadGame:
			VignetteOverlay::Invalidate();
			WetShiver::SetWorldReady(false);  // suppress the acoustic-space scan during teardown/load
			break;

			// kGameLoaded fires once the save is loaded and 3D is ready; PlayerCharacter is valid, so install the anim event hook.
			// firstPerson3D is usually null here, so the node scan is mostly for completeness.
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
			Fidgets::Install();
			AdrenalineJitter::Install();
			ReloadBlurOverride::Install();
			CrosshairHide::Install();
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
			InertiaUpdate::RequestFullReset(); // pose state must not carry across saves
			PoseGuard::Rearm();
			break;

		case F4SE::MessagingInterface::kNewGame:
			WetShiver::SetWorldReady(true);
			break;

			// kPostPostLoad fires after every plugin's Load(), so F4SE Menu Framework's DLL (optional) is loaded by now.
			// See ARCHITECTURE.md#MenuFrameworkIntegration.
		case F4SE::MessagingInterface::kPostPostLoad:
			F4SEMenuFrameworkIntegration::Install();
			break;

		default:
			break;
		}
	}
}

// Plugin entry point

// F4SE 0.6.23 (pre-NG) uses F4SEPlugin_Query + F4SEPlugin_Load.
// Both must be exported with C linkage and __cdecl (F4SEAPI) calling convention.

extern "C" __declspec(dllexport) bool F4SEAPI F4SEPlugin_Query(
	const F4SE::QueryInterface* a_f4se,
	F4SE::PluginInfo* a_info)
{
	a_info->infoVersion = F4SE::PluginInfo::kVersion;
	a_info->name = Plugin::Name.data();
	// Packed like F4SE's MAKE_EXE_VERSION_EX: major.minor.build.sub.
	a_info->version = (static_cast<std::uint32_t>(Plugin::Version[0]) << 24) |
		(static_cast<std::uint32_t>(Plugin::Version[1]) << 16) |
		((static_cast<std::uint32_t>(Plugin::Version[2]) & 0xFFF) << 4) |
		(static_cast<std::uint32_t>(Plugin::Version[3]) & 0xF);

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
		logger->set_level(spdlog::level::info);
		logger->flush_on(spdlog::level::info);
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

	// All GAHTunable statics have already self-registered by now (static init completes before
	// any exported function runs) - safe to load persisted values immediately.
	TunableRegistry::Registry::Get().Load();

	F4SE::log::info("{} loaded successfully", Plugin::Name);
	return true;
}