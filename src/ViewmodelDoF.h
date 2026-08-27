#pragma once

namespace ViewmodelDoF
{
	// Master enable switch for this feature. When false, OnFire()/OnADSEnter()/OnADSExit()/Tick()
	// all no-op — no depth-of-field IMOD is ever applied. Maps 1:1 to a future MCM toggle.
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

		// Strength actually written to the persistent ADS DoF imod at the last apply call (ramp
		// phase: every frame; steady phase: every kReapplyInterval seconds) — distinct from
		// targetStrength above, which is a live recompute off the CURRENT zoom and can drift ahead
		// of what's actually been applied between reapplies. 0 whenever nothing has been applied
		// this ADS hold yet (or since the last exit).
		float lastAppliedStrength = 0.f;
	};

	DebugData GetDebugData();
#endif
}
