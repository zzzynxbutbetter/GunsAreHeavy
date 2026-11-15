#pragma once
#include "TunableRegistry.h"

#ifdef GUNSAREHEAVY_OVERLAY
#include <cstdint>
#include <string>
#endif

// Forward declarations only — keeps d3d11.h out of files that merely call Install()/RenderFrame().
struct ID3D11Device;
struct ID3D11DeviceContext;
struct IDXGISwapChain;

namespace ViewmodelDoFShader
{
	// Forward-declared so the Simulate controls below can call them.
	void OnFire();
	void SimulateADSEntry();
	bool IsPersistentDoFEnabled();

	// Tuning: see ARCHITECTURE.md#ViewmodelDoFShader. The blur only renders in first person; the Simulate controls
	// preview it with the menu open.

	// Master switch. While off, nothing is rendered and every other entry on this page is grayed out.
	inline TunableRegistry::GAHTunable<bool> kEnabled{{
		.section = "Viewmodel Depth of Field", .group = "Blur", .key = "Enabled", .label = "Enabled",
		.description = "Master switch. While off, no depth of field is rendered, and every other "
			"setting on this page (including Simulate toggles and buttons) is grayed out.",
		.defaultValue = true,
	}};

	// ---- Blur ----

	// Holds the persistent blur at full ramp as if fully aimed down sights.
	inline TunableRegistry::GAHTunable<bool> kSimADSBlur{{
		.section = "Viewmodel Depth of Field", .group = "Blur", .key = "SimADSBlur",
		.label = "Simulate ADS Blur",
		.description = "Holds the persistent blur at full strength as if you were fully aimed down "
			"sights, even when you are not, so strength, radius and the fade window can be tuned "
			"in real time.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return IsPersistentDoFEnabled(); },
	}};
	inline TunableRegistry::GAHActionButton kSimShot{{
		.section = "Viewmodel Depth of Field", .group = "Blur", .key = "SimShot",
		.label = "Simulate Shot",
		.description = "Plays the fire pulse once.",
		.invoke = [] { OnFire(); },
	}};
	inline TunableRegistry::GAHActionButton kSimADSEntry{{
		.section = "Viewmodel Depth of Field", .group = "Blur", .key = "SimADSEntry",
		.label = "Simulate ADS Entry",
		.description = "Replays the ADS-entry ramp-in and focus pulse once.",
		.invoke = [] { SimulateADSEntry(); },
		.inlineWithPrevious = true,
	}};

