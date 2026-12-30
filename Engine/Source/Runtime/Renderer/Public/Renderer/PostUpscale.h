#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

// spatial upscale·양자화 dither의 CPU 참조다(Docs/Design/Renderer 29.8절 RS6c). Catmull-Rom은 UE
// GetBicubic2DCatmullRomSamples(TextureSampling.ush — bilinear 표본 다섯), grain 오프셋은 UE
// GrainRandomFromFrame(Halton 2·3)과 같은 식이다. GPU 셰이더 /Engine/Private/PostProcess/
// PostUpscale.rsf·PostTonemap.rsf가 같은 식을 float로 계산한다.
//
// 사용 예(입력 64×48 텍스처의 UV (0.3, 0.6)):
//   render::CatmullRomSamples samples;
//   render::ComputeCatmullRomSamples(0.3, 0.6, IntVec2(64, 48), samples);
//   for (uint32 i = 0; i < render::PostCatmullRomSampleCount; ++i) {
//       color += BilinearSample(samples.u[i], samples.v[i]) * samples.weights[i];
//   }
namespace rocks::render {

// Catmull-Rom 표본 수(UE BICUBIC_CATMULL_ROM_SAMPLES)다.
inline constexpr uint32 PostCatmullRomSampleCount = 5;
// 양자화 grain의 프레임 주기(UE OutputFrameIndex mod 8)와 Halton 밑이다.
inline constexpr uint32 PostGrainFramePeriod = 8;
inline constexpr uint32 PostGrainHaltonBaseX = 2;
inline constexpr uint32 PostGrainHaltonBaseY = 3;

// 표본 UV와 가중(합 1)이다. 순서는 UE와 같다: 왼쪽, 오른쪽, 가운데, 위, 아래.
struct CatmullRomSamples {
    double u[PostCatmullRomSampleCount] = {};
    double v[PostCatmullRomSampleCount] = {};
    double weights[PostCatmullRomSampleCount] = {};
};

// 입력 텍스처 크기 extent에서 UV (u, v)의 Catmull-Rom 표본이다. extent는 1 이상이어야 한다.
ROCKS_RENDERER_API void ComputeCatmullRomSamples(double u, double v, IntVec2 extent,
                                                 CatmullRomSamples& out) noexcept;

// UE Halton(index, base)다(index 0이면 0).
ROCKS_RENDERER_API double PostHalton(uint32 index, uint32 base) noexcept;

// 프레임 번호의 grain UV 오프셋(UE GrainRandomFull.xy)이다.
ROCKS_RENDERER_API void PostGrainOffset(uint32 frameIndex, double& x, double& y) noexcept;

} // namespace rocks::render
