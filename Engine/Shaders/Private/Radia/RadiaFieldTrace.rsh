// 광선을 거리장으로 추적하고 맞은 표면의 빛을 surface cache에서 읽는다(Docs/Design/Renderer 37.5m절 4·37.5o절 5.3, UE
// LumenSoftwareRayTracing.ush). 가까이는 전역 거리장의 객체 격자에서 찾은 객체마다의 거리장, 그 뒤는 전역 거리장이다.
// 화면 probe와 반사가 함께 쓴다. 읽는 자원의 이름은 RadiaProbeCommon.rsh의 파라미터에 있다.
//
// 사용 예:
//   RadiaFieldRay ray;
//   ... // start, direction, reached, meshRange, globalPull, maxDistance, 잡음
//   const RadiaFieldHit hit = TraceRadiaFields(ray);
//   if (hit.found) {
//       radiance = RadiaFieldRadiance(hit) + RadiaProbeSkyLeak(ray.direction, hit.distanceAlong);
//   }
#pragma once

#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"

#include "/Engine/Private/DistanceField/DistanceFieldObjectTrace.rsh"
#include "/Engine/Private/Radia/RadiaHitLighting.rsh"

// 객체 격자의 칸을 따라가는 걸음 수의 상한과, 본 객체를 기억하는 수다.
#define RADIA_FIELD_CELL_STEPS 8u
#define RADIA_FIELD_SEEN_OBJECTS 8u
// 객체마다의 거리장을 쓰는 거리는 카메라에서 이 비율부터 줄어든다(끝까지의 1 ÷ 6).
static const float RadiaMeshTraceFadeScale = 6.0;

struct RadiaMeshFieldHit {
    bool found;
    float distanceAlong;
    uint object;
};

// 광선이 [from, to]에서 만나는 가장 가까운 객체다. 전역 거리장의 칸마다 가까운 객체 넷만 본다.
RadiaMeshFieldHit TraceRadiaMeshFields(float3 start, float3 direction, float from, float to) {
    RadiaMeshFieldHit nearest;
    nearest.found = false;
    nearest.distanceAlong = to;
    nearest.object = 0u;
    uint rows = 0u;
    distanceFieldObjectRows.GetDimensions(rows);
    uint seen[RADIA_FIELD_SEEN_OBJECTS];
    [unroll]
    for (uint clearIndex = 0u; clearIndex < RADIA_FIELD_SEEN_OBJECTS; ++clearIndex) {
        seen[clearIndex] = GlobalDistanceFieldNoObject;
    }

    uint seenCount = 0u;
    float time = from;
    const uint clipmapCount = GlobalDistanceFieldClipmapCount();
    [loop]
    for (uint stepIndex = 0u; stepIndex < RADIA_FIELD_CELL_STEPS && time < nearest.distanceAlong; ++stepIndex) {
        const float3 position = start + direction * time;
        const uint clipmap = GlobalDistanceFieldClipmapOf(position);
        float cellLength = to;
        if (clipmap < clipmapCount) {
            cellLength = LoadGlobalDistanceFieldClipmap(clipmap).voxelLength *
                         (float(GlobalDistanceFieldUniquePageSize) / float(GlobalDistanceFieldObjectCellsPerAxis));
            const uint4 objects = LoadGlobalDistanceFieldObjects(position, clipmap);
            [loop]
            for (uint entry = 0u; entry < GlobalDistanceFieldObjectsPerCell; ++entry) {
                const uint row = objects[entry] & GlobalDistanceFieldObjectRowMask;
                bool fresh = objects[entry] != GlobalDistanceFieldNoObject && row < rows;
                [unroll]
                for (uint earlier = 0u; earlier < RADIA_FIELD_SEEN_OBJECTS; ++earlier) {
                    fresh = fresh && seen[earlier] != row;
                }

                if (fresh) {
                    seen[seenCount % RADIA_FIELD_SEEN_OBJECTS] = row;
                    ++seenCount;
                    const uint number = distanceFieldObjectRows.Load(row);
                    if (number != DistanceFieldNoObject) {
                        const DistanceFieldObject object = LoadDistanceFieldObject(number);
                        // 격자는 몇 프레임에 한 번 만들므로 행의 주인이 바뀌었을 수 있다.
                        if (object.sceneRow == int(row)) {
                            const float3 objectStart = DistanceFieldRelativePosition(
                                object, cameraPositionHigh, cameraPositionLow + (start + direction * from));
                            const DistanceFieldObjectHit hit = TraceDistanceFieldObject(
                                object, objectStart, direction, nearest.distanceAlong - from);
                            if (hit.found && from + hit.distanceAlong < nearest.distanceAlong) {
                                nearest.found = true;
                                nearest.distanceAlong = from + hit.distanceAlong;
                                nearest.object = number;
                            }
                        }
                    }
                }
            }
        }

        time += cellLength;
    }

    return nearest;
}

