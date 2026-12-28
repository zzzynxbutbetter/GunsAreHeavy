#pragma once

namespace LoweringBlock
{
    void Install();

    // Returns true if we are currently forcing the weapon to stay in the "Ready" state by
    // blocking vanilla lowering animations. No toggle of its own — mirrors ProximityLower::kEnabled,
    // since this module's whole purpose is to let ProximityLower's raycast-based system replace
    // vanilla proximity lowering.
    bool IsBlockingVanillaLowering();

    void SetInternalRequest(bool a_val);

    void Tick(float dt);
    void Restore();
}

