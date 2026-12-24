// 짧은 거리 AO를 구하는 CS와 되돌리는 CS가 함께 쓰는 배치다(Docs/Design/Renderer 37.5n절 7). 두 CS에서 root 상수
// probePreviousColor는 (texel 하나의 픽셀 수(0이면 AO가 없다), 이웃으로 자르는 폭(표준편차의 배율), 세기, 앞에 있는 물체를
// 버리는 지수)이다.
#pragma once

#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"
#include "/Engine/Private/Radia/RadiaShortRangeOcclusion.rsh"

int RadiaOcclusionFactor() {
    return int(RadiaProbeRoot.probePreviousColor.x);
}

// 픽셀을 담는 texel이다. 배수는 1이나 2다.
int2 RadiaOcclusionTexel(int2 pixel) {
    return pixel >> (RadiaOcclusionFactor() >> 1);
}

int2 RadiaOcclusionSize() {
    return RadiaOcclusionTexel(int2(renderSize) - 1) + 1;
}

// texel이 보는 view 사각형 안의 픽셀이다.
int2 RadiaOcclusionPixel(int2 texel) {
    int2 pixel = texel;
    if (RadiaOcclusionFactor() > 1) {
        pixel = texel * 2 + int2(RadiaOcclusionJitter(uint2(texel), RadiaProbeRoot.probeTrace.w));
    }

    return min(pixel, int2(renderSize) - 1);
}
