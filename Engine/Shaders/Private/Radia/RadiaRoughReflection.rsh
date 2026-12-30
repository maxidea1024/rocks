// 화면 probe의 빛으로 거친 반사를 구한다(Docs/Design/Renderer 37.5o절 4.2, UE LumenScreenProbeGather.usf
// ScreenProbeIntegrateCS의 Rough-Specular). RadiaProbeCommon.rsh의 파라미터에서 radiaProbeRough를 쓴다.
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Private/Math/VectorMath.rsh"
#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"

// 이 거칠기부터는 확산 간접광과 같다고 본다. 그 앞 폭에 걸쳐 바뀐다.
static const float RadiaRoughDiffuseStart = 0.8;
static const float RadiaRoughDiffuseFade = 0.1;
// probe의 칸보다 좁은 lobe는 나타내지 못한다.
static const float RadiaRoughMinRoughness = 0.2;
// 보이는 GGX 분포의 꼬리를 자르고 남기는 비율이다.
static const float RadiaRoughSampleRange = 0.9;
#define RADIA_ROUGH_SAMPLES 4u

// 확산 간접광 ÷ π로 바꾸는 비율이다.
float RadiaRoughDiffuseShare(float roughness) {
    return saturate((roughness - RadiaRoughDiffuseStart + RadiaRoughDiffuseFade) / RadiaRoughDiffuseFade);
}

// probe에서 direction 쪽으로 들어오는 빛(노출을 곱한 값)이다.
float3 ReadRadiaRoughProbe(uint2 atlas, float3 direction) {
    const float side = float(RadiaProbeRoot.probeTrace.x);
    const float bordered = side + 2.0;
    const float2 size = float2(RadiaProbeRoot.probeGrid.xz) * bordered;
    const float2 uv = (float2(atlas) * bordered + EncodeEqualAreaOctahedral(direction) * side + 1.0) / size;
    return radiaProbeRough.SampleLevel(radiaProbeRoughSampler, uv, 0.0).rgb;
}

// 보이는 GGX 방향들의 평균(노출을 곱한 값)이다. EnvBRDF는 합성이 곱한다.
float3 RadiaRoughReflection(uint2 atlas, float3 normal, float roughness, float3 towardCamera, uint2 pixel) {
    const float safe = max(roughness, RadiaRoughMinRoughness);
    const float alpha = safe * safe;
    float3 tangent;
    float3 bitangent;
    BuildOrthonormalBasis(normal, tangent, bitangent);
    const float3 view = normalize(float3(dot(towardCamera, tangent), dot(towardCamera, bitangent),
                                         max(dot(towardCamera, normal), 1.0e-3)));
    const uint2 seed = HashPcg3D16(int3(int2(pixel), int(RadiaProbeRoot.probeTrace.w % 1024u))).xy;
    float3 sum = float3(0.0, 0.0, 0.0);
    [unroll]
    for (uint number = 0u; number < RADIA_ROUGH_SAMPLES; ++number) {
        const float2 point2 = Hammersley16(number, RADIA_ROUGH_SAMPLES, seed) * float2(RadiaRoughSampleRange, 1.0);
        const float3 microNormal = SampleGgxVisibleNormal(view, float2(alpha, alpha), point2);
        const float3 local = 2.0 * dot(view, microNormal) * microNormal - view;
        if (local.z > 0.0) {
            const float3 direction = local.x * tangent + local.y * bitangent + local.z * normal;
            const float3 light = ReadRadiaRoughProbe(atlas, direction);
            // 아주 밝은 칸 하나가 평균을 차지하지 않게 눌러서 섞는다.
            sum += light / (1.0 + Luminance(light));
        }
    }

    const float3 average = sum / float(RADIA_ROUGH_SAMPLES);
    return average / max(1.0 - Luminance(average), 1.0e-3);
}
