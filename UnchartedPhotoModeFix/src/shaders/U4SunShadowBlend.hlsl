// ABI and native math: U4 1.4.21058, captured CS_TemporalAaSunShadowAutoDepthAdjust
// and CS_SunShadowResolvePrePass1. See SHADOW-CASCADE-BLEND.md for provenance.
// Both passes share the same blend so penumbra size cannot jump at the split.
#ifndef CASCADE_BLEND
#define CASCADE_BLEND 1
#endif
#ifdef PREPASS
#define SHADOW_REGISTER b0
#define PASS_REGISTER b1
#else
#define SHADOW_REGISTER b1
#define PASS_REGISTER b0
#endif
cbuffer ShadowConstants : register(SHADOW_REGISTER) {
    float4 cascadeDistances[2];
    float4 cascadeZOffsets[2];
    float4 parameters0[8];
    float4 parameters1[8];
    float4 matrixRows[24];
    float4 inverseRows[24];
    float4 sampleBlurDir[2];
    float4 shadowInfo;
    float4 shadowCurveControl;
    float4 blurParams[2];
    float4 shadowParams;
    float4 viewSpaceXyParams;
    float4 sizeParams;
    float4 cameraLensParams;
    float4 dofRangeScaleInfo;
    float4 dofRangeOffsetInfo;
    float4 dofIntensityInfo;
    float4 dofBlurParams;
    float4 clipPlanes[2];
    float4 sunShadowBlurRadius[2];
};
cbuffer PassConstants : register(PASS_REGISTER) {
    float4 screenScaleOffset;
#ifndef PREPASS
    uint4 sampleParams;
    float4 sunDirVS;
    uint numSamples;
#endif
};
#ifdef PREPASS
Texture2D<float> depthTexture : register(t0);
Texture2DArray<float> shadowTexture : register(t1);
#else
StructuredBuffer<float2> samplePattern : register(t0);
Texture2D<float> depthTexture : register(t1);
Texture2DArray<float> shadowTexture : register(t2);
Texture2D<float> cocTexture : register(t3);
SamplerComparisonState shadowSampler : register(s1);
#endif
SamplerState linearSampler : register(s0);
RWTexture2D<float> outputTexture : register(u0);

float splitDistance(uint cascade) { return cascadeDistances[cascade / 4][cascade % 4]; }
float cascadeMetric(float3 position) {
    return max(abs(dot(position, clipPlanes[0].xyz)), abs(dot(position, clipPlanes[1].xyz)));
}
uint selectCascade(float metric) {
    return (uint)dot((float4)(metric > cascadeDistances[0]), 1.0.xxxx) +
           (uint)dot((float4)(metric > cascadeDistances[1]), 1.0.xxxx);
}
float3 projectShadow(float3 position, uint cascade) {
    uint row = cascade * 3;
    return float3(dot(float4(position, 1), matrixRows[row]),
                  dot(float4(position, 1), matrixRows[row + 1]),
                  dot(float4(position, 1), matrixRows[row + 2]));
}

// Last 12% of the current interval, ending exactly at the native split. Never
// move split planes or sample beyond the actual array. All added texture work
// is inside this band; the original sampling path remains outside it.
float blendWeight(float metric, uint cascade) {
#if CASCADE_BLEND
    if (cascade >= 7) return 0;
    float end = splitDistance(cascade);
    float begin = cascade == 0 ? 0 : splitDistance(cascade - 1);
    float width = (end - begin) * 0.12;
    if (!(width > 0) || metric <= end - width) return 0;
    float t = saturate((metric - (end - width)) / width);
    return t * t * (3 - 2 * t);
#else
    return 0;
#endif
}
bool nextCovered(uint cascade, float3 nextProjection, float2 radius) {
    uint mapWidth, mapHeight, layers;
    shadowTexture.GetDimensions(mapWidth, mapHeight, layers);
    if (cascade + 1 >= layers) return false;
    // Do not invent coverage outside the engine's next projection. Include a
    // texel of filtering margin, and its native PCF footprint in the resolve.
    float2 margin = abs(radius) + 1.0 / float2(mapWidth, mapHeight);
    if (any(nextProjection.xy <= margin) || any(nextProjection.xy >= 1 - margin) ||
        nextProjection.z < 0 || nextProjection.z > 1) return false;
    return true;
}

