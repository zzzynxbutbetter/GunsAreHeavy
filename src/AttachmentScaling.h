#pragma once

// ============================================================
//  AttachmentScaling — reads the equipped weapon instance's already-patched
//  BGSAimModel (post-OMOD ApplyMods) vs. the base form's BGSAimModel, produces
//  scale multipliers consumed by ProcRecoil.
//
//  Confirmed empirically (see F4SE log comparison of plain vs. compensated
//  Combat Rifle): every equipped weapon instance gets its own distinct,
//  mod-patched BGSAimModel, so no OMOD/Attach-Point enumeration or MUL+ADD
//  property replay is needed — we just read the instance's final values.
//
//  Outputs:
//  - Recoil Impulse Scale: AimModelRecoilMax/MinDegPerShot ratio -> ProcRecoil::controlScale
//  - Recoil Accum Scale: AimModelRecoilShotsForRunaway ratio -> ProcRecoil accumulation rise
// ============================================================

namespace AttachmentScaling
{
    // Safety clamp on both output scales — keeps an exotic modded weapon from producing
    // an absurd multiplier. Recoil-specific, distinct from SharedTuning::kMinScale/kMaxScale.
    inline constexpr float kAttachmentScaleMin = 0.1f;
    inline constexpr float kAttachmentScaleMax = 2.0f;

    // AimModelRecoilShotsForRunaway is a small raw shot-count (often 1-10), not a smooth
    // continuous stat like the Max/MinDegPerShot fields — a direct base/instance ratio blows up
    // for lightly-modded weapons (e.g. 1 -> 6 shots is a 6x ratio despite being a minor buff).
    // Instead the accum scale is a saturating function of the additive shot-count delta:
    // scale = 1 / (1 + kRunawayAccumScaleFrac * (instShots - baseShots)), so each extra
    // runaway-free shot buys a diminishing, bounded reduction rather than a raw multiplicative one.
    inline constexpr float kRunawayAccumScaleFrac = 0.10f;

    void Install();
    void Tick();

    // Force an immediate cache refresh (the periodic Tick only refreshes every
    // ~60 frames, which is stale at the instant a weapon is drawn/swapped).
    void ForceRefresh();

    // Ratio of the equipped instance's AimModelRecoilMax/MinDegPerShot vs. the base form's,
    // clamped. 1.0 when no instance data or aimModel is available.
    float GetRecoilImpulseScale();

    // Inverse ratio of AimModelRecoilShotsForRunaway (instance vs. base), clamped. Higher
    // shots-for-runaway (better attachments) -> lower scale -> slower accumulation rise.
    float GetRecoilAccumScale();

#ifdef GUNSAREHEAVY_OVERLAY
    struct DebugData {
        float baseMaxDegPerShot = 0.f;
        float instMaxDegPerShot = 0.f;
        float baseMinDegPerShot = 0.f;
        float instMinDegPerShot = 0.f;
        std::uint32_t baseShotsForRunaway = 0;
        std::uint32_t instShotsForRunaway = 0;

        float recoilImpulseScale = 1.f;
        float recoilAccumScale = 1.f;
    };

    DebugData GetDebugData();
#endif
}
