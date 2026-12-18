# MenuFrameworkIntegration (`src/F4SEMenuFrameworkIntegration.cpp`)

F4SE Menu Framework (DCCStudios, vendored as the single flat `src/F4SEMenuFramework.h`, v3.x, a
port of SKSE Menu Framework/MCM; confirmed against `fo4test` and `MagnaScopes`) is optional,
GetProcAddress/host-discovery based and needs no linking; a user without it still runs correctly,
gated by `F4SEMenuFramework::IsInstalled()`. Registration happens at `kPostPostLoad` (its host DLL
must already be loaded; the framework documents `kPostLoad`/`kPostPostLoad`).

DearModdingUI was once a second adapter. It was removed because the "simulate" features (Hold Aim,
Hold Crouch, Chambering fire, Drawing/Sheathing) depend on `InputBlockHooks`' synthetic-input
injection, which DearModdingUI's closed-source host swallows. Unfixable from this repo.

## Generic adapter

The adapter walks `TunableRegistry::Registry::Get().All()` and renders each `Entry` by `Kind` with
zero per-setting code.

- **One page per `Entry::section`, one header per `Entry::group`** (consecutive entries sharing a
  group). The adapter relies on **declaration order** in the feature header for both grouping
  (a group's entries must be contiguous) and interleaving (an action button's position).
- **Each new page needs a hand-written `void __stdcall RenderXPage() { RenderPage("X"); }`** plus
  an `AddSectionItem` call in `Install()`. `AddSectionItem` takes a plain function pointer with
  no captured state, so dynamic page counts are impossible: a permanent framework limitation.
