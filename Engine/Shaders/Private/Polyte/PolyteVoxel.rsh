// Polyte voxel cluster의 brick을 읽고, 픽셀 광선이 처음 맞는 칸을 찾는다(Docs/Design/Polyte 10.6.3절). C++의
// Renderer/Private/PolyteBrickReference.h와 같은 답을 낸다. 소프트웨어 래스터, 하드웨어 래스터, 깊이만 그리는 view가 함께
// 쓴다.
//
// polyteScene과 polyteInstanceCustomData를 선언하는 파라미터 묶음을 먼저 include한다.
//
// 사용 예:
//   const PolyteVoxelCluster voxels = LoadPolyteVoxelCluster(polytePages, draw.place, cluster);
//   const PolyteBrick brick = LoadPolyteBrick(polytePages, cluster, index);
//   const PolyteBrickPlacement placement = PlacePolyteBrick(brick, voxels.size, deform, moves, bone);
//   const PolyteBrickFrame frame = ProjectPolyteBrick(placement, transform, projection);
//   const PolyteBrickRay ray = MakePolyteBrickRay(frame, projection, ndc);
#pragma once

#include "/Engine/Private/Polyte/PolyteAttributes.rsh"
#include "/Engine/Private/Polyte/PolyteDeform.rsh"
#include "/Engine/Private/Polyte/PolytePage.rsh"
#include "/Engine/Private/Polyte/PolytePose.rsh"
#include "/Engine/Private/Polyte/PolyteTransform.rsh"

static const uint PolyteBrickCells = 64u;
// 한 광선이 4 × 4 × 4 상자에서 지나는 칸 수의 상한이다.
static const uint PolyteBrickMaxSteps = 10u;
// brick을 지나는 구간의 양 끝을 이만큼(voxel) 줄인다. 상자 면 위의 점은 반올림으로 밖의 칸이 될 수 있다.
static const float PolyteBrickMargin = 0.04;
static const float PolyteBrickFar = 1.0e30;
// 저장한 비율이 뜻하는 가장 큰 값이다(C++ PolyteSggx의 MaxRoughness).
static const float PolyteMaxVoxelRoughness = 1.0e4;

// cluster의 voxel이 함께 쓰는 값이다.
struct PolyteVoxelCluster {
    // voxel 한 변(cm)이다.
    float size;
    // 거짓이면 모든 칸이 다 가린다.
    bool hasCoverage;
    // 거짓이면 정점 법선이 그대로 voxel의 법선이다.
    bool hasRoughness;
    PolyteAttributeLayout attributes;
};

struct PolyteBrick {
    // 채운 칸(칸 번호는 x + 4·y + 16·z)이다.
    uint2 mask;
    // 첫 칸의 자리(메시 공간의 voxel 칸)와 축마다의 칸 수다.
    int3 first;
    uint3 size;
    uint firstVoxel;
};

// brick을 놓는 affine 변환이다. 가운데와, voxel 축마다 한 칸의 변화(행)이고 인스턴스 local cm다.
struct PolyteBrickPlacement {
    float3 center;
    float3x3 axes;
};

// 투영이 광선에 쓰는 값이다. 깊이는 원근이면 M22 + M32 ÷ 거리, 직교면 M22 × 거리 + M32다.
struct PolyteBrickProjection {
    bool isOrthographic;
    // 거짓이면 가까운 평면으로 자르지 않는다(직교만).
    bool nearClip;
    float nearPlane;
    float2 depthTerms;
};

// 화면에 놓은 brick이다. 광선의 좌표는 brick 가운데가 원점이고 voxel 한 변이 1이다.
struct PolyteBrickFrame {
    // 거짓이면 부피가 없어 그리지 않는다.
    bool isSolid;
    // 가운데의 clip x, y와, 원근이면 view 깊이, 직교면 device Z다.
    float3 center;
    // voxel 축마다(행) clip x, y와 view 깊이의 변화다.
    float3x3 axes;
    // (clip x, clip y, view 깊이)의 차이를 voxel로 되돌리는 행렬의 열이다(행마다 하나).
    float3x3 inverse;
    // 가운데에서 센 가까운 평면이다.
    float nearest;
};

