// base pass의 볼륨 라이트맵 표본이다(Docs/Design/Renderer 30.6.10절 RS7e4 — UE VolumetricLightmapShared.ush,
// BasePassPixelShader.usf GetPrecomputedIndirectLightingAndSkyLight의 PRECOMPUTED_IRRADIANCE_VOLUME_LIGHTING).
// STATIC_LIGHTING_POLICY가 볼륨인 메시 pass의 PS만 StaticSurfaceLighting.rsh를 거쳐 include한다. 두 텍스처와 샘플러는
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
    // 하늘 층의 texel이다. 하늘 가림과 태양의 가림이 함께 있어 화소마다 한 번만 읽는다.
    float4 sky;
    // 채널 0인 directional이 보이는 비율이다. 볼륨 밖은 1이다(볼륨 안개와 같은 규칙 — 30.7.3절).
    float sunVisibility;
};

StaticLightingSource VolumeLightmapSource(float3 translatedWorldPosition) {
    StaticLightingSource source;
    source.location = LocateVolumeLightmap(translatedWorldPosition);
    source.sky = SampleVolumeLightmapLayer(source.location, VolumeLightmapSkyLayer);
    source.sunVisibility = IsInsideVolumeLightmap(translatedWorldPosition) ? source.sky.w : 1.0;
    return source;
}

// 볼륨 텍스처에서 읽은 값이다. 법선과 관계없으므로 화소마다 한 번만 읽고, 법선이 여럿인 표면은 이 값을 법선마다 푼다.
struct StaticLightingSample {
#if VOLUME_LIGHTMAP_BANDS == 1
    float3 ambient;
#elif VOLUME_LIGHTMAP_BANDS == 2
    float4 red;
    float4 green;
    float4 blue;
#else
    VolumeSh3 red;
    VolumeSh3 green;
    VolumeSh3 blue;
#endif
    // 하늘 가림을 적용하는가와 그 방향이다(길이가 가림이다).
    bool hasSkyOcclusion;
    float3 skyBentNormal;
};

StaticLightingSample SampleStaticLighting(StaticLightingSource source) {
    const VolumeLightmapLocation location = source.location;
    const float3 ambient = SampleVolumeLightmapAmbient(location);
    StaticLightingSample fetched;
#if VOLUME_LIGHTMAP_BANDS == 1
    fetched.ambient = ambient;
#elif VOLUME_LIGHTMAP_BANDS == 2
    fetched.red = DecodeVolumeSh2(ambient.r, SampleVolumeLightmapLayer(location, 0u));
    fetched.green = DecodeVolumeSh2(ambient.g, SampleVolumeLightmapLayer(location, 2u));
    fetched.blue = DecodeVolumeSh2(ambient.b, SampleVolumeLightmapLayer(location, 4u));
#else
    fetched.red =
        DecodeVolumeSh3(ambient.r, SampleVolumeLightmapLayer(location, 0u), SampleVolumeLightmapLayer(location, 1u));
    fetched.green =
        DecodeVolumeSh3(ambient.g, SampleVolumeLightmapLayer(location, 2u), SampleVolumeLightmapLayer(location, 3u));
    fetched.blue =
        DecodeVolumeSh3(ambient.b, SampleVolumeLightmapLayer(location, 4u), SampleVolumeLightmapLayer(location, 5u));
#endif
    fetched.hasSkyOcclusion = SkyLightingAddedByVolumeLightmap() && SkyLightingAppliesOcclusion();
    fetched.skyBentNormal = float3(0.0, 0.0, 0.0);
    if (fetched.hasSkyOcclusion) {
        fetched.skyBentNormal = DecodeVolumeSkyBentNormal(source.sky);
    }

    return fetched;
}

// 앞뒤 면이 받는 구운 간접광의 조도 ÷ π다.
LightmapLighting StaticIrradiance(StaticLightingSample fetched, float3 worldNormal) {
    LightmapLighting lighting;
#if VOLUME_LIGHTMAP_BANDS == 1
    lighting.diffuse = max(fetched.ambient, 0.0) * VolumeShBand0;
    lighting.subsurface = float3(0.0, 0.0, 0.0);
#elif VOLUME_LIGHTMAP_BANDS == 2
    const float4 front = VolumeDiffuseTransferSh2(worldNormal);
    const float4 back = VolumeDiffuseTransferSh2(-worldNormal);
    lighting.diffuse =
        max(float3(dot(fetched.red, front), dot(fetched.green, front), dot(fetched.blue, front)), 0.0) / Pi;
    lighting.subsurface =
        max(float3(dot(fetched.red, back), dot(fetched.green, back), dot(fetched.blue, back)), 0.0) / Pi;
#else
    const VolumeSh3 front = VolumeDiffuseTransferSh3(worldNormal);
    const VolumeSh3 back = VolumeDiffuseTransferSh3(-worldNormal);
    lighting.diffuse = max(float3(DotVolumeSh3(fetched.red, front), DotVolumeSh3(fetched.green, front),
                                  DotVolumeSh3(fetched.blue, front)),
                           0.0) /
                       Pi;
    lighting.subsurface = max(float3(DotVolumeSh3(fetched.red, back), DotVolumeSh3(fetched.green, back),
                                     DotVolumeSh3(fetched.blue, back)),
                              0.0) /
                          Pi;
#endif
    return lighting;
}

// 화소의 정적 그림자 채널 넷이다(1 = 빛). 볼륨에는 채널 0인 directional의 가림만 있다. 한 점 그림자를 쓰는 인스턴스는
// 이 값이 mask이고, 나머지는 preshadow가 덮지 않은 몫이다(30.6.6절).
float4 SampleStaticShadows(StaticLightingSource source) {
    return float4(source.sunVisibility, 1.0, 1.0, 1.0);
}

// 화소가 받는 Stationary sky light의 조도 ÷ π다. 볼륨에는 하늘을 굽지 않으므로 라이트맵 품질과 관계없이 더한다.
LightmapLighting StaticSkyLight(StaticLightingSample fetched, float3 worldNormal) {
    LightmapLighting lighting;
    lighting.diffuse = float3(0.0, 0.0, 0.0);
    lighting.subsurface = float3(0.0, 0.0, 0.0);
    if (SkyLightingAddedByVolumeLightmap()) {
        const float3 bentNormal = fetched.hasSkyOcclusion ? fetched.skyBentNormal : worldNormal;
        const float visibility = fetched.hasSkyOcclusion ? length(fetched.skyBentNormal) : 1.0;
        lighting = OccludedSkyLight(worldNormal, bentNormal, visibility);
    }

    return lighting;
}
