// base pass의 라이트맵 표본이다(Docs/Design/Renderer 30.6.5절 RS7e1 — UE LightmapCommon.ush). STATIC_LIGHTING_POLICY가
// 라이트맵인 base pass PS만 StaticSurfaceLighting.rsh를 거쳐 include한다. 계수 atlas와 샘플러는 그리기마다 묶는다
// (RendererMaterialDraw.h의 이름과 같아야 한다).
//
// 계수 atlas는 위 절반이 계수 0(색), 아래 절반이 계수 1(방향)이다. 샘플러는 trilinear·clamp다.
#pragma once

#include "/Engine/Private/Scene/GpuSceneRead.rsh"
#include "/Engine/Private/StaticLighting/LightmapDecode.rsh"
#include "/Engine/Private/StaticLighting/OccludedSkyLight.rsh"

#ifndef LIGHTMAP_READS_SKY_OCCLUSION
#define LIGHTMAP_READS_SKY_OCCLUSION 1
#endif

Texture2D<float4> StaticLightingCoefficients;
SamplerState StaticLightingCoefficientsSampler;
// 정적 그림자 거리다(채널 넷). atlas에 없으면 계수 텍스처가 묶인다(인스턴스의 채널 bit가 0이라 값을 버린다).
Texture2D<float4> StaticLightingShadow;
SamplerState StaticLightingShadowSampler;
#if LIGHTMAP_READS_SKY_OCCLUSION
// 하늘 가림이다(rgb bent normal, a 가림의 제곱근). atlas에 없으면 계수 텍스처가 묶인다(라이트맵 행의 bit로 버린다).
Texture2D<float4> StaticLightingSkyOcclusion;
SamplerState StaticLightingSkyOcclusionSampler;
#endif

// atlas 세로에서 계수 하나가 차지하는 비율이다(계수 둘을 위아래로 쌓는다).
static const float LightmapCoefficientHeight = 0.5;

// 화소 하나의 표본 입력이다.
struct StaticLightingSource {
    uint instanceIndex;
    // atlas 좌표다.
    float2 uv;
};

// 인스턴스의 라이트맵을 atlas 좌표 uv에서 읽어 worldNormal 쪽과 반대쪽의 조도 ÷ π로 푼다.
LightmapLighting SampleStaticIrradiance(StaticLightingSource source, float3 worldNormal) {
    const GpuSceneLightmap lightmap = LoadGpuSceneLightmap(source.instanceIndex);
    const float2 colorUv = source.uv * float2(1.0, LightmapCoefficientHeight);
    LightmapCoefficients coefficients;
    coefficients.color = StaticLightingCoefficients.Sample(StaticLightingCoefficientsSampler, colorUv);
    coefficients.direction = StaticLightingCoefficients.Sample(StaticLightingCoefficientsSampler,
                                                               colorUv + float2(0.0, LightmapCoefficientHeight));
    coefficients.scale[0] = lightmap.scale[0];
    coefficients.scale[1] = lightmap.scale[1];
    coefficients.add[0] = lightmap.add[0];
    coefficients.add[1] = lightmap.add[1];
    LightmapLighting lighting;
    if (lightmap.highQuality) {
        lighting = DecodeLightmapHighQuality(coefficients, worldNormal);
    } else {
        lighting = DecodeLightmapLowQuality(coefficients, worldNormal);
    }

    return lighting;
}

// 인스턴스의 정적 그림자 채널 넷이다(1 = 빛, UE GetPrecomputedShadowMasks). 라이트맵만 있고 채널이 없으면 0이다: 굽기가
// 그 광원에 완전히 가려졌다고 본 표면이다.
float4 SampleStaticShadows(StaticLightingSource source) {
    const GpuSceneLightmap lightmap = LoadGpuSceneLightmap(source.instanceIndex);
    return DecodeStaticShadowChannels(StaticLightingShadow.Sample(StaticLightingShadowSampler, source.uv),
                                      lightmap.invUniformPenumbraSize, lightmap.shadowChannelBits);
}

// 라이트맵 화소가 받는 Stationary sky light의 조도 ÷ π다. LQ 라이트맵은 하늘을 이미 담아 0이다.
LightmapLighting SampleStaticSkyLight(StaticLightingSource source, float3 worldNormal) {
    float3 bentNormal = worldNormal;
    float visibility = 1.0;
#if LIGHTMAP_READS_SKY_OCCLUSION
    // 표본은 화소 미분을 쓰므로 분기 밖에서 읽는다.
    const float4 occlusion =
        DecodeSkyOcclusionTexel(StaticLightingSkyOcclusion.Sample(StaticLightingSkyOcclusionSampler, source.uv));
    if (SkyLightingAppliesOcclusion() && LoadGpuSceneLightmap(source.instanceIndex).hasSkyOcclusion) {
        bentNormal = occlusion.xyz;
        visibility = occlusion.w;
    }
#endif

    LightmapLighting lighting;
    lighting.diffuse = float3(0.0, 0.0, 0.0);
    lighting.subsurface = float3(0.0, 0.0, 0.0);
    if (SkyLightingOccludedInLightmap()) {
        lighting = OccludedSkyLight(worldNormal, bentNormal, visibility);
    }

    return lighting;
}
