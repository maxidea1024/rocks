// 여러 번 튕기는 반사 광선이 다음에 갈 길이다(Docs/Design/RayScene 8.4.7절, 배치는 Shared/RaySceneLayout.h). 히트를 비추는
// CS(Radia/RadiaRayHitLighting.rsf)가 광선 번호의 자리에 쓰고, 다음 광선을 쏘는 CS(Radia/RadiaRayBounceTrace.rsf)가 읽는다.
//
// 사용 예:
//   StoreRayPath(rayPathsOutput, slot, EndedRayPath());
//   const RayPath path = LoadRayPath(rayPaths, slot);
//   if (path.alive) { ... path.start, path.direction ... }
#pragma once

#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

struct RayPath {
    // 거짓이면 더 쏘지 않는다.
    bool alive;
    // 카메라에 상대적인 world(cm)와 단위 벡터다.
    float3 start;
    float3 direction;
    // 이 광선이 가져오는 빛에 곱하는 무게다.
    float3 weight;
    // 지나온 표면들의 거칠기를 쌓은 값이다.
    float roughness;
    // 시작에서 광선의 폭(cm)과, 1 cm마다 넓어지는 폭이다.
    float width;
    float spread;
    // 경로 추적만 쓴다: 카메라에서 꺾이지 않고 왔다, 그렇게 배경에 닿아 끝났다(weight가 배경의 투과. alive와 함께 참이면
    // 표면 아래를 걷는다 — PathTracing/PathTracingWalkEntry.rsh), 처음 산란한 lobe의
    // 종류(RayPathScatter* — 굴절은 산란이 아니다), 튕긴 횟수, 빗나갔을 때 하늘빛에 곱하는 무게(0–1)다.
    bool straight;
    bool background;
    uint scatter;
    uint bounces;
    float skyWeight;
};

// 아직 튕기지 않은 광선이다.
RayPath FirstRayPath() {
    RayPath path = (RayPath)0;
    path.direction = float3(0.0, 0.0, 1.0);
    path.weight = float3(1.0, 1.0, 1.0);
    path.skyWeight = 1.0;
    return path;
}

RayPath EndedRayPath() {
    RayPath path = (RayPath)0;
    path.direction = float3(0.0, 0.0, 1.0);
    return path;
}

void StoreRayPath(RWByteAddressBuffer output, uint slot, RayPath path) {
    // half의 최댓값이다.
    const float width = min(path.width, 65504.0);
    const uint2 direction = QuantizeOctahedral(path.direction, 16u);
    const uint skyWeight = (uint)(saturate(path.skyWeight) * 65535.0 + 0.5);
    const uint state = (path.alive ? RayPathAlive : 0u) | (path.straight ? RayPathStraight : 0u) |
                       (path.background ? RayPathBackground : 0u) | (path.scatter << RayPathScatterShift) |
                       (min(path.bounces, RayPathBounceMask) << RayPathBounceShift) |
                       (skyWeight << RayPathSkyWeightShift);
    const uint address = slot * RayPathBytes;
    output.Store4(address, uint4(asuint(path.start), direction.x | (direction.y << 16u)));
    output.Store4(address + 16u, uint4(PackHalf2(path.weight.xy), PackHalf2(float2(path.weight.z, path.roughness)),
                                       PackHalf2(float2(width, path.spread)), state));
}

RayPath LoadRayPathWords(uint4 first, uint4 second) {
    const float2 last = UnpackHalf2(second.y);
    const float2 cone = UnpackHalf2(second.z);
    RayPath path;
    path.alive = (second.w & RayPathAlive) != 0u;
    path.straight = (second.w & RayPathStraight) != 0u;
    path.background = (second.w & RayPathBackground) != 0u;
    path.scatter = (second.w >> RayPathScatterShift) & RayPathScatterMask;
    path.bounces = (second.w >> RayPathBounceShift) & RayPathBounceMask;
    path.skyWeight = (float)(second.w >> RayPathSkyWeightShift) / 65535.0;
    path.start = asfloat(first.xyz);
    path.direction = DequantizeOctahedral(uint2(first.w & 0xFFFFu, first.w >> 16u), 16u);
    path.weight = float3(UnpackHalf2(second.x), last.x);
    path.roughness = last.y;
    path.width = cone.x;
    path.spread = cone.y;
    return path;
}

RayPath LoadRayPath(ByteAddressBuffer paths, uint slot) {
    const uint address = slot * RayPathBytes;
    return LoadRayPathWords(paths.Load4(address), paths.Load4(address + 16u));
}

RayPath LoadRayPath(RWByteAddressBuffer paths, uint slot) {
    const uint address = slot * RayPathBytes;
    return LoadRayPathWords(paths.Load4(address), paths.Load4(address + 16u));
}
