# ViewmodelDoFShader (`src/ViewmodelDoFShader.h`, `src/ViewmodelDoFShader.cpp`, `src/HLSL/`)

Near-field viewmodel depth-of-field: a depth-threshold viewmodel/world mask, a per-frame GPU
min/max depth reduction over the visible viewmodel to find its near/far range, and a hexagonal
bokeh blur (Prep → CoC dilation → MRT Vertical+Diagonal → Rhombus composite), composited at
Present time. Replaced an earlier IMOD-based blur (`ViewmodelDoF.cpp`) that never rendered in
production. Covers the *rendering pipeline* first, then the *behavioral layer* (ADS ramp,
fire/focus pulses).

`OnADSEnter()` is idempotent (no-op while `s_adsActive`) to survive the crouch/stand spurious
Enter quirk; see `AnimEventHook.md` "Stance-transition continuation".

## Tunables

Menu page "Viewmodel Depth of Field": Blur, Pulses, Combat Pressure, Reticle groups.

- `kDepthThresholdUnits` (1.02) stays a hardcoded `constexpr` (empirical); `kDebugVisualizeMode`
  stays a plain `int` on the overlay only.
- Simulate: `kSimADSBlur` holds persistent blur at full ramp (`rampFactor = 1`, no focus pulse);
  `kSimShot` calls `OnFire()`; `kSimADSEntry` runs a one-shot ramp/focus pulse on its own timer
  (`s_simEntryElapsed`, ends after `kImpulseDecayDuration`) with no real ADS needed;
  `kSimCombatPressure` substitutes 100% for `Flinch::GetCombatPressure()`. The first two are
  grayed while Persistent DoF is off. All still gated on first person.
- Safety clamps by consumer: `kImpulseDecayDuration` and `kFadeWindowWidthFraction`
  `hardMin = 0.01` (divisors); `kFadeWindowCenterFraction` 0..1 (`c + (1 - c) * pull` overshoots
  otherwise); strengths/radius/growth/padding `hardMin = 0`. `kReticleMaskPaddingPx` has `step = 1`.

## Rendering pipeline

### Composite timing: Present-time writes only

Present is the only mechanism that reliably shows up on screen. Rejected: compositing in a plain
Present hook *after* UI was baked in (blurred the UI); a pre-UI snapshot via `IMenu::PreDisplay`
(captured before tonemap/grade/bloom, so the diff was dominated by post-processing); seven
attempts to write into the game's mid-pipeline render targets (zero visible result even for a
solid-color clear; the write mechanism itself was never isolated).

The blur color source is a copy of the Present-time backbuffer; only the UI and reticle masks come
from earlier captures. Both mask captures run in first person whenever a composite can land
(`MasksWantedThisFrame()`: ADS, ADS ramp/focus pulse, the ADS simulate toggle, or a decaying fire
pulse). They once ran only in ADS, so a hip-fire pulse composited without a UI mask and blurred
the UI over viewmodel pixels.

### D3D11 state save/restore

Every pass sets device-context state unconditionally, then `HookedPresent` chains to
`s_origPresent` and any other Present hook (e.g. F4SE Menu Framework). `PipelineStateGuard`
(RAII, above `RenderFrame()`, constructed after the early resource checks and before the first
state change) saves/restores: input layout, topology, VS/PS, blend state/factor/sample mask,
rasterizer state, viewports, RTVs + DSV, PS SRV slots 0–8, PS samplers 0–1, PS cbuffer b0. Not
saved because DoF never touches them: vertex/index buffers, depth-stencil state, non-PS stages;
class instances on VS/PS are not preserved. Hardening, not a fix for a specific symptom; confirmed
no-regression in-game. Every pass also binds its own rasterizer state with `ScissorEnable = FALSE`
so an upstream scissor rect can't clip it. `DebugOverlay.cpp` relies on ImGui's own backup/restore.

### Depth-fade range: GPU min/max reduction

