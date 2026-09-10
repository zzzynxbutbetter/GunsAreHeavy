// Pre-tonemap see-through background merge — see ARCHITECTURE.md#ViewmodelDoFShader. Runs inside
// Render_PreUI, right after the real pass, alpha-blending the captured background into the live
// HDR scene-color target before Render_UI's tonemap pass runs.

cbuffer MergeParams : register(b0)
{
    float4 g_params;     // x = rawDepthThreshold, y = see-through center-influence radius (UV), z = see-through center-influence falloff exponent, w = raw debug-vis mode number
    float4 g_fadeParams; // x = fadeWindowCenterFraction, y = fadeWindowWidthFraction, z = 1.0 if the reticle diff mask is valid this frame, w unused
};

Texture2D BackgroundColor : register(t0);     // captured background (viewmodel hidden)
Texture2D SceneDepth : register(t1);          // real pass's own depth buffer, copied fresh right after Render_PreUI returns
Texture2D<float2> MinMaxDepth : register(t2); // 1x1 — this frame's (minDepth, maxDepth) across viewmodel-masked pixels, same reduction ViewmodelDoF.hlsl's composite uses
Texture2D ReticlePre : register(t3);          // render target before the reticle's draw call this frame
Texture2D ReticlePost : register(t4);         // same target, after — diffed against ReticlePre to find touched pixels
SamplerState PointClamp : register(s0);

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

float ComputeCenterInfluence(float2 uv, float radiusUV, float falloffExponent)
{
    float d = length(uv - float2(0.5, 0.5));
    float t = saturate(1.0 - d / max(radiusUV, 1e-4));
    return pow(t, max(falloffExponent, 1e-4));
}

// Camera-proximity signal — mirrors ViewmodelDoF.hlsl's ComputeCoC (same fade-window shape).
float ComputeFadeFactor(float depth, float2 minMax)
{
    if (minMax.x >= minMax.y) return 0.0;
    float t = saturate((depth - minMax.x) / max(minMax.y - minMax.x, 1e-6));
    float halfWidth = max(g_fadeParams.y, 1e-4) * 0.5;
    float windowStart = g_fadeParams.x - halfWidth;
    float windowEnd   = g_fadeParams.x + halfWidth;
    return 1.0 - saturate((t - windowStart) / max(windowEnd - windowStart, 1e-4));
}

static const float RETICLE_DIFF_THRESHOLD = 1e-5;

bool ReticleTouched(float2 uv)
{
    if (g_fadeParams.z <= 0.5) return false;
    float3 pre = ReticlePre.SampleLevel(PointClamp, uv, 0).rgb;
    float3 post = ReticlePost.SampleLevel(PointClamp, uv, 0).rgb;
    return length(post - pre) > RETICLE_DIFF_THRESHOLD;
}

struct PSOut
{
    float4 color  : SV_Target0; // RGB = background, alpha = blend weight (see EnsureMergeShaders' RT0 blend state)
    float2 motion : SV_Target1; // zeroed wherever this pixel is written — see ViewmodelDoFShader.cpp's s_motionVectorRTV comment. Only actually bound/consumed when a motion-vector target was identified this frame; harmless to always write.
};

// Pixels outside the mask discard entirely (no blend-unit work) rather than drawing alpha 0.
PSOut PSMain(VSOut input)
{
    float2 uv = input.uv;
    PSOut o;
    o.motion = float2(0.0, 0.0);

    const bool debugShowModified = g_params.w >= 5.5 && g_params.w < 6.5; // mode 6 ("pixels actually modified")

    if (ReticleTouched(uv)) discard; // never substitute the reticle — real viewmodel-skeleton geometry, not something to reveal background through

    float depth = SceneDepth.SampleLevel(PointClamp, uv, 0).r;
    if (depth >= g_params.x) discard; // not viewmodel-range at all

    float2 minMax = MinMaxDepth.Load(int3(0, 0, 0));
    float fadeFactor = ComputeFadeFactor(depth, minMax);
    if (fadeFactor <= 0.001) discard; // outside the fade window — e.g. the far/muzzle end of the gun

    float centerFactor = ComputeCenterInfluence(uv, g_params.y, g_params.z);
    float alpha = saturate(fadeFactor * centerFactor);
    if (alpha <= 0.001) discard;

    if (debugShowModified) {
        o.color = float4(1.0, 0.0, 1.0, 1.0); // solid magenta, full opacity — exactly the pixels the real (non-debug) pass would blend this frame
        return o;
    }

    float3 bg = BackgroundColor.SampleLevel(PointClamp, uv, 0).rgb;
    o.color = float4(bg, alpha);
    return o;
}
