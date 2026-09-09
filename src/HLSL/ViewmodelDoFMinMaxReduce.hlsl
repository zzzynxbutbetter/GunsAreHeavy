// Min/max depth reduction passes for ViewmodelDoFShader's depth-fade range — see
// ARCHITECTURE.md#ViewmodelDoFShader for why this replaced every earlier depth-range approach.
//
// PSMain_First reads full-res SceneDepth, classifying against the viewmodel/world threshold; a
// "world" sample gets sentinel values (+-FLT_MAX) that never win a min()/max() against a real depth,
// so an all-world 2x2 block correctly propagates "no data" instead of a fake range.
//
// PSMain_Reduce combines 2x2 blocks of the previous level down to 1x1 — sentinels combine correctly
// with no special case past the first pass. The final 1x1 level holds this frame's (minDepth,maxDepth).
//
// Reuses ViewmodelDoF.hlsl's VSMain — both PS entry points only care about SV_Position.

cbuffer Params : register(b0)
{
    float4 g_params; // x=viewmodel/world raw depth threshold (PSMain_First only), y=source level width, z=source level height, w unused
};

Texture2D SceneDepthSrc : register(t0);     // PSMain_First's source: the full-res SceneDepth copy
Texture2D<float2> PrevLevel : register(t1); // PSMain_Reduce's source: the previous level (min=r, max=g); distinct register to avoid a compile-time register conflict

struct VSOut
{
    float4 pos : SV_Position;
};

float2 PSMain_First(VSOut input) : SV_Target
{
    int2 dstXY = int2(input.pos.xy);
    int2 srcXY = dstXY * 2;
    int srcW = (int)g_params.y;
    int srcH = (int)g_params.z;
    float threshold = g_params.x;

    float minD =  3.402823466e+38; // +FLT_MAX — never wins a min() against a real depth
    float maxD = -3.402823466e+38; // -FLT_MAX — never wins a max() against a real depth

    [unroll]
    for (int dy = 0; dy < 2; ++dy)
    {
        [unroll]
        for (int dx = 0; dx < 2; ++dx)
        {
            int2 sxy = min(srcXY + int2(dx, dy), int2(srcW - 1, srcH - 1)); // clamp at odd-dimension edges — duplicates an edge texel rather than reading out of bounds, harmless for a min/max reduction
            float d = SceneDepthSrc.Load(int3(sxy, 0)).r;
            if (d < threshold) { // viewmodel — a valid sample
                minD = min(minD, d);
                maxD = max(maxD, d);
            }
            // else world — leave the sentinels untouched, this sample contributes nothing
        }
    }

    return float2(minD, maxD);
}

float2 PSMain_Reduce(VSOut input) : SV_Target
{
    int2 dstXY = int2(input.pos.xy);
    int2 srcXY = dstXY * 2;
    int srcW = (int)g_params.y;
    int srcH = (int)g_params.z;

    float minD =  3.402823466e+38;
    float maxD = -3.402823466e+38;

    [unroll]
    for (int dy = 0; dy < 2; ++dy)
    {
        [unroll]
        for (int dx = 0; dx < 2; ++dx)
        {
            int2 sxy = min(srcXY + int2(dx, dy), int2(srcW - 1, srcH - 1));
            float2 v = PrevLevel.Load(int3(sxy, 0));
            minD = min(minD, v.x);
            maxD = max(maxD, v.y);
        }
    }

    return float2(minD, maxD);
}
