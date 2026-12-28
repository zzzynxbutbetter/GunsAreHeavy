#pragma once

#include "LookInertia.h"
#include "MathUtils.h"

// Pose-jump rejection limits shared by every pose tracker. Hardcoded, never exposed, and must never clip
// configurable motion. See ARCHITECTURE.md#MotionRejectionLimits.
namespace MotionLimits
{
	inline constexpr float kTeleportDistSq = 100.0f; // 10 units per frame
	inline constexpr float kRotSpikeRad    = 0.5f;   // per axis, per frame
	inline constexpr float kAdsRotSpikeRad = 1.2f;   // the ADS follower's own (looser) base

	// PoseGuard's "this is broken, not motion" bounds.
	inline constexpr float kMaxPoseOffset = 500.0f;  // units from the engine's own pose
	inline constexpr float kMaxFovAdjust  = 180.0f;  // degrees

	// The one configurable source that creates camera rotation is Bodycam lag on the stance proxy (up to its max
	// angle per frame). Zero while Bodycam lag isn't in use.
	inline float ConfiguredStanceRotPerFrameRad()
	{
		if (!LookInertia::kUseBodycamMode.value && !LookInertia::kBodycamInADS.value) {
			return 0.0f;
		}
		const float maxDeg = (std::max)(LookInertia::kBodycamMaxAngleDeg.value, LookInertia::kBodycamMaxRollAngleDeg.value);
		return 2.0f * MathUtils::DegToRad(maxDeg);
	}

	// A base spike limit raised just enough that configured motion can never trip it.
	inline float RotSpikeRad(float a_baseRad = kRotSpikeRad)
	{
		return a_baseRad + ConfiguredStanceRotPerFrameRad();
	}
}
