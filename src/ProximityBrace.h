#pragma once
#include <RE/Fallout.h>
#include "TunableRegistry.h"

namespace ProximityBrace
{
    enum class BraceType  { kNone, kWallBack, kWall, kCorner, kLedge };
    enum class SystemType { kRecoil, kSway, kJitter, kFlinch, kShiver };

    // Forward-declared (defined in ProximityBrace.cpp) so the simulate toggles below can name it.
    void SelectSimulatedBrace(BraceType a_type, bool a_on);
    void SelectSimulatedChannel(BraceType a_type, bool a_on);

    // Tuning: see ARCHITECTURE.md#ProximityBrace.

    // ---- Core ----

    // Master switch. When off, Tick() short-circuits before the raycasts and every
    // GetStabilityBuff() channel reads back 0. Also grays out every other entry on this page.
    inline TunableRegistry::GAHTunable<bool> kEnabled{{
        .section = "Proximity Brace", .group = "Core", .key = "Enabled", .label = "Enabled",
        .description = "Master switch. When off, no brace bonuses apply, and every other setting "
            "on this page (including Simulate toggles) is grayed out.",
        .defaultValue = true,
    }};

    // Mutually exclusive: each forces that brace type as the active brace, bypassing the
    // raycasts, the ADS requirement and the detection warm-up.
    inline TunableRegistry::GAHTunable<bool> kSimLedge{{
        .section = "Proximity Brace", .group = "Core", .key = "SimLedge",
        .label = "Simulate Ledge Brace",
        .description = "Forces the ledge brace so its bonuses can be felt in the other systems' "
            "own simulations. Turns off the other brace simulations.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedBrace(BraceType::kLedge, self.value); },
    }};
    inline TunableRegistry::GAHTunable<bool> kSimCorner{{
        .section = "Proximity Brace", .group = "Core", .key = "SimCorner",
        .label = "Simulate Corner Brace",
        .description = "Forces the corner brace so its bonuses can be felt in the other systems' "
            "own simulations. Turns off the other brace simulations.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedBrace(BraceType::kCorner, self.value); },
    }};
    inline TunableRegistry::GAHTunable<bool> kSimWall{{
        .section = "Proximity Brace", .group = "Core", .key = "SimWall",
        .label = "Simulate Side Wall Brace",
        .description = "Forces the side wall brace so its bonuses can be felt in the other "
            "systems' own simulations. Turns off the other brace simulations.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedBrace(BraceType::kWall, self.value); },
    }};
    inline TunableRegistry::GAHTunable<bool> kSimWallBack{{
        .section = "Proximity Brace", .group = "Core", .key = "SimWallBack",
        .label = "Simulate Rear Wall Brace",
        .description = "Forces the rear wall brace so its bonuses can be felt in the other "
            "systems' own simulations. Turns off the other brace simulations.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedBrace(BraceType::kWallBack, self.value); },
    }};

    inline TunableRegistry::GAHTunable<float> kBuffBlendSpeed{{
        .section = "Proximity Brace", .group = "Core", .key = "BuffBlendSpeed",
        .label = "Buff Blend Rate",
        .description = "Rate at which the brace bonuses blend in and out when the active brace "
            "type changes. Higher values are snappier",
        .defaultValue = 2.0f, .min = 0.1f, .max = 60.0f,
        .hardMin = 0.0f, // a negative rate makes the first-order blend diverge instead of settle
    }};

    // ---- Detection Ranges (game units) — each ray travels this far; any hit within range counts ----

