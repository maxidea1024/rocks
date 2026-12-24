// base pass의 볼륨 라이트맵 표본이다(Docs/Design/Renderer 30.6.10절 RS7e4 — UE VolumetricLightmapShared.ush,
// BasePassPixelShader.usf GetPrecomputedIndirectLightingAndSkyLight의 PRECOMPUTED_IRRADIANCE_VOLUME_LIGHTING).
// STATIC_LIGHTING_POLICY가 볼륨인 base pass PS만 StaticSurfaceLighting.rsh를 거쳐 include한다. 두 텍스처와 샘플러는
// 그리기마다 묶는다(RendererMaterialDraw.h의 이름과 같아야 한다). 상수는 GPU Scene 버퍼의 볼륨 행이다.
//
// CPU 기준은 StaticLighting/Volume/SampleVolumeLightmap.h다. 거르기를 먼저 하고 복원을 뒤에 한다(UE와 같다).
#pragma once

#include "/Engine/Generated/RendererShaders/SceneConstants.rsh"
#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Private/Scene/GpuSceneRead.rsh"
#include "/Engine/Private/StaticLighting/LightmapDecode.rsh"
#include "/Engine/Private/StaticLighting/OccludedSkyLight.rsh"
#include "/Engine/Private/StaticLighting/VolumeLightmapDecode.rsh"

// 층 일곱과 합친 색인을 z로 쌓은 텍스처와 ambient다(배치는 VolumeLightmapTargets.rsh와 같다).
Texture3D<float4> VolumeLightmapStack;
SamplerState VolumeLightmapStackSampler;
Texture3D<float4> VolumeLightmapAmbient;
SamplerState VolumeLightmapAmbientSampler;

// 범위 안 비율의 위쪽 끝이다(UE .99f — 1이면 마지막 칸을 넘어간다).
static const float VolumeLightmapMaximumRatio = 0.99;
// bent normal과 directional 그림자의 층이다. 앞의 여섯은 색 채널마다 SH 층 둘이다.
static const uint VolumeLightmapSkyLayer = 6u;

// 화소 하나의 표본 입력이다.
struct StaticLightingSource {
    // 첫 층의 정규화 좌표다. 층 L은 z에 L × layerStep을 더한다.
    float3 stackUv;
    float layerStep;
    float3 ambientUv;
    bool hasSingleSampleShadow;
};

// 카메라 기준 위치를 벽돌 좌표로 바꾼다. 볼륨 밖은 가장자리 값이다. instanceFlags는 GPU Scene 인스턴스의 표시 비트다.
StaticLightingSource VolumeLightmapSource(float3 translatedWorldPosition, uint instanceFlags) {
    const uint base = (volumeLightmapRow - 1u) * GpuSceneInstanceFloat4Count;
    const float3 originHigh = sceneResources_instanceData[base + GpuSceneVolumeLightmapOriginHighFloat4].xyz;
    const float4 originLow = sceneResources_instanceData[base + GpuSceneVolumeLightmapOriginLowFloat4];
    const float4 cells = sceneResources_instanceData[base + GpuSceneVolumeLightmapCellsFloat4];
    const float4 indirection = sceneResources_instanceData[base + GpuSceneVolumeLightmapIndirectionFloat4];
    const float4 texel = sceneResources_instanceData[base + GpuSceneVolumeLightmapTexelFloat4];
    const uint2 stackSize = (uint2)sceneResources_instanceData[base + GpuSceneVolumeLightmapStackFloat4].xy;
    // 상위끼리 먼저 빼야 원점에서 먼 곳에서도 정밀하다.
    const float3 offset =
        (cameraPositionHigh - originHigh) + (cameraPositionLow - originLow.xyz) + translatedWorldPosition;
    const float3 cell = clamp(offset * cells.xyz, float3(0.0, 0.0, 0.0), indirection.xyz * VolumeLightmapMaximumRatio);
    const uint3 cellIndex = (uint3)cell;
    const uint2 dimensions = (uint2)indirection.xy;
    const uint linearCell = (cellIndex.z * dimensions.y + cellIndex.y) * dimensions.x + cellIndex.x;
    const uint row = linearCell / stackSize.x;
    const int4 entryTexel =
        int4(linearCell % stackSize.x, row % stackSize.y, (uint)cells.w + row / stackSize.y, 0);
    const float4 entry = round(VolumeLightmapStack.Load(entryTexel) * 255.0);
    const float brickSize = originLow.w;
    const float3 brickTexel = entry.xyz * (brickSize + 1.0) + frac(cell / max(entry.w, 1.0)) * brickSize + 0.5;
    StaticLightingSource source;
    source.stackUv = brickTexel * texel.xyz;
    source.layerStep = indirection.w * texel.z;
    source.ambientUv = brickTexel * float3(texel.xy, texel.w);
    source.hasSingleSampleShadow = (instanceFlags & GpuSceneInstanceFlagSingleSampleShadow) != 0u;
    return source;
}

float4 SampleVolumeLightmapLayer(StaticLightingSource source, uint layer) {
    const float3 uv = source.stackUv + float3(0.0, 0.0, (float)layer * source.layerStep);
    return VolumeLightmapStack.SampleLevel(VolumeLightmapStackSampler, uv, 0.0);
}

// 앞뒤 면이 받는 구운 간접광의 조도 ÷ π다.
LightmapLighting SampleStaticIrradiance(StaticLightingSource source, float3 worldNormal) {
    const float3 ambient = VolumeLightmapAmbient.SampleLevel(VolumeLightmapAmbientSampler, source.ambientUv, 0.0).rgb;
    const VolumeSh3 red =
        DecodeVolumeSh3(ambient.r, SampleVolumeLightmapLayer(source, 0u), SampleVolumeLightmapLayer(source, 1u));
    const VolumeSh3 green =
        DecodeVolumeSh3(ambient.g, SampleVolumeLightmapLayer(source, 2u), SampleVolumeLightmapLayer(source, 3u));
    const VolumeSh3 blue =
        DecodeVolumeSh3(ambient.b, SampleVolumeLightmapLayer(source, 4u), SampleVolumeLightmapLayer(source, 5u));
    const VolumeSh3 front = VolumeDiffuseTransferSh3(worldNormal);
    const VolumeSh3 back = VolumeDiffuseTransferSh3(-worldNormal);
    LightmapLighting lighting;
    lighting.diffuse =
        max(float3(DotVolumeSh3(red, front), DotVolumeSh3(green, front), DotVolumeSh3(blue, front)), 0.0) / Pi;
    lighting.subsurface =
        max(float3(DotVolumeSh3(red, back), DotVolumeSh3(green, back), DotVolumeSh3(blue, back)), 0.0) / Pi;
    return lighting;
}

// 화소의 정적 그림자 채널 넷이다(1 = 빛). 볼륨에는 채널 0인 directional의 가림만 있다. 한 점 그림자를 쓰지 않는
// 인스턴스는 모두 1이다.
float4 SampleStaticShadows(StaticLightingSource source) {
    float4 shadows = float4(1.0, 1.0, 1.0, 1.0);
    if (source.hasSingleSampleShadow) {
        shadows.x = SampleVolumeLightmapLayer(source, VolumeLightmapSkyLayer).w;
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
            bentNormal = SampleVolumeLightmapLayer(source, VolumeLightmapSkyLayer).xyz * 2.0 - 1.0;
            visibility = length(bentNormal);
        }

        lighting = OccludedSkyLight(worldNormal, bentNormal, visibility);
    }

    return lighting;
}
