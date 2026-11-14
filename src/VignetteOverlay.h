#pragma once

namespace VignetteOverlay
{
    // Call once on kGameLoaded. See ARCHITECTURE.md#VignetteOverlay.
    void Install();

    // Call every frame from Flinch::Tick.
    void UpdateAlpha(float a_level);

    // Call on kPreLoadGame / kPostLoadGame.
    void Invalidate();

#ifdef GUNSAREHEAVY_OVERLAY
    // Forces max alpha for inspection without needing to take damage. Flinch debug tab toggle.
    inline bool kDebugForceMaxVisible = false;

    struct DebugData
    {
        bool  rfctResolved     = false;
        bool  played           = false;
        bool  shaderPropCached = false;
        float lastAppliedAlpha = 0.f;
        bool  nodeLookupFailed = false;
    };

    DebugData GetDebugData();
#endif
}
