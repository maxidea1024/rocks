// 경로 추적 pass들이 함께 쓰는 자리, 난수, 빛의 버퍼다(Docs/Design/RayScene 10장, 배치는 Shared/RaySceneLayout.h).
//
// include하기 전에 PathTracingConstants를 선언해야 한다. root 상수 PathTracingRoot: pathTracingControl = (view의 폭, 띠의 첫
// 줄, 표본 번호, 추적의 번호), pathTracingState = (광원 수, 띠의 광선 수, PathTracing* flag, 최대 튕김 수), pathTracingScale = (픽셀 필터의
// 폭(픽셀), 튕긴 빛의 상한(0이면 자르지 않음), 광선의 길이(cm), 새 표본의 비율), pathTracingSky.x = 하늘의 테이블의 단계 수(0이면
// 없음), pathTracingSky.w = 볼륨에서 걷는 걸음의 상한, pathTracingLens = (렌즈의 가로와 세로 반지름, 초점 거리(cm, 0이면
// 렌즈 없음), Petzval 사각형의 모서리 반경),
// pathTracingPetzval = (세기, 감쇠 지수, 제외 사각형의 반 크기 x와 y), pathTracingAdaptive = (적응 표본의 오차 문턱,
// 표면 아래를 걷는 걸음의 상한(0이면 걷지 않음), 면 쪽으로 이끄는 비율, 하늘빛이 매질에서 산란하는 배율)이다.
// PathTracingAdaptive flag가 있으면 자원 pathTracingHistoryStats도 묶는다(PathTracingAdaptive.rsh).
#pragma once

#include "/Engine/Private/Math/IntegerHash.rsh"
#include "/Engine/Private/Math/LowDiscrepancy.rsh"
#include "/Engine/Private/PathTracing/PathTracingMedium.rsh"
#include "/Engine/Private/RayTracing/RayPath.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

// 추적 한 번에 쓰는 난수의 쓰임새다. 둘째 값까지 쓰는 것은 PathRandomChoice(광원, 끝내기), PathRandomLobe(lobe, 지나치기),
// PathRandomMedium(매질에서 산란할 거리, 유리인지 보통 표면인지)이다. PathRandomSubsurface는 표면 아래로 걸을지를 고르고, 걷는
// 추적에서는 들어가는 방향을 고른다. PathRandomSegment 셋은 광선 위에서 고르는 국소 광원의 것이다(13.10절): 광원과 자리, 광원의 면,
// 산란한 방향.
static const uint PathRandomLight = 0u;
static const uint PathRandomChoice = 1u;
static const uint PathRandomDirection = 2u;
static const uint PathRandomLobe = 3u;
static const uint PathRandomMedium = 4u;
static const uint PathRandomSubsurface = 5u;
static const uint PathRandomSegment = 6u;
static const uint PathRandomSegmentLight = 7u;
static const uint PathRandomSegmentPhase = 8u;
static const uint PathRandomCount = 9u;
// 카메라 광선의 픽셀 안의 자리와 렌즈의 점이다. 추적의 번호와 겹치지 않는다.
static const uint PathRandomCamera = 0x9E3779B9u;
static const uint PathRandomLens = 0x7F4A7C15u;
// 볼륨을 걷는 쓰임새다(PathVolumeSeed): 경로의 광선, 광원을 고른 그림자, 다음 방향의 그림자, 구름의 그림자. 뒤의 셋은 광선 위에서 고른
// 자리까지와, 그 자리의 그림자 둘이다.
static const uint PathVolumeAlongRay = 0u;
static const uint PathVolumeToLight = 1u;
static const uint PathVolumeToNext = 2u;
static const uint PathVolumeCloudShadow = 3u;
static const uint PathVolumeToSegment = 4u;
static const uint PathVolumeSegmentToLight = 5u;
static const uint PathVolumeSegmentToNext = 6u;
static const uint PathVolumeUses = 8u;

bool PathTracingHas(uint flag) {
    return (PathTracingRoot.pathTracingState.z & flag) != 0u;
}

