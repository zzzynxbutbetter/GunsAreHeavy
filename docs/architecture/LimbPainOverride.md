# LimbPainOverride (`src/LimbPainOverride.h`, `src/LimbPainOverride.cpp`)

Masks arm/leg condition scaling while MAIM Redux's `Effect_Painkillers` is active (the POTOWAMP MAIM patch
has the same effect, so one check covers both). `Install()` resolves the effect form by scanning the data
handler's small/standard file collections for a loaded `MAIM.esp`; `Tick()`/`IsActive()` are safe no-ops
whenever resolution fails (`s_painkillerEffect` stays null), independent of the menu toggle.

- **`kEnabled` lives on the shared "Miscellaneous" page** (with `Misc.h`'s button), not its own page: it's one
  toggle. **It is keyed `LimbPainOverrideEnabled`, not `"Enabled"`:** `RenderPage` treats a page's own
  `"Enabled"` entry as that page's master switch and grays out every other entry, which would have grayed
  out "Disable All Simulation Toggles".
- Grayed (`.isEnabled`) when MAIM isn't loaded, via `IsMaimPresent()` (`s_painkillerEffect != nullptr`), with a
  `Severity::kWarning` Notice ("MAIM is not in your load order") set once from `Install()` (presence can't
  change mid-session, so no per-frame check or `onChanged`).
