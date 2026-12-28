#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 추적하는 Radia 반사의 설정이다(Docs/Design/Renderer 37.5o절 5–7 — CVar render.radia.reflection.*,
// 괄호는 UE r.Lumen.Reflections.*). 품질과 추적하는 거칠기의 기본은 view마다
// PostRadiaSettings::reflection…이다.
struct RadiaReflectionSettings {
    // 끄면 반사 방식 Radia를 고른 view를 화면 공간 반사로 그린다(Allow).
    bool enabled = true;
    // 광선 하나의 픽셀 수(1–2)다. 2면 2 × 2픽셀에 광선 하나다(DownsampleFactor).
    uint32 downsample = 1;
    // 이 거칠기까지 추적한다. 음수면 view의 설정을 쓴다(MaxRoughnessToTrace).
    float maxRoughness = -1.0f;
    // 반사 광선이 튕기는 횟수(1–64)다. 0이면 view의 설정을 쓴다(MaxBounces).
    uint32 maxBounces = 0;
    // 잎(양면 잎, Subsurface)은 이 값과 위의 값 가운데 작은 쪽까지다
    // (MaxRoughnessToTraceForFoliage).
    float foliageMaxRoughness = 0.4f;
    // 상한 앞의 이 폭에서 거친 반사로 서서히 바뀐다(RoughnessFadeLength).
    float roughnessFade = 0.1f;
    // GGX 표본에서 꼬리를 자르는 비율이다. 크면 잡음이 줄고 lobe가 좁아진다(GGXSamplingBias).
    float samplingBias = 0.1f;
    // 노출을 곱한 광선 하나의 밝기의 상한이다(MaxRayIntensity).
    float maxRayIntensity = 40.0f;
    // 광선을 먼저 화면의 깊이로 추적한다. 걸음 수와, 물체의 두께와 지난 깊이의 허용 오차(깊이에
    // 대한 비율)다(ScreenTraces·HierarchicalScreenTraces.MaxIterations·…RelativeDepthThickness·
    // …HistoryDepthTestRelativeThickness).
    bool screenTraces = true;
    uint32 screenIterations = 50;
    float screenThickness = 0.005f;
    float historyDepthThickness = 0.005f;
    // 거리장에 맞은 자리가 화면에 보이면 surface cache 대신 지난 장면 색을 쓴다
    // (SampleSceneColorAtHit).
    bool sceneColorAtHit = true;
    // 거리장의 밖에서 이 거리(cm)까지 화면을 다시 추적한다(DistantScreenTraces·….MaxTraceDistance).
    bool distantScreenTraces = true;
    float distantMaxDistance = 200000.0f;
    // 이웃 픽셀의 광선까지 모은다. 픽셀마다의 이웃 수와 가장 큰 반지름(픽셀)이다
    // (ScreenSpaceReconstruction·….NumSamples·….KernelRadius).
    bool reconstruction = true;
    uint32 reconstructionSamples = 5;
    float reconstructionRadius = 8.0f;
    // 지난 프레임과 섞는다. 센 프레임의 상한, 이력을 자르는 폭(이웃의 표준편차의 배), 표면이 같다고
    // 보는 깊이의 차(비율)다(Temporal·….MaxFramesAccumulated·….NeighborhoodClampScale·
    // ….DistanceThreshold).
    bool temporal = true;
    uint32 temporalMaxFrames = 12;
    float temporalClampScale = 1.0f;
    float temporalDistanceThreshold = 0.03f;
    // 아직 흔들리는 픽셀을 이웃과 섞는다. 가장 큰 반지름(픽셀)과 이웃 수다(BilateralFilter·
    // ….KernelRadius·….NumSamples).
    bool spatialFilter = true;
    float spatialFilterRadius = 8.0f;
    uint32 spatialFilterSamples = 4;
    // 반사에 비친 표면의 고운 페이지를 부른다(SurfaceCacheFeedback).
    bool feedback = true;
    // 맨 앞의 반투명 표면에도 반사를 추적한다(37.5r절 RD9c). frontLayer는 모든 Radia 반사 view에
    // 켜고, view의 후처리로도 켤 수 있다. frontLayerAllowed를 끄면 어느 것도 하지 않는다
    // (r.Lumen.TranslucencyReflections.FrontLayer.Enable·….Allow).
    bool frontLayer = false;
    bool frontLayerAllowed = true;

    bool operator==(const RadiaReflectionSettings&) const noexcept = default;
};

} // namespace rocks::render
