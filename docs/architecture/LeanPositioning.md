# LeanPositioning (`src/LeanPositioning.h`, `src/LeanPositioning.cpp`)

Weapon pose repositioning for Uneducated Shooter's lean: reads that mod's smoothed lean roll
(`CameraHooks::GetSmoothedLeanRollRad()`) and applies a configurable roll/pitch/yaw + translate offset
scaled by the lean factor, faded out in ADS via a damped spring so it doesn't snap.

## Naming/sign convention (pre-existing mismatch)

**The "Right"-named maxima apply at positive `s_factor`, which is the visual LEFT lean; the "Left"-named
maxima apply at negative `s_factor`, the visual right lean.** `GetNodeContribution`'s `s_factor >= 0`
branch reads the "Right" constants. Rather than rewrite the branch bodies or rename constants (which would
re-risk the already-confirmed Simulate-toggle behavior, since both together determine what's visually
correct), the mismatch is corrected **purely at the UI pairing level**: for all six pairs
(MaxRoll/Pitch/Yaw, TransX/Y/Z) `.pairedFloatKey` and the shared `.description` sit on the `kRightMax…`/
`kRightTrans…` declaration, making the "Right"-named variable the LEFT-column entry and the "Left"-named one
the hidden RIGHT-column sibling. No default, branch or `Tick()` sign changed. Right values are the exact
negative of Left wherever an axis is used (Roll, TransX); Pitch/Yaw/TransY/TransZ default to 0 on both.

## Simulate Lean Left/Right

A mutually exclusive pair (`SyncSimLean`, forward-declared like `FatigueOscillator::SyncSimApRatio`) forcing
the **pre-fade** lean input to ±1.0 directly in `Tick()`, so the ADS/proximity/relaxed fades still apply
naturally and the preview behaves like a real lean under whatever state is active. **Sign:**
`kSimLeanLeft → +1`, `kSimLeanRight → -1`, because the "Right"-named constants produce the visual left lean
(wiring by naming produced a visual left lean from "Simulate Lean Right"). No page-close release net is
needed: it forces a value in `Tick()` rather than injecting real input.

## Lock Left/Right Values

`kLockLeftRight` (Core, persisted, default on since every shipped default is a mirrored pair), declared
directly above the pairs it governs (display order = declaration order). When on, editing either side of
any pair pushes the exact negative onto the other (`SyncLeanPair`, `LeanAxis`-keyed and forward-declared;
both sides call through it because a Left entry's `onChanged` can't name its later-declared Right sibling;
defined in the `.cpp`). Direct `.value` assignment so the sibling's `onChanged` doesn't re-fire. Safe
against clamping since every pair has a symmetric range. See `TunableRegistry.md` for the `pairedFloatKey`
two-column widget.

A vector-drawn padlock icon (`Entry::lockIcon`, `DrawLockIcon`) was built then removed as not worth the
complexity for one checkbox; it renders as a plain checkbox. If wanted again, rebuild rather than revive
dead code.
