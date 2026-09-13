// Final composite pass for ViewmodelDoFShader's near-field viewmodel DoF (CPU-side pipeline in
// src/ViewmodelDoFShader.cpp). See ARCHITECTURE.md#ViewmodelDoFShader for full rationale.

cbuffer Params : register(b0)
{
    float4 g_params;        // x=depthThreshold, y=blurStrength, z=blurRadiusUV, w=debug mode (0=off,1=mask,2=fade,3=UI diff,4=reticle diff)
    float4 g_fadeParams;    // x=fadeWindowCenterFraction, y=fadeWindowWidthFraction, z=1.0 if HUDMenuPre/Post captured this frame, w unused
    float4 g_reticleParams; // x=1.0 if ReticleMaskBlack/White captured this frame, y=extra dilation radius px, z=reveal fraction (1=protected,0=withdrawn), w unused
    float4 g_viewParams;    // x=viewport width px, y=viewport height px, zw=SceneDepth uv scale
                             // (FO4's native DRS ratio, top-left-anchored — see
                             // ARCHITECTURE.md#ViewmodelDoFShader); (1,1) when DRS isn't active.
};

Texture2D SceneColor : register(t0);
Texture2D SceneDepth : register(t1);
Texture2D<float2> MinMaxDepth : register(t2); // 1x1 — this frame's (minDepth, maxDepth) across viewmodel-masked pixels
Texture2D VerticalTex : register(t3);  // hex blur MRT target 0 — rgb=90-degree-blurred color, a=this pixel's own CoC radius (px)
Texture2D DiagonalTex : register(t4);  // hex blur MRT target 1 — rgb=blurred at -30 degrees
Texture2D HUDMenuPre : register(t5);   // render target before this frame's real gameplay-UI compositing began
Texture2D HUDMenuPost : register(t6);  // same target, after — diffed against HUDMenuPre below
// Isolated redirect capture of the reticle's own draw against solid black/white backgrounds —
// see ARCHITECTURE.md#ViewmodelDoFShader (ported from DCCStudios/MagnaScopes).
Texture2D ReticleMaskBlack : register(t7);
Texture2D ReticleMaskWhite : register(t8);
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

// Only used for this pass's own debug-vis modes below — the real blur radius comes from
// VerticalTex's alpha (computed once in ViewmodelDoFPrep.hlsl).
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
static const float RETICLE_MASK_THRESHOLD = 1e-5;

// DRS sub-rect remap, same as SceneDepth's. ORs two coverage signals (additive-blend and
// reconstructed-alpha) — see ARCHITECTURE.md#ViewmodelDoFShader for why both are needed.
bool RawReticleTouchedAny(float2 uv)
{
    if (g_reticleParams.x <= 0.5) return false;

    float2 rUV = uv * g_viewParams.zw;
    float3 blackColor = ReticleMaskBlack.SampleLevel(PointClamp, rUV, 0).rgb;
    float3 whiteColor = ReticleMaskWhite.SampleLevel(PointClamp, rUV, 0).rgb;

    bool touched = false;
    touched = touched || length(blackColor) > RETICLE_MASK_THRESHOLD;
    float alphaEst = 1.0 - dot(whiteColor - blackColor, float3(1.0, 1.0, 1.0) / 3.0);
    touched = touched || alphaEst > RETICLE_MASK_THRESHOLD;
    return touched;
}

// Is uv within g_reticleParams.y pixels of a reticle-touched pixel? Radius 0 is just the exact
// per-pixel test; a nonzero radius grows the footprint so bloom/AA fringe past the hard edge is excluded too.
bool ReticleTouched(float2 uv)
{
    if (g_reticleParams.x <= 0.5) return false;
    if (RawReticleTouchedAny(uv)) return true;

    float radiusPx = g_reticleParams.y;
    if (radiusPx <= 0.05) return false;

    int steps = min((int)ceil(radiusPx), RETICLE_PADDING_MAX_STEPS);
    float2 texel = float2(1.0 / max(g_viewParams.x, 1.0), 1.0 / max(g_viewParams.y, 1.0));
    float radiusSq = radiusPx * radiusPx;

    for (int y = -steps; y <= steps; ++y) {
        for (int x = -steps; x <= steps; ++x) {
            if (x == 0 && y == 0) continue; // already checked above
            if ((float)(x * x + y * y) > radiusSq) continue;
            if (RawReticleTouchedAny(uv + float2(x, y) * texel)) return true;
        }
    }
    return false;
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
    float depth = SceneDepth.SampleLevel(PointClamp, uv * g_viewParams.zw, 0).r;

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

    float3 finalColor;
    if (coc <= 0.05) {
        finalColor = originalColor.rgb; // fast path off the mask and its silhouette edge band entirely
    } else {
        float2 invDims = float2(1.0 / max(g_viewParams.x, 1.0), 1.0 / max(g_viewParams.y, 1.0));
        float3 rhombus1 = HexDirectionalAvg(VerticalTex, LinearClamp, uv, invDims, -PI / 6.0, coc);
        float3 rhombus2 = HexDirectionalAvg(DiagonalTex, LinearClamp, uv, invDims, -5.0 * PI / 6.0, coc);
        finalColor = 0.5 * (rhombus1 + rhombus2);
    }

    // g_reticleParams.z (reveal): 1.0 forces fully sharp (needed since dilation can still pull a
    // nonzero CoC back in from a neighbor); 0.0 lets the computed blur through untouched.
    if (reticleTouched)
        finalColor = lerp(finalColor, originalColor.rgb, g_reticleParams.z);

    return float4(finalColor, originalColor.a);
}
