#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

// 광선 추적 GI(DynamicGiMethod::RayTraced)의 설정이다(Docs/Design/RayScene 9.3.6절). 픽셀마다
// 광선을 쏘고 이웃 픽셀, 지난 프레임과 표본을 나눠 쓴다.
//
// 사용 예:
//   const uint32 bounces = RayTracedGiBouncesOf(settings, view.post.rayTracedGiMaxBounces);
//   const IntVec2 rays = RayTracedGiSizeOf(view.renderSize, settings.downsample);
namespace rocks::render {

// CVar render.ray_traced_gi.*다(괄호는 UE r.Lumen.ReSTIRGather.*). 광선이 표면에서 뜨는 거리는
// RadiaRayTracingSettings의 bias와 normalBias를 쓴다.
struct RayTracedGiSettings {
    // 끄면 이 방식을 고른 view에 동적 GI가 없다.
    bool enabled = true;
    // 광선 하나가 맡는 한 변의 픽셀 수(1, 2)다(DownsampleFactor).
    uint32 downsample = 2;
    // 0 이상이면 모든 view의 튕기는 횟수다. 0은 히트를 비추지 않고 하늘만 본다.
    int32 maxBounces = -1;
    // 표본 하나의 밝기(노출을 곱한 값)의 상한이다(MaxRayIntensity). 아주 밝은 점을 줄인다.
    float maxRayIntensity = 100.0f;
    // 지난 프레임의 표본을 쓴다(TemporalResampling). 지난 표본이 세는 수의 상한과, 깊이 차이 ÷
    // 깊이의 상한이다(TemporalResampling.DistanceThreshold).
    bool temporal = true;
    uint32 temporalHistory = 20;
    float temporalDepthThreshold = 0.005f;
    // 이웃의 표본을 쓰는 되풀이와 한 번에 보는 이웃의 수(16까지), 화면 폭에 대한 반경이다
    // (SpatialResampling.NumPasses, .NumSamples, .KernelRadius).
    uint32 spatialPasses = 2;
    uint32 spatialSamples = 4;
    float spatialRadius = 0.05f;
    // 이웃으로 보는 법선의 각(도)과, 평면에서 떨어진 거리 ÷ 깊이의 상한이다
    // (SpatialResampling.ResamplingAngleThreshold, .ResamplingDepthErrorThreshold).
    float spatialNormalAngle = 25.0f;
    float spatialDepthThreshold = 0.01f;
    // 마지막 되풀이에서 고른 표본까지 광선을 하나 더 쏘아 막혔으면 버린다. 끄면 구석이 밝아진다.
    bool visibility = true;
    // 시간 누적 뒤에 이웃 픽셀과 섞는다(SpatialFilter). 화면 폭에 대한 반경(.KernelRadius)과 이웃의
    // 수(.NumSamples)다.
    bool filter = true;
    float filterRadius = 0.002f;
    uint32 filterSamples = 8;

    bool operator==(const RayTracedGiSettings&) const noexcept = default;
};

// 튕기는 횟수다. view는 PostSettings::rayTracedGiMaxBounces이고 1–8로 자른다. settings.maxBounces가
// 0 이상이면 그것이 먼저다.
ROCKS_RENDERER_API uint32 RayTracedGiBouncesOf(const RayTracedGiSettings& settings,
                                               uint32 view) noexcept;

// 광선 하나에 texel 하나인 표본 텍스처의 크기다. renderSize가 비었으면 비어 있다.
ROCKS_RENDERER_API IntVec2 RayTracedGiSizeOf(IntVec2 renderSize, uint32 downsample) noexcept;

} // namespace rocks::render
