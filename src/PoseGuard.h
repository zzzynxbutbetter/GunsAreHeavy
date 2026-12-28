#pragma once

#include "TunableRegistry.h"

// Catches non-finite or absurd values before they reach the camera, FOV or pose, and optionally logs them.
// See ARCHITECTURE.md#PoseGuard.
namespace PoseGuard
{
	// Gates logging only; recovery always runs.
	inline TunableRegistry::GAHTunable<bool> kDiagnosticLogging{{
		.section = "Miscellaneous", .group = "Troubleshooting", .key = "DiagnosticLogging",
		.label = "Diagnostic Logging",
		.description = "For bug reports. Writes to GunsAreHeavy.log when an invalid camera, FOV or pose value is "
			"caught, and saves a snapshot of the mod's state when you press Reset Mod Systems. Turn it on, "
			"wait for the problem, press Reset Mod Systems while it is still happening, then send the log.",
		.defaultValue = false,
	}};

	enum class Source
	{
		kEngineCamera,  // already bad before the mod touched it
		kCamera,
		kStanceProxy,
		kProceduralPose,
		kFov,
		kCount
	};

	// Finite, with every component within a_limit.
	[[nodiscard]] bool IsSane(float a_value, float a_limit);
	[[nodiscard]] bool IsSane(const RE::NiPoint3& a_value, float a_limit);
	[[nodiscard]] bool IsSane(const RE::NiMatrix3& a_value);

	// Call on a failed check: logs (once per source per save load) and queues a throttled mod reset.
	void Report(Source a_source, const std::string& a_detail);

	void Rearm();            // on save load: each source may log again
	void RequestSnapshot();  // menu thread; the snapshot is written on the game thread
	[[nodiscard]] bool ConsumeSnapshotRequest();

	[[nodiscard]] std::string Format(const RE::NiPoint3& a_value);
	[[nodiscard]] std::string Format(const RE::NiMatrix3& a_value);
}