// 점 = origin + direction × (view 깊이 − 가운데의 view 깊이)다.
struct PolyteBrickRay {
    float3 origin;
    float3 direction;
};

struct PolyteBrickHit {
    bool found;
    uint cell;
    // 가운데에서 센 view 깊이다.
    float depth;
};

PolyteVoxelCluster LoadPolyteVoxelCluster(ByteAddressBuffer pages, uint place, PolyteCluster cluster) {
    const uint header =
        cluster.page + (PolytePageHeaderWords + (place & PolytePlaceClusterBits) * PolyteClusterWords) * 4u;
    PolyteVoxelCluster voxels;
    voxels.size = asfloat(pages.Load(cluster.page + cluster.positionPlace * 4u));
    const uint shape = pages.Load(header + PolyteClusterVertexWord * 4u);
    voxels.hasCoverage = (shape & PolyteVoxelCoverage) != 0u;
    voxels.hasRoughness = (shape & PolyteVoxelRoughness) != 0u;
    voxels.attributes = LoadPolyteAttributeLayout(pages, place);
    return voxels;
}

// index는 cluster.brickCount보다 작아야 한다.
PolyteBrick LoadPolyteBrick(ByteAddressBuffer pages, PolyteCluster cluster, uint index) {
    const uint place = cluster.positionPlace + PolyteBrickHeaderWords + index * PolyteBrickWords;
    const uint4 words = pages.Load4(cluster.page + place * 4u);
    PolyteBrick brick;
    brick.mask = words.xy;
    brick.first = cluster.positionMin + int3(uint3(words.z & PolyteBrickPlaceMask, words.z >> PolyteBrickPlaceShift,
                                                   words.w & PolyteBrickPlaceMask));
    brick.size = ((uint3(words.w, words.w >> PolyteBrickSizeBits, words.w >> (PolyteBrickSizeBits * 2u)) >>
                   PolyteBrickSizeShift) &
                  PolyteBrickSizeMask) +
                 1u;
    brick.firstVoxel = words.w >> PolyteBrickFirstVoxelShift;
    return brick;
}

bool IsPolyteCellFilled(PolyteBrick brick, uint cell) {
    const uint word = cell < 32u ? brick.mask.x : brick.mask.y;
    return ((word >> (cell % 32u)) & 1u) != 0u;
}

// 채운 칸의 voxel 번호다. 앞에 채운 칸의 수만큼 뒤다.
uint PolyteCellVoxel(PolyteBrick brick, uint cell) {
    const uint before = PolyteBitMask(cell % 32u);
    const uint count = cell < 32u ? countbits(brick.mask.x & before)
                                  : countbits(brick.mask.x) + countbits(brick.mask.y & before);
    return brick.firstVoxel + count;
}

// 법선이 흩어진 모양의 비율이다(10.3.5절, C++ DecodeSggxRoughness). 0에 가까우면 축 둘레에 모였고, 크면 축에 수직으로
// 흩어졌다. hasRoughness가 거짓인 cluster에서는 부르지 않는다. 가림 앞에 있다.
float LoadPolyteVoxelRoughness(ByteAddressBuffer pages, PolyteVoxelCluster voxels, uint voxel) {
    const uint tail = voxels.hasCoverage ? 2u : 1u;
    uint bit = (voxel + 1u) * voxels.attributes.stride - tail * PolyteVoxelShapeBits;
    const float stored =
        float(TakePolyteAttributeBits(pages, voxels.attributes, bit, PolyteVoxelShapeBits)) * (1.0 / 255.0);
    return stored <= 0.5 ? 2.0 * stored : 0.5 / max(1.0 - stored, 0.5 / PolyteMaxVoxelRoughness);
}

