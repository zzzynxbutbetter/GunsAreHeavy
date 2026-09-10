// Final composite pass for ViewmodelDoFShader's near-field viewmodel DoF (CPU-side pipeline in
// src/ViewmodelDoFShader.cpp). Compiled offline via fxc, no runtime compilation.
// See ARCHITECTURE.md#ViewmodelDoFShader for full rationale and rejected-approach history.
//
// ComputeCoC here is a trimmed copy for this pass's own debug visualizations only — the real blur
// radius comes from VerticalTex's alpha. ViewmodelDoFPrep.hlsl has its own differently-shaped copy
// (no shared #include convention between shaders).
//
// UI/HUD exclusion: diffs HUDMenuPre/Post (captured around UI::ImageSpace_RenderMenus, see
// HookedImageSpaceRenderMenus) — wherever they differ, real UI drew there, so that pixel shows raw SceneColor.

cbuffer Params : register(b0)
{
    float4 g_params;        // x=depthThreshold, y=blurStrength, z=blurRadiusUV, w=debug mode (0=off,1=mask,2=fade,3=UI diff,4=reticle diff,5=raw center-influence factor)
    float4 g_fadeParams;    // x=fadeWindowCenterFraction, y=fadeWindowWidthFraction, z=1.0 if HUDMenuPre/Post captured this frame, w=1.0 if the see-through background was captured this frame (gates the blur-then-blend see-through step, which now sources its background from SceneColor — see PSMain)
    float4 g_reticleParams; // x=1.0 if ReticlePre/Post captured this frame, y=extra dilation radius px, z=reveal fraction (1=protected,0=withdrawn), w unused
    float4 g_viewParams;    // x=viewport width px, y=viewport height px, z=see-through center-influence radius (UV), w=see-through center-influence falloff exponent
};

Texture2D SceneColor : register(t0);
Texture2D SceneDepth : register(t1);
Texture2D<float2> MinMaxDepth : register(t2); // 1x1 — this frame's (minDepth, maxDepth) across viewmodel-masked pixels
Texture2D VerticalTex : register(t3);  // hex blur MRT target 0 — rgb=90-degree-blurred color, a=this pixel's own CoC radius (px)
Texture2D DiagonalTex : register(t4);  // hex blur MRT target 1 — rgb=blurred at -30 degrees
Texture2D HUDMenuPre : register(t5);   // render target before this frame's real gameplay-UI compositing began
Texture2D HUDMenuPost : register(t6);  // same target, after — diffed against HUDMenuPre below
Texture2D ReticlePre : register(t7);   // render target before the reticle's draw call this frame
Texture2D ReticlePost : register(t8);  // same target, after — diffed against ReticlePre to find touched pixels
SamplerState PointClamp : register(s0);
SamplerState LinearClamp : register(s1);

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

struct CoCResult
{
    bool  isViewmodel;
    float fadeFactor;
};

CoCResult ComputeCoC(float2 uv, float depth, float2 minMax, float4 g_p, float4 g_fade)
{
    CoCResult r;
    r.isViewmodel = depth < g_p.x;

    r.fadeFactor = 0.0;
    if (r.isViewmodel && minMax.x < minMax.y) {
        float t = saturate((depth - minMax.x) / max(minMax.y - minMax.x, 1e-6));
        float halfWidth = max(g_fade.y, 1e-4) * 0.5;
        float windowStart = g_fade.x - halfWidth;
        float windowEnd   = g_fade.x + halfWidth;
        r.fadeFactor = 1.0 - saturate((t - windowStart) / max(windowEnd - windowStart, 1e-4));
    }
    return r;
}

static const float PI = 3.14159265359;
static const int HEXBLUR_NUM_SAMPLES = 16;

