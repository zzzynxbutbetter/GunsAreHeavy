#pragma once

namespace VignetteOverlay
{
    // Post-normalization gain; >1.0 lets a maxed-out vignette budget render slightly past
    // the nominal [0,1] alpha range before engine/shader clamping — intentional headroom,
    // not a bug (Flinch::kFlinchVignetteMaxLevel is what normalizes level to [0,1] first).
    inline constexpr float kVignetteOverdriveGain = 1.2f;

    // Resolves GAH_VignetteRfct (GunsAreHeavy.esp local ID 0x002 — confirmed by parsing the
    // actual ESP's RFCT record; the Papyrus script's own property-assignment comment claimed
    // 0x803, which was wrong and silently broke resolution). Call once on kGameLoaded.
    void Install();

    // Alpha only — call every frame from Flinch::Tick. Also lazily fires the native
    // Play() (equivalent of VignetteControl.psc's VignetteVFX.Play) the first time it's
    // able to each session, retrying on later frames if the player has no 3D yet.
    void UpdateAlpha(float a_level);

    // Clears the cached shader-property ptr and, if the effect was playing, native-Stops
    // it first. Call on kPreLoadGame / kPostLoadGame.
    void Invalidate();

#ifdef GUNSAREHEAVY_OVERLAY
    // Debug-only override: forces the vignette to always render at maximum alpha, ignoring
    // the real Flinch-driven level, so it can be inspected without needing to take damage.
    // Toggle lives in the Flinch debug overlay tab. Defaults off.
    inline bool kDebugForceMaxVisible = false;

    struct DebugData
    {
        bool  rfctResolved     = false; // GAH_VignetteRfct resolved from GunsAreHeavy.esp
        bool  played           = false; // native Play() has fired this session
        bool  shaderPropCached = false; // FindShaderProp located the material on the played node
        float lastAppliedAlpha = 0.f;   // last alpha value actually written to the shader property
        bool  nodeLookupFailed = false; // GetObjectByName/FindShaderProp failed while played == true
    };

    DebugData GetDebugData();
#endif
}