The fade window's near/far reference (`kFadeWindowCenterFraction`/`kFadeWindowWidthFraction`)
comes from a per-frame min/max reduction of `SceneDepth` over viewmodel-masked pixels
(`ViewmodelDoFMinMaxReduce.hlsl`). Four approaches failed first: a 2D screen-projected line
between weapon nodes (can't tell near/far posts apart when aligned); per-pixel depth at node
projections (broken in ADS, nodes project off-screen); per-weapon constants or a single
reticle-node focus point (no reticle node on every weapon, not necessarily the nearest part); a
screen-center autofocus sample (unstable under sway, and ADS puts the target at center).

`PSMain_First` classifies each sample against the viewmodel/world threshold and replaces a world
sample with `±FLT_MAX` sentinels that can't win `min()`/`max()`, so an all-world block propagates
"no data". `PSMain_Reduce` halves resolution with ceiling division (odd sizes exact). Format
`R32G32_FLOAT` throughout: lower precision lost the numerically narrow signal.

### Blur radius, not a sharp/blurred blend

Lerping original and blurred color gave a "dry/wet" double image; a lens's circle of confusion
grows continuously from zero. So `kGlobalBlurStrength` scales the blur *radius*. Keep at `1.0`; it
is a testing knob only.

### Hexagonal bokeh

Colin Barre-Brisebois / John White (SIGGRAPH 2011, Battlefield 3), improved 2-pass version, at
full resolution with a continuous per-pixel radius; three 120°-spaced directional averages form a
real hexagonal aperture. Rejected: single-pass Poisson disc (grainy at large radius); a downsampled
chain (GPU mip chain blocky, box filters never round; Dual Kawase converges to a Gaussian smear
and reads pixelated).

`VerticalDiagonalPS` produces the vertical/diagonal averages from the dilated source (reference
Pass 1); `ViewmodelDoF.hlsl`'s `PSMain` re-blurs them into two rhombi and averages (Pass 2),
including the reference's half-sample-offset fix for the double-bright seam. Each tap is weighted
by its own CoC ("scatter as gather", stops a sharp texel bleeding into a blurred neighbor); an
earlier floor-clamp on this weight was removed to match the reference. Sampling is deliberately
**not** filtered by gun-vs-world class nor reweighted by brightness (content-aware-inpainting look
and oversaturated bokeh respectively).

### CoC silhouette dilation: distance-attenuated

The silhouette is softened by screen-space CoC dilation (`ViewmodelDoFDilate.hlsl`, GPU Gems 3
ch. 28), not a depth-proximity test (which blurs unrelated background props near that depth while
true screen-adjacent background at another depth gets none). A flat max over a fixed window just
moved the hard edge outward. Each tap is attenuated by its distance:
`contribution = max(tapCoc - distance, 0)`. The window is sized to the frame's worst-case CoC,
hard-capped at `MAX_DILATE_STEPS = 48`; blur sliders far past default can exceed the cap and
bring back a faint, farther-out edge.

## Masks

### UI mask: `UI::ImageSpace_RenderMenus` before/after diff

`HookedImageSpaceRenderMenus` (REL::ID 337550, fires once per enabled renderer per pass) captures
"pre" on the first matching call each frame and re-captures "post" on every match. It filters by
comparing the resolved render target size to the swapchain size (gameplay-UI renderers match;
Pipboy renders to its own smaller target), so no renderer-name matching and other HUD mods'
renderers work. Reads render-target state with read-only calls only.

Replaced a pre-UI snapshot at `DrawWorld::Render_UI`'s tail diffed against Present: MagnaScopes'
scope composite drew to the backbuffer in the same window and got masked as if it were UI (a
weakness of any pure timing diff). The same investigation found the `BSImagespaceShaderHUDGlassCopy::Render`
HUD signal showed compass/quest-marker ghosts hundreds of frames stale. Both predecessors
(`BindMainSceneColorTarget`/`CapturePreUISceneColor`, the HUDGlassCopy vtable hook) were removed.
**Never call `SetCurrentRenderTarget` with an unvalidated index** (crashed a predecessor).
`UI::ScreenSpace_RenderMenus` is deliberately unhooked (console need not be protected; Pipboy is
3D geometry).

### Reticle exclusion: GPU draw-call identification

A scope reticle is a textured node inside the viewmodel skeleton, not UI, so it needs explicit
exclusion. Rejected: `FindScopeAperture` (CPU-projected scope node to a screen disc, ported from
MagnaScopes; five rounds of fixes, sizing still inconsistent across NIFs); hooking
`BSBatchRenderer::Draw` by raw geometry-pointer offset (crashed twice: unvalidated pointer walk,
linker-folded address collision; mask still black).

Current: hook `ID3D11DeviceContext::DrawIndexed` (MinHook) and match bound vertex/index-buffer GPU
identity against the reticle node's meshes (same technique as DCCStudios/MagnaScopes; offsets
cross-confirmed against its vendored CommonLibF4). The reticle node is resolved once per frame at
`DrawWorld::Render_PreUI` entry by name under `firstPerson3D` (`ReticleNode`, then `Reticle:0`),
identity only. The matching draw is replayed twice into isolated targets
`s_reticleIsolatedBlackTex` (cleared black) and `s_reticleIsolatedWhiteTex` (cleared white), then
the real draw runs unmodified. Only the first matching draw per frame clears the buffers, so
sub-meshes union for free.