	// Ramped ADS-hold blur; ported from kPersistentADSDoF.
	inline TunableRegistry::GAHTunable<bool> kPersistentDoFEnabled{{
		.section = "Viewmodel Depth of Field", .group = "Blur", .key = "PersistentDoFEnabled",
		.label = "Persistent DoF Enabled",
		.description = "Whether the blur is held for as long as you are aimed down sights, ramping "
			"in after entry. When off, only the fire and ADS-entry pulses blur the weapon. Grays "
			"out Global Blur Strength and the Combat Pressure group",
		.defaultValue = true,
	}};
	inline TunableRegistry::GAHTunable<float> kGlobalBlurStrength{{
		.section = "Viewmodel Depth of Field", .group = "Blur", .key = "GlobalBlurStrength",
		.label = "Global Blur Strength",
		.description = "Strength of the persistent blur while aiming down sights. Fire and ADS-entry "
			"pulses add on top of it",
		.defaultValue = 0.75f, .min = 0.0f, .max = 1.0f,
		.hardMin = 0.0f, // a negative strength would invert the blend
		.isEnabled = [] { return kPersistentDoFEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kBlurRadiusUV{{
		.section = "Viewmodel Depth of Field", .group = "Blur", .key = "BlurRadiusUV",
		.label = "Blur Radius",
		.description = "Blur size at full strength, as a fraction of the screen",
		.defaultValue = 0.0040f, .min = 0.001f, .max = 0.010f,
		.hardMin = 0.0f, // a negative radius would sample on the wrong side
	}};
	inline TunableRegistry::GAHTunable<float> kFadeWindowCenterFraction{{
		.section = "Viewmodel Depth of Field", .group = "Blur", .key = "FadeWindowCenterFraction",
		.label = "Fade Window Center",
		.description = "Middle of the blur's fade-out along the weapon's depth range (0 = nearest "
			"part, 1 = farthest). Parts nearer than the window are blurred, parts beyond it stay sharp",
		.defaultValue = 0.75f, .min = 0.0f, .max = 1.0f,
		.hardMin = 0.0f, .hardMax = 1.0f, // c + (1 - c) * pull overshoots past 1 otherwise
	}};
	inline TunableRegistry::GAHTunable<float> kFadeWindowWidthFraction{{
		.section = "Viewmodel Depth of Field", .group = "Blur", .key = "FadeWindowWidthFraction",
		.label = "Fade Window Width",
		.description = "How wide the blur's fade-out is. Low values give a sharp cutoff, high "
			"values a gradual falloff",
		.defaultValue = 0.30f, .min = 0.01f, .max = 1.0f,
		.hardMin = 0.01f, // the shader divides by the window width
	}};

	// ---- Pulses ----

	inline TunableRegistry::GAHTunable<float> kFireImpulseStrength{{
		.section = "Viewmodel Depth of Field", .group = "Pulses", .key = "FireImpulseStrength",
		.label = "Fire Impulse Strength",
		.description = "Strength of the extra blur pulse each shot, added on top of the persistent "
			"blur. The fade window also shifts so the whole weapon (and the reticle, with Reticle "
			"Refocus on) blurs for the pulse",
		.defaultValue = 0.8f, .min = 0.0f, .max = 2.0f,
		.hardMin = 0.0f,
	}};
	inline TunableRegistry::GAHTunable<bool> kFocusPulseOnADSEntry{{
		.section = "Viewmodel Depth of Field", .group = "Pulses", .key = "FocusPulseOnADSEntry",
		.label = "Focus Pulse On ADS Entry",
		.description = "Whether entering ADS plays a focus pulse that fades out as the persistent "
			"blur ramps in",
		.defaultValue = true,
	}};
	inline TunableRegistry::GAHTunable<float> kADSFocusImpulse{{
		.section = "Viewmodel Depth of Field", .group = "Pulses", .key = "ADSFocusImpulse",
		.label = "ADS Focus Impulse",
		.description = "Strength of the ADS-entry focus pulse",
		.defaultValue = 1.0f, .min = 0.0f, .max = 2.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return kFocusPulseOnADSEntry.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kImpulseDecayDuration{{
		.section = "Viewmodel Depth of Field", .group = "Pulses", .key = "ImpulseDecayDuration",
		.label = "Impulse Decay Duration",
		.description = "Seconds for the fire pulse to fade out, and for the persistent blur to ramp "
			"in after ADS entry",
		.defaultValue = 1.5f, .min = 0.02f, .max = 3.0f,
		.hardMin = 0.01f, // elapsed / duration — zero divides by zero
	}};

	// ---- Combat Pressure ----

	inline TunableRegistry::GAHTunable<bool> kSimCombatPressure{{
		.section = "Viewmodel Depth of Field", .group = "Combat Pressure", .key = "SimCombatPressure",
		.label = "Simulate Combat Pressure",
		.description = "Simulates 100% Combat Pressure for the blur growth and focus pull below.",
		.defaultValue = false, .transient = true,
		.isEnabled = [] { return kPersistentDoFEnabled.value; },
	}};
	inline TunableRegistry::GAHTunable<float> kCombatPressureBlurGrowth{{
		.section = "Viewmodel Depth of Field", .group = "Combat Pressure", .key = "CombatPressureBlurGrowth",
		.label = "Combat Pressure Blur Growth",
		.description = "Percentage the blur radius grows at 100% Combat Pressure, persistent blur "
			"only. The fade window also shifts toward blurring the whole weapon (and the reticle, "
			"with Reticle Refocus on) as Combat Pressure rises, the same as for a fresh shot",
		.defaultValue = 1.6f, .min = 0.0f, .max = 2.0f,
		.hardMin = 0.0f,
		.isEnabled = [] { return kPersistentDoFEnabled.value; },
	}};

	// ---- Reticle ----

	inline TunableRegistry::GAHTunable<bool> kReticleRefocusEnabled{{
		.section = "Viewmodel Depth of Field", .group = "Reticle", .key = "ReticleRefocusEnabled",
		.label = "Reticle Refocus Enabled",
		.description = "Whether the reticle's protection from blur briefly lifts on the same pulses "
			"that shift the fade window toward blurring the whole weapon",
		.defaultValue = true,
	}};
	inline TunableRegistry::GAHTunable<float> kReticleMaskPaddingPx{{
		.section = "Viewmodel Depth of Field", .group = "Reticle", .key = "ReticleMaskPaddingPx",
		.label = "Reticle Mask Padding",
		.description = "Extra pixels of padding around the reticle's protected area, to cover "
			"anti-aliasing and bloom fringing. 0 is off",
		.defaultValue = 0.0f, .min = 0.0f, .max = 12.0f,
		.hardMin = 0.0f, // a negative dilation radius is meaningless
		.step = 1.0f,
	}};

	// 0 = off, 1 = tint viewmodel mask magenta, 2 = color by fadeFactor, 3 = UI diff mask, 4 = reticle diff mask.
	inline int kDebugVisualizeMode = 0;

	void Install();
	void AttachExternalDevice(ID3D11Device* a_device, ID3D11DeviceContext* a_context, IDXGISwapChain* a_swapChain);
	void RenderFrame();

	// Mirror ViewmodelDoF::OnFire()/OnADSEnter()/OnADSExit()'s call sites (OnFire is declared above).
	void OnADSEnter();
	void OnADSExit();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool deviceAttached = false;
		bool depthCaptured  = false;
		int  depthFormat    = 0;
		int  depthWidth     = 0; // SceneDepth's own resolution — differs from the backbuffer under an upscaler
		int  depthHeight    = 0;
		int  backbufferWidth  = 0; // scDesc.BufferDesc — what the composite viewport actually renders at
		int  backbufferHeight = 0;
		float depthUVScaleX = 1.f; // FO4's native DRS ratio — what actually got baked into the shared cbuffer this frame
		float depthUVScaleY = 1.f;

		bool shadersReady  = false;
		bool shadersFailed = false;
		std::string lastShaderError;

		bool inFirstPerson = false;
		bool adsActive     = false;
		bool frustumValid  = false;

		float rawDepthThreshold = 0.f;
		bool drewThisFrame = false;
		bool hudMenuCaptured = false;

		bool reticleNodeFound   = false;
		bool reticleMaskCaptured = false;

		bool  persistentActive   = false;
		float rampFactor         = 0.f;
		float fireFactor         = 0.f;
		float focusFactor        = 0.f;
		float combatPressure     = 0.f;
		float pressureGrowth     = 0.f;
		float effectiveStrength  = 0.f;
		float effectiveRadius    = 0.f;
		float effectiveFadeWindowCenter = 0.f;
		float combatPull = 0.f;
		float reticleRevealFraction = 1.f;
	};

	DebugData GetDebugData();
#endif
}
