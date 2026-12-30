// 깊이만 그리는 view의 voxel 칸이 함께 쓰는 정점 읽기다(Docs/Design/Polyte 10.6.5절). 삼각형의 짝은 PolyteListCorner.rsh이고
// 먼저 include할 것과 그리기의 뜻도 그것과 같다. 정점은 cluster마다 PolyteVoxelDrawVertices개다.
//
// root 상수 PolyteListDraw의 polyteListDrawControl.yz가 그릴 자리의 가로와 세로(픽셀)다.
#pragma once

#include "/Engine/Private/Polyte/PolyteBrickQuad.rsh"
#include "/Engine/Private/Polyte/PolyteDrawCluster.rsh"
#include "/Engine/Private/Polyte/PolyteInstance.rsh"
#include "/Engine/Shared/PolyteShadingLayout.h"

struct PolyteListBrickVaryings {
    PolytePackedBrick brick;
    // cluster의 자리, GPU Scene 행, 섹션 번호와 그 상태(PolyteSections)다.
    nointerpolation uint4 source : TEXCOORD5;
    // 이 픽셀의 clip x, y ÷ w다.
    noperspective float2 ndc : TEXCOORD6;
};

struct PolyteListBrick {
    // 그릴 것이 없으면 거짓이고, 나머지 값은 0이다.
    bool visible;
    // brick의 가장 가까운 자리다(PolyteBrickBounds::nearest).
    float nearest;
    PolyteBrickFrame frame;
    PolyteListBrickVaryings varyings;
};

// toClip은 이 pass가 그리는 translated world → clip 행렬이고 projection은 그 투영이다.
PolyteListBrick LoadPolyteListBrick(uint vertexId, uint instanceId, float4x4 toClip,
                                    PolyteBrickProjection projection) {
    const uint3 control = PolyteListDraw.polyteListDrawControl.xyz;
    const uint first = polyteBinStateRead.Load((control.x * PolyteBinStateWords + PolyteBinStateStart) * 4u);
    const PolyteDrawCluster draw = LoadPolyteDrawCluster(polyteBinStateRead.Load((first + instanceId) * 4u));
    const PolyteCluster cluster = LoadPolyteCluster(polytePages, draw.place);
    const uint index = vertexId / PolyteBrickDrawVertices;
    PolyteListBrick result = (PolyteListBrick)0;
    if (index < cluster.brickCount) {
        const uint section = LoadPolyteSection(polytePages, cluster, index);
        const uint state = PolyteSectionState(draw.row, section);
        const PolyteVoxelCluster voxels = LoadPolyteVoxelCluster(polytePages, draw.place, cluster);
        const PolyteBrick brick = LoadPolyteBrick(polytePages, cluster, index);
        const PolytePose pose =
            LoadPolytePose(polyteScene, polyteSkin, polyteAttachments, draw.row, draw.attachment, cluster, false);
        const PolyteBrickPlacement placement = LoadPolyteBrickPlacement(
            polytePages, polyteSkin, cluster, brick, index, voxels.size, draw.row, pose, false);
        const PolyteTransform transform =
            MakePolyteTransform(draw.row, GpuSceneCurrentPositionFloat4, GpuSceneCurrentMatrixFloat4,
                                cameraPositionHigh, cameraPositionLow, toClip);
        result.frame = ProjectPolyteBrick(placement, transform, projection);
        const PolyteBrickBounds bounds = BoundPolyteBrick(brick, result.frame, projection);
        result.visible = result.frame.isSolid && (state & PolyteSectionHidden) == 0u;
        result.nearest = bounds.nearest;
        result.varyings.brick = PackPolyteBrick(result.frame, brick, voxels.hasCoverage, index);
        result.varyings.source = uint4(draw.place, draw.row, section, state);
        result.varyings.ndc = PolyteBrickQuadCorner(bounds, 2.0 / float2(control.yz), vertexId);
    }

    return result;
}

// 가림의 잡음은 움직이지 않는다: 그림자는 여러 프레임 남고, 집기와 선택은 프레임을 섞지 않는다.
PolyteBrickHit TracePolyteListBrick(PolyteListBrickVaryings varyings, PolyteBrickProjection projection, float2 pixel) {
    return TracePackedPolyteBrick(varyings.brick, projection, varyings.ndc, uint2(pixel), 0u, varyings.source.x);
}
