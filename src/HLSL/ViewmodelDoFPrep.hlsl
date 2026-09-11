// Prep pass for ViewmodelDoFShader's hexagonal bokeh blur — see ARCHITECTURE.md#ViewmodelDoFShader.
// Classifies each pixel and packs a per-pixel blur radius (px) into alpha alongside scene color.
// Does NOT special-case the silhouette edge band — ViewmodelDoFDilate.hlsl's DilateVPS owns that.
//
// DOES special-case UI/reticle: forces radiusPixels to 0 for touched pixels here (not just at
// composite time), since every downstream blur convolution weights neighbors by their own radius —
// without this, raw UI/reticle color visibly bled into the surrounding blur (confirmed in-game bug).
//
// HUDMenuPre/Post are a diff signal only, never a color source — sourcing SceneColor from
// HUDMenuPre produced solid-black output in an earlier version (capture point isn't displayable scene color).

cbuffer Params : register(b0)
{
    float4 g_params;        // x=depthThreshold, y=blurStrength, z=blurRadiusUV, w=debug mode
    float4 g_fadeParams;    // x=fadeWindowCenterFraction, y=fadeWindowWidthFraction, z=1.0 if HUDMenuPre/Post captured this frame, w unused
    float4 g_reticleParams; // x=1.0 if ReticlePre/Post captured this frame, y=extra dilation radius px, z=reveal fraction (1=protected,0=withdrawn), w unused
    float4 g_viewParams;    // x=viewport width px, y=viewport height px, zw=SceneDepth uv scale
                             // (FO4's native DRS ratio, top-left-anchored — see
                             // ARCHITECTURE.md#ViewmodelDoFShader); (1,1) when DRS isn't active.
};

Texture2D SceneColor : register(t0); // real Present-quality backbuffer, not HUDMenuPre — see header comment
Texture2D SceneDepth : register(t1);
Texture2D<float2> MinMaxDepth : register(t2);
Texture2D ReticlePre : register(t3);
Texture2D ReticlePost : register(t4);
Texture2D HUDMenuPre : register(t5);   // captured before this frame's real gameplay-UI compositing began
Texture2D HUDMenuPost : register(t6);  // same target, after — diffed against HUDMenuPre below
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
static const float RETICLE_DIFF_THRESHOLD = 1e-5;

bool RawReticleDiff(float2 uv)
{
    float3 pre = ReticlePre.SampleLevel(PointClamp, uv, 0).rgb;
    float3 post = ReticlePost.SampleLevel(PointClamp, uv, 0).rgb;
    return length(post - pre) > RETICLE_DIFF_THRESHOLD;
}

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