// voxel이 가리는 비율이다(255가 전부). 속성의 끝에 있다.
uint LoadPolyteVoxelCoverage(ByteAddressBuffer pages, PolyteVoxelCluster voxels, uint voxel) {
    uint coverage = 255u;
    if (voxels.hasCoverage) {
        uint bit = (voxel + 1u) * voxels.attributes.stride - PolyteVoxelShapeBits;
        coverage = TakePolyteAttributeBits(pages, voxels.attributes, bit, PolyteVoxelShapeBits);
    }

    return coverage;
}

// 가림이 coverage인 칸을 광선이 맞는가다. cell은 brick 번호 × 64 + 칸 번호, frame은 view의 잡음 프레임이다. 칸마다 따로 뽑아야
// 겹친 칸의 투과가 곱해진다.
bool IsPolyteVoxelHit(uint2 pixel, uint frame, uint place, uint cell, uint coverage) {
    uint hash = pixel.x | (pixel.y << 16u);
    hash = (hash ^ place) * 0x9E3779B1u;
    hash ^= hash >> 15u;
    hash = (hash ^ (cell | (frame << 13u))) * 0x85EBCA77u;
    hash ^= hash >> 13u;
    hash *= 0xC2B2AE3Du;
    hash ^= hash >> 16u;
    return hash % 255u < coverage;
}

float3 PolyteSkinVector(PolyteSkinMatrix blend, float3 direction) {
    return float3(dot(direction, blend.column0.xyz), dot(direction, blend.column1.xyz),
                  dot(direction, blend.column2.xyz));
}

// brick을 본 하나나 붙임의 변환으로 옮기고(moves가 참일 때) 휘는 메시면 가운데의 단면으로 휜다. 진행 축은 brick의 양 끝이 놓이는 두 자리를
// 이으므로 이웃한 brick의 끝이 맞닿는다(C++ SplineMeshReference::PlaceAround).
PolyteBrickPlacement PlacePolyteBrick(PolyteBrick brick, float voxelSize, PolyteDeform deform, bool moves,
                                      PolyteSkinMatrix bone) {
    PolyteBrickPlacement placement;
    placement.center = (float3(brick.first) + float3(brick.size) * 0.5) * voxelSize;
    placement.axes = float3x3(voxelSize, 0.0, 0.0, 0.0, voxelSize, 0.0, 0.0, 0.0, voxelSize);
    if (moves) {
        placement.center = PolyteSkinPosition(bone, placement.center);
        placement.axes =
            float3x3(PolyteSkinVector(bone, placement.axes[0]), PolyteSkinVector(bone, placement.axes[1]),
                     PolyteSkinVector(bone, placement.axes[2]));
    }

    if (deform.bends) {
        const SplineMeshValues spline = deform.spline;
        const float3 extent = mul(float3(brick.size) * 0.5, abs(placement.axes));
        const float along = SplineMeshAxisValue(placement.center, spline.axis);
        // 진행 축으로 두께가 없는 brick도 나눌 수 있게 한다.
        const float reach = max(SplineMeshAxisValue(extent, spline.axis), voxelSize * 1.0e-3);
        const SplineMeshSlice middle = SplineMeshSliceAt(spline, SplineMeshRatio(spline, along));
        const float3 low = SplineMeshSliceAt(spline, SplineMeshRatio(spline, along - reach)).origin;
        const float3 high = SplineMeshSliceAt(spline, SplineMeshRatio(spline, along + reach)).origin;
        const float3 forward = (high - low) / (2.0 * reach);
        const float3x3 bent = float3x3(spline.axis == 0u ? forward : middle.axes[0] * middle.scale.x,
                                       spline.axis == 1u ? forward : middle.axes[1] * middle.scale.y,
                                       spline.axis == 2u ? forward : middle.axes[2] * middle.scale.z);
        const float3 inSlice =
            float3(spline.axis == 0u ? 0.0 : placement.center.x, spline.axis == 1u ? 0.0 : placement.center.y,
                   spline.axis == 2u ? 0.0 : placement.center.z);
        placement.center = (low + high) * 0.5 + mul(inSlice, bent);
        placement.axes = mul(placement.axes, bent);
    }

    return placement;
}

