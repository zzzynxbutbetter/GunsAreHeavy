#pragma once
// Frame-by-frame weapon draw/sheathe/chamber/reload speed control via direct Havok clip
// manipulation. See ARCHITECTURE.md#ClipSpeed for RE'd offsets and the self-start bug history.

#include <vector>

namespace ClipSpeed
{
	// Sigmoid (Hill Equation) ramp: speed = minSpeed + (1-minSpeed) * p^3/(K^3+p^3), K = window.
	inline bool  kEnabled   = true;

	// Chamber-only: simulated per-cycle animation-pool variance. See ARCHITECTURE.md#ClipSpeed.
	inline bool  kChamberDipEnabled = true;

	// First-dip chance scales linearly with combat pressure between these two; each subsequent
	// dip (up to kChamberDipMaxCount) is half as likely as the one before it.
	inline constexpr float kChamberDipBaseChance = 0.50f; // chance at 0 combat pressure
	inline constexpr float kChamberDipMaxChance  = 0.90f; // chance at 100% combat pressure (worst case)
	inline constexpr int   kChamberDipMaxCount   = 2;      // worst-case dip count at 100% combat pressure

	// Dip width (gaussian sigma, clip-progress units) and depth (speed subtracted at dip center)
	// both scale linearly with combat pressure between these two.
	inline constexpr float kChamberDipMinWidth = 0.008f;
	inline constexpr float kChamberDipMaxWidth = 0.014f; // worst case
	inline constexpr float kChamberDipMinDepth = 0.65f;
	inline constexpr float kChamberDipMaxDepth = 0.80f; // worst case

	inline constexpr float kChamberDipEdgeMargin = 0.20f; // keep dip centers away from p=0 / p=1
	inline constexpr float kChamberDipMinSpacing = 0.15f; // min separation between dip centers

	// Reversal points come from the chamber clip's interior annotations, gated by
	// kChamberDipEnabled — see ARCHITECTURE.md#ClipSpeed.
	inline constexpr float kChamberReversalBaseChance   = 0.25f; // per-point chance at 0% combat pressure
	inline constexpr float kChamberReversalMaxChance    = 0.65f; // per-point chance at 100% combat pressure
	inline constexpr float kChamberReversalMinDuration  = 0.40f; // seconds, at 0% combat pressure
	inline constexpr float kChamberReversalMaxDuration  = 0.60f; // seconds, at 100% combat pressure
	inline constexpr float kChamberReversalMinSpeedMult = -0.9f; // at 0% combat pressure (severe)
	inline constexpr float kChamberReversalMaxSpeedMult = -0.6f; // at 100% combat pressure (mild)

	// Draw/sheathe dips — no reversals here, chamber-only. See ARCHITECTURE.md#ClipSpeed.
	inline bool  kDrawDipEnabled = true;
	inline constexpr float kDrawDipBaseChance = 0.50f;
	inline constexpr float kDrawDipMaxChance  = 0.90f;
	inline constexpr int   kDrawDipMaxCount   = 2;

	inline constexpr float kDrawDipMinWidth   = 0.008f;
	inline constexpr float kDrawDipMaxWidth   = 0.014f;
	inline constexpr float kDrawDipMinDepth   = 0.40f;
	inline constexpr float kDrawDipMaxDepth   = 0.80f;

	inline constexpr float kDrawDipEdgeMargin = 0.25f;
	inline constexpr float kDrawDipMinSpacing = 0.15f;

	struct TuningParams {
		float minSpeed;
		float baseWindow;
		float weightWindowPenalty;
		float armWeightWindowPenalty;
		float moveWindowPenalty;
		float fatigueWindowPenalty;
		float armConditionWindowPenalty;
		float strengthWindowBonus;
		float crouchWindowBonus;
		float combatPressureWindowPenalty;
		float powerArmorWindowBonus;
	};

	// Draw/Sheathe animation scaling.
	inline constexpr TuningParams kDrawTuning = {
		.minSpeed                    = 0.30f,
		.baseWindow                  = 0.01f,
		.weightWindowPenalty         = 0.15f,
		.armWeightWindowPenalty      = 0.10f,
		.moveWindowPenalty           = 0.20f,
		.fatigueWindowPenalty        = 0.25f,
		.armConditionWindowPenalty   = 0.30f,
		.strengthWindowBonus         = 0.15f,
		.crouchWindowBonus           = 0.10f,
		.combatPressureWindowPenalty = 0.20f,
		.powerArmorWindowBonus       = 0.15f };

