// 볼륨 구름 공용 식이다(Docs/Design/Renderer 44.5a·44.5b절 — UE VolumetricCloud.usf). CPU 짝은 Renderer/VolumetricCloud.h
// (ComputeVolumetricCloudTraceRange·VolumetricCloudSampleCount·VolumetricCloudPhase·ComputeVolumetricCloudOctaves)다.
// 상수 VolumetricCloud(Generated/RendererShaders/VolumetricCloudConstants.rsh)를 먼저 include한다. 거리는 광선 원점 기준이다(원근은
// 카메라 = translated 원점, 직교는 픽셀 근평면 점 — 44.5f절 VC6e).
//
// 사용 예:
//   VolumetricCloudRange range = VolumetricCloudTraceRange(origin, direction, true, depthCm);
//   if (range.trace) { const uint count = VolumetricCloudSampleCountOf(range.tMaxCm - range.tMinCm); }
#pragma once

#include "/Engine/Shared/VolumetricCloudNearDefinitions.h"

static const float VolumetricCloudKilometersToCentimeters = 100000.0;
static const float VolumetricCloudCentimetersToKilometers = 0.00001;
static const float VolumetricCloudCentimetersToMeters = 0.01;
// 깊이 출력 상한(UE MaxHalfFloat)이다.
static const float VolumetricCloudMaxHalfFloat = 65504.0;
// 위상 g 자르기(UE SamplePhaseFunction)·등방 위상(1/(4π))·안전 소멸(UE SafeExtinctionThreshold)이다.
static const float VolumetricCloudMaxPhaseG = 0.999;
static const float VolumetricCloudIsotropicPhase = 0.0795774715;
static const float VolumetricCloudSafeExtinction = 0.000001;
// 다중 산란 항 상한(UE MSCOUNT 최대)이다.
static const uint VolumetricCloudMaxOctaveCount = 3u;
// 구 교차가 없음을 뜻하는 해다(UE tTop2·tBottom2 초기값).
static const float VolumetricCloudNoSolution = -1.0;

struct VolumetricCloudRange {
    bool trace;
    // 층과 만나고 시작 최대 거리 안이라 깊이 버퍼를 읽는 단계에 이르렀는가다(UE :612 — 깊이 출력이 깊이 버퍼 거리가 된다).
    bool reachedDepth;
    float tMinCm;
    float tMaxCm;
};

// UE RayIntersectSphereSolution(원점 기준 광선 — 해 (가까운, 먼)). 판별식이 음이면 거짓이다.
bool VolumetricCloudSphereSolutions(float3 direction, float3 centerKm, float radiusKm, out float2 solutions) {
    const float3 local = -centerKm;
    const float b = 2.0 * dot(direction, local);
    const float c = dot(local, local) - radiusKm * radiusKm;
    const float discriminant = b * b - 4.0 * c;
    solutions = float2(VolumetricCloudNoSolution, VolumetricCloudNoSolution);
    bool hit = false;
    if (discriminant >= 0.0) {
        const float root = sqrt(discriminant);
        solutions = float2(-b - root, -b + root) * 0.5;
        hit = true;
    }

    return hit;
}

