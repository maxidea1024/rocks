// compute가 voxel cluster의 brick을 직접 그리는 함수다(Docs/Design/Polyte 10.6.3절). brick이 덮는 픽셀을 그룹의 thread에 고르게
// 나눠 광선을 쏜다.
// visibility buffer(PolyteRasterSoftware.rsf)와 가상 그림자(PolyteVirtualShadowRaster.rsf)가 함께 쓴다.
//
// polytePages와 polyteSkin을 선언하는 파라미터 묶음과 PolyteSectionState를 먼저 include하고, 그룹의 thread 수(2의 거듭제곱)를
// GROUP_OPERATION_THREADS로 정의한다. 픽셀을 쓰는 함수
// WritePolyteRasterPixel(PolyteRasterTriangle.rsh의 것과 같다)과 아래 함수를 먼저 정의한다:
//   bool MayWritePolyteRasterPixel(int2 pixel, float depth, uint word);
// depth보다 가깝지 않은 값을 그 픽셀에 쓸 수 있는가다. 거짓이면 광선을 쏘지 않는다(UE NaniteRasterizer.usf
// OcclusionTestPixel). 이미 그린 깊이가 depth와 같으면 참이어야 한다: 같은 깊이에서는 번호가 큰 쪽이 남는다.
#pragma once

#include "/Engine/Private/Common/WaveOperations.rsh"
#include "/Engine/Private/Polyte/PolyteBrickQuad.rsh"
#include "/Engine/Private/Polyte/PolyteDrawCluster.rsh"
#include "/Engine/Private/Polyte/PolytePose.rsh"

// brick의 사각형을 부풀리는 픽셀 수다.
static const float PolyteBrickRounding = 1.0 / 16.0;

// brick을 놓을 화면이다.
struct PolyteBrickScreen {
    PolyteTransform transform;
    PolyteBrickProjection projection;
    // 화면 전체의 픽셀 수다.
    float2 size;
    // 채울 수 있는 픽셀의 사각형(첫 픽셀 xy, 마지막 픽셀 zw — 양 끝을 포함한다)이다.
    int4 clip;
    // 쓰는 픽셀에서 뺄 자리다. 화면의 한 조각에만 쓰는 쪽이 그 조각의 왼쪽 위를 준다.
    int2 origin;
    // 가림의 잡음이 쓰는 프레임이다. 0이면 프레임마다 같다.
    uint noiseFrame;
};

// cluster의 brick이 함께 쓰는 값이다. 그룹마다 한 번 읽는다.
struct PolyteBrickCluster {
    uint place;
    PolyteCluster cluster;
    PolyteVoxelCluster voxels;
    PolyteDeform deform;
    PolytePose pose;
    // 숨긴 섹션을 가려내는 인스턴스의 GPU Scene 행과 그리기 플래그다.
    uint row;
    uint flags;
    // 쓰는 함수에 넘기는 값이다: word + brick 번호 × wordStride.
    uint word;
    uint wordStride;
};

// 한 번에 나눌 brick의 수이자 thread의 수다.
static const uint PolyteBrickThreads = GROUP_OPERATION_THREADS;
// 광선을 쏠 픽셀을 모아 두는 고리의 칸 수다. 덜 찬 묶음(thread 수보다 적다)에 한 번의 시험이 더해져도 넘치지 않는다.
static const uint PolyteBrickQueueSize = PolyteBrickThreads * 2u;
// 모은 픽셀의 꼴이다: brick을 맡은 thread, 사각형 안의 자리 x, y. 자리는 PolyteSoftwareMaxPixels까지다.
static const uint PolyteBrickQueueColumnShift = 8u;
static const uint PolyteBrickQueueRowShift = 16u;
static const uint PolyteBrickQueueMask = 255u;

// 한 묶음의 brick이다. 배열의 자리는 brick을 맡은 thread다.
groupshared float4 PolyteBrickFrame0[PolyteBrickThreads];
groupshared float4 PolyteBrickFrame1[PolyteBrickThreads];
groupshared float4 PolyteBrickFrame2[PolyteBrickThreads];
groupshared float PolyteBrickNearest[PolyteBrickThreads];
groupshared uint4 PolyteBrickShape[PolyteBrickThreads];
// 사각형의 첫 픽셀(x 16 bit, y 16 bit), 폭, 가장 가까운 device Z의 bit다.
groupshared uint3 PolyteBrickRect[PolyteBrickThreads];
// 이 thread까지의 픽셀 수를 더한 것이다.
groupshared uint PolyteBrickEnds[PolyteBrickThreads];
groupshared uint PolyteBrickQueue[PolyteBrickQueueSize];
// 지금까지 모은 픽셀의 수다.
groupshared uint PolyteBrickQueueTail;

