# VignetteOverlay (`src/VignetteOverlay.h`, `src/VignetteOverlay.cpp`)

Native re-implementation of `VignetteControl.psc`'s `VignetteVFX.Play()`/`Stop()`, driving a screen-space
vignette shader's alpha directly from Flinch's damage-flinch level instead of through Papyrus.

- **RFCT form resolution.** `Install()` resolves `GAH_VignetteRfct` as `GunsAreHeavy.esp` local form ID
  `0x002`, confirmed by parsing the ESP's own RFCT record. The Papyrus property-assignment comment claimed
  `0x803`, which was wrong and silently broke resolution. The ESP record is ground truth, not the script
  comment.
- **Native dispatcher.** `s_instantiateArt`/`s_instantiateShader` are
  `ReferenceEffect::InstantiateTransientHitEffect<BGSArtObject/TESEffectShader, ...>`, the two functions
  `VisualEffect.Play()` dispatches to depending on whether the RFCT carries an art object or effect shader.
  Call args mirror the decompiled dispatcher exactly, including its no-op-if-no-3D gate.
- **The cached shader property is never dropped on alpha-zero.** `UpdateAlpha()` deliberately keeps
  `s_shaderProp` when alpha decays to 0: the node is a persistent, Play()-once overlay that never leaves the
  scene tree, so dropping the cache forces a node-tree re-walk on the next trigger and a brief dropout around
  rapid alpha cycling (e.g. ADS exit). Only `root != s_lastRoot` (a real 3D reload) or `Invalidate()` (save
  load) re-acquires it.
- **`kVignetteOverdriveAlpha` lives in `Flinch.h`** (formerly `kVignetteOverdriveGain`). `UpdateAlpha(a_level)`
  doesn't normalize: `a_level` arrives already `[0,1]` from `Flinch::Tick`, so `raw = a_level`; only
  `Flinch::kVignetteOverdriveAlpha` (the >1.0 post-normalization headroom) applies. It was moved to group
  under Flinch's tunables though consumed here. Don't re-add a local copy.