**Why black *and* white.** One black capture can't tell "nothing drawn" from "dark content
alpha-blended" (a black crosshair vanished while only a red-dot sub-mesh masked). The shaders OR:
non-zero in the black capture (additive content), and alpha `1 - (white - black)` (any blended
color). No MagnaScopes-specific code: an earlier `PSSetShaderResources`-watcher hybrid built to
"fix" MagnaScopes interception regressed the DLAA case and didn't fix the crosshair, because the
bug reproduced with MagnaScopes inactive. Removed.

**Why not diff the live scene buffer.** The original before/after diff of the scene color target
broke under jarari/fo4test's "Native AA" (mask inverted, thin black curves along silhouettes: an
edge-aware temporal diff). DLSS runs as compute on a separate D3D12 queue inside Streamline's
D3D11–D3D12 bridge, invisible to D3D11 hooks and racing the diff. RenderDoc can't be used to dig:
loading it in-process makes NGX silently disable DLSS/DLAA. Isolated textures are never touched by
Streamline.

The isolated textures are sized to the reticle draw's bound target at capture time, so the DRS
sub-rect UV remap in `ReticleTouched`/`RawReticleTouchedAny` (`uv * g_viewParams.zw`) still applies.

**Reticle refocus (`kReticleRefocusEnabled`).** `reticleRevealFraction = kReticleRefocusEnabled ?
(1 - pull) : 1` is passed to `ViewmodelDoFPrep.hlsl` (lerps the reticle radius toward zero) and
`ViewmodelDoF.hlsl` (blends the blur result toward the original color by `reveal` for
reticle-touched pixels, not an early return: dilation can pull a nonzero CoC into a reticle pixel
from a neighbor even when Prep zeroed its own radius). `reveal = 1` when off.

## D3D11 hooking environment (fo4test, ENB, DRS)

- **MinHook, not vtable overwrite, for `DrawIndexed` and `OMSetRenderTargets`.** On at least one
  machine the `DrawIndexed` vtable-slot write silently reverted within seconds while the sibling
  slot was untouched, and attaching ENB or RenderDoc made it work; under fo4test the
  `OMSetRenderTargets` write was defeated the same way (overlay showed depth buffer NO, 0x0). Both
  are now function-body patches from the vtable address, invisible to anything that only inspects
  the vtable pointer. See top-level CLAUDE.md's D3D11 vtable caveat.
- **Depth buffer = largest resolvable-format DSV, not a swapchain-size match.** An upscaler renders
  color+depth at internal resolution, so the main DSV never matched the swapchain and
  `s_lastMainDSVTex` stayed null (cascading into "Depth buffer captured: NO" and `RenderFrame()`
  early-returning so "Shaders ready" read NO). Candidates accumulate in
  `s_dsvCandidateTex/Format/Area` across `OMSetRenderTargets` calls and promote to the sticky
  `s_lastMainDSVTex/Format` once per frame at the top of `RenderFrame()`; a frame with no 3D pass
  keeps the last-known-good DSV. (Same heuristic as ReShade; the 3D depth is nearly always larger
  than shadow/reflection targets.)
- **Color and depth scratch textures are sized separately**: `EnsureColorScratchTextures` off the
  backbuffer (composite writes at output res), `EnsureDepthScratchTexture` off the DSV's own
  `GetDesc()` each frame. The min/max chain and Prep sample by `SV_Position`/normalized UV, so they
  were already resolution-agnostic.
- **DRS: the DSV allocation is larger than its valid content.** A DRS-style upscaler allocates
  depth at max resolution but the 3D pass writes only a top-left sub-rect at the current internal
  resolution, so full-screen UV sampling classified "viewmodel" only inside that corner (blur and
  mask/fade debug modes were confined to the upper-left; UI/reticle modes, which never touch
  `SceneDepth`, were fine). Rejected: `CopySubresourceRegion` of the sub-rect out of the DSV
  (silently wrote nothing, destination stayed zero); an `RSSetViewports` hook to infer the ratio
  (depth is bound with several viewports per frame; "last/smallest wins" latched the wrong one).
  **Fix:** read the engine's own ratio, `RE::BSGraphics::RenderTargetManager::GetDynamicWidthRatio()`/
  `GetDynamicHeightRatio()`, via `RenderTargetManagerShim` (`REL::ID{1508457}`, `widthRatio` @
  `+0xF88`, `heightRatio` @ `+0xF8C`; cross-confirmed against fallout4-community-shaders' fork and
  the Address Library). DRS is always top-left anchored so no offset; the remap reuses
  `ConstantBufferData::viewParams.zw`. `SceneDepth` is still copied/reduced at full allocation size.
