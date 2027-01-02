// compute가 나눈 작은 삼각형을 채우기 전에 거른다(Docs/Design/Polyte 13.4.4절). cluster 래스터와 patch 래스터가 함께 쓴다.
// WritePolyteRasterPixel을 먼저 정의한다(PolyteRasterTriangle.rsh).
#pragma once

#include "/Engine/Private/Polyte/PolyteRasterTriangle.rsh"
#include "/Engine/Shared/PolyteMaterialRasterLayout.h"

// 작은 꼭짓점 하나는 (1/PolyteSubpixels 픽셀로 반올림한 자리, 깊이)다. 그리지 못하는 꼭짓점은 깊이에 이 값들을 적는다: 마스크가
// 지운 것과 카메라 뒤의 것이다.
static const float PolyteMaskedPointDepth = -2.0e38;
static const float PolyteBehindPointDepth = -3.0e38;
static const float PolyteNoPointDepth = -1.0e38;

// clip 좌표를 작은 꼭짓점으로 바꾼다. size는 대상의 픽셀 크기다.
float3 PolyteDicedPoint(float4 clip, float2 size, bool isMasked) {
    float3 result = float3(0.0, 0.0, PolyteBehindPointDepth);
    if (clip.w > 0.0) {
        const float3 device = clip.xyz / clip.w;
        const float2 pixel = float2(device.x * 0.5 + 0.5, device.y * -0.5 + 0.5) * size;
        result = float3(round(pixel * float(PolyteSubpixels)), device.z);
    }

    if (isMasked) {
        result.z = PolyteMaskedPointDepth;
    }

    return result;
}

struct PolyteDicedTriangle {
    PolyteScreenTriangle screen;
    bool isDrawn;
    // 카메라 뒤에 걸치거나 너무 커서 그리지 못한 픽셀이 있다.
    bool losesPixels;
};

// size는 왼쪽 위부터 그릴 수 있는 픽셀 크기다.
PolyteDicedTriangle SetupPolyteDicedTriangle(float3 corners[3], float2 size, bool flipped, bool twoSided) {
    PolyteDicedTriangle result = (PolyteDicedTriangle)0;
    const float shallowest = max(corners[0].z, max(corners[1].z, corners[2].z));
    const float deepest = min(corners[0].z, min(corners[1].z, corners[2].z));
    if (deepest < PolyteNoPointDepth) {
        result.losesPixels = deepest == PolyteBehindPointDepth && shallowest > PolyteNoPointDepth;
        return result;
    }

    // 정수로 바꾸기 전에 거른다. 화면에서 아주 먼 자리는 정수에 들지 않는다.
    const float2 lowest = min(corners[0].xy, min(corners[1].xy, corners[2].xy));
    const float2 highest = max(corners[0].xy, max(corners[1].xy, corners[2].xy));
    const float2 extent = highest - lowest;
    const float longest = max(extent.x, extent.y);
    if (any(highest < 0.0) || any(lowest > size * float(PolyteSubpixels))) {
        return result;
    }

    result.losesPixels = !(longest <= float(PolyteSoftwareMaxPixels * PolyteSubpixels));
    if (longest <= float(PolyteMaterialRasterDropPixels * PolyteSubpixels)) {
        const int2 points[3] = {int2(corners[0].xy), int2(corners[1].xy), int2(corners[2].xy)};
        result.isDrawn = SetupPolytePoints(points, float3(corners[0].z, corners[1].z, corners[2].z), flipped, twoSided,
                                           int4(0, 0, int2(size) - 1), result.screen);
        // 뒷면과 화면 밖은 그릴 것이 없었다.
        result.losesPixels = result.losesPixels && result.isDrawn;
    }

    return result;
}
