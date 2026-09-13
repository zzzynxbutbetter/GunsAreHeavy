// Prep pass for ViewmodelDoFShader's hexagonal bokeh blur — classifies each pixel and packs a
// per-pixel blur radius (px) into alpha alongside scene color. See ARCHITECTURE.md#ViewmodelDoFShader.
//
// Forces radiusPixels to 0 for UI/reticle pixels HERE (not just at composite time) so downstream
// blur convolutions, which weight neighbors by their own radius, don't bleed raw UI/reticle color.

cbuffer Params : register(b0)
{
    float4 g_params;        // x=depthThreshold, y=blurStrength, z=blurRadiusUV, w=debug mode
    float4 g_fadeParams;    // x=fadeWindowCenterFraction, y=fadeWindowWidthFraction, z=1.0 if HUDMenuPre/Post captured this frame, w unused
    float4 g_reticleParams; // x=1.0 if ReticleMaskBlack/White captured this frame, y=extra dilation radius px, z=reveal fraction (1=protected,0=withdrawn), w unused
    float4 g_viewParams;    // x=viewport width px, y=viewport height px, zw=SceneDepth uv scale
                             // (FO4's native DRS ratio, top-left-anchored — see
                             // ARCHITECTURE.md#ViewmodelDoFShader); (1,1) when DRS isn't active.
};

Texture2D SceneColor : register(t0); // real Present-quality backbuffer — HUDMenuPre/Post are a diff signal only, not a usable color source
Texture2D SceneDepth : register(t1);
Texture2D<float2> MinMaxDepth : register(t2);
// Isolated redirect capture of the reticle's own draw against solid black/white backgrounds —
// see ARCHITECTURE.md#ViewmodelDoFShader (ported from DCCStudios/MagnaScopes).
Texture2D ReticleMaskBlack : register(t3);
Texture2D HUDMenuPre : register(t4);   // captured before this frame's real gameplay-UI compositing began
Texture2D HUDMenuPost : register(t5);  // same target, after — diffed against HUDMenuPre below
Texture2D ReticleMaskWhite : register(t6);
SamplerState PointClamp : register(s0);

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float ComputeInteriorRadiusUV(float depth, float2 minMax, float4 g_p, float4 g_fade)
{
    if (depth >= g_p.x || minMax.x >= minMax.y) return 0.0; // not viewmodel, or no viewmodel pixels this frame

    float t = saturate((depth - minMax.x) / max(minMax.y - minMax.x, 1e-6));
    float halfWidth = max(g_fade.y, 1e-4) * 0.5;
    float windowStart = g_fade.x - halfWidth;
    float windowEnd   = g_fade.x + halfWidth;
    float fadeFactor = 1.0 - saturate((t - windowStart) / max(windowEnd - windowStart, 1e-4));
    return g_p.z * g_p.y * fadeFactor;
}

// Duplicated from ViewmodelDoF.hlsl (no shader-to-shader #include convention) — keep in sync.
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

// Duplicated from ViewmodelDoF.hlsl — keep in sync (same threshold).
static const float UI_DIFF_THRESHOLD = 1e-5;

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
    float3 color = SceneColor.SampleLevel(PointClamp, uv, 0).rgb;
    float depth = SceneDepth.SampleLevel(PointClamp, uv * g_viewParams.zw, 0).r;
    float2 minMax = MinMaxDepth.Load(int3(0, 0, 0));

    float radiusUV = ComputeInteriorRadiusUV(depth, minMax, g_params, g_fadeParams);
    float radiusPixels = radiusUV * max(g_viewParams.x, 1.0);

    // Normally a hard zero (reveal=1.0); blends toward the unprotected radius as kReticleRefocusEnabled withdraws protection.
    if (ReticleTouched(uv))
        radiusPixels = lerp(radiusPixels, 0.0, g_reticleParams.z);

    // UI has no refocus/reveal feature — always a hard zero, no blend.
    if (HUDMenuTouched(uv))
        radiusPixels = 0.0;

    return float4(color, radiusPixels);
}
