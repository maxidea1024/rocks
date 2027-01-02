// compute가 voxel cluster의 brick을 직접 그리는 함수다(Docs/Design/Polyte 10.6.3절). brick마다 덮는 픽셀에서 광선을 쏜다.
// visibility buffer(PolyteRasterSoftware.rsf)와 가상 그림자(PolyteVirtualShadowRaster.rsf)가 함께 쓴다.
//
// polytePages와 polyteSkin을 선언하는 파라미터 묶음을 먼저 include하고, 픽셀을 쓰는 함수
// WritePolyteRasterPixel(PolyteRasterTriangle.rsh의 것과 같다)과 아래 함수를 먼저 정의한다:
//   bool MayWritePolyteRasterPixel(int2 pixel, float depth, uint word);
// depth보다 가깝지 않은 값을 그 픽셀에 쓸 수 있는가다. 거짓이면 광선을 쏘지 않는다(UE NaniteRasterizer.usf
// OcclusionTestPixel). 이미 그린 깊이가 depth와 같으면 참이어야 한다: 같은 깊이에서는 번호가 큰 쪽이 남는다.
#pragma once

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
};

// index는 cluster 안의 brick 번호다. word는 그대로 두 함수에 넘긴다. 픽셀은 화면 전체의 왼쪽 위에서 센다.
void FillPolyteBrick(PolyteBrickCluster owner, uint index, PolyteBrickScreen screen, uint word) {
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
    // brick의 어느 칸도 이보다 가깝지 않다.
    const float nearestDevice = PolyteBrickDeviceDepth(frame, screen.projection, bounds.nearest);
    if (frame.isSolid && nearestDevice >= 0.0) {
        [loop]
        for (int y = first.y; y <= last.y; ++y) {
            [loop]
            for (int x = first.x; x <= last.x; ++x) {
                const uint2 pixel = uint2(int2(x, y));
                const int2 target = int2(x, y) - screen.origin;
                [branch]
                if (MayWritePolyteRasterPixel(target, nearestDevice, word)) {
                    const PolyteBrickRay ray =
                        MakePolyteBrickRay(frame, screen.projection, PolytePixelNdc(pixel, screen.size));
                    const PolyteBrickHit hit =
                        TracePolyteBrick(polytePages, owner.voxels, brick, ray, frame.nearest, index, pixel,
                                         screen.noiseFrame, owner.place);
                    const float device = PolyteBrickDeviceDepth(frame, screen.projection, hit.depth);
                    if (hit.found && device >= 0.0) {
                        WritePolyteRasterPixel(target, device, word);
                    }
                }
            }
        }
    }
}
