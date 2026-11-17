#pragma once

// Ground-truth isolation for Scaling "Simulate" toggles: an input reads its full-effect value while its own toggle
// is on, neutral while any other toggle in the same pool is on, and live otherwise. See ARCHITECTURE.md#TunableRegistry.
namespace SimIsolation
{
	// 0..1 input where 1 is full effect (weight lerps, SPECIAL lerps, speed, crouch blend, combat pressure).
	inline float Lerp(bool a_sim, bool a_anySim, float a_live)
	{
		return a_sim ? 1.0f : (a_anySim ? 0.0f : a_live);
	}

	// 0..1 input where 1 is healthy/neutral (fatigue control, AP ratio, limb condition).
	inline float Factor(bool a_sim, bool a_anySim, float a_live)
	{
		return a_sim ? 0.0f : (a_anySim ? 1.0f : a_live);
	}

	// On/off input (power armor, crouching).
	inline bool Flag(bool a_sim, bool a_anySim, bool a_live)
	{
		return a_sim || (!a_anySim && a_live);
	}
}