#ifdef PREPASS
float penumbra(float3 projected, uint cascade) {
    float blocker = shadowTexture.SampleLevel(linearSampler, float3(saturate(projected.xy), cascade), 0);
    float separation = max(projected.z - blocker, 0) * parameters0[cascade].x;
    return saturate(separation * blurParams[0].x + blurParams[0].y) * blurParams[0].z +
           blurParams[0].w + saturate(separation * blurParams[1].x + blurParams[1].y) * blurParams[1].z;
}
[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID) {
    float depth = depthTexture.Load(int3(pixel * 2, 0));
    float z = shadowParams.w / (depth - shadowParams.z);
    float3 position = float3(((float2(pixel * 2) + 0.5) * screenScaleOffset.xy + screenScaleOffset.zw) * z, z);
    float result = 0;
    if (z < cascadeDistances[1].w) {
        float metric = cascadeMetric(position);
        uint cascade = selectCascade(metric);
        result = penumbra(projectShadow(position, cascade), cascade);
#if CASCADE_BLEND
        float weight = blendWeight(metric, cascade);
        [branch] if (weight > 0) {
            float3 next = projectShadow(position, cascade + 1);
            [branch] if (nextCovered(cascade, next, 0)) result = lerp(result, penumbra(next, cascade + 1), weight);
        }
#endif
    }
    outputTexture[pixel] = result;
}
#else
float filteredShadow(float3 projected, uint cascade, float alignment, float coc, uint2 pixel) {
    float compare = shadowParams.x * projected.z + shadowParams.y -
        (1 - abs(alignment)) * max(cascadeZOffsets[0][min(cascade, 3)], 0);
    float2 radius = coc * parameters1[cascade].xy;
    uint2 tile = (pixel + sampleParams.zw) & sampleParams.xx;
    float result = 0;
    [loop] for (uint i = 0; i < numSamples; ++i) {
        uint index = sampleParams.y * sampleParams.y * i + sampleParams.y * tile.y + tile.x;
        float2 offset = samplePattern[index] * radius;
        result += shadowTexture.SampleCmpLevelZero(shadowSampler, float3(projected.xy + offset, cascade), compare);
    }
    return result / numSamples;
}
[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID, uint2 local : SV_GroupThreadID) {
    float depth = depthTexture.Load(int3(pixel, 0));
    float z = shadowParams.w / (depth - shadowParams.z);
    float3 position = float3((float2(pixel) * screenScaleOffset.xy + screenScaleOffset.zw) * z, z);
    float result = 1;
    if (z < cascadeDistances[1].w) {
        uint lane = WaveGetLaneIndex() & 63;
        float3 dx = WaveReadLaneAt(position, lane ^ 1) - position;
        float3 dy = WaveReadLaneAt(position, lane ^ 8) - position;
        float alignment = dot(normalize(cross(dx, dy)), sunDirVS.xyz) * (((local.x ^ local.y) & 1) ? 1 : -1);
        if (max(abs(dx.z), abs(dy.z)) > 0.05) alignment = 0;
        float metric = cascadeMetric(position);
        uint cascade = selectCascade(metric);
        float coc = cocTexture.SampleLevel(linearSampler, float2(pixel) * sizeParams.xy, 0);
        result = filteredShadow(projectShadow(position, cascade), cascade, alignment, coc, pixel);
#if CASCADE_BLEND
        float weight = blendWeight(metric, cascade);
        [branch] if (weight > 0) {
            float3 next = projectShadow(position, cascade + 1);
            [branch] if (nextCovered(cascade, next, coc * parameters1[cascade + 1].xy))
                result = lerp(result, filteredShadow(next, cascade + 1, alignment, coc, pixel), weight);
        }
#endif
    }
    outputTexture[pixel] = result;
}
#endif
