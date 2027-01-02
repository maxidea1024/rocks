// compute가 작은 삼각형을 직접 채우는 함수다(Docs/Design/Polyte 5.5.2절, UE NaniteRasterizationCommon.ush). visibility
// buffer(PolyteRasterSoftware.rsf)와 가상 그림자(PolyteVirtualShadowRaster.rsf)가 함께 쓴다. 정점은 1/256 픽셀 격자로
// 옮기고, 왼쪽 위 채움 규칙의 정수 모서리식으로 픽셀 중심을 고른다.
//
// include하기 전에 픽셀을 쓰는 함수를 정의한다:
//   void WritePolyteRasterPixel(int2 pixel, float depth, uint word);
//
// 사용 예:
//   PolyteGroupPoints[vertex_] = int2(round(pixel * float(PolyteSubpixels)));   // 정점마다
//   PolyteGroupDepths[vertex_] = depth;
//   GroupMemoryBarrierWithGroupSync();
//   PolyteScreenTriangle tri;
//   if (SetupPolyteTriangle(corners, flipped, twoSided, int4(0, 0, size - 1), tri)) {
//       FillPolyteTriangle(tri, word);
//   }
#pragma once

#include "/Engine/Shared/PolyteVisibilityLayout.h"

// 1/PolyteSubpixels 픽셀 단위의 자리와 깊이다. 부르는 쪽이 그룹의 thread로 나눠 채우고 barrier를 넣는다.
groupshared int2 PolyteGroupPoints[PolyteLayoutMaxVertices];
groupshared float PolyteGroupDepths[PolyteLayoutMaxVertices];

// 화면에 옮긴 삼각형이다. 세 모서리식은 모두 0 이상인 곳이 안쪽이다.
struct PolyteScreenTriangle {
    // 픽셀 범위(양 끝을 포함한다)다.
    int2 first;
    int2 last;
    // 첫 픽셀 중심에서의 값과, 한 픽셀마다의 변화다.
    int3 edges;
    int3 stepX;
    int3 stepY;
    // 첫 픽셀 중심에서의 깊이와, 한 픽셀마다의 변화다.
    float depth;
    float2 depthStep;
};

// 왼쪽과 위 모서리가 아니면 −1이다. 넓이가 양수인(화면에서 시계 방향) 차례의 모서리다.
int PolyteFillBias(int2 edge) {
    return edge.y < 0 || (edge.y == 0 && edge.x > 0) ? 0 : -1;
}

// 모서리 from → from + edge의 식을 point에서 구한다.
int PolyteEdgeValue(int2 edge, int2 from, int2 position) {
    return edge.x * (position.y - from.y) - edge.y * (position.x - from.x);
}

