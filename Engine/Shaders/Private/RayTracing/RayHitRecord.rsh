// 광선 하나가 맞은 자리의 기록이다(Docs/Design/RayScene 8.3.2절, 배치는 Shared/RaySceneLayout.h). 추적하는 pass가 광선
// 번호의 자리에 쓰고, 모으는 CS(RayHitGather.rsf)와 평가하는 CS(RayHitSurface.rsf)가 읽는다.
//
// 사용 예:
//   const RaySceneHit hit = TraceRayScene(ray, RAY_FLAG_NONE, RayMaskOpaque);
//   StoreRayHitRecord(rayHitsOutput, slot, MakeRayHitRecord(hit, ray.Direction, width));    // RaySceneCommon.rsh 뒤
//   const RayHitRecord record = LoadRayHitRecord(rayHits, slot);
#pragma once

#include "/Engine/Private/Math/UnitVectorEncoding.rsh"
#include "/Engine/Shared/RaySceneLayout.h"

struct RayHitRecord {
    bool found;
    // 매질에서 산란했다. found는 거짓이고, 방향과 거리와 폭만 있다. 경로 추적만 쓴다.
    bool medium;
    // 행성의 땅에 닿았다. found와 medium은 거짓이다. 경로 추적만 쓴다.
    bool ground;
    // medium이면서, 국소 광원의 빛을 광선 위에서 이미 더한 자리다(13.10절). 경로 추적만 쓴다.
    bool segment;
    // 구획 테이블의 자리, GPU Scene 행, 구획 안의 삼각형이다.
    uint geometry;
    uint sceneRow;
    uint primitive;
    // 정점 1과 2의 무게다.
    float2 barycentrics;
    bool frontFace;
    float3 direction;
    // 광선 시작에서의 거리와, 그 거리에서 광선이 퍼진 폭(cm)이다.
    float distanceAlong;
    float coneWidth;
};

#if defined(RAY_SCENE_COMMON)
RayHitRecord MakeRayHitRecord(RaySceneHit hit, float3 direction, float coneWidth) {
    RayHitRecord record;
    record.found = hit.found;
    record.medium = false;
    record.ground = false;
    record.segment = false;
    record.geometry = hit.geometry;
    record.sceneRow = hit.sceneRow;
    record.primitive = hit.primitive;
    record.barycentrics = hit.barycentrics;
    record.frontFace = hit.frontFace;
    record.direction = direction;
    record.distanceAlong = hit.distanceAlong;
    record.coneWidth = coneWidth;
    return record;
}
#endif

void StoreRayHitRecord(RWByteAddressBuffer output, uint slot, RayHitRecord record) {
    const uint2 direction = QuantizeOctahedral(record.direction, 16u);
    const uint place = record.geometry | (record.frontFace ? RayHitFrontFace : 0u);
    const uint missed = record.medium || record.ground ? RayHitMedium : RayHitNone;
    const uint missedRow = record.ground ? RayHitGroundRow : (record.segment ? RayHitSegmentRow : 0u);
    const uint address = slot * RayHitRecordBytes;
    output.Store4(address, uint4(record.found ? place : missed, record.found ? record.sceneRow : missedRow,
                                 record.primitive, asuint(record.barycentrics.x)));
    output.Store4(address + 16u, uint4(asuint(record.barycentrics.y), direction.x | (direction.y << 16u),
                                       asuint(record.distanceAlong), asuint(record.coneWidth)));
}

RayHitRecord LoadRayHitRecordWords(uint4 first, uint4 second) {
    RayHitRecord record;
    record.found = first.x < RayHitMedium;
    record.medium = first.x == RayHitMedium && first.y != RayHitGroundRow;
    record.ground = first.x == RayHitMedium && first.y == RayHitGroundRow;
    record.segment = first.x == RayHitMedium && first.y == RayHitSegmentRow;
    record.geometry = first.x & ~RayHitFrontFace;
    record.sceneRow = first.y;
    record.primitive = first.z;
    record.barycentrics = float2(asfloat(first.w), asfloat(second.x));
    record.frontFace = (first.x & RayHitFrontFace) != 0u;
    record.direction = DequantizeOctahedral(uint2(second.y & 0xFFFFu, second.y >> 16u), 16u);
    record.distanceAlong = asfloat(second.z);
    record.coneWidth = asfloat(second.w);
    return record;
}

RayHitRecord LoadRayHitRecord(ByteAddressBuffer hits, uint slot) {
    const uint address = slot * RayHitRecordBytes;
    return LoadRayHitRecordWords(hits.Load4(address), hits.Load4(address + 16u));
}

RayHitRecord LoadRayHitRecord(RWByteAddressBuffer hits, uint slot) {
    const uint address = slot * RayHitRecordBytes;
    return LoadRayHitRecordWords(hits.Load4(address), hits.Load4(address + 16u));
}
