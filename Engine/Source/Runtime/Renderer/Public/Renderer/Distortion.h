#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <RenderData/MaterialEnums.h>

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
    // view 사각형의 렌더 크기(픽셀)와, 아래 렌더 버퍼 크기(픽셀)다.
    double renderWidth = 1.0;
    double renderHeight = 1.0;
    // 출력 사각형 크기(픽셀 — UE UnscaledViewRect)다. 렌더 배율이 1이면 렌더 크기와 같다. 휘는
    // 거리는 이 값으로 정하므로 렌더 배율이 달라도 화면에서 같다.
    double outputWidth = 1.0;
    double outputHeight = 1.0;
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

// 분리 반투명(28.4.1절 RS5c2 — UE r.Translucency.StandardSeparated)을 쓰는지 정한다: 설정이 켜져
// 있고, view가 반투명 분리를 허용하고(28.4.2절 RS5c3 — render.translucency.separate가 켜져 있고
// capture face view가 아님, 거짓이면 UE AllTranslucency 한 묶음), view에 굴절 batch가 있고, 표본
// 수가 1일 때다(UE bAllowStandardTranslucencySeparated도 MSAA 1표본만). 아니면 반투명은
// SceneColor에 바로 그리고 굴절이 그 결과를 휜다(28.4절).
ROCKS_RENDERER_API bool StandardTranslucencySeparated(bool enabled, bool separationAllowed,
                                                      bool hasDistortion,
                                                      uint32 sampleCount) noexcept;

// 분리 반투명 누적 값이다: 분리 색 C(clear 0), 배경 가시도 a(clear 1), Modulate 투과 T(clear 1).
struct SeparatedTranslucency {
    Vec3d color = Vec3d(0.0, 0.0, 0.0);
    double alpha = 1.0;
    Vec3d transmittance = Vec3d(1.0, 1.0, 1.0);
};

// 투명 PS 출력 하나(블렌드 앞 rgb·α)를 그 블렌드 모드의 UE 블렌드로 분리 누적에 더한다(뒤 → 앞
// 차례로 부른다): Translucent C ← rgb·α + C(1 − α); Additive C ← C + rgb; AlphaComposite
// C ← rgb + C(1 − α); 이 셋은 a ← a(1 − α)(Additive 출력 α는 0이다); Modulate C ← C·rgb,
// T ← T·rgb(a 그대로 — 분리 투과 pass가 같은 블렌드로 T를 그린다). 다른 모드는 무동작이다.
ROCKS_RENDERER_API void AccumulateSeparatedTranslucency(SeparatedTranslucency& accumulated,
                                                        BlendMode mode, const Vec3d& rgb,
                                                        double alpha) noexcept;

// 같은 PS 출력을 장면 색 dst에 바로 섞은 값이다(28.3절 직접 블렌드 — 분리하지 않는 경로).
ROCKS_RENDERER_API Vec3d BlendTranslucentDirect(const Vec3d& destination, BlendMode mode,
                                                const Vec3d& rgb, double alpha) noexcept;

// 휜 장면 색 위에 분리 반투명을 합성한다(UE DistortApplyScreenPS Merge): rgb = scene.rgb·a·T + C,
// α = scene.a·a·(T.r + T.g + T.b)/3.
ROCKS_RENDERER_API Vec4d
CompositeSeparatedTranslucency(const Vec4d& scene, const SeparatedTranslucency& separated) noexcept;

} // namespace rocks::render
