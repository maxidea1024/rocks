#pragma once

#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Renderer/RenderView.h>

// TAA·TAAU의 CPU 몫이다(Docs/Design/Renderer 29.9절 RS6d — UE 5.8 SceneVisibility.cpp jitter,
// SceneView.cpp ClipToPrevClip, IsLargeCameraMovement, 자동 view mip bias). 셰이더 식은
// /Engine/Private/PostProcess/PostTemporalAA.rsf다.
//
// 사용 예(Renderer::BuildViews):
//   const uint32 count = render::TemporalSampleCount(true, fraction);
//   const uint32 index =
//       render::NextTemporalSampleIndex(previous.temporalSampleIndex, count, reset);
//   const Vec2d jitter = render::TemporalJitterPixels(index, true, perspective);
//   render::ApplyTemporalJitter(view, jitter, index, count);
namespace rocks::render {

// 기본 jitter 표본 수(UE r.TemporalAASamples 8)다.
inline constexpr uint32 TemporalAABaseSampleCount = 8;
// jitter Halton 밑(UE Halton(i + 1, 2)·(i + 1, 3))이다.
inline constexpr uint32 TemporalJitterHaltonBaseX = 2;
inline constexpr uint32 TemporalJitterHaltonBaseY = 3;
// Main(upsampling 0) Gaussian jitter의 σ(UE 0.47 × r.TemporalAAFilterSize 1)와 창 반지름이다.
inline constexpr double TemporalJitterSigma = 0.47;
inline constexpr double TemporalJitterOutWindow = 0.5;
// 큰 카메라 이동(UE IsLargeCameraMovement — 회전 75°, 이동 GCameraCutTranslationThreshold
// 10000 cm)이다.
inline constexpr double LargeCameraRotationDegrees = 75.0;
inline constexpr double LargeCameraTranslation = 10000.0;
// 자동 view mip bias(UE r.ViewTextureMipBias.Offset·Min·Quantization, ±4 범위)다.
inline constexpr double ViewTextureMipBiasOffset = -0.3;
inline constexpr double ViewTextureMipBiasMin = -2.0;
inline constexpr double ViewTextureMipBiasRange = 4.0;
inline constexpr double ViewTextureMipBiasQuantization = 1024.0;
// Main + 필터의 Gaussian 계수(UE SetupSampleWeightParameters exp(−2.29 d²), r.TemporalAAFilterSize
// 1)다. 셰이더(PostTemporalAA.rsf TemporalMainGaussianScale)와 같은 값이다.
inline constexpr double TemporalMainGaussianScale = 2.29;
// + 모양 표본 수(UE PlusWeights — 위·왼쪽·가운데·오른쪽·아래)다.
inline constexpr uint32 TemporalPlusSampleCount = 5;

// jitter 표본 수다. upsampling이면 round(8 × max(1, 1 ÷ fractionX²))(UE r.TemporalAAScaleSamples
// 1 — fractionX = render 폭 ÷ 출력 폭), 아니면 8이다.
ROCKS_RENDERER_API uint32 TemporalSampleCount(bool upsampling, double fractionX) noexcept;

// 다음 표본 번호다(UE TemporalAASampleIndex): reset이면 0, 이전 + 1이 count 이상이면 0.
ROCKS_RENDERER_API uint32 NextTemporalSampleIndex(uint32 previous, uint32 count,
                                                  bool reset) noexcept;

// 표본 번호의 jitter(render 픽셀, x 오른쪽·y 아래)다. upsampling이면 균일 Halton − 0.5, 아니면
// 원근은 Gaussian 매핑, 직교는 (0, 0)이다(UE SceneVisibility.cpp:5331–5433).
ROCKS_RENDERER_API Vec2d TemporalJitterPixels(uint32 index, bool upsampling,
                                              bool perspective) noexcept;

// view에 jitter를 넣는다: jitter 없는 행렬(…NoJitter)에서 viewToClip 칸(원근 [2][0]·[2][1], 직교
// [3][0]·[3][1])에 (2 jx ÷ render 폭, −2 jy ÷ render 높이)를 더하고
// clipToView·translatedWorldToClip· clipToTranslatedWorld를 다시 만든다(UE
// HackAddTemporalAAProjectionJitter). 표본 번호·수도 적는다. 오류: 역행렬이 없으면
// InvalidArgument(view는 바뀌지 않는다).
ROCKS_RENDERER_API Result<void> ApplyTemporalJitter(RenderView& view, Vec2d jitterPixels,
                                                    uint32 index, uint32 count) noexcept;

// 현재 jitter 없는 clip → 이전 jitter 없는 clip 행렬이다(UE ClipToPrevClip — 카메라 상대 좌표의
// 이동은 현재 카메라 − 이전 카메라). 같은 view면 항등이다.
ROCKS_RENDERER_API Mat4d ComputeClipToPrevClip(const RenderView& current,
                                               const RenderView& previous) noexcept;

// 큰 카메라 이동인가(UE IsLargeCameraMovement — world→view 회전의 열 셋 중 하나라도 이전과의 내적이
// cos 75° 미만이거나 이동 거리가 10000 cm를 넘음)다.
ROCKS_RENDERER_API bool IsLargeCameraMovement(const RenderView& current,
                                              const RenderView& previous) noexcept;

// 문턱을 받는 판이다(회전 각 도·이동 cm — PathTracing 리셋은 0.18°·0.001 cm, Renderer 35.2절
// RS11b). 회전은 translated world → view 행렬의 열 셋이다.
ROCKS_RENDERER_API bool IsLargeCameraMovement(const Mat4d& currentWorldToView,
                                              const Vec3d& currentLocation,
                                              const Mat4d& previousWorldToView,
                                              const Vec3d& previousLocation, double rotationDegrees,
                                              double translation) noexcept;

// Main + 모양 필터 가중이다(UE SetupSampleWeightParameters — 3×3 Gaussian exp(−2.29 |offset −
// jitter|²)을 9개 합으로 나눈 뒤 + 다섯(offset (0, −1)·(−1, 0)·(0, 0)·(1, 0)·(0, 1))을 그 합으로
// 다시 나눈다 — 합은 1). jitter는 render 픽셀이다. 셰이더는 정규화 없이 같은 exp를 쓴다(필터
// 나눗셈에서 지워진다 — 29.9절 RS6d2).
ROCKS_RENDERER_API void TemporalPlusWeights(Vec2d jitterPixels,
                                            double (&out)[TemporalPlusSampleCount]) noexcept;

// 자동 view mip bias다(UE TemporalUpscale일 때): −max(−log₂ fraction, 0) + offset, max(·, min),
// [−4, 4]로 자르고 8 ÷ 1024 단계로 올림 양자화한다. fraction은 render 폭 ÷ 출력 폭이다.
ROCKS_RENDERER_API double TemporalMaterialMipBias(double fraction) noexcept;

} // namespace rocks::render
