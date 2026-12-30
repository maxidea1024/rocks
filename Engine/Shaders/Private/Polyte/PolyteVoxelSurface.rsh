// 보이는 voxel의 픽셀에서 표면의 자리와 voxel을 되찾는다(Docs/Design/Polyte 10.7절). 셰이딩과 velocity가 함께 쓴다.
// PolyteVoxel.rsh의 조건대로 파라미터 묶음을 먼저 include한다.
//
// 사용 예:
//   const PolyteBrickProjection projection = MakePolyteBrickProjection(transform.toClip);
//   const PolyteBrickFrame frame = ProjectPolyteBrick(placement, transform, projection);
//   const float3 place = FindPolyteBrickPlace(frame, projection, ndc, depth);
//   const float3 local = PolytePlacedPosition(placement, place);
#pragma once

#include "/Engine/Private/Polyte/PolyteVoxel.rsh"

// translated world → clip 행렬에서 광선이 쓰는 투영 값을 되찾는다. translated world의 원점은 카메라다. 가까운 평면은
// device Z가 1인 곳이다.
PolyteBrickProjection MakePolyteBrickProjection(float4x4 toClip) {
    const float3 forward = float3(toClip[0].w, toClip[1].w, toClip[2].w);
    const float3 depthAxis = float3(toClip[0].z, toClip[1].z, toClip[2].z);
    const float squared = dot(forward, forward);
    PolyteBrickProjection projection;
    projection.isOrthographic = squared == 0.0;
    projection.nearClip = true;
    if (projection.isOrthographic) {
        // 멀수록 device Z가 작다.
        projection.depthTerms = float2(-length(depthAxis), toClip[3].z);
        projection.nearPlane = 0.0;
    } else {
        projection.depthTerms.x = dot(depthAxis, forward) / squared;
        projection.depthTerms.y = toClip[3].z - projection.depthTerms.x * toClip[3].w;
        projection.nearPlane = projection.depthTerms.y / (1.0 - projection.depthTerms.x);
    }

    return projection;
}

// device Z가 device인 픽셀의 자리다. 좌표는 brick 가운데가 원점이고 voxel 한 변이 1이다. ndc는 픽셀 중심의 clip x, y ÷
// w다.
float3 FindPolyteBrickPlace(PolyteBrickFrame frame, PolyteBrickProjection projection, float2 ndc, float device) {
    const float2 terms = projection.depthTerms;
    const float w = projection.isOrthographic ? 1.0 : terms.y / (device - terms.x);
    const float depth = projection.isOrthographic ? (device - frame.center.z) / terms.x : w - frame.center.z;
    return PolyteBrickVoxels(frame, float3(ndc * w - frame.center.xy, depth));
}

// brick 안의 자리 place의 인스턴스 local 위치다.
float3 PolytePlacedPosition(PolyteBrickPlacement placement, float3 place) {
    return placement.center + mul(place, placement.axes);
}

// 본으로 움직이거나 휘기 전의 위치다(메시 공간).
float3 PolyteUnplacedPosition(PolyteBrick brick, float voxelSize, float3 place) {
    return (float3(brick.first) + float3(brick.size) * 0.5 + place) * voxelSize;
}

// place가 든 칸의 voxel 번호다. 깊이는 칸 구간의 가운데라 보통은 그 칸이 찼다. 반올림으로 옆의 빈 칸이 나오면 래스터와 같은
// 광선을 다시 걷는다. brickIndex, pixel, frameIndex, clusterPlace는 래스터가 쓴 값과 같아야 한다.
uint FindPolyteSurfaceVoxel(ByteAddressBuffer pages, PolyteVoxelCluster voxels, PolyteBrick brick,
                            PolyteBrickFrame frame, PolyteBrickProjection projection, float2 ndc, float3 place,
                            uint brickIndex, uint2 pixel, uint frameIndex, uint clusterPlace) {
    const int3 at = clamp(int3(floor(place + float3(brick.size) * 0.5)), int3(0, 0, 0), int3(brick.size) - 1);
    uint cell = uint(at.x + at.y * 4 + at.z * 16);
    uint voxel = brick.firstVoxel;
    bool found = IsPolyteCellFilled(brick, cell);
    [branch]
    if (!found) {
        const PolyteBrickHit hit =
            TracePolyteBrick(pages, voxels, brick, MakePolyteBrickRay(frame, projection, ndc), frame.nearest,
                             brickIndex, pixel, frameIndex, clusterPlace);
        found = hit.found;
        cell = hit.cell;
    }

    if (found) {
        voxel = PolyteCellVoxel(brick, cell);
    }

    return voxel;
}
