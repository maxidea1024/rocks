// 전역 거리장을 따라가는 광선 추적이다(Docs/Design/Renderer 37.5d절 — UE GlobalDistanceFieldUtils.ush). CPU 짝은
// Renderer/GlobalDistanceFieldTrace.h다.
//
// include하기 전에 GlobalDistanceFieldCommon.rsh의 자원 다섯을 선언해야 한다.
//
// 사용 예:
//   GlobalDistanceFieldRay ray = MakeGlobalDistanceFieldRay(start, direction, 0.0, maxDistance);
//   ray.startBias = 1.0;                                   // 시작 clipmap의 voxel 반 개
//   const GlobalDistanceFieldHit hit = TraceGlobalDistanceField(ray);
//   if (hit.found) {
//       const float3 position = start + direction * hit.distanceAlong;
//   }
#pragma once

#include "/Engine/Private/DistanceField/GlobalDistanceFieldCommon.rsh"
#include "/Engine/Private/Lighting/ScreenRayNoise.rsh"

static const uint GlobalDistanceFieldTraceSteps = 256u;

struct GlobalDistanceFieldRay {
    // 카메라에 상대적인 world(cm)와 단위 벡터다.
    float3 start;
    float3 direction;
    float minDistance;
    float maxDistance;
    // 거리에 곱해 나아가는 배율과, 최소 걸음(voxel 반 개 대비)이다.
    float stepScale;
    float minStepScale;
    // 표면을 얇은 곳에서 새지 않게 넓힌다. 참이면 광선 거리, 거짓이면 지금까지 가장 멀었던 표면 거리에
    // 비례해 넓힌다: 앞의 것은 더 가리고(확산 간접광), 뒤의 것은 자기를 덜 맞는다(반사).
    bool expandsByRayDistance;
    float initialSurfaceDistance;
    // 시작과 끝을 당기는 양(voxel 반 개 대비)이다.
    float startBias;
    float endBias;
    // coverage가 낮은 곳을 잡음으로 통과시킨다.
    bool ditheredTransparency;
    float2 noisePixel;
    // view 프레임 번호 mod 8이다.
    uint noiseFrame;
};

struct GlobalDistanceFieldHit {
    bool found;
    // 시작에서 맞은 자리까지의 거리(cm)다.
    float distanceAlong;
    uint clipmap;
    uint steps;
    // 맞은 자리에서 표면을 넓힌 양(cm)이다.
    float expanded;
};

GlobalDistanceFieldRay MakeGlobalDistanceFieldRay(float3 start, float3 direction, float minDistance,
                                                  float maxDistance) {
    GlobalDistanceFieldRay ray;
    ray.start = start;
    ray.direction = direction;
    ray.minDistance = minDistance;
    ray.maxDistance = maxDistance;
    ray.stepScale = 1.0;
    ray.minStepScale = 1.0;
    ray.expandsByRayDistance = true;
    ray.initialSurfaceDistance = 0.0;
    ray.startBias = 0.0;
    ray.endBias = 0.0;
    ray.ditheredTransparency = false;
    ray.noisePixel = float2(0.0, 0.0);
    ray.noiseFrame = 0u;
    return ray;
}

// 광선이 clipmap(가장자리의 voxel 반 개를 뺀 상자) 안에 있는 구간이다. 0 이상 maxTime 이하로 자르고, 만나지
// 않으면 x > y다.
float2 GlobalDistanceFieldClipmapInterval(GlobalDistanceFieldClipmap placed, float3 start, float3 direction,
                                          float maxTime) {
    const float3 extent = (placed.extent - 0.5 * placed.voxelLength).xxx;
    const float3 relative = start - placed.center;
    // 축과 나란한 광선은 아주 작은 기울기로 본다(0으로 나누지 않는다).
    const float3 safe = float3(abs(direction.x) < 1.0e-12 ? 1.0e-12 : direction.x,
                               abs(direction.y) < 1.0e-12 ? 1.0e-12 : direction.y,
                               abs(direction.z) < 1.0e-12 ? 1.0e-12 : direction.z);
    const float3 first = (-extent - relative) / safe;
    const float3 second = (extent - relative) / safe;
    const float3 enter = min(first, second);
    const float3 leave = max(first, second);
    return float2(max(max(enter.x, max(enter.y, enter.z)), 0.0), min(min(leave.x, min(leave.y, leave.z)), maxTime));
}