// clip은 채울 수 있는 픽셀의 사각형(첫 픽셀 xy, 마지막 픽셀 zw — 양 끝을 포함한다)이다. 그리지 않을 삼각형이면 거짓이다.
bool SetupPolyteTriangle(uint3 corners, bool flipped, bool twoSided, int4 clip, out PolyteScreenTriangle result) {
    const int2 a = PolyteGroupPoints[corners.x];
    int2 b = PolyteGroupPoints[corners.y];
    int2 c = PolyteGroupPoints[corners.z];
    const float depthA = PolyteGroupDepths[corners.x];
    float depthB = PolyteGroupDepths[corners.y];
    float depthC = PolyteGroupDepths[corners.z];
    const int half_pixel = int(PolyteSubpixels) / 2;
    const int2 lowest = min(a, min(b, c));
    const int2 highest = max(a, max(b, c));
    // 중심이 [lowest, highest]에 드는 픽셀이다.
    result.first = max((lowest + half_pixel - 1) >> int(PolyteSubpixelBits), clip.xy);
    result.last = min((highest - half_pixel) >> int(PolyteSubpixelBits), clip.zw);
    // culling이 고른 삼각형은 이 한계를 넘지 않는다. 넘어도 반복이 끝나게 한다.
    result.last = min(result.last, result.first + int(PolyteSoftwareMaxPixels));
    const int2 ab = b - a;
    const int2 ac = c - a;
    int area = ab.x * ac.y - ab.y * ac.x;
    // 앞면은 화면에서 반시계 방향이다.
    const bool front = (area < 0) != flipped;
    if (area < 0) {
        const int2 point_ = b;
        const float depth = depthB;
        b = c;
        c = point_;
        depthB = depthC;
        depthC = depth;
        area = -area;
    }

    const int2 edgeAb = b - a;
    const int2 edgeBc = c - b;
    const int2 edgeCa = a - c;
    const int2 origin = result.first * int(PolyteSubpixels) + half_pixel;
    const int2 values = int2(PolyteEdgeValue(edgeCa, c, origin), PolyteEdgeValue(edgeAb, a, origin));
    result.edges = int3(values.y + PolyteFillBias(edgeAb), PolyteEdgeValue(edgeBc, b, origin) + PolyteFillBias(edgeBc),
                        values.x + PolyteFillBias(edgeCa));
    result.stepX = -int3(edgeAb.y, edgeBc.y, edgeCa.y) * int(PolyteSubpixels);
    result.stepY = int3(edgeAb.x, edgeBc.x, edgeCa.x) * int(PolyteSubpixels);
    // b의 무게는 모서리 ca, c의 무게는 모서리 ab의 값이다.
    const float2 slopes = float2(depthB - depthA, depthC - depthA) / float(max(area, 1));
    result.depth = depthA + dot(slopes, float2(values));
    result.depthStep = float2(dot(slopes, float2(int2(result.stepX.z, result.stepX.x))),
                              dot(slopes, float2(int2(result.stepY.z, result.stepY.x))));
    return area != 0 && (front || twoSided) && all(result.first <= result.last);
}

void FillPolytePixel(PolyteScreenTriangle tri, int2 offset, uint word) {
    WritePolyteRasterPixel(tri.first + offset, tri.depth + dot(tri.depthStep, float2(offset)), word);
}

// 줄의 안쪽 구간을 이만큼(픽셀) 넓게 잡는다. float로 구한 끝이 반올림으로 한 픽셀 안쪽에 놓여도 빠지지 않는다.
static const float PolyteSpanRounding = 1.0 / 64.0;

// word는 그대로 WritePolyteRasterPixel에 넘긴다.
void FillPolyteTriangle(PolyteScreenTriangle tri, uint word) {
    const int2 extent = tri.last - tri.first;
    int3 row = tri.edges;
    // 한 픽셀마다의 변화의 역수다. 줄마다 나누지 않는다(UE NaniteRasterizer.ush RasterizeTri_Scanline).
    const float3 inverse = 1.0 / float3(tri.stepX.x == 0 ? 1 : tri.stepX.x, tri.stepX.y == 0 ? 1 : tri.stepX.y,
                                        tri.stepX.z == 0 ? 1 : tri.stepX.z);
    [loop]
    for (int y = 0; y <= extent.y; ++y) {
        int begin = 0;
        int end = extent.x;
        if (extent.x > 4) {
            // 모서리값이 0이 되는 자리로 줄의 안쪽 구간을 어림하고, 픽셀마다 정수로 다시 본다.
            const float3 crossing = float3(row) * -inverse;
            [unroll]
            for (uint edge = 0u; edge < 3u; ++edge) {
                if (tri.stepX[edge] > 0) {
                    begin = max(begin, int(ceil(crossing[edge] - PolyteSpanRounding)));
                } else if (tri.stepX[edge] < 0) {
                    end = min(end, int(floor(crossing[edge] + PolyteSpanRounding)));
                } else if (row[edge] < 0) {
                    end = -1;
                }
            }
        }

        int3 values = row + tri.stepX * begin;
        [loop]
        for (int x = begin; x <= end; ++x) {
            if (all(values >= 0)) {
                FillPolytePixel(tri, int2(x, y), word);
            }

            values += tri.stepX;
        }

        row += tri.stepY;
    }
}