// 목록의 cluster에 든 brick을 인스턴스 local에 놓는다. deform과 pose는 cluster가 함께 쓰므로 brick마다 다시 읽지 않는다.
PolyteBrickPlacement PosePolyteBrick(ByteAddressBuffer pages, Buffer<float4> skin, PolyteCluster cluster,
                                     PolyteBrick brick, uint index, float voxelSize, PolyteDeform deform,
                                     PolytePose pose) {
    const bool moves = PolytePoseMoves(pose);
    PolyteSkinMatrix bone = (PolyteSkinMatrix)0;
    if (moves) {
        bone = LoadPolytePoseMatrix(pages, skin, cluster, index, pose);
    }

    return PlacePolyteBrick(brick, voxelSize, deform, moves, bone);
}

// PosePolyteBrick과 같고 곡선을 직접 읽는다. row는 GPU Scene 행, previous는 이전 프레임의 곡선을 쓰는가다. pose도 그 프레임의
// 것이어야 한다.
PolyteBrickPlacement LoadPolyteBrickPlacement(ByteAddressBuffer pages, Buffer<float4> skin, PolyteCluster cluster,
                                              PolyteBrick brick, uint index, float voxelSize, uint row,
                                              PolytePose pose, bool previous) {
    return PosePolyteBrick(pages, skin, cluster, brick, index, voxelSize, LoadPolyteDeform(row, previous), pose);
}

PolyteBrickFrame ProjectPolyteBrick(PolyteBrickPlacement placement, PolyteTransform transform,
                                    PolyteBrickProjection projection) {
    const float4 center = PolyteClipPosition(transform, placement.center);
    PolyteBrickFrame frame;
    frame.center = float3(center.xy, projection.isOrthographic ? center.z : center.w);
    [unroll]
    for (uint axis = 0u; axis < 3u; ++axis) {
        const float3 local = placement.axes[axis];
        const float3 along = float3(dot(local, transform.column0.xyz), dot(local, transform.column1.xyz),
                                    dot(local, transform.column2.xyz));
        const float4 clip = mul(float4(along, 0.0), transform.toClip);
        frame.axes[axis] =
            float3(clip.xy, projection.isOrthographic ? clip.z / projection.depthTerms.x : clip.w);
    }

    const float3 first = cross(frame.axes[1], frame.axes[2]);
    const float determinant = dot(frame.axes[0], first);
    frame.isSolid = determinant != 0.0;
    const float scale = frame.isSolid ? 1.0 / determinant : 0.0;
    frame.inverse = float3x3(first * scale, cross(frame.axes[2], frame.axes[0]) * scale,
                             cross(frame.axes[0], frame.axes[1]) * scale);
    // 직교에서 가까운 평면은 device Z가 1인 곳이다.
    const float orthographicNear =
        projection.nearClip ? (1.0 - center.z) / projection.depthTerms.x : -PolyteBrickFar;
    frame.nearest = projection.isOrthographic ? orthographicNear : projection.nearPlane - center.w;
    return frame;
}

float3 PolyteBrickVoxels(PolyteBrickFrame frame, float3 offset) {
    return float3(dot(offset, frame.inverse[0]), dot(offset, frame.inverse[1]), dot(offset, frame.inverse[2]));
}

// ndc는 픽셀 중심의 clip x, y ÷ w다.
PolyteBrickRay MakePolyteBrickRay(PolyteBrickFrame frame, PolyteBrickProjection projection, float2 ndc) {
    const float w = projection.isOrthographic ? 1.0 : frame.center.z;
    PolyteBrickRay ray;
    ray.origin = PolyteBrickVoxels(frame, float3(ndc * w - frame.center.xy, 0.0));
    ray.direction = PolyteBrickVoxels(frame, projection.isOrthographic ? float3(0.0, 0.0, 1.0) : float3(ndc, 1.0));
    return ray;
}

