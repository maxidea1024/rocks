// 광선 하나가 맞은 자리와 거기서 나가는 빛이다(Docs/Design/RayScene 8.4.2절, 배치는 Shared/RaySceneLayout.h). 자리는 추적하는
// pass가 히트 기록(RayHitRecord.rsh)과 함께 쓰고, 빛은 히트를 비추는 CS(Radia/RadiaRayHitLighting.rsf)가 쓴다. 히트 기록의 방향은
// 16 bit로 줄인 것이라 먼 자리를 되돌리면 어긋난다. 그래서 자리를 따로 담는다.
//
// 사용 예:
//   StoreRayHitPlace(rayHitPlacesOutput, slot, place);
//   const RayHitPlace place = LoadRayHitPlace(rayHitPlaces, slot);
//   const RayHitLight light = LoadRayHitLight(rayHitLights, slot);
//   if (light.lit) { ... light.radiance ... }
#pragma once

#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

struct RayHitPlace {
    // 카메라에 상대적인 world(cm)다.
    float3 position;
    // 광선 쪽을 보는 면 법선이다.
    float3 normal;
    bool lit;
    bool readsCache;
    bool moving;
    // 경로 추적만 쓴다: 빛을 내지 않고 가리기만 한다(13.12절).
    bool holdout;
};

struct RayHitLight {
    // 거짓이면 표면을 구하지 못해 비추지 않았다.
    bool lit;
    // 노출을 곱한 값이다.
    float3 radiance;
};

RayHitPlace NoRayHitPlace() {
    RayHitPlace place;
    place.position = float3(0.0, 0.0, 0.0);
    place.normal = float3(0.0, 0.0, 1.0);
    place.lit = false;
    place.readsCache = false;
    place.moving = false;
    place.holdout = false;
    return place;
}

void StoreRayHitPlace(RWByteAddressBuffer output, uint slot, RayHitPlace place) {
    const uint2 normal = QuantizeOctahedral(place.normal, RayHitPlaceNormalBits);
    const uint flags = (place.lit ? RayHitPlaceLit : 0u) | (place.readsCache ? RayHitPlaceReadsCache : 0u) |
                       (place.moving ? RayHitPlaceMoving : 0u) | (place.holdout ? RayHitPlaceHoldout : 0u);
    output.Store4(slot * RayHitPlaceBytes,
                  uint4(asuint(place.position), normal.x | (normal.y << RayHitPlaceNormalBits) | flags));
}

RayHitPlace LoadRayHitPlaceWords(uint4 stored) {
    const uint mask = (1u << RayHitPlaceNormalBits) - 1u;
    RayHitPlace place;
    place.position = asfloat(stored.xyz);
    place.normal = DequantizeOctahedral(uint2(stored.w & mask, (stored.w >> RayHitPlaceNormalBits) & mask),
                                        RayHitPlaceNormalBits);
    place.lit = (stored.w & RayHitPlaceLit) != 0u;
    place.readsCache = (stored.w & RayHitPlaceReadsCache) != 0u;
    place.moving = (stored.w & RayHitPlaceMoving) != 0u;
    place.holdout = (stored.w & RayHitPlaceHoldout) != 0u;
    return place;
}

RayHitPlace LoadRayHitPlace(ByteAddressBuffer places, uint slot) {
    return LoadRayHitPlaceWords(places.Load4(slot * RayHitPlaceBytes));
}

RayHitPlace LoadRayHitPlace(RWByteAddressBuffer places, uint slot) {
    return LoadRayHitPlaceWords(places.Load4(slot * RayHitPlaceBytes));
}

// 유한하지 않은 값과 음수는 0이 된다.
void StoreRayHitLight(RWByteAddressBuffer output, uint slot, RayHitLight light) {
    // half의 최댓값이다.
    const float3 radiance = min(max(light.radiance, 0.0), 65504.0);
    output.Store2(slot * RayHitLightBytes,
                  uint2(PackHalf2(radiance.xy), PackHalf2(float2(radiance.z, light.lit ? 1.0 : 0.0))));
}

RayHitLight LoadRayHitLightWords(uint2 stored) {
    const float2 last = UnpackHalf2(stored.y);
    RayHitLight light;
    light.lit = last.y > 0.0;
    light.radiance = float3(UnpackHalf2(stored.x), last.x);
    return light;
}

RayHitLight LoadRayHitLight(ByteAddressBuffer lights, uint slot) {
    return LoadRayHitLightWords(lights.Load2(slot * RayHitLightBytes));
}

RayHitLight LoadRayHitLight(RWByteAddressBuffer lights, uint slot) {
    return LoadRayHitLightWords(lights.Load2(slot * RayHitLightBytes));
}