    // hardMin = 1 on the ray lengths: a zero-length raycast is degenerate.
    inline TunableRegistry::GAHTunable<float> kFwdDist{{
        .section = "Proximity Brace", .group = "Detection Ranges", .key = "FwdDist",
        .label = "Forward Clearance Distance",
        .description = "Distance in units of the forward probe at eye level. A ledge only counts "
            "if this probe is unobstructed",
        .defaultValue = 60.0f, .min = 1.0f, .max = 500.0f, .hardMin = 1.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kCornerDist{{
        .section = "Proximity Brace", .group = "Detection Ranges", .key = "CornerDist",
        .label = "Corner Distance",
        .description = "Distance in units of the two 45 degree diagonal probes. Hitting exactly "
            "one of them counts as a corner",
        .defaultValue = 65.0f, .min = 1.0f, .max = 500.0f, .hardMin = 1.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kWallDist{{
        .section = "Proximity Brace", .group = "Detection Ranges", .key = "WallDist",
        .label = "Wall Distance",
        .description = "Distance in units of the side (90 degree) and rear probes. Hitting a side "
            "probe, or both diagonal probes, counts as a wall",
        .defaultValue = 40.0f, .min = 1.0f, .max = 500.0f, .hardMin = 1.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kLedgeFaceDist{{
        .section = "Proximity Brace", .group = "Detection Ranges", .key = "LedgeFaceDist",
        .label = "Ledge Face Distance",
        .description = "Distance in units of the weapon-height probe that looks for the front "
            "face of a ledge",
        .defaultValue = 60.0f, .min = 1.0f, .max = 500.0f, .hardMin = 1.0f,
    }};
    inline TunableRegistry::GAHTunable<float> kLedgeHeightOffset{{
        .section = "Proximity Brace", .group = "Detection Ranges", .key = "LedgeHeightOffset",
        .label = "Ledge Height Offset",
        .description = "How far in units below the eyes the ledge face probe is cast, toward the "
            "weapon's height. Also the depth of the downward probe that confirms there is a "
            "surface to rest on",
        .defaultValue = 40.0f, .min = 1.0f, .max = 200.0f, .hardMin = 1.0f, // also the down ray's length
    }};
    inline TunableRegistry::GAHTunable<float> kLedgeProbeOvershoot{{
        .section = "Proximity Brace", .group = "Detection Ranges", .key = "LedgeProbeOvershoot",
        .label = "Ledge Probe Overshoot",
        .description = "How far in units past the detected ledge face the downward probe is placed",
        .defaultValue = 5.0f, .min = 0.0f, .max = 50.0f,
    }};

    // ---- Stability buffs per brace type per system. Each is applied as (1 - buff) on that
    // system's amplitude/impulse. ----

    // Ledge
    inline TunableRegistry::GAHTunable<bool> kSimLedgeRecoil{{
        .section = "Proximity Brace", .group = "Ledge Brace", .key = "SimLedgeRecoil",
        .label = "Simulate Recoil",
        .description = "Forces the ledge brace and fires simulated automatic shots, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kLedge, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kLedgeRecoil{{
        .section = "Proximity Brace", .group = "Ledge Brace", .key = "LedgeRecoil",
        .label = "Recoil Reduction",
        .description = "Percentage of Procedural Recoil impulse reduction while braced on a ledge",
        .defaultValue = 0.70f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimLedgeSway{{
        .section = "Proximity Brace", .group = "Ledge Brace", .key = "SimLedgeSway",
        .label = "Simulate Sway",
        .description = "Forces the ledge brace and maximizes Fatigue Sway (as if exhausted), so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kLedge, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kLedgeSway{{
        .section = "Proximity Brace", .group = "Ledge Brace", .key = "LedgeSway",
        .label = "Sway Reduction",
        .description = "Percentage of Fatigue Sway amplitude reduction while braced on a ledge",
        .defaultValue = 0.85f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimLedgeJitter{{
        .section = "Proximity Brace", .group = "Ledge Brace", .key = "SimLedgeJitter",
        .label = "Simulate Jitter",
        .description = "Forces the ledge brace and maximizes Adrenaline Jitter, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kLedge, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kLedgeJitter{{
        .section = "Proximity Brace", .group = "Ledge Brace", .key = "LedgeJitter",
        .label = "Jitter Reduction",
        .description = "Percentage of Adrenaline Jitter amplitude reduction while braced on a ledge",
        .defaultValue = 0.80f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimLedgeFlinch{{
        .section = "Proximity Brace", .group = "Ledge Brace", .key = "SimLedgeFlinch",
        .label = "Simulate Flinch",
        .description = "Forces the ledge brace and triggers a maximum ballistic flinch every 2 seconds, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kLedge, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kLedgeFlinch{{
        .section = "Proximity Brace", .group = "Ledge Brace", .key = "LedgeFlinch",
        .label = "Flinch Reduction",
        .description = "Percentage of Combat Flinch magnitude reduction while braced on a ledge",
        .defaultValue = 0.30f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimLedgeShiver{{
        .section = "Proximity Brace", .group = "Ledge Brace", .key = "SimLedgeShiver",
        .label = "Simulate Shiver",
        .description = "Forces the ledge brace and maximizes Wet Shiver, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kLedge, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kLedgeShiver{{
        .section = "Proximity Brace", .group = "Ledge Brace", .key = "LedgeShiver",
        .label = "Shiver Reduction",
        .description = "Percentage of Wet Shiver amplitude reduction while braced on a ledge",
        .defaultValue = 0.80f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};

    // Corner
    inline TunableRegistry::GAHTunable<bool> kSimCornerRecoil{{
        .section = "Proximity Brace", .group = "Corner Brace", .key = "SimCornerRecoil",
        .label = "Simulate Recoil",
        .description = "Forces the corner brace and fires simulated automatic shots, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kCorner, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kCornerRecoil{{
        .section = "Proximity Brace", .group = "Corner Brace", .key = "CornerRecoil",
        .label = "Recoil Reduction",
        .description = "Percentage of Procedural Recoil impulse reduction while braced in a corner",
        .defaultValue = 0.60f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimCornerSway{{
        .section = "Proximity Brace", .group = "Corner Brace", .key = "SimCornerSway",
        .label = "Simulate Sway",
        .description = "Forces the corner brace and maximizes Fatigue Sway (as if exhausted), so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kCorner, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kCornerSway{{
        .section = "Proximity Brace", .group = "Corner Brace", .key = "CornerSway",
        .label = "Sway Reduction",
        .description = "Percentage of Fatigue Sway amplitude reduction while braced in a corner",
        .defaultValue = 0.60f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimCornerJitter{{
        .section = "Proximity Brace", .group = "Corner Brace", .key = "SimCornerJitter",
        .label = "Simulate Jitter",
        .description = "Forces the corner brace and maximizes Adrenaline Jitter, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kCorner, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kCornerJitter{{
        .section = "Proximity Brace", .group = "Corner Brace", .key = "CornerJitter",
        .label = "Jitter Reduction",
        .description = "Percentage of Adrenaline Jitter amplitude reduction while braced in a corner",
        .defaultValue = 0.55f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimCornerFlinch{{
        .section = "Proximity Brace", .group = "Corner Brace", .key = "SimCornerFlinch",
        .label = "Simulate Flinch",
        .description = "Forces the corner brace and triggers a maximum ballistic flinch every 2 seconds, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kCorner, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kCornerFlinch{{
        .section = "Proximity Brace", .group = "Corner Brace", .key = "CornerFlinch",
        .label = "Flinch Reduction",
        .description = "Percentage of Combat Flinch magnitude reduction while braced in a corner",
        .defaultValue = 0.50f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimCornerShiver{{
        .section = "Proximity Brace", .group = "Corner Brace", .key = "SimCornerShiver",
        .label = "Simulate Shiver",
        .description = "Forces the corner brace and maximizes Wet Shiver, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kCorner, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kCornerShiver{{
        .section = "Proximity Brace", .group = "Corner Brace", .key = "CornerShiver",
        .label = "Shiver Reduction",
        .description = "Percentage of Wet Shiver amplitude reduction while braced in a corner",
        .defaultValue = 0.55f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};

    // Side wall
    inline TunableRegistry::GAHTunable<bool> kSimWallRecoil{{
        .section = "Proximity Brace", .group = "Side Wall Brace", .key = "SimWallRecoil",
        .label = "Simulate Recoil",
        .description = "Forces the side wall brace and fires simulated automatic shots, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kWall, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kWallRecoil{{
        .section = "Proximity Brace", .group = "Side Wall Brace", .key = "WallRecoil",
        .label = "Recoil Reduction",
        .description = "Percentage of Procedural Recoil impulse reduction while braced against a side wall",
        .defaultValue = 0.25f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimWallSway{{
        .section = "Proximity Brace", .group = "Side Wall Brace", .key = "SimWallSway",
        .label = "Simulate Sway",
        .description = "Forces the side wall brace and maximizes Fatigue Sway (as if exhausted), so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kWall, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kWallSway{{
        .section = "Proximity Brace", .group = "Side Wall Brace", .key = "WallSway",
        .label = "Sway Reduction",
        .description = "Percentage of Fatigue Sway amplitude reduction while braced against a side wall",
        .defaultValue = 0.35f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimWallJitter{{
        .section = "Proximity Brace", .group = "Side Wall Brace", .key = "SimWallJitter",
        .label = "Simulate Jitter",
        .description = "Forces the side wall brace and maximizes Adrenaline Jitter, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kWall, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kWallJitter{{
        .section = "Proximity Brace", .group = "Side Wall Brace", .key = "WallJitter",
        .label = "Jitter Reduction",
        .description = "Percentage of Adrenaline Jitter amplitude reduction while braced against a side wall",
        .defaultValue = 0.45f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimWallFlinch{{
        .section = "Proximity Brace", .group = "Side Wall Brace", .key = "SimWallFlinch",
        .label = "Simulate Flinch",
        .description = "Forces the side wall brace and triggers a maximum ballistic flinch every 2 seconds, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kWall, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kWallFlinch{{
        .section = "Proximity Brace", .group = "Side Wall Brace", .key = "WallFlinch",
        .label = "Flinch Reduction",
        .description = "Percentage of Combat Flinch magnitude reduction while braced against a side wall",
        .defaultValue = 0.30f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimWallShiver{{
        .section = "Proximity Brace", .group = "Side Wall Brace", .key = "SimWallShiver",
        .label = "Simulate Shiver",
        .description = "Forces the side wall brace and maximizes Wet Shiver, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kWall, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kWallShiver{{
        .section = "Proximity Brace", .group = "Side Wall Brace", .key = "WallShiver",
        .label = "Shiver Reduction",
        .description = "Percentage of Wet Shiver amplitude reduction while braced against a side wall",
        .defaultValue = 0.45f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};

    // Rear wall
    inline TunableRegistry::GAHTunable<bool> kSimWallBackRecoil{{
        .section = "Proximity Brace", .group = "Rear Wall Brace", .key = "SimWallBackRecoil",
        .label = "Simulate Recoil",
        .description = "Forces the rear wall brace and fires simulated automatic shots, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kWallBack, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kWallBackRecoil{{
        .section = "Proximity Brace", .group = "Rear Wall Brace", .key = "WallBackRecoil",
        .label = "Recoil Reduction",
        .description = "Percentage of Procedural Recoil impulse reduction while braced with your back against a wall",
        .defaultValue = 0.40f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimWallBackSway{{
        .section = "Proximity Brace", .group = "Rear Wall Brace", .key = "SimWallBackSway",
        .label = "Simulate Sway",
        .description = "Forces the rear wall brace and maximizes Fatigue Sway (as if exhausted), so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kWallBack, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kWallBackSway{{
        .section = "Proximity Brace", .group = "Rear Wall Brace", .key = "WallBackSway",
        .label = "Sway Reduction",
        .description = "Percentage of Fatigue Sway amplitude reduction while braced with your back against a wall",
        .defaultValue = 0.50f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimWallBackJitter{{
        .section = "Proximity Brace", .group = "Rear Wall Brace", .key = "SimWallBackJitter",
        .label = "Simulate Jitter",
        .description = "Forces the rear wall brace and maximizes Adrenaline Jitter, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kWallBack, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kWallBackJitter{{
        .section = "Proximity Brace", .group = "Rear Wall Brace", .key = "WallBackJitter",
        .label = "Jitter Reduction",
        .description = "Percentage of Adrenaline Jitter amplitude reduction while braced with your back against a wall",
        .defaultValue = 0.50f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimWallBackFlinch{{
        .section = "Proximity Brace", .group = "Rear Wall Brace", .key = "SimWallBackFlinch",
        .label = "Simulate Flinch",
        .description = "Forces the rear wall brace and triggers a maximum ballistic flinch every 2 seconds, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kWallBack, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kWallBackFlinch{{
        .section = "Proximity Brace", .group = "Rear Wall Brace", .key = "WallBackFlinch",
        .label = "Flinch Reduction",
        .description = "Percentage of Combat Flinch magnitude reduction while braced with your back against a wall",
        .defaultValue = 0.40f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};
    inline TunableRegistry::GAHTunable<bool> kSimWallBackShiver{{
        .section = "Proximity Brace", .group = "Rear Wall Brace", .key = "SimWallBackShiver",
        .label = "Simulate Shiver",
        .description = "Forces the rear wall brace and maximizes Wet Shiver, so you can tune this reduction against a live effect.",
        .defaultValue = false, .transient = true,
        .onChanged = [](TunableRegistry::GAHTunable<bool>& self) { SelectSimulatedChannel(BraceType::kWallBack, self.value); },
    }};
    inline TunableRegistry::GAHTunable<float> kWallBackShiver{{
        .section = "Proximity Brace", .group = "Rear Wall Brace", .key = "WallBackShiver",
        .label = "Shiver Reduction",
        .description = "Percentage of Wet Shiver amplitude reduction while braced with your back against a wall",
        .defaultValue = 0.50f, .min = 0.0f, .max = 1.0f,
        .inlineWithPrevious = true,
    }};

    void Install();
    void Tick(float dt);
    void Reset();
    void SetADS(bool active);

    [[nodiscard]] float     GetStabilityBuff(SystemType a_system);   // smoothed [0.0, 1.0]
    [[nodiscard]] BraceType GetActiveBrace();

    // True while any Simulate toggle for this system is on (any brace type's group). Each consuming
    // system uses it to force its own max-visible state, so the buff can be tuned against a live effect.
    [[nodiscard]] bool IsSystemSimulated(SystemType a_system);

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