// 추적 구간이다(UE VolumetricCloud.usf:529–705 — CPU ComputeVolumetricCloudTraceRange). origin은 광선 원점(translated cm), direction은
// 단위 광선 방향, depthCm은 원점에서 깊이 버퍼까지 거리다(depthTest가 거짓이면 보지 않는다). 직교 view(cloudProjection.x)는 원점이
// 꼭대기 구 안이면 그리지 않고, 깊이 시험은 tMax < 먼 평면일 때만이다(44.5f절 VC6e — UE :563–569·:626).
VolumetricCloudRange VolumetricCloudTraceRange(float3 origin, float3 direction, bool depthTest, float depthCm) {
    VolumetricCloudRange range;
    range.trace = false;
    range.reachedDepth = false;
    range.tMinCm = 0.0;
    range.tMaxCm = 0.0;
    // 원점 기준 층 중심(km)이다.
    const float3 centerKm = cloudLayerCenterKm.xyz - origin * VolumetricCloudCentimetersToKilometers;
    float2 top;
    float2 bottom = float2(VolumetricCloudNoSolution, VolumetricCloudNoSolution);
    if (VolumetricCloudSphereSolutions(direction, centerKm, cloudLayerRadiiKm.y, top)) {
        float tMin = 0.0;
        float tMax = 0.0;
        const bool bottomHit = VolumetricCloudSphereSolutions(direction, centerKm, cloudLayerRadiiKm.x, bottom);
        const bool bottomAhead = bottomHit && all(bottom > 0.0);
        if (bottomHit) {
            float nearTop = all(top > 0.0) ? min(top.x, top.y) : max(top.x, top.y);
            const float nearBottom = bottomAhead ? min(bottom.x, bottom.y) : max(bottom.x, bottom.y);
            if (bottomAhead) {
                nearTop = max(0.0, min(top.x, top.y));
            }

            tMin = min(nearBottom, nearTop);
            tMax = max(nearBottom, nearTop);
        } else {
            tMin = top.x;
            tMax = top.y;
        }

        tMin = max(0.0, tMin) * VolumetricCloudKilometersToCentimeters;
        tMax = max(0.0, tMax) * VolumetricCloudKilometersToCentimeters;
        // 직교 view는 먼 평면까지 그리므로 꼭대기 구 안의 원점은 앞을 모두 자른다(깊이 버퍼를 읽기 전 — UE :563–569).
        const bool orthographic = cloudProjection.x > 0.0;
        const bool orthoInside = orthographic && depthTest && length(centerKm) < cloudLayerRadiiKm.y;
        bool valid = !orthoInside && !(tMax <= tMin || tMin > cloudLayerRadiiKm.z);
        range.reachedDepth = valid;
        if (valid && depthTest && (!orthographic || tMax < cloudProjection.y)) {
            valid = !(depthCm < tMin);
            tMax = min(tMax, depthCm);
        }

        if (valid) {
            const float maxDistanceCm = cloudTracing.x;
            if (cloudControl.x == 0u) {
                // 층 진입점에서 최대 거리까지다.
                tMax = tMin + min(maxDistanceCm, tMax - tMin);
            } else {
                // 카메라에서 최대 거리까지다(바닥 두 해가 앞이고 먼 바닥이 최대 거리 안이면 꼭대기 먼 해까지 다시 든다).
                tMin = min(maxDistanceCm, tMin);
                const float maxBottomCm = max(bottom.x, bottom.y) * VolumetricCloudKilometersToCentimeters;
                if (bottomAhead && maxBottomCm <= maxDistanceCm) {
                    tMax = min(maxDistanceCm, max(top.x, top.y) * VolumetricCloudKilometersToCentimeters);
                    if (depthTest) {
                        tMax = min(tMax, depthCm);
                    }
                } else {
                    tMax = min(tMax, maxDistanceCm);
                }

                valid = tMax - tMin > 0.0;
            }
        }

        if (valid) {
            tMin = max(tMin, cloudLayerRadiiKm.w);
            range.trace = true;
            range.tMinCm = tMin;
            range.tMaxCm = max(tMin, tMax);
        }
    }

    return range;
}

// 구간의 표본 수다(UE :709–716 — max(최소, 최대 × saturate(구간 ÷ 거리))를 내리고 clamp로 자른다).
uint VolumetricCloudSampleCountOf(float rangeCm) {
    const float evaluated = max(float(cloudControl.y), cloudTracing.y * saturate(rangeCm * cloudTracing.z));
    return min(uint(evaluated), cloudControl.z);
}

// 구간의 표본 간격(cm)이다(UE :709–720 — 자르기 전 표본 수로 나눈다. clamp에 걸리면 구간 끝까지 가지 않는다).
float VolumetricCloudStepOf(float rangeCm) {
    const uint evaluated = uint(cloudTracing.y * saturate(rangeCm * cloudTracing.z));
    return rangeCm / float(max(max(cloudControl.y, evaluated), 1u));
}

// 카메라에서 distanceCm 떨어진 표본 칸(길이 stepCm)에서 매질을 읽을 자리의 수다(44.5g절 VC8c 21). 자리 사이의 간격은
// cloudEmptySpaceSkipping.w(cm)이고 멀어지면 거리에 비례해 넓어진다. w가 0이면 늘 하나다(UE).
uint VolumetricCloudNearPartCount(float distanceCm, float stepCm) {
    uint parts = 1u;
    if (cloudEmptySpaceSkipping.w > 0.0) {
        const float spacing = max(cloudEmptySpaceSkipping.w, distanceCm * VOLUMETRIC_CLOUD_NEAR_SPACING_PER_DISTANCE);
        parts = uint(clamp(ceil(stepCm / spacing), 1.0, float(VOLUMETRIC_CLOUD_NEAR_MAX_PARTS)));
    }

    return parts;
}

// Henyey–Greenstein(UE HenyeyGreensteinPhase — (1 − g²)/(4π(1 + g² + 2g·cosθ)^1.5))다.
float VolumetricCloudHenyeyGreenstein(float g, float cosTheta) {
    const float numerator = 1.0 - g * g;
    const float denominator = 1.0 + g * g + 2.0 * g * cosTheta;
    return numerator / (4.0 * 3.14159265 * denominator * sqrt(denominator));
}

// 이중 HG 위상이다(UE SamplePhaseFunction — cosTheta = dot(광원 쪽, 광선 방향)을 뒤집어 넣는다).
float VolumetricCloudPhase(float cosTheta, float g, float g2, float blend) {
    const float first = VolumetricCloudHenyeyGreenstein(clamp(g, -VolumetricCloudMaxPhaseG, VolumetricCloudMaxPhaseG), -cosTheta);
    const float second = VolumetricCloudHenyeyGreenstein(clamp(g2, -VolumetricCloudMaxPhaseG, VolumetricCloudMaxPhaseG), -cosTheta);
    return first + saturate(blend) * (second - first);
}