// 광선 번호의 픽셀이다(view 사각형의 왼쪽 위에서 잰다).
uint2 PathTracingPixelOf(uint slot) {
    const uint width = PathTracingRoot.pathTracingControl.x;
    return uint2(slot % width, PathTracingRoot.pathTracingControl.y + slot / width);
}

// 이 픽셀이 지금까지 쌓은 표본의 수다. 적응 표본은 픽셀마다 다르다(11.4절).
uint PathTracingSampleOf(uint2 pixel) {
    uint count = PathTracingRoot.pathTracingControl.z;
    if (PathTracingHas(PathTracingAdaptive) && PathTracingHas(PathTracingBlendsHistory)) {
        count = (uint)pathTracingHistoryStats.Load(int3(pixel, 0)).z;
    }

    return count;
}

// 프레임 번호를 쓰지 않으므로 같은 장면은 같은 그림이 된다.
float2 PathTracingRandomOf(uint slot, uint salt) {
    const uint2 pixel = PathTracingPixelOf(slot);
    return SobolOwen2D(PathTracingSampleOf(pixel), HashCombine(HashCombine(pixel.x, pixel.y), salt));
}

float2 PathTracingRandom(uint slot, uint use) {
    return PathTracingRandomOf(slot, PathTracingRoot.pathTracingControl.w * PathRandomCount + use);
}

// 볼륨을 걷는 난수의 씨앗이다. 걸음의 수가 정해져 있지 않아 Sobol 수열을 쓰지 않는다. 마지막 값에 걸음의 번호를 더한다.
uint4 PathVolumeSeed(uint slot, uint use) {
    const uint2 pixel = PathTracingPixelOf(slot);
    const uint trace = PathTracingRoot.pathTracingControl.w;
    return uint4(HashCombine(pixel.x, pixel.y), PathTracingSampleOf(pixel), trace * PathVolumeUses + use, 0u);
}

// 이 광선이 볼륨을 보는가다. 유리나 물 안에서는 보지 않는다.
bool PathSeesVolumes(PathMedium medium) {
    return PathTracingHas(PathTracingVolumeMask) && !any(medium.extinction > 0.0);
}

// 튕긴 광선이 가져온 빛을 색을 지키며 줄인다. 상한은 노출을 곱한 값으로 잰다.
float3 LimitPathLight(float3 light) {
    const float limit = PathTracingRoot.pathTracingScale.y;
    const float brightest = max(light.x, max(light.y, light.z)) * preExposure;
    return limit > 0.0 && brightest > limit ? light * (limit / brightest) : light;
}

// 이번 표본을 쏘지 않는 픽셀의 경로다. 끝난 경로 가운데 straight가 남은 것은 이것뿐이라, 누적하는 CS가 알아본다.
RayPath RestingRayPath() {
    RayPath path = EndedRayPath();
    path.straight = true;
    return path;
}

bool IsRestingRayPath(RayPath path) {
    return !path.alive && path.straight;
}

// 광선의 매질이 있는 byte다. 경로의 버퍼에서 모든 RayPath 뒤다.
uint PathMediumAddress(uint slot) {
    return PathTracingRoot.pathTracingState.y * RayPathBytes + slot * PathTracingMediumBytes;
}

// 표면 아래로 들어간 경로의 매질이 있는 byte다. 모든 매질의 뒤다.
uint PathWalkAddress(uint slot) {
    return PathTracingRoot.pathTracingState.y * (RayPathBytes + PathTracingMediumBytes) + slot * PathTracingWalkBytes;
}

// 이 광선이 매질이나 볼륨에서 산란할 수 있는가다. 더 튕길 수 없거나 마지막 추적이면 줄어들기만 한다.
bool MayPathScatter(RayPath path) {
    return path.bounces < PathTracingRoot.pathTracingState.w && !PathTracingHas(PathTracingLast);
}

// 이 광선이 매질에서 산란할 거리를 고르는 확률이다(PathMediumChoice).
float3 PathMediumChoiceOf(RayPath path, PathMedium medium) {
    return MayPathScatter(path) ? PathMediumChoice(medium, path.weight) : float3(0.0, 0.0, 0.0);
}