// Mirrors ViewmodelDoFHexBlur.hlsl's HexDirectionalAvg (half-sample-offset fix, alpha weighting).
// Rhombus1/Rhombus2 both computed inline here (Pass 2, "Rhomboid Blur") rather than a separate pass.
float3 HexDirectionalAvg(Texture2D tex, SamplerState samp, float2 uv, float2 invViewDims, float angleRad, float radiusPixels)
{
    // if/else, not an early return — lets fxc's flow analysis prove result is always assigned (X4000 fix).
    float3 result;
    if (radiusPixels <= 0.05) {
        result = tex.SampleLevel(samp, uv, 0).rgb;
    } else {
        float2 fullOffset = radiusPixels * invViewDims * float2(cos(angleRad), sin(angleRad));
        float2 step = fullOffset / float(HEXBLUR_NUM_SAMPLES - 1);
        float2 startUV = uv - fullOffset * 0.5 + step * 0.5; // centered span + half-sample-offset fix

        float3 total = 0.0;
        float weight = 0.0;
        [unroll]
        for (int i = 0; i < HEXBLUR_NUM_SAMPLES; ++i) {
            float4 s = tex.SampleLevel(samp, startUV + step * i, 0);
            float w = s.a;
            total  += s.rgb * w;
            weight += w;
        }
        result = total / max(weight, 1e-5);
    }
    return result;
}

// Caps how far ReticleTouched's dilation loop searches (bounds worst-case per-pixel cost).
static const int RETICLE_PADDING_MAX_STEPS = 12;
static const float RETICLE_DIFF_THRESHOLD = 1e-5;

bool RawReticleDiff(float2 uv)
{
    float3 pre = ReticlePre.SampleLevel(PointClamp, uv, 0).rgb;
    float3 post = ReticlePost.SampleLevel(PointClamp, uv, 0).rgb;
    return length(post - pre) > RETICLE_DIFF_THRESHOLD;
}

// Is uv within g_reticleParams.y pixels of a reticle-touched pixel? Radius 0 is just the exact
// per-pixel diff; a nonzero radius grows the footprint so bloom/AA fringe past the hard edge is excluded too.
bool ReticleTouched(float2 uv)
{
    if (g_reticleParams.x <= 0.5) return false;
    if (RawReticleDiff(uv)) return true;

    float radiusPx = g_reticleParams.y;
    if (radiusPx <= 0.05) return false;

    int steps = min((int)ceil(radiusPx), RETICLE_PADDING_MAX_STEPS);
    float2 texel = float2(1.0 / max(g_viewParams.x, 1.0), 1.0 / max(g_viewParams.y, 1.0));
    float radiusSq = radiusPx * radiusPx;

    for (int y = -steps; y <= steps; ++y) {
        for (int x = -steps; x <= steps; ++x) {
            if (x == 0 && y == 0) continue; // already checked above
            if ((float)(x * x + y * y) > radiusSq) continue;
            if (RawReticleDiff(uv + float2(x, y) * texel)) return true;
        }
    }
    return false;
}

// Proximity to literal screen center (0.5,0.5) — see ARCHITECTURE.md#ViewmodelDoFShader.
float ComputeCenterInfluence(float2 uv, float radiusUV, float falloffExponent)
{
    float d = length(uv - float2(0.5, 0.5));
    float t = saturate(1.0 - d / max(radiusUV, 1e-4));
    return pow(t, max(falloffExponent, 1e-4));
}

static const float UI_DIFF_THRESHOLD = 1e-5; // noise floor, not a real perceptual threshold

// Is uv a pixel real gameplay Scaleform UI actually drew to this frame? Same before/after-diff
// technique as ReticleTouched, for the whole UI-compositing window instead of one draw call.
bool HUDMenuTouched(float2 uv)
{
    if (g_fadeParams.z <= 0.5) return false;
    float3 pre = HUDMenuPre.SampleLevel(PointClamp, uv, 0).rgb;
    float3 post = HUDMenuPost.SampleLevel(PointClamp, uv, 0).rgb;
    return length(post - pre) > UI_DIFF_THRESHOLD;
}

