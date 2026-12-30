// 볼륨 라이트맵 텍스처 두 장에 벽돌을 쓰는 CS가 같이 쓰는 배치다(Docs/Design/Renderer 30.6.10절
// RS7e4). C++ 짝은 Renderer/VolumeLightmapLayout.h다.
//
// 쌓은 텍스처(rgba8)는 z로 벽돌 층 일곱(SH 여섯, bent normal과 알파의 directional 그림자)을 쌓고 그 뒤에
// 합친 색인을 둔다. ambient 텍스처의 크기는 층 하나와 같다. 벽돌 자리는 x, y, z 순이다.
//
// 쓰는 쪽은 파라미터 구조체에 volumeLightmapStackTarget, volumeLightmapAmbientTarget(r11g11b10f),
// volumeLightmapAmbientHalfTarget(rgba16f)을 두고, 퍼뮤테이션 VOLUME_LIGHTMAP_AMBIENT_FORMAT으로 ambient
// 텍스처의 형식을 고른다(C++ VolumeLightmapAmbientFormat). 고르지 않은 대상은 읽지도 쓰지도 않는다.
//
// 사용 예:
//   #include "/Engine/Private/StaticLighting/VolumeLightmapTargets.rsh"
//   const uint3 origin = VolumeLightmapBrickOrigin(slot, bricksXY, paddedSize);
//   StoreVolumeLightmapAmbient(origin + texel, ambient);
//   StoreVolumeLightmapLayer(origin + texel, layerDepth, layer, value);
#pragma once

// 쌓은 벽돌 층의 수다(C++ VolumeLightmapStackLayers).
static const uint VolumeLightmapStackLayers = 7u;

// 자리 slot의 벽돌이 시작하는 층 안 texel이다. bricksXY는 가로와 세로의 벽돌 수다.
uint3 VolumeLightmapBrickOrigin(uint slot, uint2 bricksXY, uint paddedSize) {
    const uint row = slot / bricksXY.x;
    return uint3(slot % bricksXY.x, row % bricksXY.y, row / bricksXY.y) * paddedSize;
}

// 벽돌 안의 선형 texel 번호의 좌표다(x가 가장 빠르다).
uint3 VolumeLightmapBrickTexel(uint index, uint paddedSize) {
    const uint row = index / paddedSize;
    return uint3(index % paddedSize, row % paddedSize, row / paddedSize);
}

void StoreVolumeLightmapAmbient(uint3 texel, float3 ambient) {
#if VOLUME_LIGHTMAP_AMBIENT_FORMAT == 0
    volumeLightmapAmbientTarget[texel] = ambient;
#elif VOLUME_LIGHTMAP_AMBIENT_FORMAT == 1
    volumeLightmapAmbientHalfTarget[texel] = float4(ambient, 0.0);
#else
#error "VOLUME_LIGHTMAP_AMBIENT_FORMAT must be 0 (R11G11B10) or 1 (RGBA16F)"
#endif
}

void StoreVolumeLightmapLayer(uint3 texel, uint layerDepth, uint layer, float4 value) {
    volumeLightmapStackTarget[uint3(texel.xy, texel.z + layer * layerDepth)] = value;
}
