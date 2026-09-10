#pragma once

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
	inline bool kEnabled = true;

	// Radius multiplier on top of kBlurRadiusUV and the focus-distance falloff, ADS-only. Scales
	// blur RADIUS, not a sharp/blurred blend — see ARCHITECTURE.md#ViewmodelDoFShader.
	inline float kGlobalBlurStrength = 0.75f;

	// Fade window (0 = nearest viewmodel pixel this frame, 1 = farthest, from a per-frame GPU
	// min/max depth reduction) center + width as fractions of that range. See ARCHITECTURE.md#ViewmodelDoFShader.
	inline float kFadeWindowCenterFraction = 0.75f;
	inline float kFadeWindowWidthFraction  = 0.30f;

	// Blur radius in screen-space UV at full fade strength; IS the blur size, no downsample chain.
	inline float kBlurRadiusUV = 0.0045f;

	// ---- Legacy IMOD-parity knobs — see ARCHITECTURE.md#ViewmodelDoFShader ----

	inline bool kPersistentDoFEnabled	= true;		// ramped ADS-hold blur; ported from kPersistentADSDoF
	inline float kCombatPressureBlurGrowth = 0.5f;	// kBlurRadiusUV growth at full combat pressure, persistent-only
	inline float kFireImpulseStrength	= 1.0f;		// fire pulse strength, additive on top of persistent strength
	inline float kImpulseDecayDuration	= 1.5f;		// shared decay for fire pulse and persistent ramp-in
	inline float kADSFocusImpulse		= 1.0f;		// ADS-entry focus pulse strength; ported from kADSFocusStrength
	inline bool kFocusPulseOnADSEntry	= true;		// ported from kFocusOnADSEntry
	inline bool kReticleRefocusEnabled	= true;		// reticle mask briefly withdraws on the same pull as the fade push

	// Extra dilation radius (px) past the reticle diff mask's exact edge, for AA/bloom fringe. 0 = off.
	inline float kReticleMaskPaddingPx = 0.0f;

	// See-through translucency (MW4-style). See ARCHITECTURE.md#ViewmodelDoFShader.
	inline bool  kSeeThroughEnabled               = true;
	inline float kSeeThroughCenterRadiusUV        = 0.10f;  // UV-space radius of influence from literal screen center (0.5,0.5)
	inline float kSeeThroughCenterFalloffExponent = 2.0f;   // 1=linear falloff, >1=tighter toward center

	// 0=off, 1=mask, 2=fadeFactor, 3=UI diff, 4=reticle diff, 5=center-influence, 6=see-through blend mask.
	inline int kDebugVisualizeMode = 0;

	void Install();
	void AttachExternalDevice(ID3D11Device* a_device, ID3D11DeviceContext* a_context, IDXGISwapChain* a_swapChain);
	void RenderFrame();

	// Mirror ViewmodelDoF::OnFire()/OnADSEnter()/OnADSExit()'s call sites.
	void OnFire();
	void OnADSEnter();
	void OnADSExit();

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool deviceAttached = false;
		bool depthCaptured  = false;
		int  depthFormat    = 0;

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
		bool reticleComposeDrawFound = false;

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

		bool seeThroughEnabled        = false;
		bool backgroundCaptured       = false;  // mirrors hudMenuCaptured/reticleMaskCaptured's shape
		bool set1stPersonAddrResolved = false;  // whether Set1stPersonEnable's REL::ID resolved at startup
	};

	DebugData GetDebugData();
#endif
}
