// 볼륨에서 산란한 자리의 위상 함수다(Docs/Design/RayScene 13.2절). Rayleigh와 Henyey-Greenstein, 구름의 것을 채널마다 다른
// 비율로 섞는다. 추적하는 pass가 광선의 매질 칸(PathTracingMedium.rsh)에 적고 비추는 pass가 읽는다. 볼륨은 유리나 물 안에서 보지
// 않으므로 두 쓰임이 겹치지 않는다. word의 배치는 13.2절의 표다.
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

// 구름의 g가 넘지 못하는 크기다. 1이면 위상 함수가 한 방향에 모여 유한하지 않다.
static const float PathCloudSharpestPhase = 0.99;

struct PathPhase {
    // 채널마다 Rayleigh로 흩어지는 비율과 구름이 흩뜨리는 비율이다. 나머지는 g의 Henyey-Greenstein이다.
    float3 rayleigh;
    float3 cloud;
    float g;
    // 구름의 g 둘과, 둘째를 섞는 비율이다.
    float2 cloudG;
    float cloudBlend;
    // 구름에서 고르게 흩어지는 몫이다.
    float cloudEven;
    // 이 자리에서 광원을 보는 그림자 광선이 구름의 소멸에 곱하는 배수다. 1보다 작으면 다중 산란의 옥타브다(13.9절).
    float cloudShadow;
};

PathPhase MakePathPhase(float g) {
    PathPhase phase;
    phase.rayleigh = float3(0.0, 0.0, 0.0);
    phase.cloud = float3(0.0, 0.0, 0.0);
    phase.g = g;
    phase.cloudG = float2(0.0, 0.0);
    phase.cloudBlend = 0.0;
    phase.cloudEven = 0.0;
    phase.cloudShadow = 1.0;
    return phase;
}

bool HoldsPathPhase(uint4 words) {
    return (words.w & PathMediumHoldsPhase) != 0u;
}

uint PackPathShares(float3 shares) {
    const uint3 levels = (uint3)round(saturate(shares) * 1023.0);
    return levels.x | (levels.y << 10u) | (levels.z << 20u);
}

float3 UnpackPathShares(uint word) {
    return float3(word & 1023u, (word >> 10u) & 1023u, (word >> 20u) & 1023u) / 1023.0;
}

uint4 PackPathPhase(PathPhase phase) {
    const float2 cloudG = clamp(phase.cloudG, -PathCloudSharpestPhase, PathCloudSharpestPhase);
    const uint second = (uint)round((cloudG.y + 1.0) * 127.0);
    const uint blend = (uint)round(saturate(phase.cloudBlend) * 127.0);
    const uint even = (uint)round(saturate(phase.cloudEven) * 127.0);
    // 작은 배수가 0이 되지 않게 제곱근을 담는다.
    const uint shadow = (uint)round(sqrt(saturate(phase.cloudShadow)) * 255.0);
    return uint4(PackPathShares(phase.rayleigh), PackHalf2(float2(phase.g, cloudG.x)), PackPathShares(phase.cloud),
                 PathMediumHoldsPhase | (second << 22u) | (blend << 15u) | (even << 8u) | shadow);
}

PathPhase UnpackPathPhase(uint4 words) {
    const float2 lobes = UnpackHalf2(words.y);
    const float shadow = float(words.w & 255u) / 255.0;
    PathPhase phase;
    phase.rayleigh = UnpackPathShares(words.x);
    phase.cloud = UnpackPathShares(words.z);
    phase.g = lobes.x;
    phase.cloudG = float2(lobes.y, float((words.w >> 22u) & 255u) / 127.0 - 1.0);
    phase.cloudBlend = float((words.w >> 15u) & 127u) / 127.0;
    phase.cloudEven = float((words.w >> 8u) & 127u) / 127.0;
    phase.cloudShadow = shadow * shadow;
    return phase;
}

void StorePathPhase(RWByteAddressBuffer output, uint address, PathPhase phase) {
    output.Store4(address, PackPathPhase(phase));
}

float RayleighPhase(float cosine) {
    return 0.75 * HenyeyGreensteinInvFourPi * (1.0 + cosine * cosine);
}

float CloudPhase(PathPhase phase, float cosine) {
    const float shaped = lerp(HenyeyGreensteinPhase(phase.cloudG.x, cosine),
                              HenyeyGreensteinPhase(phase.cloudG.y, cosine), phase.cloudBlend);
    return lerp(shaped, HenyeyGreensteinInvFourPi, phase.cloudEven);
}

// 채널마다의 비율 셋이다: Rayleigh, 구름, 나머지. 담을 때 반올림한 합이 1을 조금 넘을 수 있다.
float3 PathPhaseRest(PathPhase phase) {
    return max(1.0 - phase.rayleigh - phase.cloud, 0.0);
}

// 방향을 고를 때 그 lobe를 쓸 비율이다.
float PathPhaseChoice(float3 shares) {
    return dot(shares, float3(1.0, 1.0, 1.0) / 3.0);
}

// cosine은 dot(광선이 온 쪽을 보는 방향, 떠나는 방향)이다.
float3 EvaluatePathPhase(PathPhase phase, float cosine) {
    return phase.rayleigh * RayleighPhase(cosine) + phase.cloud * CloudPhase(phase, cosine) +
           PathPhaseRest(phase) * HenyeyGreensteinPhase(phase.g, cosine);
}

float PathPhasePdf(PathPhase phase, float cosine) {
    const float rayleigh = PathPhaseChoice(phase.rayleigh);
    const float cloud = PathPhaseChoice(phase.cloud);
    return rayleigh * RayleighPhase(cosine) + cloud * CloudPhase(phase, cosine) +
           max(1.0 - rayleigh - cloud, 0.0) * HenyeyGreensteinPhase(phase.g, cosine);
}

float3 RayleighDirection(float2 random) {
    // cosine³ + 3 cosine = 8 random − 4의 해다.
    const float quarter = 4.0 * random.x - 2.0;
    const float root = pow(abs(quarter) + sqrt(quarter * quarter + 1.0), 1.0 / 3.0);
    const float cosine = clamp((root - 1.0 / root) * (quarter < 0.0 ? -1.0 : 1.0), -1.0, 1.0);
    const float angle = TwoPi * random.y;
    const float sine = sqrt(1.0 - cosine * cosine);
    return float3(cos(angle) * sine, sin(angle) * sine, cosine);
}

// 광선이 가던 방향이 +z인 좌표의 방향이다.
float3 SamplePathPhase(PathPhase phase, float2 random, float lobeRandom) {
    const float rayleigh = PathPhaseChoice(phase.rayleigh);
    const float cloud = PathPhaseChoice(phase.cloud);
    float3 direction;
    if (lobeRandom < rayleigh) {
        direction = RayleighDirection(random);
    } else {
        float g = phase.g;
        if (lobeRandom < rayleigh + cloud) {
            // 난수 하나를 구름의 lobe 셋(고른 것, g 둘)으로 늘려 다시 쓴다.
            const float inner = (lobeRandom - rayleigh) / cloud;
            const float shaped = (inner - phase.cloudEven) / max(1.0 - phase.cloudEven, 1.0e-6);
            g = inner < phase.cloudEven ? 0.0 : (shaped < phase.cloudBlend ? phase.cloudG.y : phase.cloudG.x);
        }

        direction = HenyeyGreensteinDirection(random, g);
    }

    return direction;
}
