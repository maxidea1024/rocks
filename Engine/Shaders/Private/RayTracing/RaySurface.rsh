// 히트에서 평가한 표면이다(Docs/Design/RayScene 8.3.3절, 배치는 Shared/RaySceneLayout.h). RayHitSurface.rsf가 광선 번호의
// 자리에 쓰고, 시각화와 히트의 조명이 읽는다.
//
// 사용 예:
//   const RaySurface surface = LoadRaySurface(raySurfaces, slot);
//   if (surface.found) { ... surface.diffuse, surface.normal ... }      // 거짓이면 셰이더나 텍스처가 아직 없다
#pragma once

#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

struct RaySurface {
    bool found;
    // 블렌드가 AlphaHoldout이다. 경로 추적만 쓴다(13.12절).
    bool holdout;
    uint shadingModel;
    float roughness;
    float3 diffuse;
    float3 f0;
    // 셰이딩 법선과, 광선이 온 쪽을 보는 면 법선이다(world, 단위 길이).
    float3 normal;
    float3 geometryNormal;
    // 빛이 비쳐 나오는 모델의 색이다. 아니면 0이다.
    float3 subsurface;
    // 노출을 곱한 값이다.
    float3 emissive;
    float opacity;
};

// 어두운 색의 단계를 촘촘히 두려고 제곱근을 담는다.
uint PackRaySurfaceColor(float3 color) {
    return PackRGB10A2Unorm(float4(sqrt(saturate(color)), 0.0));
}

float3 UnpackRaySurfaceColor(uint packed) {
    const float3 root = UnpackRGB10A2Unorm(packed).xyz;
    return root * root;
}

uint PackRaySurfaceNormal(float3 normal) {
    const uint2 code = QuantizeOctahedral(normal, 16u);
    return code.x | (code.y << 16u);
}

float3 UnpackRaySurfaceNormal(uint packed) {
    return DequantizeOctahedral(uint2(packed & 0xFFFFu, packed >> 16u), 16u);
}

void StoreRaySurface(RWByteAddressBuffer output, uint slot, RaySurface surface) {
    // half의 최댓값이다.
    const float3 emissive = min(max(surface.emissive, 0.0), 65504.0);
    const uint state = surface.found ? RaySurfaceFound | (surface.shadingModel << RaySurfaceModelShift) |
                                           (surface.holdout ? RaySurfaceHoldout : 0u) |
                                           EncodeUnorm(saturate(surface.roughness), 16u)
                                     : 0u;
    const uint address = slot * RaySurfaceBytes;
    output.Store4(address, uint4(state, PackRaySurfaceColor(surface.diffuse), PackRaySurfaceColor(surface.f0),
                                 PackRaySurfaceNormal(surface.normal)));
    output.Store4(address + 16u,
                  uint4(PackRaySurfaceNormal(surface.geometryNormal), PackRaySurfaceColor(surface.subsurface),
                        PackHalf2(emissive.xy), PackHalf2(float2(emissive.z, saturate(surface.opacity)))));
}

RaySurface LoadRaySurface(ByteAddressBuffer surfaces, uint slot) {
    const uint4 first = surfaces.Load4(slot * RaySurfaceBytes);
    const uint4 second = surfaces.Load4(slot * RaySurfaceBytes + 16u);
    const float2 last = UnpackHalf2(second.w);
    RaySurface surface;
    surface.found = (first.x & RaySurfaceFound) != 0u;
    surface.holdout = (first.x & RaySurfaceHoldout) != 0u;
    surface.shadingModel = (first.x >> RaySurfaceModelShift) & RaySurfaceModelMask;
    surface.roughness = DecodeUnorm(first.x & 0xFFFFu, 16u);
    surface.diffuse = UnpackRaySurfaceColor(first.y);
    surface.f0 = UnpackRaySurfaceColor(first.z);
    surface.normal = UnpackRaySurfaceNormal(first.w);
    surface.geometryNormal = UnpackRaySurfaceNormal(second.x);
    surface.subsurface = UnpackRaySurfaceColor(second.y);
    surface.emissive = float3(UnpackHalf2(second.z), last.x);
    surface.opacity = last.y;
    return surface;
}
