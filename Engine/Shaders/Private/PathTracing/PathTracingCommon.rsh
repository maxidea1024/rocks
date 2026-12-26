// 경로 추적 pass들이 함께 쓰는 자리, 난수, 빛의 버퍼다(Docs/Design/RayScene 10장, 배치는 Shared/RaySceneLayout.h).
//
// include하기 전에 PathTracingConstants를 선언해야 한다. root 상수 PathTracingRoot: pathTracingControl = (view의 폭, 띠의 첫
// 줄, 표본 번호, 추적의 번호), pathTracingState = (광원 수, 띠의 광선 수, PathTracing* flag, 최대 튕김 수), pathTracingScale = (픽셀 필터의
// 폭(픽셀), 튕긴 빛의 상한(0이면 자르지 않음), 광선의 길이(cm), 새 표본의 비율), pathTracingSky.x = 하늘의 테이블의 단계 수(0이면
// 없음), pathTracingLens = (렌즈의 가로와 세로 반지름, 초점 거리(cm, 0이면 렌즈 없음), Petzval 사각형의 모서리 반경),
// pathTracingPetzval = (세기, 감쇠 지수, 제외 사각형의 반 크기 x와 y)이다.
#pragma once

#include "/Engine/Private/Math/IntegerHash.rsh"
#include "/Engine/Private/Math/LowDiscrepancy.rsh"
#include "/Engine/Private/PathTracing/PathTracingMedium.rsh"
#include "/Engine/Private/RayTracing/RayPath.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

// 추적 한 번에 쓰는 난수의 쓰임새다. 둘째 값까지 쓰는 것은 PathRandomChoice(광원, 끝내기), PathRandomLobe(lobe, 지나치기),
// PathRandomMedium(매질에서 산란할 거리, 유리인지 보통 표면인지)이다.
static const uint PathRandomLight = 0u;
static const uint PathRandomChoice = 1u;
static const uint PathRandomDirection = 2u;
static const uint PathRandomLobe = 3u;
static const uint PathRandomMedium = 4u;
static const uint PathRandomCount = 5u;
// 카메라 광선의 픽셀 안의 자리와 렌즈의 점이다. 추적의 번호와 겹치지 않는다.
static const uint PathRandomCamera = 0x9E3779B9u;
static const uint PathRandomLens = 0x7F4A7C15u;

bool PathTracingHas(uint flag) {
    return (PathTracingRoot.pathTracingState.z & flag) != 0u;
}

// 광선 번호의 픽셀이다(view 사각형의 왼쪽 위에서 잰다).
uint2 PathTracingPixelOf(uint slot) {
    const uint width = PathTracingRoot.pathTracingControl.x;
    return uint2(slot % width, PathTracingRoot.pathTracingControl.y + slot / width);
}

// 프레임 번호를 쓰지 않으므로 같은 장면은 같은 그림이 된다.
float2 PathTracingRandomOf(uint slot, uint salt) {
    const uint2 pixel = PathTracingPixelOf(slot);
    return SobolOwen2D(PathTracingRoot.pathTracingControl.z, HashCombine(HashCombine(pixel.x, pixel.y), salt));
}

float2 PathTracingRandom(uint slot, uint use) {
    return PathTracingRandomOf(slot, PathTracingRoot.pathTracingControl.w * PathRandomCount + use);
}

// 튕긴 광선이 가져온 빛을 색을 지키며 줄인다. 상한은 노출을 곱한 값으로 잰다.
float3 LimitPathLight(float3 light) {
    const float limit = PathTracingRoot.pathTracingScale.y;
    const float brightest = max(light.x, max(light.y, light.z)) * preExposure;
    return limit > 0.0 && brightest > limit ? light * (limit / brightest) : light;
}

// 광선의 매질이 있는 byte다. 경로의 버퍼에서 모든 RayPath 뒤다.
uint PathMediumAddress(uint slot) {
    return PathTracingRoot.pathTracingState.y * RayPathBytes + slot * PathTracingMediumBytes;
}

// 이 광선이 매질에서 산란할 거리를 고르는 확률이다(PathMediumChoice). 더 튕길 수 없거나 마지막 추적이면 산란하지 않는다.
float3 PathMediumChoiceOf(RayPath path, PathMedium medium) {
    const bool scatters =
        path.bounces < PathTracingRoot.pathTracingState.w && !PathTracingHas(PathTracingLast);
    return scatters ? PathMediumChoice(medium, path.weight) : float3(0.0, 0.0, 0.0);
}