- **`RenderTargetManagerShim` pointer arity.** It crashed on the first full-pipeline frame because
  it used `REL::Relocation<void**>` + dereference (the `s_ptr_1stPersonCamera` shape). The manager
  is a static object *at* the resolved address, so the correct form is
  `REL::Relocation<void*> s_ptr{...}; s_ptr.get()`. Match the source's template arity exactly when
  porting a `REL::Relocation` accessor.
- **Known limitation: black rectangle with fo4test + ENB together.** The composite draws a solid
  black rectangle at the upscaler's internal resolution in the upper-left, for the blur *and* every
  debug mode including depth-free ones. Each tool alone is fine. fo4test renders in DX11, then
  composites DX11 content onto its D3D12 proxy swapchain via a before/after diff around the game's
  UI window; under this combination `SceneColor` reads black when we capture (we run before
  fo4test has populated that buffer), and our opaque-black write is picked up as new content.
  ENB's `d3d11.dll` proxying likely shifts hook-install order. **Not fixable from here.** A "skip
  if `SceneColor` reads blank" guard was deliberately not added (the visible rectangle is a more
  useful signal than a silent no-op). Mitigation: don't combine ENB with this class of upscaler
  while the shader is on, or set `ViewmodelDoFShader::kEnabled` off.

## Behavioral layer

Ported from the legacy IMOD blur because its ADS-entry ramp and fire/focus pulse design were
validated in-game; `OnFire()`/`OnADSEnter()`/`OnADSExit()` keep the legacy call sites
(`FireDeviationHook.cpp`, `AnimEventHook.cpp`).

**Deliberately not ported** (IMOD workarounds that don't apply):
- *Zoom scaling*: the fade window already tracks zoom via the real depth reduction; a multiplier
  would double up.
- *Separate hip vs. ADS fire pulse strengths*: one `kFireImpulseStrength`.
- *Suppressive-fire vignette gate*: it existed to stop two IMODs stacking; Present-time compositing
  has no equivalent conflict.

### Strength combination: additive

```cpp
const float persistentStrength = persistentActive ? kGlobalBlurStrength * rampFactor : 0.f;
const float effectiveStrength = persistentStrength + kFireImpulseStrength * fireFactor + kADSFocusImpulse * focusFactor;
```
One scalar, one shader parameter, one draw, so there's no blur-pass stacking risk. An earlier
version made pulses *multipliers* on persistent strength, which diluted the focus pulse to nearly
nothing at ADS entry (persistent still ~0 from its own ramp). Pulses are unconditionally additive;
persistent is 0 when inactive, so no branch is needed.

### Fade-window-center rack-focus push

```cpp
const float combatPull = persistentActive ? combatPressure : 0.f;
const float pull = (std::max)({ fireFactor, focusFactor, combatPull });
const float effectiveFadeWindowCenter = kFadeWindowCenterFraction + (1.f - kFadeWindowCenterFraction) * pull;
```
`pull` pushes the window center toward 1.0 (whole viewmodel blurred) and also drives reticle
refocus. `std::max`, not a sum, so simultaneous triggers can't overshoot 1.0. Combat pressure
feeds it unscaled, like the other two.

### Timing

- `rampFactor` and `fireFactor` share one `kImpulseDecayDuration` (1.5s, a settled default; no
  legacy source of truth). `focusFactor = 1 - rampFactor` reuses the ramp timer so the focus pulse
  ends exactly as the ramp settles; the fire pulse has its own `s_fireElapsed`.
- Pulses decay strictly to 0 and never re-arm; `effectiveStrength` settles to the bare persistent
  term, the only one that holds indefinitely.
- Both timers tick **before** the `kEnabled`/device/first-person gates that can make `RenderFrame()`
  return early, so a flickering gate can't freeze them mid-decay.
- While persistent DoF is active the blur *radius* grows with `Flinch::GetCombatPressure()` scaled
  by `kCombatPressureBlurGrowth` (impossible under IMOD, whose kernel isn't a runtime scalar).
