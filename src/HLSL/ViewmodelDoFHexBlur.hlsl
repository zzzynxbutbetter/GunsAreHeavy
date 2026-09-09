// Directional box-average pass for ViewmodelDoFShader's hexagonal bokeh blur — the "scatter as
// gather" separable technique from John White / Colin Barre-Brisebois (SIGGRAPH 2011, Battlefield
// 3 / NFS: The Run, "improved 2-pass" Part 2). See ARCHITECTURE.md#ViewmodelDoFShader for why this
// replaced the earlier Dual Kawase and basic 3-pass approaches.
//
// This MRT pass computes both vertical (90°) and diagonal (-30°) directional averages off SourceTex
// (Pass 1); ViewmodelDoF.hlsl's PSMain is Pass 2 ("Rhomboid Blur"), re-blurring these into two
// rhombi and averaging 50/50. SourceTex is ViewmodelDoFDilate.hlsl's dilated output, not Prep's raw CoC.
//
// HexDirectionalAvg is duplicated in ViewmodelDoF.hlsl (no shader-to-shader #include) — keep in sync.

cbuffer Params : register(b0)
{
    float4 g_params;
    float4 g_fadeParams;
    float4 g_reticleParams; // unused by this file — see ViewmodelDoF.hlsl's PSMain
    float4 g_viewParams; // x=viewport width px, y=viewport height px, zw unused
};

Texture2D SourceTex : register(t0);
SamplerState LinearClamp : register(s0);

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

struct PSOutMRT
{
    float4 vertical : SV_Target0;
    float4 diagonal : SV_Target1;
};

static const float PI = 3.14159265359;
static const int HEXBLUR_NUM_SAMPLES = 16;

// Weighted directional average: each tap weighted by its OWN alpha (that pixel's blur radius, not
// the center's) — the "scatter as gather" trick preventing hard-edge bleed. Radius centered on uv,
// not one-sided, so the result doesn't shift off the original geometry as radius grows.
//
// Half-sample offset (colinbarrebrisebois.com Part 4) avoids a double-brightening artifact from
// overlapping rhombi. Alpha weighting is plain s.a, matching the reference exactly — see
// ARCHITECTURE.md#ViewmodelDoFShader for why an earlier floor-clamped variant was reverted.
float3 HexDirectionalAvg(Texture2D tex, SamplerState samp, float2 uv, float2 invViewDims, float angleRad, float radiusPixels)
{
    // if/else, not an early return — avoids a spurious fxc X4000 warning.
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

// MRT: both outputs read SourceTex independently (diagonal NOT chained off vertical, per Pass 1).
// Both carry their own CoC unblurred in alpha — ViewmodelDoF.hlsl's PSMain needs this pixel's own radius.
PSOutMRT VerticalDiagonalPS(VSOut input)
{
    float2 uv = input.uv;
    float2 invDims = float2(1.0 / max(g_viewParams.x, 1.0), 1.0 / max(g_viewParams.y, 1.0));
    float coc = SourceTex.SampleLevel(LinearClamp, uv, 0).a;

    PSOutMRT o;
    o.vertical = float4(HexDirectionalAvg(SourceTex, LinearClamp, uv, invDims, PI * 0.5, coc), coc);
    o.diagonal = float4(HexDirectionalAvg(SourceTex, LinearClamp, uv, invDims, -PI / 6.0, coc), coc);
    return o;
}
