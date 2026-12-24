// base pass의 볼륨 라이트맵 표본이다(Docs/Design/Renderer 30.6.10절 RS7e4 — UE VolumetricLightmapShared.ush,
// BasePassPixelShader.usf GetPrecomputedIndirectLightingAndSkyLight의 PRECOMPUTED_IRRADIANCE_VOLUME_LIGHTING).
// STATIC_LIGHTING_POLICY가 볼륨인 base pass PS만 StaticSurfaceLighting.rsh를 거쳐 include한다. 두 텍스처와 샘플러는
// 그리기마다 묶는다(RendererMaterialDraw.h의 이름과 같아야 한다). 상수는 GPU Scene 버퍼의 볼륨 행이다.
//
// CPU 기준은 StaticLighting/Volume/SampleVolumeLightmap.h다. 거르기를 먼저 하고 복원을 뒤에 한다(UE와 같다).
#pragma once

#include "/Engine/Generated/RendererShaders/SceneConstants.rsh"
#include "/Engine/Private/Scene/GpuSceneRead.rsh"
#include "/Engine/Private/StaticLighting/LightmapDecode.rsh"
#include "/Engine/Private/StaticLighting/OccludedSkyLight.rsh"

// 구운 조도를 푸는 SH band 수다. 투명은 조명 방식마다 다르다(Renderer 30.7.4절 RS7e5b — UE BasePassPixelShader.usf
// GetPrecomputedIndirectLightingAndSkyLight). 1이면 법선을 보지 않고 뒷면 몫이 없다.
#ifndef VOLUME_LIGHTMAP_BANDS
#define VOLUME_LIGHTMAP_BANDS 3
#endif

// 층 일곱과 합친 색인을 z로 쌓은 텍스처와 ambient다(배치는 VolumeLightmapTargets.rsh와 같다).
Texture3D<float4> VolumeLightmapStack;
SamplerState VolumeLightmapStackSampler;
Texture3D<float4> VolumeLightmapAmbient;
SamplerState VolumeLightmapAmbientSampler;

#define VOLUME_LIGHTMAP_CONSTANT(index)                                                                                \
    sceneResources_instanceData[(volumeLightmapRow - 1u) * GpuSceneInstanceFloat4Count + (index)]
#define VOLUME_LIGHTMAP_STACK VolumeLightmapStack
#define VOLUME_LIGHTMAP_STACK_SAMPLER VolumeLightmapStackSampler
#define VOLUME_LIGHTMAP_AMBIENT VolumeLightmapAmbient
#define VOLUME_LIGHTMAP_AMBIENT_SAMPLER VolumeLightmapAmbientSampler
#include "/Engine/Private/StaticLighting/VolumeLightmapLookup.rsh"

// 화소 하나의 표본 입력이다.
struct StaticLightingSource {
    VolumeLightmapLocation location;
    bool hasSingleSampleShadow;
};

// instanceFlags는 GPU Scene 인스턴스의 표시 비트다.
StaticLightingSource VolumeLightmapSource(float3 translatedWorldPosition, uint instanceFlags) {
    StaticLightingSource source;
    source.location = LocateVolumeLightmap(translatedWorldPosition);
    source.hasSingleSampleShadow = (instanceFlags & GpuSceneInstanceFlagSingleSampleShadow) != 0u;
    return source;
}

// 앞뒤 면이 받는 구운 간접광의 조도 ÷ π다.
LightmapLighting SampleStaticIrradiance(StaticLightingSource source, float3 worldNormal) {
    const VolumeLightmapLocation location = source.location;
    const float3 ambient = SampleVolumeLightmapAmbient(location);
    LightmapLighting lighting;
#if VOLUME_LIGHTMAP_BANDS == 1
    lighting.diffuse = max(ambient, 0.0) * VolumeShBand0;
    lighting.subsurface = float3(0.0, 0.0, 0.0);
#elif VOLUME_LIGHTMAP_BANDS == 2
    const float4 red = DecodeVolumeSh2(ambient.r, SampleVolumeLightmapLayer(location, 0u));
    const float4 green = DecodeVolumeSh2(ambient.g, SampleVolumeLightmapLayer(location, 2u));
    const float4 blue = DecodeVolumeSh2(ambient.b, SampleVolumeLightmapLayer(location, 4u));
    const float4 front = VolumeDiffuseTransferSh2(worldNormal);
    const float4 back = VolumeDiffuseTransferSh2(-worldNormal);
    lighting.diffuse = max(float3(dot(red, front), dot(green, front), dot(blue, front)), 0.0) / Pi;
    lighting.subsurface = max(float3(dot(red, back), dot(green, back), dot(blue, back)), 0.0) / Pi;
#else
    const VolumeSh3 red =
        DecodeVolumeSh3(ambient.r, SampleVolumeLightmapLayer(location, 0u), SampleVolumeLightmapLayer(location, 1u));
    const VolumeSh3 green =
        DecodeVolumeSh3(ambient.g, SampleVolumeLightmapLayer(location, 2u), SampleVolumeLightmapLayer(location, 3u));
    const VolumeSh3 blue =
        DecodeVolumeSh3(ambient.b, SampleVolumeLightmapLayer(location, 4u), SampleVolumeLightmapLayer(location, 5u));
    const VolumeSh3 front = VolumeDiffuseTransferSh3(worldNormal);
    const VolumeSh3 back = VolumeDiffuseTransferSh3(-worldNormal);
    lighting.diffuse =
        max(float3(DotVolumeSh3(red, front), DotVolumeSh3(green, front), DotVolumeSh3(blue, front)), 0.0) / Pi;
    lighting.subsurface =
        max(float3(DotVolumeSh3(red, back), DotVolumeSh3(green, back), DotVolumeSh3(blue, back)), 0.0) / Pi;
#endif
    return lighting;
}

// 화소의 정적 그림자 채널 넷이다(1 = 빛). 볼륨에는 채널 0인 directional의 가림만 있다. 한 점 그림자를 쓰지 않는
// 인스턴스는 모두 1이다.
float4 SampleStaticShadows(StaticLightingSource source) {
    float4 shadows = float4(1.0, 1.0, 1.0, 1.0);
    if (source.hasSingleSampleShadow) {
        shadows.x = SampleVolumeLightmapLayer(source.location, VolumeLightmapSkyLayer).w;
    }

    return shadows;
}

// 화소가 받는 Stationary sky light의 조도 ÷ π다. 볼륨에는 하늘을 굽지 않으므로 라이트맵 품질과 관계없이 더한다.
LightmapLighting SampleStaticSkyLight(StaticLightingSource source, float3 worldNormal) {
    LightmapLighting lighting;
    lighting.diffuse = float3(0.0, 0.0, 0.0);
    lighting.subsurface = float3(0.0, 0.0, 0.0);
    if (SkyLightingAddedByVolumeLightmap()) {
        float3 bentNormal = worldNormal;
        float visibility = 1.0;
        if (SkyLightingAppliesOcclusion()) {
            bentNormal = SampleVolumeLightmapSkyBentNormal(source.location);
            visibility = length(bentNormal);
        }

        lighting = OccludedSkyLight(worldNormal, bentNormal, visibility);
    }

    return lighting;
}