struct RadiaFieldRay {
    // 카메라에 상대적인 world(cm)와 단위 벡터다.
    float3 start;
    float3 direction;
    // 앞선 추적이 멈춘 거리다. 여기부터 추적한다.
    float reached;
    // 객체마다의 거리장은 여기까지, 전역 거리장은 globalPull만큼 물러난 자리부터 maxDistance까지다.
    float meshRange;
    float globalPull;
    float maxDistance;
    float2 noisePixel;
    uint noiseFrame;
    // 전역 거리장의 걸음 배율과, 표면을 광선 거리로 넓히는가다(GlobalDistanceFieldRay).
    float stepScale;
    bool expandsByRayDistance;
};

struct RadiaFieldHit {
    bool found;
    float distanceAlong;
    float3 normal;
    RadiaSurfaceSum sum;
    // 시작 가까이에서 자기 표면을 맞은 빛을 지우는 비율이다.
    float strength;
};

// 카메라에서 depth(cm)인 자리의 광선이 객체마다의 거리장을 쓰는 거리다.
float RadiaMeshRangeAt(float depth) {
    const float fade = saturate(RadiaMeshTraceFadeScale * (1.0 - depth / max(RadiaProbeRoot.probeScale.w, 1.0)));
    return RadiaProbeRoot.probeField.y * fade;
}

RadiaFieldHit TraceRadiaFields(RadiaFieldRay ray) {
    RadiaSurfaceSampling sampling;
    sampling.bias = RadiaMeshHitBias;
    sampling.encoding = RadiaSurfaceLinear;
    sampling.finest = true;
    sampling.atlasSize = float(RadiaProbeRoot.probeControl.w);
    uint4 objects = GlobalDistanceFieldNoObject.xxxx;
    RadiaFieldHit hit;
    hit.found = false;
    hit.distanceAlong = ray.maxDistance;
    hit.normal = float3(0.0, 0.0, 1.0);
    hit.sum = MakeRadiaSurfaceSum();
    hit.strength = 1.0;
    float globalStart = ray.reached;
    if (ray.reached < ray.meshRange) {
        const RadiaMeshFieldHit mesh = TraceRadiaMeshFields(ray.start, ray.direction, ray.reached, ray.meshRange);
        globalStart = ray.meshRange;
        if (mesh.found) {
            const DistanceFieldObject object = LoadDistanceFieldObject(mesh.object);
            hit.found = true;
            hit.distanceAlong = mesh.distanceAlong;
            const float3 position = ray.start + ray.direction * mesh.distanceAlong;
            hit.normal = DistanceFieldObjectHitNormal(
                object, DistanceFieldRelativePosition(object, cameraPositionHigh, cameraPositionLow + position));
            objects = RadiaMeshHitObjects(object.sceneRow);
        }
    }

    globalStart = max(globalStart - ray.globalPull, 0.0);
    if (!hit.found && globalStart < ray.maxDistance) {
        GlobalDistanceFieldRay field =
            MakeGlobalDistanceFieldRay(ray.start, ray.direction, globalStart, ray.maxDistance);
        field.stepScale = ray.stepScale;
        field.expandsByRayDistance = ray.expandsByRayDistance;
        field.ditheredTransparency = true;
        field.noisePixel = ray.noisePixel;
        field.noiseFrame = ray.noiseFrame;
        const GlobalDistanceFieldHit traced = TraceGlobalDistanceField(field);
        if (traced.found) {
            const float3 position = ray.start + ray.direction * traced.distanceAlong;
            hit.found = true;
            hit.distanceAlong = traced.distanceAlong;
            hit.normal = GlobalDistanceFieldNormal(position, traced.clipmap);
            objects = RadiaGlobalHitObjects(position, hit.normal, traced.clipmap);
            sampling.bias = RadiaGlobalHitBias(traced.clipmap);
            hit.strength = RadiaGlobalHitFade(field, traced);
        }
    }

    if (hit.found) {
        hit.sum =
            SampleRadiaObjects(objects, ray.start + ray.direction * hit.distanceAlong, hit.normal, sampling);
    }

    return hit;
}

// 맞은 표면에서 나가는 빛(노출을 곱한 값)이다.
float3 RadiaFieldRadiance(RadiaFieldHit hit) {
    return RadiaSurfaceValue(hit.sum) * (RadiaProbeRoot.probeField.z * preExposure * hit.strength);
}

// 되먹임의 자리(Radia/RadiaSurfaceFeedback.rsh의 control)다.
uint4 RadiaTraceFeedbackControl() {
    const uint tile = RadiaProbeRoot.probeFeedback.x;
    return uint4(tile & 255u, (tile >> 8u) & 255u, (tile >> 16u) & 255u, RadiaProbeRoot.probeFeedback.y);
}
