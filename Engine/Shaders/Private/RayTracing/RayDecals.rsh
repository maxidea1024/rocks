// 광선이 맞은 자리마다 데칼을 쌓은 기록이다(Docs/Design/RayScene 10.15.3절). 경로 추적만 쓴다. 표면(RaySurface.rsh)과 같은
// 버퍼에서 투과의 뒤에 있다. 색과 법선과 거칠기는 DBuffer처럼 opacity를 곱한 값과 1 − 쌓인 opacity다.
//
// 사용 예:
//   RayDecalRecord record = LoadRayDecalRecord(raySurfacesOutput, firstByte, slot);
//   if (record.coneWidth >= 0.0) { ... record.values, record.emissive ... }
#pragma once

#include "/Engine/Private/Decal/DBufferDecode.rsh"
#include "/Engine/Private/Math/BitPacking.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

struct RayDecalRecord {
    // 카메라에 상대적인 world(cm)다.
    float3 position;
    // 광선이 퍼진 폭(cm)이다. 음수면 데칼을 받지 않는 자리다.
    float coneWidth;
    DBufferData values;
    // 노출을 곱한 값이다.
    float3 emissive;
};

// 데칼이 아직 없는 기록이다.
RayDecalRecord EmptyRayDecalRecord(float3 position, float coneWidth) {
    RayDecalRecord record;
    record.position = position;
    record.coneWidth = coneWidth;
    record.values = NoDBufferData();
    record.emissive = float3(0.0, 0.0, 0.0);
    return record;
}

uint2 PackRayDecalValue(float3 value, float opacity) {
    return uint2(PackHalf2(value.xy), PackHalf2(float2(value.z, opacity)));
}

void StoreRayDecalValues(RWByteAddressBuffer output, uint firstByte, uint slot, RayDecalRecord record) {
    // half의 최댓값이다.
    const float3 emissive = min(max(record.emissive, 0.0), 65504.0);
    const DBufferData values = record.values;
    const float3 surface = float3(values.preMulMetallic, values.preMulSpecular, values.preMulRoughness);
    const uint address = firstByte + slot * RayDecalRecordBytes + 16u;
    output.Store4(address, uint4(PackRayDecalValue(values.preMulColor, values.colorOpacity),
                                 PackRayDecalValue(values.preMulWorldNormal, values.normalOpacity)));
    output.Store4(address + 16u,
                  uint4(PackRayDecalValue(surface, values.roughnessOpacity), PackRayDecalValue(emissive, 0.0)));
}

void StoreRayDecalRecord(RWByteAddressBuffer output, uint firstByte, uint slot, RayDecalRecord record) {
    output.Store4(firstByte + slot * RayDecalRecordBytes, asuint(float4(record.position, record.coneWidth)));
    StoreRayDecalValues(output, firstByte, slot, record);
}

RayDecalRecord LoadRayDecalRecord(RWByteAddressBuffer records, uint firstByte, uint slot) {
    const uint address = firstByte + slot * RayDecalRecordBytes;
    const float4 place = asfloat(records.Load4(address));
    const uint4 first = records.Load4(address + 16u);
    const uint4 second = records.Load4(address + 32u);
    const float2 colorEnd = UnpackHalf2(first.y);
    const float2 normalEnd = UnpackHalf2(first.w);
    const float2 surfaceStart = UnpackHalf2(second.x);
    const float2 surfaceEnd = UnpackHalf2(second.y);
    RayDecalRecord record;
    record.position = place.xyz;
    record.coneWidth = place.w;
    record.values.preMulColor = float3(UnpackHalf2(first.x), colorEnd.x);
    record.values.colorOpacity = colorEnd.y;
    record.values.preMulWorldNormal = float3(UnpackHalf2(first.z), normalEnd.x);
    record.values.normalOpacity = normalEnd.y;
    record.values.preMulMetallic = surfaceStart.x;
    record.values.preMulSpecular = surfaceStart.y;
    record.values.preMulRoughness = surfaceEnd.x;
    record.values.roughnessOpacity = surfaceEnd.y;
    record.emissive = float3(UnpackHalf2(second.z), UnpackHalf2(second.w).x);
    return record;
}
