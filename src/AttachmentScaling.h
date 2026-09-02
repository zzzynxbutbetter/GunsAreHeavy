#pragma once

// ============================================================
//  AttachmentScaling — reads the equipped weapon instance's post-OMOD BGSAimModel vs. the
//  base form's, produces scale multipliers consumed by ProcRecoil. See ARCHITECTURE.md#AttachmentScaling.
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

    // Saturating-function coefficient for the runaway shot-count delta, not a raw ratio — see
    // ARCHITECTURE.md#AttachmentScaling.
    inline constexpr float kRunawayAccumScaleFrac = 0.10f;

    void Install();
    void Tick();

    // Effective weapon instance data (OMOD-modified if present, else the base form's own) for the
    // currently equipped weapon — the instance-data-with-base-fallback shape recurs wherever OMOD
    // stats are read (see this project's top-level CLAUDE.md). Returns nullptr if no weapon is
    // equipped.
    RE::TESObjectWEAP::InstanceData* GetEquippedWeaponData();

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