float4 PSMain(VSOut input) : SV_Target
{
    float2 uv = input.uv;
    float4 originalColor = SceneColor.SampleLevel(PointClamp, uv, 0);
    float depth = SceneDepth.SampleLevel(PointClamp, uv, 0).r;

    // Debug: raw center-influence factor as grayscale, independent of mask/coc.
    if (g_params.w >= 4.5 && g_params.w < 5.5) {
        float v = ComputeCenterInfluence(uv, g_viewParams.z, g_viewParams.w);
        return float4(v, v, v, 1.0);
    }

    // Debug: white where HUDMenuTouched flags this pixel, black elsewhere.
    if (g_params.w >= 2.5 && g_params.w < 3.5) {
        float v = HUDMenuTouched(uv) ? 1.0 : 0.0;
        return float4(v, v, v, 1.0);
    }

    // Debug: reticle diff mask, narrowed to the reticle's own draw call plus padding.
    if (g_params.w >= 3.5 && g_params.w < 4.5) {
        float v = ReticleTouched(uv) ? 1.0 : 0.0;
        return float4(v, v, v, 1.0);
    }

    if (HUDMenuTouched(uv)) {
        return originalColor; // real gameplay UI drew here this frame — always show it untouched
    }

    // Doesn't force-return here — see the reveal blend below (g_reticleParams.z can pull it toward 0).
    bool reticleTouched = ReticleTouched(uv);

    float2 minMax = MinMaxDepth.Load(int3(0, 0, 0));
    CoCResult r = ComputeCoC(uv, depth, minMax, g_params, g_fadeParams);

    if (r.isViewmodel) {
        if (g_params.w > 0.5 && g_params.w < 1.5)
            return float4(1.0, 0.0, 1.0, 1.0); // solid magenta — confirms the depth mask triggers at all
        if (g_params.w >= 1.5 && g_params.w < 2.5)
            return float4(r.fadeFactor, 0.0, 1.0 - r.fadeFactor, 1.0); // red=full blur/inside fade window, blue=sharp/outside it
    }

    // This pixel's own CoC radius (px), carried unblurred from ViewmodelDoFPrep.hlsl through
    // VerticalTex's alpha — simpler and always consistent vs. recomputing it here.
    float coc = VerticalTex.SampleLevel(LinearClamp, uv, 0).a;

    // Blur the viewmodel pixel first (hex-bokeh), independent of the see-through substitution below.
    float3 finalColor;
    if (coc <= 0.05) {
        finalColor = originalColor.rgb; // fast path off the mask and its silhouette edge band entirely
    } else {
        float2 invDims = float2(1.0 / max(g_viewParams.x, 1.0), 1.0 / max(g_viewParams.y, 1.0));
        float3 rhombus1 = HexDirectionalAvg(VerticalTex, LinearClamp, uv, invDims, -PI / 6.0, coc);
        float3 rhombus2 = HexDirectionalAvg(DiagonalTex, LinearClamp, uv, invDims, -5.0 * PI / 6.0, coc);
        finalColor = 0.5 * (rhombus1 + rhombus2);
    }

    // THEN blend the sharp background (already in originalColor — see MergeSeeThroughBackground)
    // on top, gated by the cylinder-of-influence mask. See ARCHITECTURE.md#ViewmodelDoFShader for
    // why this gates on coc (dilation halo) rather than r.isViewmodel alone.
    if (coc > 0.05 && g_fadeParams.w > 0.5) {
        float maxCocPx = max(g_params.z * g_viewParams.x, 1e-4);
        float blurInfluence = r.isViewmodel ? r.fadeFactor : saturate(coc / maxCocPx);
        float centerFactor = ComputeCenterInfluence(uv, g_viewParams.z, g_viewParams.w);
        float blendAlpha = saturate(blurInfluence * centerFactor);
        finalColor = lerp(finalColor, originalColor.rgb, blendAlpha);
    }

    // g_reticleParams.z (reveal): 1.0 forces fully sharp (needed since dilation can still pull a
    // nonzero CoC back in from a neighbor); 0.0 lets the computed blur through untouched.
    if (reticleTouched)
        finalColor = lerp(finalColor, originalColor.rgb, g_reticleParams.z);

    return float4(finalColor, originalColor.a);
}
