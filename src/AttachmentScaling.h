#pragma once

#include "TunableRegistry.h"

// AttachmentScaling: compares the equipped instance's post-OMOD BGSAimModel with the base form and outputs recoil impulse
// and accumulation scales for ProcRecoil. See ARCHITECTURE.md#AttachmentScaling.

namespace AttachmentScaling
{
    // Forward-declared for kAttachmentScaleMin/Max's onChanged (each references the other).
    void KeepScaleMaxAboveMin();
    void KeepScaleMinBelowMax();

    // Core: master switch, safety clamps and the runaway-accumulation coefficient.
    // See ARCHITECTURE.md#AttachmentScaling.

    // Master switch. While off, GetRecoilImpulseScale()/GetRecoilAccumScale() return neutral (1.0) and the
    // rest of the page is grayed out.
    inline TunableRegistry::GAHTunable<bool> kEnabled{{
        .section = "Attachment Scaling", .group = "Core", .key = "Enabled", .label = "Enabled",
        .description = "Master switch. When off, attachments have no effect on recoil impulse or "
            "accumulation scale (both read back as 1.0), and every other setting on this page is "
            "grayed out.",
        .defaultValue = true,
    }};

    // Recoil-specific safety clamp on both output scales (distinct from SharedTuning's); Min/Max keep each
    // other in order via onChanged. See ARCHITECTURE.md#AttachmentScaling.
    inline TunableRegistry::GAHTunable<float> kAttachmentScaleMin{{
        .section = "Attachment Scaling", .group = "Core", .key = "AttachmentScaleMin",
        .label = "Minimum Scaling Multiplier",
        .description = "Minimum/Maximum multiplier that can apply to Procedural Recoil's per-shot "
            "impulse magnitude and recoil-accumulation rise rate",
        .defaultValue = 0.10f, .min = 0.01f, .max = 10.0f,
        .hardMin = 0.0f, // this pair bounds a std::clamp lo/hi — negative would invert/skew it
        .onChanged = [](TunableRegistry::GAHTunable<float>&) { KeepScaleMaxAboveMin(); },
    }};
    inline TunableRegistry::GAHTunable<float> kAttachmentScaleMax{{
        .section = "Attachment Scaling", .group = "Core", .key = "AttachmentScaleMax",
        .label = "Maximum Scaling Multiplier",
        .description = "Minimum/Maximum multiplier that can apply to Procedural Recoil's per-shot "
            "impulse magnitude and recoil-accumulation rise rate",
        .defaultValue = 2.00f, .min = 0.01f, .max = 10.0f,
        .hardMin = 0.0f, // this pair bounds a std::clamp lo/hi — negative would invert/skew it
        .onChanged = [](TunableRegistry::GAHTunable<float>&) { KeepScaleMinBelowMax(); },
    }};

    // Saturating-function coefficient for the runaway shot-count delta, not a raw ratio — see
    // ARCHITECTURE.md#AttachmentScaling.
    inline TunableRegistry::GAHTunable<float> kRunawayAccumScaleFrac{{
        .section = "Attachment Scaling", .group = "Core", .key = "RunawayAccumScaleFrac",
        .label = "Runaway Accumulation Scale",
        .description = "Coefficient scaling how much each shot of AimModelRecoilShotsForRunaway "
            "difference (vs. base weapon) reduces/increases recoil-accumulation rise rate; higher "
            "= attachments matter more",
        .defaultValue = 0.10f, .min = 0.01f, .max = 10.0f,
    }};

    void Install();
    void Tick();

    // Effective weapon instance data (OMOD-modified if present, else the base form's own) for the
    // currently equipped weapon. Returns nullptr if no weapon is equipped.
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