GlobalDistanceFieldHit TraceGlobalDistanceField(GlobalDistanceFieldRay ray) {
    GlobalDistanceFieldHit hit;
    hit.found = false;
    hit.distanceAlong = ray.maxDistance;
    hit.clipmap = 0u;
    hit.steps = 0u;
    hit.expanded = 0.0;

    const uint count = GlobalDistanceFieldClipmapCount();
    // 표면 넓힘 배율(두꺼운 곳, 얇은 곳), 얇은 곳의 최소 걸음 배율이다.
    const float4 trace = globalDistanceFieldClipmaps.Load(GlobalDistanceFieldHeadTrace);
    // 걸음마다의 문턱, 광선마다의 문턱이다.
    const float4 dither = globalDistanceFieldClipmaps.Load(GlobalDistanceFieldHeadDither);
    const float transition = globalDistanceFieldClipmaps.Load(GlobalDistanceFieldHeadCoverageAtlas).w;
    const float mipFactor = GlobalDistanceFieldMipFactor();
    const float traceNoise = ScreenRayInterleavedGradientNoise(ray.noisePixel, ray.noiseFrame);
    const uint firstClipmap = GlobalDistanceFieldClipmapOf(ray.start + ray.direction * ray.minDistance);
    float farthest = ray.initialSurfaceDistance;
    float reached = ray.minDistance;
    // 어느 clipmap에도 없으면 밖에서 들어올 수 있으므로 처음부터 본다.
    [loop]
    for (uint clipmap = firstClipmap < count ? firstClipmap : 0u; clipmap < count && !hit.found; ++clipmap) {
        const GlobalDistanceFieldClipmap placed = LoadGlobalDistanceFieldClipmap(clipmap);
        const float halfVoxel = 0.5 * placed.voxelLength;
        const float influence = GlobalDistanceFieldInfluenceRadius(placed);
        const float bias = halfVoxel * ray.startBias;
        float2 interval = GlobalDistanceFieldClipmapInterval(placed, ray.start, ray.direction,
                                                             ray.maxDistance - halfVoxel * ray.endBias);
        interval.x = max(interval.x, max(reached, bias));
        if (interval.x < interval.y) {
            // 다음 clipmap은 여기부터 잇는다.
            reached = interval.y;
            float time = interval.x;
            uint stepIndex = 0u;
            [loop]
            for (; stepIndex < GlobalDistanceFieldTraceSteps && time <= interval.y && !hit.found; ++stepIndex) {
                const float3 position = ray.start + ray.direction * time;
                float surface = SampleGlobalDistanceFieldMip(position, clipmap);
                float coverage = 1.0;
                const GlobalDistanceFieldPage page = LocateGlobalDistanceFieldPage(placed, clipmap, position);
                // 부호화한 mip 값으로 견준다.
                if (page.valid && surface < (transition * 2.0 - 1.0) * influence * mipFactor) {
                    coverage = SampleGlobalDistanceFieldCoverage(page);
                    surface = (SampleGlobalDistanceFieldPage(page) * 2.0 - 1.0) * influence;
                }

                farthest = max(farthest, surface);
                const float reach = ray.expandsByRayDistance ? time - bias : farthest;
                const float expanded =
                    halfVoxel * saturate(reach / placed.voxelLength) * lerp(trace.y, trace.x, coverage);
                bool stops = surface < expanded;
                if (stops && ray.ditheredTransparency) {
                    const float stepNoise = ScreenRayInterleavedGradientNoise(
                        ray.noisePixel, ray.noiseFrame * GlobalDistanceFieldTraceSteps + stepIndex);
                    const float open = 1.0 - coverage;
                    stops = stepNoise * open <= dither.x && traceNoise * open <= dither.y;
                }

                if (stops) {
                    hit.found = true;
                    hit.distanceAlong = max(time + surface - expanded, 0.0);
                    hit.clipmap = clipmap;
                    hit.expanded = expanded;
                }

                time += max(surface * ray.stepScale, halfVoxel * ray.minStepScale * lerp(trace.z, 1.0, coverage));
            }

            hit.steps += stepIndex;
        }
    }

    return hit;
}

// 시작을 마지막 clipmap의 끝으로 옮긴다: 그 밖을 화면 추적처럼 다른 방법으로 이어 갈 때 쓴다. 이음새가 줄도록 끝보다
// 조금 안에서 시작한다. steps는 이어 가는 추적의 걸음 수다.
void StartRayOutsideGlobalDistanceField(inout float3 start, float3 direction, inout float rayLength, uint steps) {
    const uint count = GlobalDistanceFieldClipmapCount();
    if (count > 0u) {
        const GlobalDistanceFieldClipmap placed = LoadGlobalDistanceFieldClipmap(count - 1u);
        const float2 interval = GlobalDistanceFieldClipmapInterval(placed, start, direction, rayLength);
        if (interval.x < interval.y) {
            const float pull = 1.0 / (2.0 * float(steps) - 1.0);
            const float skipped = max(interval.y + (interval.y - rayLength) * pull, 0.0);
            start += direction * skipped;
            rayLength = max(rayLength - skipped, 0.0);
        }
    }
}
