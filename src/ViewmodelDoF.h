#pragma once

namespace ViewmodelDoF
{
	// Master enable switch. When false, OnFire()/OnADSEnter()/OnADSExit()/Tick() all no-op.
	inline bool kEnabled = true;

	// ---- Tuning constants ----
	inline constexpr float kHipfireBlurStrength = 0.3f; // configurable up to 0.5
	inline constexpr float kADSFireStrength     = 0.4f; // additional fire-triggered ADS DoF
	inline constexpr float kADSFocusStrength    = 0.4f; // one-shot "focusing" DoF on ADS entry
	inline constexpr float kADSMaxStrength      = 0.5f; // persistent ADS DoF cap
	inline constexpr bool  kPersistentADSDoF = true;    // hold ADS DoF via periodic re-apply while ADS
	inline constexpr bool  kFocusOnADSEntry  = true;    // fire a brief focusing DoF on ADS entry
	inline constexpr float kRampDuration     = 0.25f;   // strength ramp duration on ADS entry
	inline constexpr float kReapplyInterval  = 0.8f;    // steady-state re-apply interval (< IMOD hold phase)

	void Initialize();
	void OnFire();
	void OnADSEnter();   // call on sightedStateEnter
	void OnADSExit();    // call on sightedStateExit / weaponSheathe
	void Tick(float dt); // call every frame; drives periodic ADS DoF re-apply

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData {
		float hipfireBlurStrength = 0.f;
		float adsFireStrength = 0.f;
		float adsFocusStrength = 0.f;
		float adsMaxStrength = 0.f;
		bool persistentADSDoF = false;
		bool focusOnADSEntry = false;
		float rampDuration = 0.f;
		float reapplyInterval = 0.f;
		
		float adsElapsed = 0.f;
		float reapplyAccum = 0.f;
		bool adsActive = false;
		float dofBlendIn = 0.f;
		
		bool hipfireImodResolved = false;
		bool adsImodResolved = false;
		bool persistentImodResolved = false;
		
		float currentZoom = 0.f;
		float targetStrength = 0.f;

		// Last value actually written to the imod (vs. targetStrength, a live recompute that can
		// drift ahead between reapplies). 0 if nothing applied yet this ADS hold.
		float lastAppliedStrength = 0.f;
	};

	DebugData GetDebugData();
#endif
}
