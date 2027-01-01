// 보이는 cluster의 brick 하나를 화면에 놓는다(Docs/Design/Polyte 10.6.3절). 소프트웨어와 하드웨어 래스터가 함께 쓴다.
#pragma once

#include "/Engine/Private/Polyte/PolyteRaster.rsh"
#include "/Engine/Private/Polyte/PolyteBrickQuad.rsh"

// view는 view 번호다.
PolyteBrickProjection LoadPolyteBrickProjection(uint view) {
    const uint row = view * PolyteViewFloat4Count;
    const uint flags = (uint)polyteViews[row + PolyteViewForward].w;
    PolyteBrickProjection projection;
    projection.isOrthographic = (flags & PolyteViewOrtho) != 0u;
    projection.nearClip = (flags & PolyteViewNoNearClip) == 0u;
    projection.nearPlane = polyteViews[row + PolyteViewCameraHigh].w;
    projection.depthTerms = polyteViews[row + PolyteViewProjection].xy;
    return projection;
}

// 가림의 잡음이 쓰는 프레임이다.
uint LoadPolyteNoiseFrame(uint view) {
    return (uint)polyteViews[view * PolyteViewFloat4Count + PolyteViewMips].w;
}

PolyteBrickFrame LoadPolyteBrickFrame(PolyteDrawCluster draw, PolyteCluster cluster, PolyteBrick brick, uint index,
                                      float voxelSize, PolyteBrickProjection projection) {
    const PolytePose pose =
        LoadPolytePose(polyteScene, polyteSkin, polyteAttachments, draw.row, draw.attachment, cluster, false);
    const PolyteBrickPlacement placement = LoadPolyteBrickPlacement(polytePages, polyteSkin, cluster, brick, index,
                                                                    voxelSize, draw.row, pose, false);
    return ProjectPolyteBrick(placement, LoadPolyteTransform(draw), projection);
}