// 맞은 자리의 device Z다. 가까운 평면으로 자르지 않는 view에서는 그 앞을 평면에 누른다. 음수면 먼 평면 뒤다.
float PolyteBrickDeviceDepth(PolyteBrickFrame frame, PolyteBrickProjection projection, float depth) {
    const float2 terms = projection.depthTerms;
    const float device = projection.isOrthographic ? frame.center.z + terms.x * depth
                                                   : terms.x + terms.y / (frame.center.z + depth);
    return min(device, 1.0);
}

// 광선이 brick의 상자를 지나는 구간이다. 비었으면 x가 y보다 작지 않다.
float2 PolyteBrickInterval(PolyteBrick brick, PolyteBrickRay ray, float nearest) {
    const float3 reach = float3(brick.size) * 0.5;
    float enter = nearest;
    float leave = PolyteBrickFar;
    [unroll]
    for (uint axis = 0u; axis < 3u; ++axis) {
        // 0 × 무한대가 생기지 않게 축마다 나눠 본다.
        if (ray.direction[axis] == 0.0) {
            leave = abs(ray.origin[axis]) <= reach[axis] ? leave : -PolyteBrickFar;
        } else {
            const float center = -ray.origin[axis] / ray.direction[axis];
            const float extent = abs(reach[axis] / ray.direction[axis]);
            enter = max(enter, center - extent);
            leave = min(leave, center + extent);
        }
    }

    const float margin = PolyteBrickMargin / length(ray.direction);
    return float2(enter + margin, leave - margin);
}

// 광선이 처음 맞는 칸이다. 깊이는 그 칸을 지나는 구간의 가운데다: 표면이 칸 안 어디 있는지 모르므로 가장 덜 틀린다.
// brickIndex, pixel, frameIndex, place는 가림의 잡음에 쓴다.
PolyteBrickHit TracePolyteBrick(ByteAddressBuffer pages, PolyteVoxelCluster voxels, PolyteBrick brick,
                                PolyteBrickRay ray, float nearest, uint brickIndex, uint2 pixel, uint frameIndex,
                                uint place) {
    PolyteBrickHit hit = (PolyteBrickHit)0;
    const float2 interval = PolyteBrickInterval(brick, ray, nearest);
    if (interval.x < interval.y) {
        const float3 corner = ray.origin + float3(brick.size) * 0.5;
        const int3 last = int3(brick.size) - 1;
        int3 at = clamp(int3(floor(corner + ray.direction * interval.x)), int3(0, 0, 0), last);
        int3 stride;
        float3 next;
        float3 cellLength;
        [unroll]
        for (uint axis = 0u; axis < 3u; ++axis) {
            const float direction = ray.direction[axis];
            const bool still = direction == 0.0;
            const float inverse = still ? 0.0 : 1.0 / direction;
            stride[axis] = direction > 0.0 ? 1 : -1;
            const float face = float(at[axis] + (direction > 0.0 ? 1 : 0));
            next[axis] = still ? PolyteBrickFar : (face - corner[axis]) * inverse;
            cellLength[axis] = abs(inverse);
        }

        float begin = interval.x;
        [loop]
        for (uint index = 0u; index < PolyteBrickMaxSteps; ++index) {
            const float nearestFace = min(next.x, min(next.y, next.z));
            const float end = max(begin, min(nearestFace, interval.y));
            const uint cell = uint(at.x + at.y * 4 + at.z * 16);
            if (IsPolyteCellFilled(brick, cell) &&
                IsPolyteVoxelHit(pixel, frameIndex, place, brickIndex * PolyteBrickCells + cell,
                                 LoadPolyteVoxelCoverage(pages, voxels, PolyteCellVoxel(brick, cell)))) {
                hit.found = true;
                hit.cell = cell;
                hit.depth = (begin + end) * 0.5;
                break;
            }

            if (nearestFace >= interval.y) {
                break;
            }

            const uint crossed = next.x <= nearestFace ? 0u : (next.y <= nearestFace ? 1u : 2u);
            at[crossed] += stride[crossed];
            next[crossed] += cellLength[crossed];
            if (at[crossed] < 0 || at[crossed] > last[crossed]) {
                break;
            }

            begin = end;
        }
    }

    return hit;
}
