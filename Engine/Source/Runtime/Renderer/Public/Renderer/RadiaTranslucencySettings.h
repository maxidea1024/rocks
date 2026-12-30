#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 반투명과 안개가 받는 간접광 볼륨의 설정이다(Docs/Design/Renderer 37.5p절 6 — CVar
// render.radia.translucency.*, 괄호는 UE r.Lumen.TranslucencyVolume.*).
struct RadiaTranslucencySettings {
    // 끄면 반투명과 볼륨 안개가 가려지지 않은 하늘을 받는다(Enable).
    bool enabled = true;
    // 반투명의 반사가 이 볼륨의 world probe를 읽는다. 끄면 반사 capture와 하늘이다.
    bool reflections = true;
    // 칸 한 변의 픽셀 수(8–256)다. 2의 거듭제곱으로 올린다(GridPixelSize).
    uint32 gridPixelSize = 32;
    // 볼륨이 끝나는 view 깊이(cm)다. 광선이 가는 거리에 비례해 는다(EndDistanceFromCamera).
    float endDistance = 8000.0f;
    // 광선이 world probe의 구까지 전역 거리장을 추적한다. 끄면 world probe(없으면 하늘)를 바로
    // 읽어서, 가까운 것이 볼륨을 가리지 않는다(TraceFromVolume).
    bool trace = true;
    // 칸마다 쏘는 광선의 한 변(1–8)이다(TracingOctahedronResolution).
    uint32 rays = 3;
    // 광선의 방향이 되풀이하는 프레임 수다(Temporal.MaxRayDirections).
    uint32 rayDirections = 8;
    // 노출을 곱한 광선 하나의 밝기의 상한이다(MaxRayIntensity).
    float maxRayIntensity = 20.0f;
    // 표면 뒤로 넘어간 자리를 표면보다 이만큼(slice) 앞으로 당긴다. 음수면 당기지 않는다. 당기는
    // 양은 depthOffsetThreshold(slice)를 넘지 않는다(GridCenterOffsetFromDepthBuffer·
    // OffsetThresholdToAcceptDepthBufferOffset).
    float depthOffset = 0.5f;
    float depthOffsetThreshold = 1.0f;
    // 이웃 칸과 섞는다. 앞뒤로 섞는 칸 수(1–16)와 편차(칸)다(SpatialFilter·….SampleCount·
    // ….StandardDeviation).
    bool spatialFilter = true;
    uint32 spatialFilterSamples = 3;
    float spatialFilterDeviation = 5.0f;
    // 지난 프레임과 섞는다. 추적하는 자리를 프레임마다 흔들고, 지난 프레임의 무게는 historyWeight다
    // (TemporalReprojection·Temporal.Jitter·Temporal.HistoryWeight).
    bool temporal = true;
    bool jitter = true;
    float historyWeight = 0.9f;
    // 먼 빛을 담는 자기 world probe다. 끄면 광선을 끝까지 추적하고 반사도 읽지 못한다. 나머지
    // 설정은 RadiaWorldProbeSettings와 같다(RadianceCache.*).
    bool worldProbe = true;
    float probeClipmapExtent = 2500.0f;
    float probeClipmapScale = 2.0f;
    uint32 probeGridResolution = 24;
    uint32 probeResolution = 8;
    uint32 probeAtlasResolution = 128;
    uint32 probeTraceBudget = 100;
    float probeReprojectionRadius = 10.0f;

    bool operator==(const RadiaTranslucencySettings&) const noexcept = default;
};

} // namespace rocks::render
