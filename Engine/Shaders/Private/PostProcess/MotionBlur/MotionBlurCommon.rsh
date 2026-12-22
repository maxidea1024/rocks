// motion blur pass들이 같이 쓰는 값과 타일 velocity 범위다(Docs/Design/Renderer 51.6.5절 PP3b, UE MotionBlurCommon.ush).
// 픽셀 velocity는 색 픽셀 단위의 흐림 한쪽 벡터이고, polar는 (길이, 각)이다. MOTION_BLUR_DIRECTIONS가 2면 범위에
// 둘째 방향이 있다.
#pragma once

// velocity 타일과 필터 타일의 한 변(픽셀 — C++ MotionBlurTileSize와 같다)이다.
static const int MotionBlurTileSide = 16;
static const float MotionBlurPi = 3.14159265358979;
// 이보다 짧은 움직임은 흐리지 않는다.
static const float MotionBlurMinLength = 0.5;
// 가장 짧은 움직임² ÷ 가장 긴 움직임²이 이보다 크면 모두 같이 움직이는 것으로 본다.
static const float MotionBlurUniformRatio = 0.4;
// 두 방향의 각 차이가 이보다 작으면 같은 방향이다(5도).
static const float MotionBlurSameAngle = MotionBlurPi / 36.0;

float2 MotionBlurToPolar(float2 velocity) {
    const float reach = length(velocity);
    return float2(reach, reach > 0.0 ? atan2(velocity.y, velocity.x) : 0.0);
}

float2 MotionBlurToCartesian(float2 polar) {
    return float2(cos(polar.y), sin(polar.y)) * polar.x;
}

// 두 각([−π, π])의 차이([0, π])다.
float MotionBlurRelativeAngle(float first, float second) {
    const float difference = abs(first - second);
    return difference > MotionBlurPi ? 2.0 * MotionBlurPi - difference : difference;
}

// 펴진 velocity에 저장하는 각([0, 1])과 되돌리기다.
float MotionBlurEncodeAngle(float angle) {
    return angle * (0.5 / MotionBlurPi) + 0.5;
}

float MotionBlurDecodeAngle(float encoded) {
    return (encoded - 0.5) * (2.0 * MotionBlurPi);
}

// 가장 짧은 움직임, 가장 긴 움직임, (방향 2) 방향이 다른 것 가운데 가장 긴 움직임이다(모두 polar).
struct MotionBlurRange {
    float2 smallest;
    float2 largest;
#if MOTION_BLUR_DIRECTIONS > 1
    float2 second;
#endif
};

float2 MotionBlurLonger(float2 first, float2 other) {
    return first.x > other.x ? first : other;
}

float2 MotionBlurShorter(float2 first, float2 other) {
    return first.x > other.x ? other : first;
}

MotionBlurRange MotionBlurReduce(MotionBlurRange first, MotionBlurRange other) {
    MotionBlurRange range;
    range.largest = MotionBlurLonger(first.largest, other.largest);
    range.smallest = MotionBlurShorter(first.smallest, other.smallest);
#if MOTION_BLUR_DIRECTIONS > 1
    const float2 second = MotionBlurLonger(first.second, other.second);
    const bool same = MotionBlurRelativeAngle(first.largest.y, other.largest.y) < MotionBlurSameAngle;
    range.second = same ? second : MotionBlurLonger(MotionBlurShorter(first.largest, other.largest), second);
#endif
    return range;
}

// 타일 텍스처 값(직교 좌표: 짧은 것 xy·긴 것 zw, 둘째 방향 xy)이다.
MotionBlurRange MotionBlurRangeFromTile(float4 range0, float2 range1) {
    MotionBlurRange range;
    range.smallest = MotionBlurToPolar(range0.xy);
    range.largest = MotionBlurToPolar(range0.zw);
#if MOTION_BLUR_DIRECTIONS > 1
    range.second = MotionBlurToPolar(range1);
#endif
    return range;
}

float4 MotionBlurTileRange0(MotionBlurRange range) {
    return float4(MotionBlurToCartesian(range.smallest), MotionBlurToCartesian(range.largest));
}
