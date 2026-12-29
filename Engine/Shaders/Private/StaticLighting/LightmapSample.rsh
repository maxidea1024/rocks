// base pass의 라이트맵 표본이다(Docs/Design/Renderer 30.6.5절 RS7e1 — UE LightmapCommon.ush). STATIC_LIGHTING_POLICY가
// 라이트맵인 메시 pass의 PS만 StaticSurfaceLighting.rsh를 거쳐 include한다. 계수 atlas와 샘플러는 그리기마다 묶는다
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

// 1이면 UV의 기울기를 소스에서 받는다. 하드웨어의 화소 미분을 믿을 수 없는 Polyte다(30.8.2절).
#if MATERIAL_ANALYTIC_DERIVATIVES
#define LIGHTMAP_ANALYTIC_DERIVATIVES 1
#else
#define LIGHTMAP_ANALYTIC_DERIVATIVES 0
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
#if LIGHTMAP_ANALYTIC_DERIVATIVES
    // 오른쪽과 아래 픽셀까지의 차이다.
    float2 uvDdx;
    float2 uvDdy;
#endif
};

// 라이트맵 텍스처 하나를 읽는다. coordinate는 source.uv에 scale을 곱하고 옮긴 좌표다.
float4 SampleLightmapTexture(Texture2D<float4> lightmap, SamplerState lightmapSampler, StaticLightingSource source,
                             float2 coordinate, float2 scale) {
#if LIGHTMAP_ANALYTIC_DERIVATIVES
    return lightmap.SampleGrad(lightmapSampler, coordinate, source.uvDdx * scale, source.uvDdy * scale);
#else
    return lightmap.Sample(lightmapSampler, coordinate);
#endif
}

// 라이트맵 텍스처에서 읽은 값이다. 법선과 관계없으므로 화소마다 한 번만 읽고, 법선이 여럿인 표면은 이 값을 법선마다 푼다.
struct StaticLightingSample {
    LightmapCoefficients coefficients;
    bool highQuality;
    // 하늘 가림을 적용하는가와 그 값(rgb bent normal, a 가림)이다.
    bool hasSkyOcclusion;
    float4 skyOcclusion;
};

// 표본은 화소 미분을 쓰므로 분기 밖에서 부른다.
StaticLightingSample SampleStaticLighting(StaticLightingSource source) {
    const GpuSceneLightmap lightmap = LoadGpuSceneLightmap(source.instanceIndex);
    const float2 scale = float2(1.0, LightmapCoefficientHeight);
    const float2 colorUv = source.uv * scale;
    StaticLightingSample fetched;
    fetched.coefficients.color = SampleLightmapTexture(StaticLightingCoefficients, StaticLightingCoefficientsSampler,
                                                       source, colorUv, scale);
    fetched.coefficients.direction =
        SampleLightmapTexture(StaticLightingCoefficients, StaticLightingCoefficientsSampler, source,
                              colorUv + float2(0.0, LightmapCoefficientHeight), scale);
    fetched.coefficients.scale[0] = lightmap.scale[0];
    fetched.coefficients.scale[1] = lightmap.scale[1];
    fetched.coefficients.add[0] = lightmap.add[0];
    fetched.coefficients.add[1] = lightmap.add[1];
    fetched.highQuality = lightmap.highQuality;
    fetched.hasSkyOcclusion = false;
    fetched.skyOcclusion = float4(0.0, 0.0, 0.0, 1.0);
#if LIGHTMAP_READS_SKY_OCCLUSION
    fetched.skyOcclusion =
        DecodeSkyOcclusionTexel(SampleLightmapTexture(StaticLightingSkyOcclusion, StaticLightingSkyOcclusionSampler,
                                                      source, source.uv, float2(1.0, 1.0)));
    fetched.hasSkyOcclusion = SkyLightingAppliesOcclusion() && lightmap.hasSkyOcclusion;
#endif
    return fetched;
}

// worldNormal 쪽과 반대쪽이 받는 구운 조도 ÷ π다.
LightmapLighting StaticIrradiance(StaticLightingSample fetched, float3 worldNormal) {
    LightmapLighting lighting;
    if (fetched.highQuality) {
        lighting = DecodeLightmapHighQuality(fetched.coefficients, worldNormal);
    } else {
        lighting = DecodeLightmapLowQuality(fetched.coefficients, worldNormal);
    }

    return lighting;
}

// 인스턴스의 정적 그림자 채널 넷이다(1 = 빛, UE GetPrecomputedShadowMasks). 라이트맵만 있고 채널이 없으면 0이다: 굽기가
// 그 광원에 완전히 가려졌다고 본 표면이다.
float4 SampleStaticShadows(StaticLightingSource source) {
    const GpuSceneLightmap lightmap = LoadGpuSceneLightmap(source.instanceIndex);
    return DecodeStaticShadowChannels(SampleLightmapTexture(StaticLightingShadow, StaticLightingShadowSampler, source,
                                                            source.uv, float2(1.0, 1.0)),
                                      lightmap.invUniformPenumbraSize, lightmap.shadowChannelBits);
}

// 라이트맵 화소가 받는 Stationary sky light의 조도 ÷ π다. LQ 라이트맵은 하늘을 이미 담아 0이다.
LightmapLighting StaticSkyLight(StaticLightingSample fetched, float3 worldNormal) {
    LightmapLighting lighting;
    lighting.diffuse = float3(0.0, 0.0, 0.0);
    lighting.subsurface = float3(0.0, 0.0, 0.0);
    if (SkyLightingOccludedInLightmap()) {
        const float3 bentNormal = fetched.hasSkyOcclusion ? fetched.skyOcclusion.xyz : worldNormal;
        const float visibility = fetched.hasSkyOcclusion ? fetched.skyOcclusion.w : 1.0;
        lighting = OccludedSkyLight(worldNormal, bentNormal, visibility);
    }

    return lighting;
}
