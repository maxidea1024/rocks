// 보이는 voxel cluster의 brick을 화면 사각형으로 그리는 정점과 픽셀 계산이다(Docs/Design/Polyte 10.6.3절). 하드웨어 래스터와
// 겹쳐 그리기 시각화가 함께 쓴다.
#pragma once

#include "/Engine/Private/Polyte/PolyteRasterBrick.rsh"

struct PolyteVoxelVaryings {
    // word는 visibility buffer에 적을 값이다.
    PolytePackedBrick brick;
    // view 번호와 cluster 자리다.
    nointerpolation uint2 source : TEXCOORD5;
};

struct PolyteVoxelCorner {
    // 그릴 것이 없으면 NaN이다.
    float4 position;
    PolyteVoxelVaryings varyings;
};

// brick의 섹션을 그리는가다.
bool IsPolyteBrickShown(PolyteDrawCluster draw, PolyteCluster cluster, uint index) {
    const uint section = LoadPolyteSection(polytePages, cluster, index);
    return (PolyteSectionState(draw.row, draw.flags, section) & PolyteSectionHidden) == 0u;
}

// visible은 보이는 목록의 자리이고 vertexId는 PolyteVoxelDrawVertices 미만이다. 삼각형 cluster는 그리지 않는다.
PolyteVoxelCorner LoadPolyteVoxelCorner(uint visible, uint vertexId) {
    const PolyteDrawCluster draw = LoadPolyteDrawCluster(visible);
    const PolyteCluster cluster = LoadPolyteCluster(polytePages, draw.place);
    const uint index = vertexId / PolyteBrickDrawVertices;
    PolyteVoxelCorner corner = (PolyteVoxelCorner)0;
    corner.position = asfloat(0x7FC00000u).xxxx;
    if (index < cluster.brickCount && IsPolyteBrickShown(draw, cluster, index)) {
        const PolyteVoxelCluster voxels = LoadPolyteVoxelCluster(polytePages, draw.place, cluster);
        const PolyteBrick brick = LoadPolyteBrick(polytePages, cluster, index);
        const PolyteBrickProjection projection = LoadPolyteBrickProjection(draw.view);
        const PolyteBrickFrame frame = LoadPolyteBrickFrame(draw, cluster, brick, index, voxels.size, projection);
        const PolyteBrickBounds bounds = BoundPolyteBrick(brick, frame, projection);
        const float device = PolyteBrickDeviceDepth(frame, projection, bounds.nearest);
        if (frame.isSolid && device >= 0.0) {
            corner.position = float4(
                PolyteBrickQuadCorner(bounds, 2.0 / float2(PolyteRaster.polyteRasterSize.xy), vertexId), device, 1.0);
        }

        corner.varyings.brick = PackPolyteBrick(frame, brick, voxels.hasCoverage, PolyteSurfaceCode(visible, index));
        corner.varyings.source = uint2(draw.view, draw.place);
    }

    return corner;
}

// 픽셀이 맞은 칸의 장치 깊이다. 맞은 것이 없거나 원평면 밖이면 음수다. pixel은 view 사각형 안의 자리다.
float TracePolyteVoxelCorner(PolyteVoxelVaryings varyings, uint2 pixel) {
    const PolyteBrickProjection projection = LoadPolyteBrickProjection(varyings.source.x);
    const PolyteBrickHit hit = TracePackedPolyteBrick(
        varyings.brick, projection, PolytePixelNdc(pixel, float2(PolyteRaster.polyteRasterSize.xy)), pixel,
        LoadPolyteNoiseFrame(varyings.source.x), varyings.source.y);
    return hit.found ? PolyteBrickDeviceDepth(UnpackPolyteBrickFrame(varyings.brick), projection, hit.depth) : -1.0;
}