// brick을 화면에 놓아 묶음에 적고 덮는 픽셀의 수를 돌려준다. 그리지 않을 brick은 0이다. index는 cluster 안의 brick 번호다.
uint PlacePolyteRasterBrick(PolyteBrickCluster owner, uint index, PolyteBrickScreen screen, uint thread) {
    const PolyteBrick brick = LoadPolyteBrick(polytePages, owner.cluster, index);
    const PolyteBrickPlacement placement = PosePolyteBrick(polytePages, polyteSkin, owner.cluster, brick, index,
                                                           owner.voxels.size, owner.deform, owner.pose);
    const PolyteBrickFrame frame = ProjectPolyteBrick(placement, screen.transform, screen.projection);
    const PolyteBrickBounds bounds = BoundPolyteBrick(brick, frame, screen.projection);
    // 중심이 사각형에 드는 픽셀이다. 반올림으로 스치는 픽셀이 빠지지 않게 조금 부풀린다.
    const float2 low =
        float2(bounds.low.x * 0.5 + 0.5, bounds.high.y * -0.5 + 0.5) * screen.size - 0.5 - PolyteBrickRounding;
    const float2 high =
        float2(bounds.high.x * 0.5 + 0.5, bounds.low.y * -0.5 + 0.5) * screen.size - 0.5 + PolyteBrickRounding;
    const int2 first = max(int2(ceil(clamp(low, 0.0.xx, screen.size))), screen.clip.xy);
    // culling이 고른 brick은 이 한계를 넘지 않는다. 넘어도 반복이 끝나게 한다.
    const int2 last = min(min(int2(floor(clamp(high, -1.0.xx, screen.size - 1.0))), screen.clip.zw),
                          first + int(PolyteSoftwareMaxPixels));
    const int2 extent = last - first + 1;
    // brick의 어느 칸도 이보다 가깝지 않다.
    const float nearestDevice = PolyteBrickDeviceDepth(frame, screen.projection, bounds.nearest);
    const PolytePackedBrick packed = PackPolyteBrick(frame, brick, owner.voxels.hasCoverage, index);
    PolyteBrickFrame0[thread] = packed.frame0;
    PolyteBrickFrame1[thread] = packed.frame1;
    PolyteBrickFrame2[thread] = packed.frame2;
    PolyteBrickNearest[thread] = packed.reach.x;
    PolyteBrickShape[thread] = packed.brick;
    PolyteBrickRect[thread] =
        uint3(uint(first.x) | (uint(first.y) << 16u), uint(max(extent.x, 1)), asuint(nearestDevice));
    return frame.isSolid && nearestDevice >= 0.0 && all(extent > 0) ? uint(extent.x) * uint(extent.y) : 0u;
}

// pixel번째 픽셀이 든 brick의 thread다. pixel은 묶음의 픽셀 수보다 작아야 한다.
uint FindPolyteRasterBrick(uint pixel) {
    uint found = 0u;
    [unroll]
    for (uint stride = PolyteBrickThreads / 2u; stride > 0u; stride >>= 1u) {
        found += PolyteBrickEnds[found + stride - 1u] <= pixel ? stride : 0u;
    }

    return found;
}

// 모은 픽셀 하나에서 광선을 쏜다.
void TracePolyteRasterPixel(PolyteBrickCluster owner, PolyteBrickScreen screen, uint entry) {
    const uint slot = entry & PolyteBrickQueueMask;
    const uint corner = PolyteBrickRect[slot].x;
    const uint2 pixel = uint2(corner & 0xFFFFu, corner >> 16u) +
                        (uint2(entry >> PolyteBrickQueueColumnShift, entry >> PolyteBrickQueueRowShift) &
                         PolyteBrickQueueMask);
    PolytePackedBrick packed;
    packed.frame0 = PolyteBrickFrame0[slot];
    packed.frame1 = PolyteBrickFrame1[slot];
    packed.frame2 = PolyteBrickFrame2[slot];
    packed.reach = float3(PolyteBrickNearest[slot], 0.0, 0.0);
    packed.brick = PolyteBrickShape[slot];
    const PolyteBrickFrame frame = UnpackPolyteBrickFrame(packed);
    const PolyteBrick brick = UnpackPolyteBrick(packed);
    const uint index = packed.brick.x;
    const PolyteBrickRay ray = MakePolyteBrickRay(frame, screen.projection, PolytePixelNdc(pixel, screen.size));
    const PolyteBrickHit hit = TracePolyteBrick(polytePages, owner.voxels, brick, ray, frame.nearest, index, pixel,
                                                screen.noiseFrame, owner.place);
    const float device = PolyteBrickDeviceDepth(frame, screen.projection, hit.depth);
    if (hit.found && device >= 0.0) {
        WritePolyteRasterPixel(int2(pixel) - screen.origin, device, owner.word + index * owner.wordStride);
    }
}

