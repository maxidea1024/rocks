// 보이는 cluster의 brick 하나를 화면에 놓는다(Docs/Design/Polyte 10.6.3절). 소프트웨어와 하드웨어 래스터가 함께 쓴다.
#pragma once

#include "/Engine/Private/Polyte/PolyteRaster.rsh"
#include "/Engine/Private/Polyte/PolyteVoxel.rsh"

// brick이 덮는 화면의 사각형이다(ndc). 가까운 평면에 걸친 brick은 화면 전체다.
struct PolyteBrickBounds {
    float2 low;
    float2 high;
    // 가장 가까운 자리의 device Z다. 음수면 brick 전체가 먼 평면 뒤다.
    float nearestDevice;
};

// 픽셀 중심의 ndc다(위가 +y).
float2 PolytePixelNdc(uint2 pixel, float2 size) {
    const float2 unit = (float2(pixel) + 0.5) / size;
    return float2(unit.x * 2.0 - 1.0, 1.0 - unit.y * 2.0);
}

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
    const PolyteSkinPose pose = LoadPolyteSkinPose(polyteScene, polyteSkin, draw.row, cluster);
    const bool moves = pose.current != 0u;
    PolyteSkinMatrix bone = (PolyteSkinMatrix)0;
    if (moves) {
        bone = LoadPolyteSkinMatrix(polytePages, polyteSkin, cluster, index, pose.current);
    }

    const PolyteBrickPlacement placement =
        PlacePolyteBrick(brick, voxelSize, LoadPolyteDeform(draw.row, false), moves, bone);
    return ProjectPolyteBrick(placement, LoadPolyteTransform(draw), projection);
}

PolyteBrickBounds BoundPolyteBrick(PolyteBrick brick, PolyteBrickFrame frame, PolyteBrickProjection projection) {
    PolyteBrickBounds bounds;
    bounds.low = PolyteBrickFar.xx;
    bounds.high = -PolyteBrickFar.xx;
    float closest = PolyteBrickFar;
    [unroll]
    for (uint corner = 0u; corner < 8u; ++corner) {
        const float3 side = float3(uint3(corner, corner >> 1u, corner >> 2u) & 1u) - 0.5;
        const float3 offset = mul(side * float3(brick.size), frame.axes);
        const float w = projection.isOrthographic ? 1.0 : max(frame.center.z + offset.z, 1.0e-6);
        const float2 ndc = (frame.center.xy + offset.xy) / w;
        bounds.low = min(bounds.low, ndc);
        bounds.high = max(bounds.high, ndc);
        closest = min(closest, offset.z);
    }

    if (!projection.isOrthographic && closest <= frame.nearest) {
        bounds.low = -1.0.xx;
        bounds.high = 1.0.xx;
    }

    bounds.nearestDevice = PolyteBrickDeviceDepth(frame, projection, max(closest, frame.nearest));
    return bounds;
}
