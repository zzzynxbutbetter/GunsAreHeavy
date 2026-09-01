#pragma once
// Frame-by-frame weapon draw/sheathe/chamber/reload speed control via direct Havok clip
// manipulation. See ARCHITECTURE.md#ClipSpeed for RE'd offsets and the self-start bug history.

namespace ClipSpeed
{
	// Sigmoid (Hill Equation) ramp: speed = minSpeed + (1-minSpeed) * p^3/(K^3+p^3), K = window.
	inline bool  kEnabled   = true;
	inline constexpr float kFindGrace = 0.01f; // seconds
	inline constexpr float kLostGrace = 0.01f; // seconds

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
		.minSpeed                    = 0.30f,
		.baseWindow                  = 0.01f,
		.weightWindowPenalty         = 0.15f,
		.armWeightWindowPenalty      = 0.10f,
		.moveWindowPenalty           = 0.125f,
		.fatigueWindowPenalty        = 0.20f,
		.armConditionWindowPenalty   = 0.25f,
		.strengthWindowBonus         = 0.10f,
		.crouchWindowBonus           = 0.10f,
		.combatPressureWindowPenalty = 0.15f,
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

	void OnBeginReload();    // AnimEventHook: reloadStateEnter (magazine reload) — distinct from chamber
	void OnReloadInterrupt(); // AnimEventHook: ReloadEnd / cancel — restore speed
	bool IsReloadActive();   // AnimEventHook: guard against double-trigger

	void Tick(float a_dt);   // InertiaUpdate::DoUpdate, every frame

	bool IsDrawActive();    // true while the draw Havok clip is confirmed active
	bool IsSheatheActive(); // same, for the sheathe clip

	// --- Diagnostics (armed after first manual sheathe) ---
	void Arm();
	void DumpPlayerGraphState(const char* a_tag);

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

		bool  chamberActive = false;
		bool  chamberFound = false;
		float chamberTimer = 0.f;
		float chamberDuration = -1.f;
		float chamberProgress = 0.f;
		float chamberSpeedMult = 1.f;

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
