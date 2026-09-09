// CoC dilation passes for ViewmodelDoFShader's hexagonal bokeh blur — standard real-time DoF
// technique (GPU Gems 3 ch. 28, also used by Unreal/Unity) for bleeding a blurred foreground's
// radius into the sharp background at the silhouette boundary. See ARCHITECTURE.md#ViewmodelDoFShader
// for why this replaced the earlier depth-proximity "edge band" approach.
//
// Separable MAX filter (horizontal DilateHPS, then vertical DilateVPS) over Prep's raw CoC radius,
// distance-attenuated (`max(tapCoc - distance, 0)`, GPU Gems 3 ch. 28's pseudocode) so a radius-R
// source ramps linearly to 0 at distance R, no artificial cutoff — see ARCHITECTURE.md#ViewmodelDoFShader
// for why a flat-max version within a fixed window failed.
//
// g_reticleParams is unused here (kept only for shared cbuffer layout) — reticle exclusion is
// handled entirely by the before/after diff at composite time, independent of this pass.

cbuffer Params : register(b0)
{
    float4 g_params;
    float4 g_fadeParams;    // z unused
    float4 g_reticleParams; // unused by this file — see header comment
    float4 g_viewParams;    // x = viewport width px, y = viewport height px
};

Texture2D SourceTex : register(t0);
SamplerState PointClamp : register(s0);

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

// Hard cap on search radius — defaults need ~8 steps; cranking blur sliders well past default can
// exceed it and reintroduce a fainter, farther-out hard edge.
static const int MAX_DILATE_STEPS = 48;

// Search radius sized to this frame's true worst-case per-pixel CoC (blurStrength x blurRadiusUV x
// viewport width — real upper bound since depth fade factor is always <= 1).
int ComputeDilateSteps()
{
    float maxPossibleRadiusPixels = g_params.y * g_params.z * g_viewParams.x;
    return min((int)ceil(max(maxPossibleRadiusPixels, 0.0)), MAX_DILATE_STEPS);
}

float4 DilateHPS(VSOut input) : SV_Target
{
    float2 uv = input.uv;
    float3 color = SourceTex.SampleLevel(PointClamp, uv, 0).rgb;
    float texelX = 1.0 / max(g_viewParams.x, 1.0);
    int steps = ComputeDilateSteps();

    float maxCoc = 0.0;
    [loop]
    for (int i = -steps; i <= steps; ++i) {
        float tapCoc = SourceTex.SampleLevel(PointClamp, uv + float2(texelX * i, 0.0), 0).a;
        maxCoc = max(maxCoc, max(tapCoc - abs((float)i), 0.0));
    }
    return float4(color, maxCoc);
}

float4 DilateVPS(VSOut input) : SV_Target
{
    float2 uv = input.uv;
    float3 color = SourceTex.SampleLevel(PointClamp, uv, 0).rgb; // SourceTex here is DilateHPS's own output
    float texelY = 1.0 / max(g_viewParams.y, 1.0);
    int steps = ComputeDilateSteps();

    float maxCoc = 0.0;
    [loop]
    for (int i = -steps; i <= steps; ++i) {
        float tapCoc = SourceTex.SampleLevel(PointClamp, uv + float2(0.0, texelY * i), 0).a;
        maxCoc = max(maxCoc, max(tapCoc - abs((float)i), 0.0));
    }

    return float4(color, maxCoc);
}
