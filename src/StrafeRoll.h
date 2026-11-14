#pragma once
#include "TunableRegistry.h"

namespace StrafeRoll
{
    // Forward-declared so the simulate toggles' onChanged callbacks can reference it by name.
    void SyncSimStrafe(bool a_value, bool a_isRight);

    // Tuning: see ARCHITECTURE.md#StrafeRoll.

    // Master switch. When false, Tick() short-circuits and GetNodeContribution() returns
    // zero/identity. Also grays out every other entry on this page.
    inline TunableRegistry::GAHTunable<bool> kEnabled{{
        .section = "Strafe Roll", .group = "Core", .key = "Enabled", .label = "Enabled",
        .description = "Master switch. When off, no strafe roll is applied, and every other "
            "setting on this page (including Simulate toggles) is grayed out.",
        .defaultValue = true,
    }};

    // ---- Simulate toggle pair: hold the roll target at full strafe regardless of real movement.
    // Mutually exclusive — see SyncSimStrafe. ----
    inline TunableRegistry::GAHTunable<bool> kSimStrafeLeft{{
        .section = "Strafe Roll", .group = "Core", .key = "SimStrafeLeft",
        .label = "Simulate Strafing Left",
        .description = "Holds the roll target at full strafe to the left for preview, regardless "
            "of actual movement. Turning this on turns Simulate Strafing Right off.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SyncSimStrafe(self.value, false); },
    }};
    inline TunableRegistry::GAHTunable<bool> kSimStrafeRight{{
        .section = "Strafe Roll", .group = "Core", .key = "SimStrafeRight",
        .label = "Simulate Strafing Right",
        .description = "Holds the roll target at full strafe to the right for preview, regardless "
            "of actual movement. Turning this on turns Simulate Strafing Left off.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SyncSimStrafe(self.value, true); },
        .inlineWithPrevious = true,
    }};

    inline TunableRegistry::GAHTunable<float> kMaxRollAngleDeg{{
        .section = "Strafe Roll", .group = "Core", .key = "MaxRollAngleDeg",
        .label = "Maximum Roll Angle",
        .description = "Degrees the weapon rolls at full strafe speed",
        .defaultValue = 15.0f, .min = 0.0f, .max = 45.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kSpringK{{
        .section = "Strafe Roll", .group = "Core", .key = "SpringK",
        .label = "Spring Stiffness",
        .description = "Stiffness of the spring that smooths the roll as you start or stop strafing",
        .defaultValue = 30.0f, .min = 1.0f, .max = 1000.0f,
        .hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
    }};
    inline TunableRegistry::GAHTunable<float> kDampingRatio{{
        .section = "Strafe Roll", .group = "Core", .key = "DampingRatio",
        .label = "Spring Damping Ratio",
        .description = "Damping ratio zeta of the roll spring. Above 1 settles without overshoot, "
            "below 1 overshoots and wobbles",
        .defaultValue = 1.1f, .min = 0.1f, .max = 2.0f,
        .hardMin = 0.0f, // negative zeta injects energy every step instead of removing it
    }};
    inline TunableRegistry::GAHTunable<float> kAdsBlendSpringK{{
        .section = "Strafe Roll", .group = "Core", .key = "AdsBlendSpringK",
        .label = "ADS Blend Spring Stiffness",
        .description = "Spring stiffness for easing the roll between its hip-fire path (which drifts "
            "the camera sideways) and its ADS path (which keeps iron sights aligned) when aiming "
            "down sights",
        .defaultValue = 180.0f, .min = 1.0f, .max = 1000.0f,
        .hardMin = 0.0f, // negative K feeds sqrt() in the damping-C formula — see ARCHITECTURE.md#TunableRegistry
    }};

    void Install();
    void Tick(float dt);
    void Reset();

    // Splits the roll by the ADS blend: outOrbitRotate gets roll*(1-blend) (orbit path, fine for hip-fire), outLegacyRotate gets
    // roll*blend (camera-local, keeps iron sights aligned in ADS). They recombine to the same total.
    void GetNodeContribution(RE::NiPoint3& outTranslate, RE::NiMatrix3& outOrbitRotate, RE::NiMatrix3& outLegacyRotate);

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		float rollFactor = 0.f;
		float rollVelocity = 0.f;
		float target = 0.f;
		float rollAngle = 0.f;

		// Parameters
		float stiffnessK = 0.f;
		float dampingC = 0.f;
		float maxRollAngle = 0.f;

		// Telemetry
		float rawStrafeFactor = 0.f;
		float magMult = 1.f;
		float adsBlend = 0.f; // 0 = full orbit-path roll, 1 = full legacy-path roll
	};

	DebugData GetDebugData();
#endif
}
