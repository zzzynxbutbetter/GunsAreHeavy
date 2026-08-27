#pragma once
#include <RE/Fallout.h>

namespace ProximityBrace
{
    enum class BraceType  { kNone, kWallBack, kWall, kCorner, kLedge };
    enum class SystemType { kRecoil, kSway, kJitter, kFlinch, kShiver };

    // Master enable switch for this feature. When false, Tick() short-circuits before the 8
    // raycasts and every GetStabilityBuff() channel reads back 0 (no brace bonus). Maps 1:1 to a
    // future MCM toggle.
    inline bool kEnabled = true;

    // ---- Tuning constants ----
    // Detection ranges (game units) — ray travels this far; any hit within range counts.
    inline constexpr float kFwdDist       = 60.0f;  // slot 0: forward clear probe
    inline constexpr float kCornerDist    = 65.0f;  // slots 1-2: 45° diagonal (corner detection)
    inline constexpr float kWallDist      = 40.0f;  // slots 3-5: 90° side and back (wall detection)
    inline constexpr float kLedgeFaceDist = 60.0f;  // slot 6 phase A: ledge front-face
    inline constexpr float kLedgeHeightOffset   = 40.0f; // phase A origin drop from eye toward weapon height
    inline constexpr float kLedgeProbeOvershoot = 5.0f;  // phase B overshoot past the front-face hit

    // Stability buffs per brace type per system [0.0, 1.0].
    inline constexpr float kLedgeRecoil   = 0.40f, kLedgeSway   = 0.40f, kLedgeJitter   = 0.80f, kLedgeFlinch   = 0.30f, kLedgeShiver   = 0.80f;
    inline constexpr float kCornerRecoil  = 0.25f, kCornerSway  = 0.25f, kCornerJitter  = 0.60f, kCornerFlinch  = 0.20f, kCornerShiver  = 0.60f;
    inline constexpr float kWallRecoil    = 0.10f, kWallSway    = 0.10f, kWallJitter    = 0.30f, kWallFlinch    = 0.10f, kWallShiver    = 0.30f;
    inline constexpr float kWallBackRecoil = 0.17f, kWallBackSway = 0.17f, kWallBackJitter = 0.40f, kWallBackFlinch = 0.15f, kWallBackShiver = 0.40f;

    inline constexpr float kBuffBlendSpeed = 6.0f; // first-order buff transition rate

    void Install();
    void Tick(float dt);
    void Reset();
    void SetADS(bool active);

    [[nodiscard]] float     GetStabilityBuff(SystemType a_system);   // smoothed [0.0, 1.0]
    [[nodiscard]] BraceType GetActiveBrace();

#ifdef GUNSAREHEAVY_OVERLAY
    struct SlotDebugData {
        bool hit = false;
        float dist = 66.f;
    };

    struct DebugData {
        bool adsActive = false;
        BraceType activeBrace = BraceType::kNone;
        int slotIndex = 0;
        int warmupSlots = 0;
        
        // Slot results
        SlotDebugData slots[6]; // 0: Left-45, 1: Right-45, 2: Left-90, 3: Right-90, 4: Back-180, 5: Ledge
        
        // Dynamic smoothed buffs
        float recoilBuff = 0.f;
        float swayBuff = 0.f;
        float jitterBuff = 0.f;
        float flinchBuff = 0.f;
        float shiverBuff = 0.f;

        // Constants for ranges
        float fwdDist = 60.f;
        float cornerDist = 65.f;
        float wallDist = 40.f;
        float ledgeFaceDist = 60.f;
        float ledgeHeightOffset = 40.f;
        float ledgeProbeOvershoot = 5.f;

        float ledgeDropHitDist = 9999.f;
        bool ledgeClearPassed = false;
    };

    DebugData GetDebugData();
#endif
}
