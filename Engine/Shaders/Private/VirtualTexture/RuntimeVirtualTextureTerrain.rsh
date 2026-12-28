// 런타임 가상 텍스처의 페이지에 그리는 지형의 높이를 픽셀에서 읽는다(Docs/Design/VirtualTexture 6.4절, UE
// LandscapeVertexFactory.ush의 VF_LANDSCAPE_VIRTUAL_TEXTURE_QUAD). RuntimeVirtualTexturePass.rsf가 Terrain 정점 입력일
// 때 include한다. 가장 거친 격자를 그리고 여기서 표면을 heightmap의 높이로 옮긴다. 지형과 볼륨의 위쪽이 나란할
// 때만 쓰므로(CanReadTerrainHeightPerPixel) 옮겨도 화면의 자리는 같다.
#pragma once

// 페이지 texel 하나가 덮는 heightmap texel의 제곱이 이보다 작으면 삼각형으로 보간한다(UE와 같다). heightmap texel
// 하나가 페이지 texel 약 셋보다 넓은 때다.
static const float RuntimeVirtualTextureTriangleTexelsSquared = 0.125;

bool RuntimeVirtualTextureReadsTerrainHeight() {
    return (MeshDraw.instanceListOffset & (TerrainFixedLodPixelBilinear | TerrainFixedLodPixelTriangle)) != 0u;
}

float RuntimeVirtualTextureLoadTerrainHeight(int2 texel) {
    return TerrainDecodeHeight(TerrainHeightmap.Load(int3(texel, 0)).xy);
}

// 화면의 LOD 0 메시와 같은 두 삼각형으로 보간한다. 대각선은 (0, 0)–(1, 1)이다(공유 index 버퍼와 같다). first는
// subsection의 첫 texel, last는 마지막 칸이 시작하는 texel이다.
float RuntimeVirtualTextureTriangleHeight(float2 texel, float2 first, float2 last) {
    const float2 position = texel - 0.5;
    const float2 cell = clamp(floor(position), first, last);
    const float2 inside = saturate(position - cell);
    const int2 corner = int2(cell);
    const float height00 = RuntimeVirtualTextureLoadTerrainHeight(corner);
    const float height11 = RuntimeVirtualTextureLoadTerrainHeight(corner + int2(1, 1));
    // 픽셀이 든 삼각형의 셋째 꼭짓점이다. 두 변을 따라 (0, 0) → 셋째 → (1, 1)로 간다.
    const int2 side = inside.x > inside.y ? int2(1, 0) : int2(0, 1);
    const float heightSide = RuntimeVirtualTextureLoadTerrainHeight(corner + side);
    return height00 + (heightSide - height00) * max(inside.x, inside.y) +
           (height11 - heightSide) * min(inside.x, inside.y);
}

// heightmap UV 자리의 local 높이다. 미분을 쓰므로 흐름이 갈리지 않은 곳에서 부른다.
float RuntimeVirtualTextureTerrainHeight(TerrainRecord record, float2 heightmapUv) {
    const float2 size = TerrainRecordLoad(TerrainRecordHeightmapSizeFloat4).xy;
    const float vertices = record.subsectionSize.x;
    const float2 texel = heightmapUv * size;
    const float2 texelX = ddx(texel);
    const float2 texelY = ddy(texel);
    const float texelsSquared = max(dot(texelX, texelX), dot(texelY, texelY));
    const float2 first = floor(texel / vertices) * vertices;
    // 올라온 heightmap의 가장 자세한 mip이 아니면 texel 번호가 다르다.
    const float missingMips = record.lod.z;
    float height = 0.0;
    if ((MeshDraw.instanceListOffset & TerrainFixedLodPixelTriangle) != 0u && missingMips <= 0.0 &&
        texelsSquared < RuntimeVirtualTextureTriangleTexelsSquared) {
        height = RuntimeVirtualTextureTriangleHeight(texel, first, first + vertices - 2.0);
    } else {
        // 고른 mip의 texel 반 칸만큼 안으로 좁혀 heightmap의 옆 subsection이 섞이지 않게 한다.
        const float mip = clamp(0.5 * log2(max(texelsSquared, 1.0e-12)), missingMips, log2(vertices));
        const float margin = min(0.5 * exp2(ceil(mip)), 0.5 * vertices);
        const float2 inside = clamp(texel, first + margin, first + vertices - margin);
        const float4 sampled =
            TerrainHeightmap.SampleLevel(TerrainHeightmapSampler, inside / size, mip - missingMips);
        height = TerrainDecodeHeight(sampled.xy);
    }

    return height;
}

// 픽셀의 표면을 heightmap의 높이로 옮긴다. 정점의 깊이는 볼륨 안의 값으로 두었으므로 옮긴 자리가 볼륨 밖이면 여기서
// 버린다. 메시로 그릴 때와 같은 자리가 잘린다.
void RuntimeVirtualTextureMoveTerrain(inout VertexInputVaryings varyings) {
    // 그리기 상수라 픽셀마다 갈리지 않는다.
    if (!RuntimeVirtualTextureReadsTerrainHeight()) {
        return;
    }

    const float height =
        RuntimeVirtualTextureTerrainHeight(LoadTerrainRecord(), varyings.weightHeightTexCoords.zw);
    const GpuSceneInstance instance = LoadGpuSceneInstance(VertexInputGetInstanceIndex(varyings));
    const float3 local = MaterialPassTranslatedWorldPositionToLocal(instance, varyings.translatedWorldPosition);
    const float3 offset = GpuSceneLocalToWorldLinear(instance)[2] * (height - local.z);
    varyings.translatedWorldPosition += offset;
#if MATERIAL_USES_WPO
    varyings.translatedWorldPositionNoOffsets += offset;
#endif
    const float4 clipPosition = MeshPassClipPosition(varyings.translatedWorldPosition);
    varyings.position.z = clipPosition.z / clipPosition.w;
    clip(min(varyings.position.z, 1.0 - varyings.position.z));
}
