// 히트의 표면이 빛을 지나게 하는 방식과 몫이다(Docs/Design/RayScene 10.13.2·10.14.1절). 경로 추적만 쓴다. 표면(RaySurface.rsh)과
// 같은 버퍼에서 모든 표면의 뒤에 있고, 시작 byte는 광선 수 × RaySurfaceBytes, 간격은 RaySurfacePathBytes다(그 사이에
// RaySurfaceDetail이 있다). 자체발광에는 이미 되비추는 몫을 곱했다.
//
// 사용 예:
//   const RaySurfaceTransparency behind = LoadRaySurfaceTransparency(raySurfaces, firstByte, slot);
//   if (behind.kind == RaySurfaceKindSolid) { ... behind.color, behind.ior ... }
#pragma once

#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

struct RaySurfaceTransparency {
    // RaySurfaceKind* 가운데 하나다.
    uint kind;
    // 곧은 투과: 뒤의 빛에 곱하는 색, 속이 찬 유리와 물: 소멸 계수(1/cm), 얇은 유리: 판의 투과색이다.
    float3 color;
    // 곧은 투과: BRDF에 곱하는 비율, 유리: opacity(유리가 아니라 보통 표면으로 되비추는 비율)다.
    float coverage;
    // 물이 산란하는 빛의 비율이다. 다른 종류는 0이다.
    float3 albedo;
    // 굴절률이다. 0이면 빛이 꺾이지 않는다.
    float ior;
    // 물: 위상 g, 얇은 유리: 표면이 덮는 비율, 속이 찬 유리: 표면이 덮지 않아 곧게 지나는 비율, 볼륨 조명을 받는 반투명
    // (RaySurfaceModelVolumetric): 방향성의 절반이다.
    float detail;
};

// 불투명한 표면이다.
RaySurfaceTransparency OpaqueRaySurface() {
    RaySurfaceTransparency behind;
    behind.kind = RaySurfaceKindStraight;
    behind.color = float3(0.0, 0.0, 0.0);
    behind.coverage = 1.0;
    behind.albedo = float3(0.0, 0.0, 0.0);
    behind.ior = 0.0;
    behind.detail = 0.0;
    return behind;
}

// 굴절하는 표면이 덮지 않아 빛이 곧게 지나는 비율이다. 물은 표면을 모두 덮고 detail이 위상 g라서 0이다.
float RaySurfaceUncovered(RaySurfaceTransparency behind) {
    float uncovered = 0.0;
    if (behind.kind == RaySurfaceKindSolid) {
        uncovered = behind.detail;
    } else if (behind.kind == RaySurfaceKindThin) {
        uncovered = 1.0 - behind.detail;
    }

    return uncovered;
}

void StoreRaySurfaceTransparency(RWByteAddressBuffer output, uint firstByte, uint slot,
                                 RaySurfaceTransparency behind) {
    // half의 최댓값이다.
    const float3 color = min(max(behind.color, 0.0), 65504.0);
    output.Store4(firstByte + slot * RaySurfacePathBytes,
                  uint4(PackHalf2(color.xy), PackHalf2(float2(color.z, saturate(behind.coverage))),
                        PackRGB10A2Unorm(float4(saturate(behind.albedo), 0.0)) | (behind.kind << RaySurfaceKindShift),
                        PackHalf2(float2(clamp(behind.ior, 0.0, 65504.0), clamp(behind.detail, -1.0, 1.0)))));
}

RaySurfaceTransparency LoadRaySurfaceTransparency(ByteAddressBuffer surfaces, uint firstByte, uint slot) {
    const uint4 words = surfaces.Load4(firstByte + slot * RaySurfacePathBytes);
    const float2 second = UnpackHalf2(words.y);
    const float2 last = UnpackHalf2(words.w);
    RaySurfaceTransparency behind;
    behind.kind = words.z >> RaySurfaceKindShift;
    behind.color = float3(UnpackHalf2(words.x), second.x);
    behind.coverage = second.y;
    behind.albedo = UnpackRGB10A2Unorm(words.z).xyz;
    behind.ior = last.x;
    behind.detail = last.y;
    return behind;
}
