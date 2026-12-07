#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <MaterialSchema/MaterialTraitEnums.h>

// 굴절(distortion) offset의 CPU 참조다(Docs/Design/Renderer 28.4절 RS5c — UE DistortionCommon.ush
// ComputeBufferUVDistortion·PostProcessUVDistortion의 Substrate 아닌 경로). 셰이더
// DistortionPixel과 같은 식이라 self-test·단위 시험이 GPU 결과를 이것과 대조한다.
//
// 사용 예(픽셀 하나):
//   render::DistortionSurface surface;
//   surface.method = material::RefractionMethod::Offset2D;
//   surface.data = Vec2d(0.5, -0.3);
//   const render::DistortionOffset offset = render::ComputeDistortionOffset(surface, view);
//   if (!offset.clipped) {
//       const double weight = render::DistortionDepthWeight(sceneDepth, pixelDepth, 0.0);
//       const Vec2d uvOffset = offset.offset * weight;   // buffer UV offset
//   }
namespace rocks::render {

// UE 굴절 offset 보정 계수(DistortionCommon.ush OffsetFudgeFactor)다.
inline constexpr double DistortionOffsetFudge = 0.00023;
// 누적 텍스처에 offset을 키워 쓰는 배율(UE DistortionScaleBias — 적용이 나눈다)이다.
inline constexpr double DistortionScaleBias = 4.0;
// 깊이 가중 폭의 상한(cm — UE PostProcessUVDistortion)이다.
inline constexpr double DistortionMaxDepthRange = 50.0;

// 굴절 offset을 계산할 view 값이다.
struct DistortionView {
    // view 사각형 크기와 렌더 버퍼 크기(픽셀)다.
    double renderWidth = 1.0;
    double renderHeight = 1.0;
    double bufferWidth = 1.0;
    double bufferHeight = 1.0;
    // viewToClip[0][0](1 / tan(가로 반화각))이다.
    double viewToClip00 = 1.0;
};

// 픽셀 하나의 머티리얼 굴절 입력이다.
struct DistortionSurface {
    material::RefractionMethod method = material::RefractionMethod::None;
    // 머티리얼 world 법선의 view 값(정규화)과 정점 법선의 view 값이다(PixelNormalOffset만).
    Vec3d viewNormal = Vec3d(0.0, 0.0, -1.0);
    Vec3d vertexViewNormal = Vec3d(0.0, 0.0, -1.0);
    // Refraction 입력 xy(UE 기본 (1, 0))다.
    Vec2d data = Vec2d(1.0, 0.0);
    // 표면 F0(IndexOfRefractionFromF0만)다.
    Vec3d f0 = Vec3d(0.04, 0.04, 0.04);
};

// 깊이 가중 전 buffer UV offset이다. clipped면 두 축 모두 1 픽셀 미만이라 셰이더가 픽셀을 버린다.
struct DistortionOffset {
    Vec2d offset;
    bool clipped = false;
};

// 머티리얼 입력과 view에서 buffer UV offset(깊이 가중 전)을 계산한다. None 방식은 0(버림)이다.
ROCKS_RENDERER_API DistortionOffset ComputeDistortionOffset(const DistortionSurface& surface,
                                                            const DistortionView& view) noexcept;

// 깊이 가중이다: saturate((sceneDepth − pixelDepth)/max(1, range) + bias), bias = −depthBias,
// range = clamp(|bias/2|, 0, 50). 깊이는 view 깊이(cm)다(하늘은 큰 값을 넘긴다).
ROCKS_RENDERER_API double DistortionDepthWeight(double sceneDepth, double pixelDepth,
                                                double depthBias) noexcept;

} // namespace rocks::render
