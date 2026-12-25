// 볼륨 라이트맵의 자리 찾기와 층 표본이다(Docs/Design/Renderer 30.6.10절 RS7e4 — UE VolumetricLightmapShared.ush
// ComputeVolumetricLightmapBrickTextureUVs). base pass(VolumeLightmapSample.rsh)와 볼륨 안개(Fog/VolumetricFog.rsf)가
// 같이 쓴다. 거르기를 먼저 하고 복원을 뒤에 한다(UE와 같다). CPU 기준은 StaticLighting/Volume/SampleVolumeLightmap.h다.
//
// include하는 쪽이 자원을 정한다:
//   VOLUME_LIGHTMAP_CONSTANT(index)                       볼륨 행의 float4(GpuSceneVolumeLightmap*Float4 번호)
//   VOLUME_LIGHTMAP_STACK, VOLUME_LIGHTMAP_STACK_SAMPLER      층 일곱과 색인을 z로 쌓은 텍스처
//   VOLUME_LIGHTMAP_AMBIENT, VOLUME_LIGHTMAP_AMBIENT_SAMPLER  ambient 텍스처(정의하지 않으면 ambient 표본 함수가 없다)
//
// 사용 예:
//   const VolumeLightmapLocation location = LocateVolumeLightmap(translatedWorldPosition);
//   const float3 ambient = SampleVolumeLightmapAmbient(location);
//   const float4 red = DecodeVolumeSh2(ambient.r, SampleVolumeLightmapLayer(location, 0u));
#pragma once

#include "/Engine/Generated/RendererShaders/ViewConstants.rsh"
#include "/Engine/Private/StaticLighting/VolumeLightmapDecode.rsh"
#include "/Engine/Shared/GpuSceneLayout.h"

// 범위 안 비율의 위쪽 끝이다(UE .99f — 1이면 마지막 칸을 넘어간다).
static const float VolumeLightmapMaximumRatio = 0.99;
// bent normal과 directional 그림자의 층이다. 앞의 여섯은 색 채널마다 SH 층 둘이다.
static const uint VolumeLightmapSkyLayer = 6u;

struct VolumeLightmapLocation {
    // 첫 층의 정규화 좌표다. 층 L은 z에 L × layerStep을 더한다.
    float3 stackUv;
    float layerStep;
    float3 ambientUv;
};

// 볼륨 왼쪽 아래에서 잰 위치다. 상위끼리 먼저 빼야 원점에서 먼 곳에서도 정밀하다.
float3 VolumeLightmapOffset(float3 translatedWorldPosition) {
    const float3 originHigh = VOLUME_LIGHTMAP_CONSTANT(GpuSceneVolumeLightmapOriginHighFloat4).xyz;
    const float3 originLow = VOLUME_LIGHTMAP_CONSTANT(GpuSceneVolumeLightmapOriginLowFloat4).xyz;
    return (cameraPositionHigh - originHigh) + (cameraPositionLow - originLow) + translatedWorldPosition;
}

// 볼륨 안인가다. 켜진 볼륨이 없으면 거짓이다.
bool IsInsideVolumeLightmap(float3 translatedWorldPosition) {
    const float3 cell = VolumeLightmapOffset(translatedWorldPosition) *
                        VOLUME_LIGHTMAP_CONSTANT(GpuSceneVolumeLightmapCellsFloat4).xyz;
    const float3 cells = VOLUME_LIGHTMAP_CONSTANT(GpuSceneVolumeLightmapIndirectionFloat4).xyz;
    return all(cell >= float3(0.0, 0.0, 0.0)) && all(cell < cells);
}

// 칸의 합친 색인이 놓인 texel이다(Load한 값에 255를 곱해 반올림하면 벽돌 x, y, z와 한 변의 칸 수다).
int4 VolumeLightmapIndirectionTexel(uint3 cell) {
    const uint2 dimensions = (uint2)VOLUME_LIGHTMAP_CONSTANT(GpuSceneVolumeLightmapIndirectionFloat4).xy;
    const uint2 stackSize = (uint2)VOLUME_LIGHTMAP_CONSTANT(GpuSceneVolumeLightmapStackFloat4).xy;
    const uint firstZ = (uint)VOLUME_LIGHTMAP_CONSTANT(GpuSceneVolumeLightmapCellsFloat4).w;
    const uint linearCell = (cell.z * dimensions.y + cell.y) * dimensions.x + cell.x;
    const uint row = linearCell / stackSize.x;
    return int4(linearCell % stackSize.x, row % stackSize.y, firstZ + row / stackSize.y, 0);
}

// 카메라 기준 위치를 벽돌 좌표로 바꾼다. 볼륨 밖은 가장자리 값이다. 켜진 볼륨이 있을 때만 부른다.
VolumeLightmapLocation LocateVolumeLightmap(float3 translatedWorldPosition) {
    const float4 originLow = VOLUME_LIGHTMAP_CONSTANT(GpuSceneVolumeLightmapOriginLowFloat4);
    const float4 cells = VOLUME_LIGHTMAP_CONSTANT(GpuSceneVolumeLightmapCellsFloat4);
    const float4 indirection = VOLUME_LIGHTMAP_CONSTANT(GpuSceneVolumeLightmapIndirectionFloat4);
    const float4 texel = VOLUME_LIGHTMAP_CONSTANT(GpuSceneVolumeLightmapTexelFloat4);
    const float3 offset = VolumeLightmapOffset(translatedWorldPosition);
    const float3 cell = clamp(offset * cells.xyz, float3(0.0, 0.0, 0.0), indirection.xyz * VolumeLightmapMaximumRatio);
    const float4 entry = round(VOLUME_LIGHTMAP_STACK.Load(VolumeLightmapIndirectionTexel((uint3)cell)) * 255.0);
    const float brickSize = originLow.w;
    const float3 brickTexel = entry.xyz * (brickSize + 1.0) + frac(cell / max(entry.w, 1.0)) * brickSize + 0.5;
    VolumeLightmapLocation location;
    location.stackUv = brickTexel * texel.xyz;
    location.layerStep = indirection.w * texel.z;
    location.ambientUv = brickTexel * float3(texel.xy, texel.w);
    return location;
}

float4 SampleVolumeLightmapLayer(VolumeLightmapLocation location, uint layer) {
    const float3 uv = location.stackUv + float3(0.0, 0.0, (float)layer * location.layerStep);
    return VOLUME_LIGHTMAP_STACK.SampleLevel(VOLUME_LIGHTMAP_STACK_SAMPLER, uv, 0.0);
}

#ifdef VOLUME_LIGHTMAP_AMBIENT
float3 SampleVolumeLightmapAmbient(VolumeLightmapLocation location) {
    return VOLUME_LIGHTMAP_AMBIENT.SampleLevel(VOLUME_LIGHTMAP_AMBIENT_SAMPLER, location.ambientUv, 0.0).rgb;
}
#endif

// 층 VolumeLightmapSkyLayer의 texel에서 하늘이 보이는 쪽을 얻는다. 길이는 보이는 비율이다. w는 채널 0 directional의
// 정적 그림자다.
float3 DecodeVolumeSkyBentNormal(float4 texel) {
    return texel.xyz * 2.0 - 1.0;
}

float3 SampleVolumeLightmapSkyBentNormal(VolumeLightmapLocation location) {
    return DecodeVolumeSkyBentNormal(SampleVolumeLightmapLayer(location, VolumeLightmapSkyLayer));
}