- A `kBool` with `key == "Enabled"` is its page's master switch: off grays out every other entry
  (composing with each entry's `isEnabled`).
- **Widget IDs = translated label + `"##" + key`.** Identical labels across groups (e.g. the
  ClipSpeed Chamber/Draw groups mirror each other, ~20 collisions) otherwise share an ImGui ID and
  the later widget stops responding (clicks ignored, checkboxes never check, sliders won't drag).
  `key` is unique (it's the INI key). The `##` suffix is stripped from the displayed text.
- **Group headers** are `ImGui::CollapsingHeader` with `DefaultOpen` (collapse state isn't persisted).

## Layout rules

- **Reset button** (`"Reset##<key>"`, `SmallButton`) follows the entry's widget inside the same
  `BeginDisabled`/`EndDisabled` scope. Capture `ImGui::IsItemHovered()` for the tooltip *before*
  drawing it, or the tooltip attaches to the Reset button. Skipped for `transient` entries
  (simulate toggles, actions): nothing meaningful to revert, and it cut a Scaling row from four
  widgets to three.
- **`Entry::inlineWithPrevious`** is a plain `ImGui::SameLine()` (used for each Scaling simulate
  toggle + its slider).
- **Width-aware sliders.** `SliderFloat`/`SliderInt` claim the whole rest of the row by default and
  draw their label *after* the box, outside `SetNextItemWidth`. Before `SetNextItemWidth`, reserve
  the translated label (`CalcTextSize(label) + ItemInnerSpacing.x`) then the Reset button
  (`CalcTextSize("Reset") + FramePadding*2 + ItemSpacing.x`, ImGui's own formula), and give the
  box the remainder of `GetContentRegionAvail()`. Calling it *after* any preceding `SameLine()`
  widget lets one code path handle both full-width rows and an inline pair's second widget.
  Checkbox needs none of this (fixed size).
- **Tooltips** go through `ShowWrappedTooltip` (`BeginTooltip` + `PushTextWrapPos(fontSize * 35)`
  + `TextUnformatted`); `SetTooltip` never wraps. Use it for any new tooltip.
- **Per-entry notices.** `Notice` (severity + text) belongs to one tunable (`GAHTunable` carries
  `std::optional<Notice>`, `SetNotice`/`ClearNotice`; post one from `onChanged`) and renders as a
  colored `TextColored` line right under that widget (Info/Warning/Error/Success; same colors as
  `DebugOverlay.cpp`). A page-global banner was tried first and rejected: it appeared away from the
  control. The framework has no native per-row feedback API (confirmed by grep). `GAHActionButton`
  supports `Notice` too, with a per-button `kNoticeDisplaySec` auto-expire.

## Localization

Every user-facing string goes through a local `Tr()` wrapping `F4SEMenuFramework::Translate()`
with the English text as the key (the framework's convention for a plugin shipping no language
files). GunsAreHeavy ships none; the plumbing lets a community member drop in
`Data/F4SE/Plugins/GunsAreHeavy/Languages/<lang>.json`. The `PluginLocalization: no language
files` line in `F4SEMenuFramework.log` is expected and harmless. `Plugin::DisplayName` (the brand,
passed to `SetSection`) is deliberately not translated.

## Popout window

`AddWindow`'s callback draws its own `ImGui::Begin`/`End` (the framework doesn't wrap it) and
visibility is toggled via the returned `WindowInterface*`'s `IsOpen`. All pages share **one**
`WindowInterface*` (`s_popoutWindow`, one `AddWindow` call); `s_popoutActiveSection` names the page
shown (empty = none) and `RenderSharedPopout` calls `RenderPage(section)`. An "Open in popout
window" checkbox (`RenderOpenPopoutToggle(a_page, a_onClose)`) at the top of each page hands the
window over; switching pages fires the previous page's `a_onClose` safety net first (so Hold Aim
isn't orphaned).

**Closing the main panel and taking mouse input** (confirmed against MagnaScopes'
`ApplyPopoutInputCapture`/`OnFrameworkEvent`/`RenderMenu`):
`WindowInterface::BlockUserInput` is the same flag the framework checks, so toggling it is enough
(no WndProc/cursor-clip code).
1. Opening a popout calls `F4SEMenuFramework::CloseMenu()` but leaves `BlockUserInput = false`: the
   framework's own "close every blocking window" sweep would otherwise also close the popout.
2. `OnMenuEvent`'s `kOpenMenu`/`kCloseMenu` track `s_frameworkMenuOpen` and call
   `ApplyPopoutInputCaptureAll()`, setting `BlockUserInput = IsOpen && s_captureMouseOutsidePanel &&
   !s_frameworkMenuOpen`, so capture arms only after the main panel has finished closing.
3. `s_captureMouseOutsidePanel` is a shared, unpersisted opt-in (like MagnaScopes) surfaced as a
   checkbox inside the popout, for a passive click-through popout.

### Intermittent popout freeze

A recurring hard freeze (rendering and audio both stop) on "Open in popout window". Four rounds of
fixes were each hypotheses, diffed against MagnaScopes' *usage* and not resolving the freeze on
retest, so all were **reverted** except where noted:
1. Deferring `CloseMenu()` to a `kAfterRender` event (reentrancy hypothesis). Reverted to a
   synchronous call matching MagnaScopes.
2. Suppressing double-render with an `if(popoutOpen){status}else{RenderImgui()}` helper. Reverted;
   both panels render the same widgets again.
3. `Events::RegisterPriority(-100)` like MagnaScopes. Reverted. (Reading the framework source later
   showed `Event::AddEventListener` never stores `priority`: it's a no-op in this build.)
4. `std::atomic` on `s_frameworkMenuOpen`/`s_captureMouseOutsidePanel` (matching MagnaScopes'
   declarations and `InputBlockHooks.cpp`'s convention for cross-callback flags). **Kept** as
   correct hygiene, but it did not fix the freeze. `s_captureMouseOutsidePanel`'s `ImGui::Checkbox`
   uses a local `bool` mirror (load before/store after).

The freeze was synchronous with the click, ruling out a delayed race. Reading the framework's
actual public source (`DCCStudios/F4SEMenuFramework`): `WindowManager::Close()` skips
`MainInterface`/`ConfigInterface`, which live in the *same* `WindowManager::Windows` vector every
plugin's `AddWindow` uses, and `Renderer::RenderWindows()` iterates that vector to render every
open window including the main panel. Our checkbox calls `CloseMenu()` from inside that iteration,
and `Close()` re-iterates `Windows` and synchronously dispatches `kCloseMenu` to every other plugin
using the framework. If anything changes the vector's size during that reentrant window, the outer
iterators go stale: a genuine infinite loop. With 11 separate `AddWindow` popouts (vs. MagnaScopes'
one), that surface was 11x larger.

**Likely resolved, not proven:** consolidating to the single shared `s_popoutWindow` above is believed to
have fixed it (no recurrence since). An intermittent bug can't be proven fixed by absence, so keep it listed
as a known issue and reopen it if a freeze is ever reported.

**Lessons:** a repro with no pattern across page/sequence/timing suggests missing synchronization,
but a freeze synchronous with the trigger means inspect that click's own call chain. Don't mark an
intermittent-bug fix "confirmed" until the user retests. When a dependency's source is public, read
it instead of inferring from one consumer's usage (the root cause here was only visible in the
framework's own code).
