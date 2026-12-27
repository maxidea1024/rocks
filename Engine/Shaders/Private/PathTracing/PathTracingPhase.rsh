// 볼륨에서 산란한 자리의 위상 함수다(Docs/Design/RayScene 13.2절). Rayleigh와 Henyey-Greenstein을 채널마다 다른 비율로 섞는다.
// 추적하는 pass가 광선의 매질 칸(PathTracingMedium.rsh)에 적고 비추는 pass가 읽는다. 볼륨은 유리나 물 안에서 보지 않으므로 두
// 쓰임이 겹치지 않는다.
//
//   word 0: Rayleigh의 몫 rgb(10 bit씩),  word 1: Henyey-Greenstein의 g(half),  word 3: PathMediumHoldsPhase
//
// 사용 예:
//   StorePathPhase(rayPathsOutput, PathMediumAddress(slot), phase);
//   const float3 value = EvaluatePathPhase(phase, dot(toViewer, direction));
#pragma once

#include "/Engine/Private/Common/HenyeyGreenstein.rsh"
#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Private/Math/MathConstants.rsh"
#include "/Engine/Private/Math/SampleWarping.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

struct PathPhase {
    // 채널마다 Rayleigh로 흩어지는 비율이다. 나머지는 Henyey-Greenstein이다.
    float3 rayleigh;
    float g;
};

PathPhase MakePathPhase(float g) {
    PathPhase phase;
    phase.rayleigh = float3(0.0, 0.0, 0.0);
    phase.g = g;
    return phase;
}

bool HoldsPathPhase(uint4 words) {
    return (words.w & PathMediumHoldsPhase) != 0u;
}

PathPhase UnpackPathPhase(uint4 words) {
    PathPhase phase;
    phase.rayleigh = float3(words.x & 1023u, (words.x >> 10u) & 1023u, (words.x >> 20u) & 1023u) / 1023.0;
    phase.g = UnpackHalf2(words.y).x;
    return phase;
}

void StorePathPhase(RWByteAddressBuffer output, uint address, PathPhase phase) {
    const uint3 shares = (uint3)round(saturate(phase.rayleigh) * 1023.0);
    output.Store4(address, uint4(shares.x | (shares.y << 10u) | (shares.z << 20u), PackHalf2(float2(phase.g, 0.0)), 0u,
                                 PathMediumHoldsPhase));
}

float RayleighPhase(float cosine) {
    return 0.75 * HenyeyGreensteinInvFourPi * (1.0 + cosine * cosine);
}

// 방향을 고를 때 Rayleigh를 쓸 비율이다.
float PathPhaseChoice(PathPhase phase) {
    return dot(phase.rayleigh, float3(1.0, 1.0, 1.0) / 3.0);
}

// cosine은 dot(광선이 온 쪽을 보는 방향, 떠나는 방향)이다.
float3 EvaluatePathPhase(PathPhase phase, float cosine) {
    return lerp(HenyeyGreensteinPhase(phase.g, cosine).xxx, RayleighPhase(cosine).xxx, phase.rayleigh);
}

float PathPhasePdf(PathPhase phase, float cosine) {
    return lerp(HenyeyGreensteinPhase(phase.g, cosine), RayleighPhase(cosine), PathPhaseChoice(phase));
}

// 광선이 가던 방향이 +z인 좌표의 방향이다.
float3 SamplePathPhase(PathPhase phase, float2 random, float lobeRandom) {
    float3 direction;
    if (lobeRandom < PathPhaseChoice(phase)) {
        // cosine³ + 3 cosine = 8 random − 4의 해다.
        const float quarter = 4.0 * random.x - 2.0;
        const float root = pow(abs(quarter) + sqrt(quarter * quarter + 1.0), 1.0 / 3.0);
        const float cosine = clamp((root - 1.0 / root) * (quarter < 0.0 ? -1.0 : 1.0), -1.0, 1.0);
        const float angle = TwoPi * random.y;
        const float sine = sqrt(1.0 - cosine * cosine);
        direction = float3(cos(angle) * sine, sin(angle) * sine, cosine);
    } else {
        direction = HenyeyGreensteinDirection(random, phase.g);
    }

    return direction;
}