	// Bolt-action per-shot cycling (clip name contains "Bolt", excludes "Reload").
	inline constexpr TuningParams kChamberTuning = {
		.minSpeed                    = 0.35f,
		.baseWindow                  = 0.01f,
		.weightWindowPenalty         = 0.15f,
		.armWeightWindowPenalty      = 0.08f,
		.moveWindowPenalty           = 0.10f,
		.fatigueWindowPenalty        = 0.15f,
		.armConditionWindowPenalty   = 0.20f,
		.strengthWindowBonus         = 0.10f,
		.crouchWindowBonus           = 0.12f,
		.combatPressureWindowPenalty = 0.10f,
		.powerArmorWindowBonus       = 0.20f };

	// Magazine reload: flat penalty, not the sigmoid ramp — see ARCHITECTURE.md#ClipSpeed.
	inline constexpr float kADSReloadSpeedPenalty = 0.25f;
	inline constexpr float kADSReloadZoomSpeedPenalty = 0.30f; // extra penalty, ramps to full at max zoom

	// --- Driver ---
	void OnBeginDraw();      // AnimEventHook: BeginWeaponDraw
	void OnDrawInterrupt();  // AnimEventHook: sheathe / cancel — restore speed
	void OnBeginSheathe();   // AnimEventHook: BeginWeaponSheathe
	void OnSheatheInterrupt(); // AnimEventHook: cancel / draw — restore speed
	// Called by Tick()'s self-start detection, not event-driven — see ARCHITECTURE.md#ClipSpeed.
	void OnBeginChamber();
	void OnChamberInterrupt(); // AnimEventHook: ReloadEnd / cancel — restore speed
	bool IsChamberActive();  // AnimEventHook: guard against double-trigger

	// CasingEjectGuard: true if a casing eject should be suppressed this call — see ARCHITECTURE.md#ClipSpeed.
	bool ShouldSuppressCasingEject();

	void OnBeginReload();    // AnimEventHook: reloadStateEnter (magazine reload) — distinct from chamber
	void OnReloadInterrupt(); // AnimEventHook: ReloadEnd / cancel — restore speed
	bool IsReloadActive();   // AnimEventHook: guard against double-trigger

	void Tick(float a_dt);   // InertiaUpdate::DoUpdate, every frame

	bool IsDrawActive();    // true while the draw Havok clip is confirmed active
	bool IsSheatheActive(); // same, for the sheathe clip

#ifdef GUNSAREHEAVY_OVERLAY
	struct DebugData
	{
		bool  drawActive = false;
		bool  drawFound = false;
		float drawTimer = 0.f;
		float drawDuration = -1.f;
		float drawProgress = 0.f;
		float drawSpeedMult = 1.f;

		bool  sheatheActive = false;
		bool  sheatheFound = false;
		float sheatheTimer = 0.f;
		float sheatheDuration = -1.f;
		float sheatheProgress = 0.f;
		float sheatheSpeedMult = 1.f;

		// Shared by draw and sheathe (mutually exclusive, one dip pool).
		int   drawDipCount = 0;
		float drawDipCenter[kDrawDipMaxCount] = {};
		float drawDipWidth[kDrawDipMaxCount]  = {};
		float drawDipDepth[kDrawDipMaxCount]  = {};

		bool  chamberActive = false;
		bool  chamberFound = false;
		float chamberTimer = 0.f;
		float chamberDuration = -1.f;
		float chamberProgress = 0.f;
		float chamberSpeedMult = 1.f;
		int   chamberDipCount = 0;
		float chamberDipCenter[kChamberDipMaxCount] = {};
		float chamberDipWidth[kChamberDipMaxCount]  = {};
		float chamberDipDepth[kChamberDipMaxCount]  = {};
		bool  chamberReversalActive = false;
		std::vector<float> chamberReversalPointProgress; // one entry per interior annotation found this cycle
		std::vector<bool>  chamberReversalPointArmed;    // parallel to the above

		bool  reloadActive = false;
		bool  reloadFound = false;
		float reloadTimer = 0.f;
		float reloadDuration = -1.f;
		float reloadProgress = 0.f;
		float reloadSpeedMult = 1.f;

		// Emerging Window bounds
		float rampWindowK = 0.1f;

		// Real-time scaling variables
		float weaponWeightLerp = 0.f;
		float armArmorWeightLerp = 0.f;
		float strengthBonus = 0.f;
		float apRatio = 1.f;
		float armCondition = 1.f;
		float speedFactor = 0.f;
		bool  crouchActive = false;
		float combatPressure = 0.f;
		bool  inPowerArmor = false;

		bool  adsReloadActive = false; // ReloadADSHold::IsActive() while a reload clip is tracked
		float adsReloadSpeedMult = 1.f;
	};

	DebugData GetDebugData();
#endif
}
