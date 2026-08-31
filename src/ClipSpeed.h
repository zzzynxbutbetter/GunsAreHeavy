#pragma once
// ============================================================================
//  ClipSpeed — frame-by-frame weapon DRAW speed control via Havok.
// ----------------------------------------------------------------------------
//  Confirmed in-game (1.10.163 pre-NG):
//    * player active graph  = manager->GetGraph(activeGraph)  (index 1)
//    * activeNodes[i] is hkbNodeInfo*; live node = m_nodeClone @ +0x08
//    * draw/sheathe clip    = animationName contains "Equip" / "Unequip", mode == 0
//    * write lever          = clip->playbackSpeed (+0xB0)
//
//  Driver v1: during the transition window we scale the Equip/Unequip clone's playbackSpeed
//  with a weight-scaled ease — slow start (overcome inertia) ramping to a peak
//  that is lower for heavier weapons (longer draw = more heft). The clip ends
//  naturally; we restore on interrupt.
// ============================================================================

namespace ClipSpeed
{
	// ---- Tuning constants (Natural Sigmoid Ramp) ----
	// speed = minSpeed + (1 - minSpeed) * (p^3 / (K^3 + p^3)); the "Window" (K) is the scaling factor.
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

	// Chambering/Cycling animation scaling (milder) — bolt-action per-shot cycling ONLY
	// (clip name contains "Bolt", excludes "Reload"). Completely unrelated to the magazine
	// reload animation below — kept functionally distinct on purpose (a bolt cycle can occur
	// independent of any reload, and vice versa).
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

	// Magazine reload animation (clip name contains "Reload", e.g. confirmed in-game
	// "WPNReloadTactical.hkt"). Distinct from kChamberTuning — reload and bolt-cycling are
	// unrelated animations/events and must not affect one another.
	//
	// Deliberately NOT on the sigmoid/Hill-equation ramp system the other three clip types use —
	// a flat constant penalty instead: 0 (native/unscaled) in hip-fire, and a single flat
	// penalty fraction while ReloadADSHold::IsActive(). No weight/arm/movement/fatigue/
	// armCondition/strength/crouch/combatPressure scaling applies to reload at all.
	inline constexpr float kADSReloadSpeedPenalty = 0.25f;

	// Additional penalty fraction stacked on kADSReloadSpeedPenalty when reloading under a
	// zoomed sight — mirrors ViewmodelDoF's zoom-scaled focus blur (CameraHooks.h's
	// GetCurrentZoomMagnification(), 1.0 = no zoom). Ramps linearly from no extra penalty at
	// mag=1 up to the full extra penalty at SharedTuning::kMaxZoomMagnification, so iron-sight/
	// no-scope reloads are byte-for-byte unchanged from today.
	inline constexpr float kADSReloadZoomSpeedPenalty = 0.30f; // extra penalty fraction at/above the shared max-zoom cap

	// --- Driver ---
	void OnBeginDraw();      // AnimEventHook: BeginWeaponDraw
	void OnDrawInterrupt();  // AnimEventHook: sheathe / cancel — restore speed
	void OnBeginSheathe();   // AnimEventHook: BeginWeaponSheathe
	void OnSheatheInterrupt(); // AnimEventHook: cancel / draw — restore speed
	// Called by Tick()'s own self-start detection (see its comment) — NOT event-driven. The
	// natural candidate event, initiateBoltStart ("Bolt-cycle event after fire"), was confirmed
	// via in-game logging to also fire on plain semi-auto weapons (10mm pistol) while ADS'd, with
	// no genuine "Bolt"-named clip ever appearing afterward — so it cannot be trusted to mean a
	// real chamber cycle is happening. Detecting the clip's actual presence directly, the same way
	// OnBeginDraw()'s self-start already does for the Equip clip, sidesteps that unreliability
	// entirely and needs no event at all.
	void OnBeginChamber();
	void OnChamberInterrupt(); // AnimEventHook: ReloadEnd / cancel — restore speed
	bool IsChamberActive();  // AnimEventHook: guard against double-trigger

	void OnBeginReload();    // AnimEventHook: reloadStateEnter (magazine reload) — distinct from chamber
	void OnReloadInterrupt(); // AnimEventHook: ReloadEnd / cancel — restore speed
	bool IsReloadActive();   // AnimEventHook: guard against double-trigger

	void Tick(float a_dt);   // InertiaUpdate::DoUpdate, every frame

	// True while a weapon-draw Havok clip is confirmed active (found and not yet at
	// 100% progress, or still within the initial find-grace window). Goes false the
	// instant the actual draw animation clip finishes or disappears — the authoritative
	// "is the draw animation still playing" signal, independent of animation-event timing.
	bool IsDrawActive();

	// Same "confirmed active" signal as IsDrawActive(), for the sheathe clip instead of draw —
	// previously only visible via the overlay-only DebugData::sheatheActive.
	bool IsSheatheActive();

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

		// ADS-reload flat speed multiplier (ReloadADSHold::IsActive() only, and only while a
		// reload clip is actually being tracked — never affects kChamberTuning/kDrawTuning)
		bool  adsReloadActive = false;
		float adsReloadSpeedMult = 1.f;
	};

	DebugData GetDebugData();
#endif
}
