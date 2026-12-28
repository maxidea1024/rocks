// 광선을 쏘는 CS를 둘로 나누어 그 사이에서 히트를 비추게 하는 함수다(Docs/Design/RayScene 8.4.2절). 퍼뮤테이션 RADIA_RAY_STAGE가
// 단계다: 0 = 한 번에 추적해 surface cache의 빛을 읽는다, 1 = 맞은 자리를 적기만 한다, 2 = 비춘 빛을 읽어 나머지를 한다.
//
// include하기 전에 RadiaSurfaceRay.rsh의 자원을 선언해야 한다. 1은 rayHitsOutput과 rayHitPlacesOutput, 2는 rayHits,
// rayHitPlaces, rayHitLights를 쓴다.
//
// 사용 예:
//   #if RADIA_RAY_STAGE == RADIA_RAY_STAGE_RECORD
//       RecordRadiaRayHit(slot, ray, FindRadiaSurfaceHit(ray), width, false);    // 쏘지 않은 thread는 RecordNoRadiaRayHit
//   #elif RADIA_RAY_STAGE == RADIA_RAY_STAGE_RESOLVE
//       const RadiaSurfaceRayHit hit = LoadRadiaRayHit(slot, ray, moving);
//   #endif
#pragma once

#include "/Engine/Private/Radia/RadiaSurfaceRay.rsh"
#include "/Engine/Private/RayTracing/RayHitPlace.rsh"
#include "/Engine/Private/RayTracing/RayHitRecord.rsh"

#define RADIA_RAY_STAGE_TRACE 0
#define RADIA_RAY_STAGE_RECORD 1
#define RADIA_RAY_STAGE_RESOLVE 2

#if RADIA_RAY_STAGE == RADIA_RAY_STAGE_RECORD
// 감싼 묶음 수 때문에 버퍼의 끝을 넘는 번호가 올 수 있다.
bool RadiaRayHitFits(uint slot) {
    uint bytes = 0u;
    rayHitPlacesOutput.GetDimensions(bytes);
    return slot < bytes / RayHitPlaceBytes;
}

// coneWidth는 맞은 자리에서 광선이 퍼진 폭(cm)이다.
void RecordRadiaRayHit(uint slot, RadiaSurfaceRay ray, RaySceneHit hit, float coneWidth, bool moving) {
    if (RadiaRayHitFits(slot)) {
        RayHitPlace place = NoRayHitPlace();
        if (hit.found) {
            place.position = RadiaRayHitPosition(ray, hit.distanceAlong);
            place.normal = RadiaRayHitNormal(hit);
            place.lit = RadiaRayHitLit(hit);
            place.readsCache = hit.distanceAlong >= ray.minLitDistance;
            place.moving = moving;
        }

        StoreRayHitRecord(rayHitsOutput, slot, MakeRayHitRecord(hit, ray.direction, coneWidth));
        StoreRayHitPlace(rayHitPlacesOutput, slot, place);
    }
}

void RecordNoRadiaRayHit(uint slot) {
    if (RadiaRayHitFits(slot)) {
        rayHitsOutput.Store(slot * RayHitRecordBytes, RayHitNone);
    }
}
#endif

#if RADIA_RAY_STAGE == RADIA_RAY_STAGE_RESOLVE
// 1단계에서 적은 자리다. 비춘 빛이 없는 표면(셰이더나 텍스처가 아직 없다)은 surface cache의 빛을 쓴다. 카드는 되먹임도
// 읽으므로 언제나 찾는다.
RadiaSurfaceRayHit LoadRadiaRayHit(uint slot, RadiaSurfaceRay ray, out bool moving) {
    const RayHitRecord record = LoadRayHitRecord(rayHits, slot);
    RadiaSurfaceRayHit result = MakeRadiaSurfaceRayMiss(ray.ending);
    moving = false;
    if (record.found) {
        const RayHitPlace place = LoadRayHitPlace(rayHitPlaces, slot);
        const RayHitLight light = LoadRayHitLight(rayHitLights, slot);
        moving = place.moving;
        result.found = true;
        result.distanceAlong = record.distanceAlong;
        result.normal = place.normal;
        result.sceneRow = record.sceneRow;
        result.strength = place.lit && place.readsCache ? 1.0 : 0.0;
        result.shaded = float4(light.radiance, light.lit ? 1.0 : 0.0);
        result.sum = SampleRadiaRayHit(record.sceneRow, place.position, place.normal, ray.atlasSize, ray.finest);
    }

    return result;
}
#endif
