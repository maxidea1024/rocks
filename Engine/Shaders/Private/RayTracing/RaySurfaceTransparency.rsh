// 히트의 표면이 뒤의 빛을 통과시키는 몫이다(Docs/Design/RayScene 10.13.2절). 경로 추적만 쓴다. 표면(RaySurface.rsh)과 같은
// 버퍼에서 모든 표면의 뒤에 있고, 시작 byte는 광선 수 × RaySurfaceBytes다.
//
// 사용 예:
//   const RaySurfaceTransparency behind = LoadRaySurfaceTransparency(raySurfaces, firstByte, slot);
#pragma once

#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

struct RaySurfaceTransparency {
    // 뒤의 빛에 곱하는 색과, BRDF에 곱하는 비율이다. 불투명한 표면은 0과 1이다.
    float3 transparency;
    float coverage;
};

void StoreRaySurfaceTransparency(RWByteAddressBuffer output, uint firstByte, uint slot,
                                 RaySurfaceTransparency behind) {
    // half의 최댓값이다.
    const float3 color = min(max(behind.transparency, 0.0), 65504.0);
    output.Store4(firstByte + slot * RaySurfaceTransparencyBytes,
                  uint4(PackHalf2(color.xy), PackHalf2(float2(color.z, saturate(behind.coverage))), 0u, 0u));
}

RaySurfaceTransparency LoadRaySurfaceTransparency(ByteAddressBuffer surfaces, uint firstByte, uint slot) {
    const uint2 words = surfaces.Load2(firstByte + slot * RaySurfaceTransparencyBytes);
    const float2 last = UnpackHalf2(words.y);
    RaySurfaceTransparency behind;
    behind.transparency = float3(UnpackHalf2(words.x), last.x);
    behind.coverage = last.y;
    return behind;
}
