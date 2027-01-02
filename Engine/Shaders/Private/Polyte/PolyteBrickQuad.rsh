// Polyte voxel의 brick 하나를 화면 사각형으로 그릴 때 쓰는 함수다(Docs/Design/Polyte 10.6.3절). 정점 셰이더가 brick을 화면에
// 놓아 값을 싸고, 픽셀 셰이더가 풀어 픽셀 광선으로 맞은 칸을 찾는다. visibility buffer의 하드웨어 래스터와 깊이만 그리는
// pass가 함께 쓴다.
//
// 사용 예(정점):
//   const PolyteBrickBounds bounds = BoundPolyteBrick(brick, frame, projection);
//   const float2 ndc = PolyteBrickQuadCorner(bounds, 2.0 / size, vertexId);
//   varyings.brick = PackPolyteBrick(frame, brick, voxels.hasCoverage, index);
// 사용 예(픽셀):
//   const PolyteBrickHit hit = TracePackedPolyteBrick(varyings.brick, projection, ndc, pixel, frameIndex, place);
#pragma once

#include "/Engine/Private/Polyte/PolyteVoxel.rsh"
#include "/Engine/Shared/PolyteVisibilityLayout.h"

// brick이 덮는 화면의 사각형이다(ndc). 가까운 평면에 걸친 brick은 화면 전체다.
struct PolyteBrickBounds {
    float2 low;
    float2 high;
    // 가장 가까운 자리다. 가운데에서 센 view 깊이이고 가까운 평면보다 앞이 아니다.
    float nearest;
};

// 픽셀 중심의 ndc다(위가 +y).
float2 PolytePixelNdc(uint2 pixel, float2 size) {
    const float2 unit = (float2(pixel) + 0.5) / size;
    return float2(unit.x * 2.0 - 1.0, 1.0 - unit.y * 2.0);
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

    bounds.nearest = max(closest, frame.nearest);
    return bounds;
}

// 사각형의 모서리다. pixel은 픽셀 하나의 ndc 크기다. 비면 안쪽이 없는 사각형이 된다.
float2 PolyteBrickQuadCorner(PolyteBrickBounds bounds, float2 pixel, uint vertexId) {
    // 고정소수점 반올림으로 광선이 스치는 픽셀이 빠지지 않게 한 픽셀 부풀린다.
    const float2 low = max(bounds.low - pixel, -1.0.xx);
    const float2 high = max(min(bounds.high + pixel, 1.0.xx), low);
    // 삼각형 둘의 모서리다: 0, 1, 2와 2, 1, 3.
    const uint side = (0xDA4u >> (vertexId % PolyteBrickDrawVertices * 2u)) & 3u;
    return float2((side & 1u) != 0u ? high.x : low.x, (side & 2u) != 0u ? high.y : low.y);
}

// 정점 셰이더가 픽셀 셰이더에 넘기는 brick이다.
struct PolytePackedBrick {
    // PolyteBrickFrame의 inverse(행마다 하나)와 center다.
    nointerpolation float4 frame0 : TEXCOORD0;
    nointerpolation float4 frame1 : TEXCOORD1;
    nointerpolation float4 frame2 : TEXCOORD2;
    // PolyteBrickFrame::nearest, 가림이 있는 cluster인가(1), voxel 하나가 차지하는 view 깊이다.
    nointerpolation float3 reach : TEXCOORD3;
    // 부르는 쪽의 word(아래 PolyteVisibilityTriangleBits bit는 brick 번호), 채운 칸, 축마다의 칸 수 − 1(2 bit씩)과 첫
    // voxel(6)이다.
    nointerpolation uint4 brick : TEXCOORD4;
};

static const uint PolytePackedSizeBits = 2u;
static const uint PolytePackedVoxelShift = 6u;

PolytePackedBrick PackPolyteBrick(PolyteBrickFrame frame, PolyteBrick brick, bool hasCoverage, uint word) {
    const uint3 size = brick.size - 1u;
    PolytePackedBrick packed;
    packed.frame0 = float4(frame.inverse[0], frame.center.x);
    packed.frame1 = float4(frame.inverse[1], frame.center.y);
    packed.frame2 = float4(frame.inverse[2], frame.center.z);
    packed.reach = float3(frame.nearest, hasCoverage ? 1.0 : 0.0,
                          abs(frame.axes[0].z) + abs(frame.axes[1].z) + abs(frame.axes[2].z));
    packed.brick = uint4(word, brick.mask,
                         size.x | (size.y << PolytePackedSizeBits) | (size.z << (PolytePackedSizeBits * 2u)) |
                             (brick.firstVoxel << PolytePackedVoxelShift));
    return packed;
}

// 놓은 자리다. axes는 싣지 않으므로 0이다.
PolyteBrickFrame UnpackPolyteBrickFrame(PolytePackedBrick packed) {
    PolyteBrickFrame frame = (PolyteBrickFrame)0;
    frame.isSolid = true;
    frame.center = float3(packed.frame0.w, packed.frame1.w, packed.frame2.w);
    frame.inverse = float3x3(packed.frame0.xyz, packed.frame1.xyz, packed.frame2.xyz);
    frame.nearest = packed.reach.x;
    return frame;
}

// 채운 칸과 크기다. first는 싣지 않으므로 0이다.
PolyteBrick UnpackPolyteBrick(PolytePackedBrick packed) {
    PolyteBrick brick;
    brick.mask = packed.brick.yz;
    brick.first = int3(0, 0, 0);
    brick.size = (uint3(packed.brick.w, packed.brick.w >> PolytePackedSizeBits,
                        packed.brick.w >> (PolytePackedSizeBits * 2u)) &
                  ((1u << PolytePackedSizeBits) - 1u)) +
                 1u;
    brick.firstVoxel = packed.brick.w >> PolytePackedVoxelShift;
    return brick;
}

// 이 픽셀의 광선이 처음 맞는 칸이다. ndc는 픽셀 중심의 clip x, y ÷ w, place는 cluster의 자리다. pixel과 frameIndex는 가림의
// 잡음에 쓴다.
PolyteBrickHit TracePackedPolyteBrick(PolytePackedBrick packed, PolyteBrickProjection projection, float2 ndc,
                                      uint2 pixel, uint frameIndex, uint place) {
    const PolyteBrickFrame frame = UnpackPolyteBrickFrame(packed);
    const PolyteBrick brick = UnpackPolyteBrick(packed);
    PolyteVoxelCluster voxels = (PolyteVoxelCluster)0;
    [branch]
    if (packed.reach.y != 0.0) {
        voxels = LoadPolyteVoxelCluster(polytePages, place, LoadPolyteCluster(polytePages, place));
    }

    return TracePolyteBrick(polytePages, voxels, brick, MakePolyteBrickRay(frame, projection, ndc), frame.nearest,
                            packed.brick.x & PolyteVisibilityTriangleMask, pixel, frameIndex, place);
}
