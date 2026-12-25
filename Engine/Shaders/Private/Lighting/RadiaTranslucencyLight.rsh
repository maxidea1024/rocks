// Radia 간접광 볼륨과 그 world probe를 읽는다(Docs/Design/Renderer 37.5p절 4.1·5, UE LumenTranslucencyVolumeShared.ush
// GetTranslucencyGIVolumeLighting). forwardLight 자원(ForwardLightResources)과 View 상수를 가진 셰이더가 넣는다. 표면이 없는
// 곳을 그리는 pass(반투명·볼륨 안개)만 볼륨을 묶는다. GLES에는 Radia가 없으므로 넣지 않는다.
#pragma once

#include "/Engine/Private/Radia/RadiaTranslucencyMath.rsh"

// 볼륨이 끝나기 전 이만큼의 slice에서 하늘로 바뀐다.
static const float RadiaTranslucencyFadeSlices = 0.5;

struct ForwardRadiaTranslucency {
    // 노출을 빼고 후처리의 간접광 배율을 곱한 빛이다.
    RadiaTranslucencyLight light;
    // 하늘 대신 쓰는 비율이다. 볼륨이 없으면 0이다.
    float weight;
};

bool ForwardRadiaTranslucencyPresent() {
    return forwardLight_radiaTranslucency.Load(int(RadiaTranslucencyInfoGrid)).z > 0.0;
}

// pixel은 view 사각형 안의 자리(픽셀), viewDepth는 view 깊이(cm)다.
ForwardRadiaTranslucency LoadForwardRadiaTranslucency(float2 pixel, float viewDepth) {
    const float4 grid = forwardLight_radiaTranslucency.Load(int(RadiaTranslucencyInfoGrid));
    ForwardRadiaTranslucency result;
    result.light.average = float3(0.0, 0.0, 0.0);
    result.light.moment = float3(0.0, 0.0, 0.0);
    result.light.valid = 0.0;
    result.weight = 0.0;
    if (grid.z > 0.0) {
        const float slice = RadiaTranslucencySliceOf(viewDepth);
        result.light = SampleRadiaTranslucency(forwardLight_indirectIrradiance, forwardLight_indirectIrradianceSampler,
                                               float3(pixel / grid.w, slice), uint3(grid.xyz));
        // 배율에 색이 있으면 휘도도 다르게 바뀐다.
        const float3 scaled = result.light.average * indirectLightingColorScale.rgb;
        result.light.moment *= Luminance(scaled) / max(Luminance(result.light.average), 1.0e-6);
        result.light.average = scaled;
        result.weight = saturate((grid.z - slice) / RadiaTranslucencyFadeSlices);
    }

    return result;
}

#define radiaWorldProbeTable forwardLight_radiaWorldProbeTable
#define radiaWorldProbeCells forwardLight_radiaWorldProbeCells
#define RADIA_WORLD_PROBE_HIT_DISTANCE 0
// probe의 빛은 볼륨과 같은 텍스처의 아래쪽에 있다.
#define RADIA_WORLD_PROBE_RADIANCE_AT(texel, invSize) SampleForwardRadiaProbeAtlas(texel)

float3 SampleForwardRadiaProbeAtlas(float2 texel) {
    uint width = 0u;
    uint height = 0u;
    forwardLight_indirectIrradiance.GetDimensions(width, height);
    const float row = forwardLight_radiaTranslucency.Load(int(RadiaTranslucencyInfoProbes)).x;
    const float2 uv = (texel + float2(0.0, row)) / float2(float(width), float(height));
    return forwardLight_indirectIrradiance.SampleLevel(forwardLight_indirectIrradianceSampler, uv, 0.0).rgb;
}

#include "/Engine/Private/Radia/RadiaWorldProbeSampling.rsh"

#undef radiaWorldProbeTable
#undef radiaWorldProbeCells

// 맨 앞의 반투명 표면에 추적한 반사(37.5r절)다. pixel은 view 사각형 안의 자리(픽셀), viewDepth는 이 표면의 view
// 깊이(cm)다. 이 표면이 그 자리의 앞층일 때만 found가 참이다.
float3 ForwardRadiaFrontLayerReflection(float2 pixel, float viewDepth, out bool found) {
    const float4 rows = forwardLight_radiaTranslucency.Load(int(RadiaTranslucencyInfoProbes));
    float3 radiance = float3(0.0, 0.0, 0.0);
    found = false;
    if (rows.w > 0.0) {
        const float4 stored =
            forwardLight_indirectIrradiance.Load(int3(int2(pixel) + int2(0, int(rows.z)), 0));
        const float apart = abs(stored.a * RadiaFrontLayerDepthUnit - viewDepth);
        found = stored.a > 0.0 && apart <= viewDepth * RadiaFrontLayerDepthTolerance;
        radiance = found ? stored.rgb * indirectLightingColorScale.rgb : radiance;
    }

    return radiance;
}

// position에서 reflection 쪽으로 보이는 빛이다(UE처럼 거칠기는 보지 않는다). 둘러싼 probe를 모두 읽을 수 있을 때만 found가
// 참이다.
float3 ForwardRadiaProbeReflection(float3 position, float3 reflection, out bool found) {
    float3 radiance = float3(0.0, 0.0, 0.0);
    found = false;
    if (forwardLight_radiaTranslucency.Load(int(RadiaTranslucencyInfoProbes)).y > 0.0) {
        const RadiaWorldProbeCoverage coverage = RadiaWorldProbeCoverageAt(position);
        found = coverage.covered;
        if (coverage.covered) {
            radiance =
                SampleRadiaWorldProbes(coverage, position, reflection).radiance * indirectLightingColorScale.rgb;
        }
    }

    return radiance;
}
