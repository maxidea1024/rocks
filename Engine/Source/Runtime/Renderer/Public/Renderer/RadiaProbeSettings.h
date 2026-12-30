#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 화면 probe 간접광의 설정이다(Docs/Design/Renderer 37.5m절 7 — CVar render.radia.probe.*, 괄호는
// UE r.Lumen.ScreenProbeGather.*).
struct RadiaProbeSettings {
    // probe 하나가 맡는 화면 타일 한 변의 픽셀 수(4–64)다(DownsampleFactor).
    uint32 downsample = 16;
    // probe마다 구를 이 수의 제곱으로 나눈다(4–16, TracingOctahedronResolution).
    uint32 traceResolution = 8;
    // 이웃 probe로 나타낼 수 없는 표면에 더 놓는다. 비율은 처음 놓은 수에 대한 상한이다
    // (AdaptiveProbeAllocationFraction).
    bool adaptive = true;
    float adaptiveFraction = 0.5f;
    // 기여가 큰 쪽으로 광선을 모은다(ImportanceSample). 확률(표면이 받는 비율 × 지난 밝기 ÷ 평균
    // 밝기)이 minTracePdf보다 작은 칸은 쏘지 않는다(ImportanceSample.MinPDFToTrace).
    bool importanceSampling = true;
    float minTracePdf = 0.1f;
    // 광선을 먼저 화면의 깊이로 추적한다(ScreenTraces). 걸음 수의 상한과, 물체의 두께·지난 깊이와의
    // 허용 오차(깊이에 대한 비율)다(ScreenTraces.HZBTraversal.*).
    bool screenTraces = true;
    uint32 screenIterations = 50;
    float screenThickness = 0.02f;
    float historyDepthThickness = 0.005f;
    // 객체마다의 거리장을 추적하는 거리(cm)다. 0이면 전역 거리장만 본다
    // (TraceMeshSDFs·MaxMeshSDFTraceDistance).
    float meshTraceDistance = 180.0f;
    // 한 광선이 가져오는 밝기의 상한이다. 화면의 노출을 곱한 값으로 견준다(MaxRayIntensity).
    float maxRayIntensity = 10.0f;
    // 이웃 probe와 섞는 횟수와, 섞지 않는 각도(도)·깊이 차이의 엄격함이다(SpatialFilter*).
    bool spatialFilter = true;
    uint32 spatialFilterPasses = 3;
    float spatialFilterMaxHitAngle = 10.0f;
    float spatialFilterPositionScale = 1000.0f;
    // 지난 프레임과 섞는다(Temporal.*). temporalMaxFrames는 세는 프레임 수의 상한이다.
    bool temporal = true;
    uint32 temporalMaxFrames = 10;
    float temporalDistanceThreshold = 0.01f;
    // 맞은 물체가 움직이는 광선이 movingFraction을 넘으면 센 수를 이 비율까지 줄인다
    // (Temporal.MaxFastUpdateModeAmount·FractionOfLightingMovingForFastUpdateMode).
    float temporalFastUpdate = 0.9f;
    float temporalMovingFraction = 0.1f;
    // 음수가 아니면 probe와 광선을 흔드는 순서를 그 번호로 고정한다(진단 — FixedJitterIndex).
    int32 fixedJitter = -1;

    bool operator==(const RadiaProbeSettings&) const noexcept = default;
};

} // namespace rocks::render