// cluster의 brick을 모두 그린다. 그룹의 모든 thread가 같은 흐름에서 부른다. UE NaniteRasterizer.usf ClusterTraceBricks와
// 같은 차례다: brick마다의 픽셀을 thread에 고르게 나누고, 이미 그린 깊이를 통과한 픽셀만 모아 그룹이 찰 때마다 광선을 쏜다.
// 그래서 넓은 brick 하나를 thread 하나가 끝까지 맡지 않는다. 픽셀은 가장 큰 값을 남기므로 쓰는 차례는 그림에 드러나지 않는다.
void FillPolyteBricks(PolyteBrickCluster owner, PolyteBrickScreen screen, uint thread) {
    [loop]
    for (uint base = 0u; base < owner.cluster.brickCount; base += PolyteBrickThreads) {
        const uint index = base + thread;
        uint covered = 0u;
        if (index < owner.cluster.brickCount) {
            const uint state =
                PolyteSectionState(owner.row, owner.flags, LoadPolyteSection(polytePages, owner.cluster, index));
            if ((state & PolyteSectionHidden) == 0u) {
                covered = PlacePolyteRasterBrick(owner, index, screen, thread);
            }
        }

        if (thread == 0u) {
            PolyteBrickQueueTail = 0u;
        }

        // prefix 합이 여러 번 기다리므로 위에서 적은 것을 아래에서 모두 읽을 수 있다.
        PolyteBrickEnds[thread] = GroupPrefixSumUint(covered, thread) + covered;
        GroupMemoryBarrierWithGroupSync();
        const uint total = PolyteBrickEnds[PolyteBrickThreads - 1u];
        uint head = 0u;
        [loop]
        for (uint begin = 0u; begin < total; begin += PolyteBrickThreads) {
            const uint pixel = begin + thread;
            if (pixel < total) {
                const uint slot = FindPolyteRasterBrick(pixel);
                const uint3 rect = PolyteBrickRect[slot];
                const uint local = pixel - (slot != 0u ? PolyteBrickEnds[slot - 1u] : 0u);
                // 한 변이 65 이하라 float 나눗셈이 정확하다.
                const uint row = uint((float(local) + 0.5) / float(rect.y));
                const uint column = local - row * rect.y;
                const int2 target =
                    int2(uint2(rect.x & 0xFFFFu, rect.x >> 16u) + uint2(column, row)) - screen.origin;
                const uint word = owner.word + PolyteBrickShape[slot].x * owner.wordStride;
                [branch]
                if (MayWritePolyteRasterPixel(target, asfloat(rect.z), word)) {
                    uint place;
                    InterlockedAdd(PolyteBrickQueueTail, 1u, place);
                    PolyteBrickQueue[place % PolyteBrickQueueSize] =
                        slot | (column << PolyteBrickQueueColumnShift) | (row << PolyteBrickQueueRowShift);
                }
            }

            GroupMemoryBarrierWithGroupSync();
            const uint tail = PolyteBrickQueueTail;
            if (tail - head >= PolyteBrickThreads) {
                TracePolyteRasterPixel(owner, screen, PolyteBrickQueue[(head + thread) % PolyteBrickQueueSize]);
                head += PolyteBrickThreads;
            }

            // 다음 시험이 고리를 덮어쓰기 전에 모두 읽기를 기다린다.
            GroupMemoryBarrierWithGroupSync();
        }

        if (head + thread < PolyteBrickQueueTail) {
            TracePolyteRasterPixel(owner, screen, PolyteBrickQueue[(head + thread) % PolyteBrickQueueSize]);
        }

        GroupMemoryBarrierWithGroupSync();
    }
}
