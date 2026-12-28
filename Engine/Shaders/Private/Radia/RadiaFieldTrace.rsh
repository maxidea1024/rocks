// 광선을 거리장으로 추적하고 맞은 표면의 빛을 surface cache에서 읽는다(Docs/Design/Renderer 37.5m절 4·37.5o절 5.3, UE
// LumenSoftwareRayTracing.ush). 가까이는 전역 거리장의 객체 격자에서 찾은 객체마다의 거리장(지형은 카드의 깊이 — 37.5s절 5), 그
// 뒤는 전역 거리장이다.
// 화면 probe와 반사가 함께 쓴다. 읽는 자원의 이름은 RadiaProbeCommon.rsh의 파라미터에 있다.
//
// 사용 예:
//   RadiaFieldRay ray;
//   ... // start, direction, reached, meshRange, globalPull, maxDistance, 잡음
//   const RadiaTraceHit hit = TraceRadiaFields(ray);
//   if (hit.found) {
//       radiance = RadiaTraceRadiance(hit) + RadiaProbeSkyLeak(ray.direction, hit.distanceAlong);
//   }
#pragma once

#include "/Engine/Private/Radia/RadiaProbeCommon.rsh"

#include "/Engine/Private/DistanceField/DistanceFieldObjectTrace.rsh"
#include "/Engine/Private/Radia/RadiaHeightfieldTrace.rsh"
#include "/Engine/Private/Radia/RadiaHitLighting.rsh"
#include "/Engine/Private/Radia/RadiaTraceHit.rsh"

// 객체 격자의 칸을 따라가는 걸음 수의 상한과, 본 객체를 기억하는 수다.
#define RADIA_FIELD_CELL_STEPS 8u
#define RADIA_FIELD_SEEN_OBJECTS 8u
// 객체마다의 거리장을 쓰는 거리는 카메라에서 이 비율부터 줄어든다(끝까지의 1 ÷ 6).
static const float RadiaMeshTraceFadeScale = 6.0;

struct RadiaMeshFieldHit {
    bool found;
    float distanceAlong;
    // 맞은 것의 GPU Scene 행이다.
    uint row;
    // 거리장 객체의 번호다. 지형이면 DistanceFieldNoObject이고 card가 그 카드의 번호다.
    uint object;
    uint card;
    // 지형을 위에서 맞혔는가다(메시는 언제나 참).
    bool frontFace;
};

RadiaHeightfieldTracing RadiaFieldHeightfieldTracing() {
    RadiaHeightfieldTracing tracing;
    tracing.atlasSize = float(RadiaProbeRoot.probeControl.w);
    tracing.steps = (RadiaProbeRoot.probeFeedback.x >> 24u) + 1u;
    tracing.bias = f16tof32(RadiaProbeRoot.probeFeedback.w >> 16u);
    return tracing;
}

// GPU Scene 행이 지형이면 그 카드의 번호를 낸다.
bool FindRadiaHeightfieldCard(uint row, out uint card) {
    uint rows = 0u;
    radiaInstances.GetDimensions(rows);
    const uint meshCards = row < rows ? radiaInstances.Load(row) : RadiaNoMeshCards;
    bool found = false;
    card = 0u;
    [branch]
    if (meshCards != RadiaNoMeshCards) {
        const uint2 range = radiaMeshCards.Load(meshCards * RadiaMeshCardsUint4Count + RadiaMeshCardsRange).xy;
        found = (range.y & RadiaMeshCardsHeightfield) != 0u;
        card = range.x;
    }

    return found;
}

// 광선이 [from, to]에서 만나는 가장 가까운 객체다. 전역 거리장의 칸마다 가까운 객체 넷만 본다.
RadiaMeshFieldHit TraceRadiaMeshFields(float3 start, float3 direction, float from, float to) {
    RadiaMeshFieldHit nearest;
    nearest.found = false;
    nearest.distanceAlong = to;
    nearest.row = 0u;
    nearest.object = DistanceFieldNoObject;
    nearest.card = 0u;
    nearest.frontFace = true;
    const RadiaHeightfieldTracing tracing = RadiaFieldHeightfieldTracing();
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
                bool fresh = objects[entry] != GlobalDistanceFieldNoObject;
                [unroll]
                for (uint earlier = 0u; earlier < RADIA_FIELD_SEEN_OBJECTS; ++earlier) {
                    fresh = fresh && seen[earlier] != row;
                }

                if (fresh) {
                    seen[seenCount % RADIA_FIELD_SEEN_OBJECTS] = row;
                    ++seenCount;
                    const uint number = row < rows ? distanceFieldObjectRows.Load(row) : DistanceFieldNoObject;
                    uint card = 0u;
                    [branch]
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
                                nearest.row = row;
                                nearest.object = number;
                                nearest.frontFace = true;
                            }
                        }
                    } else if (FindRadiaHeightfieldCard(row, card)) {
                        const RadiaHeightfieldHit hit =
                            TraceRadiaHeightfield(LoadRadiaCard(card), cameraPositionHigh, cameraPositionLow, start,
                                                  direction, from, nearest.distanceAlong, tracing);
                        if (hit.found) {
                            nearest.found = true;
                            nearest.distanceAlong = hit.distanceAlong;
                            nearest.row = row;
                            nearest.object = DistanceFieldNoObject;
                            nearest.card = card;
                            nearest.frontFace = hit.frontFace;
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

// 카메라에서 depth(cm)인 자리의 광선이 객체마다의 거리장을 쓰는 거리다.
float RadiaMeshRangeAt(float depth) {
    const float fade = saturate(RadiaMeshTraceFadeScale * (1.0 - depth / max(RadiaProbeRoot.probeScale.w, 1.0)));
    return RadiaProbeRoot.probeField.y * fade;
}

RadiaTraceHit TraceRadiaFields(RadiaFieldRay ray) {
    RadiaSurfaceSampling sampling;
    sampling.bias = RadiaMeshHitBias;
    sampling.encoding = RadiaSurfaceLinear;
    sampling.finest = true;
    sampling.atlasSize = float(RadiaProbeRoot.probeControl.w);
    uint4 objects = GlobalDistanceFieldNoObject.xxxx;
    RadiaTraceHit hit = MakeRadiaTraceMiss(ray.maxDistance);
    float globalStart = ray.reached;
    if (ray.reached < ray.meshRange) {
        const RadiaMeshFieldHit mesh = TraceRadiaMeshFields(ray.start, ray.direction, ray.reached, ray.meshRange);
        globalStart = ray.meshRange;
        if (mesh.found) {
            hit.found = true;
            hit.distanceAlong = mesh.distanceAlong;
            const float3 position = ray.start + ray.direction * mesh.distanceAlong;
            [branch]
            if (mesh.object != DistanceFieldNoObject) {
                const DistanceFieldObject object = LoadDistanceFieldObject(mesh.object);
                hit.normal = DistanceFieldObjectHitNormal(
                    object, DistanceFieldRelativePosition(object, cameraPositionHigh, cameraPositionLow + position));
            } else {
                const float3 up =
                    RadiaHeightfieldNormal(LoadRadiaCard(mesh.card), cameraPositionHigh, cameraPositionLow, position,
                                           sampling.atlasSize);
                hit.normal = mesh.frontFace ? up : -up;
            }

            // 지형을 아래에서 맞히면 읽을 빛이 없다.
            if (mesh.frontFace) {
                objects = RadiaMeshHitObjects(int(mesh.row));
            }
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
