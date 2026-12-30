// 경로가 지나는 매질이다(Docs/Design/RayScene 10.14.4절, UE PathTracingMedium.ush와 PathTracingVolumeSampling.ush의 분광 추출).
// 유리와 물로 들어가면 소멸 계수와 산란 계수를 더하고 나오면 뺀다. 광선마다의 것은 경로의 버퍼에서 모든 RayPath 뒤에 있다.
//
// 산란하는 매질에서는 추적하는 pass가 산란할 거리를 고르고(ChoosePathMediumDistance), 비추는 pass가 같은 값으로 무게를
// 구한다(PathMediumTravel). 채널마다 소멸이 다르므로 채널 하나를 골라 거리를 뽑고 세 채널의 확률을 합친 값으로 나눈다.
//
// 사용 예:
//   const PathMedium medium = LoadPathMedium(rayPaths, rays * RayPathBytes + slot * PathTracingMediumBytes);
//   path.weight *= PathMediumTravel(medium, choice, distance, false);
#pragma once

#include "/Engine/Private/Color/ColorSpaces.rsh"
#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Private/Math/ScalarMath.rsh"
#include "/Engine/Private/RayTracing/RaySurfaceTransparency.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

struct PathMedium {
    // 1 cm마다의 소멸 계수와 산란 계수, Henyey-Greenstein의 g다.
    float3 extinction;
    float3 scattering;
    float phaseG;
};

// 볼륨에서 산란한 자리의 위상 함수(PathTracingPhase.rsh)가 든 칸은 빈 매질이다.
PathMedium MakePathMedium(uint4 stored) {
    const uint4 words = (stored.w & PathMediumHoldsPhase) != 0u ? uint4(0u, 0u, 0u, 0u) : stored;
    const float2 second = UnpackHalf2(words.y);
    PathMedium medium;
    medium.extinction = float3(UnpackHalf2(words.x), second.x);
    medium.phaseG = second.y;
    medium.scattering = float3(UnpackHalf2(words.z), UnpackHalf2(words.w).x);
    return medium;
}

uint4 PackPathMedium(PathMedium medium) {
    // half의 최댓값이다.
    const float3 extinction = min(medium.extinction, 65504.0);
    const float3 scattering = min(medium.scattering, 65504.0);
    return uint4(PackHalf2(extinction.xy), PackHalf2(float2(extinction.z, medium.phaseG)), PackHalf2(scattering.xy),
                 PackHalf2(float2(scattering.z, 0.0)));
}

PathMedium LoadPathMedium(ByteAddressBuffer source, uint address) {
    return MakePathMedium(source.Load4(address));
}

PathMedium LoadPathMedium(RWByteAddressBuffer source, uint address) {
    return MakePathMedium(source.Load4(address));
}

void StorePathMedium(RWByteAddressBuffer output, uint address, PathMedium medium) {
    output.Store4(address, PackPathMedium(medium));
}

// 매질을 담는 표면인가다.
bool BoundsPathMedium(RaySurfaceTransparency surface) {
    return surface.kind == RaySurfaceKindSolid || surface.kind == RaySurfaceKindWater;
}

// 표면을 지난 뒤의 매질이다. 들어가면 표면의 값을 더하고, 나오면 뺀다. 위상 g는 소멸 계수의 밝기로 섞는다. clampsToZero가
// 거짓이면 음수를 남긴다(카메라의 매질을 구할 때 나온 면을 먼저 센다).
PathMedium CrossPathMedium(PathMedium medium, RaySurfaceTransparency surface, bool enters, bool clampsToZero) {
    const float side = enters ? 1.0 : -1.0;
    const float before = max(Luminance(medium.extinction), 0.0);
    const float added = Luminance(surface.color);
    const float phase = surface.kind == RaySurfaceKindWater ? surface.detail : 0.0;
    PathMedium result;
    result.extinction = medium.extinction + surface.color * side;
    result.scattering = medium.scattering + surface.color * surface.albedo * side;
    result.phaseG = before + added > 0.0 ? lerp(medium.phaseG, phase, added / (before + added)) : 0.0;
    if (clampsToZero) {
        result.extinction = max(result.extinction, 0.0);
        result.scattering = clamp(result.scattering, 0.0, result.extinction);
    }

    return result;
}

// 채널마다 거리를 고를 확률이다. 산란하는 빛이 많은 채널을 더 고른다. 모두 0이면 산란하지 않는다.
float3 PathMediumChoice(PathMedium medium, float3 weight) {
    const float3 scattered = weight * (medium.scattering / max(medium.extinction, 1.0e-20));
    const float total = scattered.x + scattered.y + scattered.z;
    return total > 0.0 ? scattered / total : float3(0.0, 0.0, 0.0);
}

// 산란할 때까지의 거리(cm)다. choice의 합은 1이어야 한다. 난수 하나를 남은 구간으로 늘려 다시 쓴다.
float ChoosePathMediumDistance(PathMedium medium, float3 choice, float random) {
    float extinction = medium.extinction.z;
    float remaining = (random - choice.x - choice.y) / max(choice.z, 1.0e-20);
    if (random < choice.x) {
        extinction = medium.extinction.x;
        remaining = random / choice.x;
    } else if (random < choice.x + choice.y) {
        extinction = medium.extinction.y;
        remaining = (random - choice.x) / choice.y;
    }

    return -log(max(1.0 - saturate(remaining), 1.0e-7)) / max(extinction, 1.0e-20);
}

// distance만큼 지난 경로의 무게에 곱하는 값이다. choice가 0이면 줄어들기만 한다. scattered는 그 자리에서 산란했는가다.
float3 PathMediumTravel(PathMedium medium, float3 choice, float distance, bool scattered) {
    const float3 passed = exp(-medium.extinction * distance);
    float3 result = passed;
    if (any(choice > 0.0)) {
        const float3 value = scattered ? passed * medium.scattering : passed;
        const float pdf = dot(choice, scattered ? passed * medium.extinction : passed);
        result = pdf > 0.0 ? value / pdf : float3(0.0, 0.0, 0.0);
    }

    return result;
}
