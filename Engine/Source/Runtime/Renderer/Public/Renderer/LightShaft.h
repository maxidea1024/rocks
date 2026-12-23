#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderLightDesc.h>

// 광선 축(directional 광원의 화면 공간 가림·bloom)의 설정·셰이더 값·CPU 참조다(Docs/Design/Renderer
// 40.5g절 LS1 — UE LightShaftRendering.cpp·LightShaftShader.usf). 셰이더(/Engine/Private/Lighting/
// LightShaft.rsf)와 같은 식이다. 영상 좌표는 view 사각형 기준이다(다운샘플 텍스처 크기 = view 크기
// ÷ 배율 올림, UV는 그 텍스처의 0–1).
//
// 사용 예(view·광원 하나 — 가림):
//   const LightShaftParameters parameters = ComputeLightShaftParameters(view, sun, 2);
//   if (parameters.visible) {
//       LightShaftImage low(allocator), blurred(allocator), occlusion(allocator);
//       (void)LightShaftDownsampleOcclusion(parameters, depths, view.renderSize, low);
//       (void)LightShaftRadialBlur(parameters, 0, 0.1, low, blurred);
//       (void)LightShaftFinishOcclusion(parameters, blurred, occlusion);
//   }
namespace rocks::render {

struct RenderView;

// 설정 기본값·범위(UE r.LightShaft* — LightShaftRendering.cpp:18–75)다. 흐림 pass 수 상한은 Rocks가
// 둔다(UE는 상한 없음).
inline constexpr uint32 LightShaftDefaultDownsampleFactor = 2;
inline constexpr uint32 LightShaftMinDownsampleFactor = 1;
inline constexpr uint32 LightShaftMaxDownsampleFactor = 8;
inline constexpr uint32 LightShaftDefaultBlurPasses = 3;
inline constexpr uint32 LightShaftMaxBlurPasses = 16;
inline constexpr float LightShaftDefaultFirstPassDistance = 0.1f;
// 흐림 표본 수(UE r.LightShaftNumSamples — 읽기 전용, 셰이더 상수)와 광원 위치 거리(cm — UE
// WORLD_MAX)다.
inline constexpr uint32 LightShaftBlurSampleCount = 12;
inline constexpr double LightShaftWorldMax = 2097152.0;
// 광선 축 TAA 섞기(UE AA_LERP 64 — 40.5h절 LS1c)다.
inline constexpr double LightShaftTemporalBlendWeight = 1.0 / 64.0;

// 설정(render.light_shaft.*)이다.
struct LightShaftSettings {
    bool enabled = true;
    bool allowTemporalAntiAliasing = true;
    uint32 downsampleFactor = LightShaftDefaultDownsampleFactor;
    uint32 blurPasses = LightShaftDefaultBlurPasses;
    float firstPassDistance = LightShaftDefaultFirstPassDistance;
};

// view·광원 하나의 셰이더 값이다(UE GetLightShaftParameters).
struct LightShaftParameters {
    // 광원 화면 위치의 w > 0(광원이 카메라 앞)인가다. 거짓이면 그리지 않는다.
    bool visible = false;
    // 다운샘플 텍스처 크기다(view 크기 ÷ 배율 올림).
    IntVec2 extent;
    // 텍스처 공간 흐림 원점(UE TextureSpaceBlurOrigin — view UV × 역종횡비 공간)이다.
    Vec2d blurOrigin;
    // 종횡비(xy — (1, 가로 ÷ 세로))와 그 역수(zw)다.
    Vec4d aspectRatio;
    // bilinear 안전 UV 최소(xy)·최대(zw)다(UE UVViewportBilinearMin·Max).
    Vec4d uvMinMax;
    // 1 ÷ 가림 깊이 범위, bloom 배율, 가림 어둡기다(UE LightShaftParameters x·y·w).
    double inverseOcclusionDepthRange = 0.0;
    double bloomScale = 0.0;
    double occlusionMaskDarkness = 0.0;
    // bloom tint(선형)·문턱·최대 밝기다.
    Vec3d bloomTint;
    double bloomThreshold = 0.0;
    double bloomMaxBrightness = 0.0;
    // 광원 id다(광선 축 TAA history 열쇠 — 40.5h절 LS1c).
    RenderLightId light;
};

// 광선 축 광원 쪽 단위 벡터다: 덮어쓰기(lightShaftOverrideToLight)가 0이 아니면 그것, 아니면
// direction이다.
ROCKS_RENDERER_API Vec3d LightShaftToLight(const RenderLightDesc& light) noexcept;

// 광원 위치(카메라 + 광원 쪽 × WORLD_MAX)를 view의 translated world → clip으로 투영해 흐림 원점을
// 구한다. downsampleFactor는 [1, 8]로 자른다. temporal은 광선 축 TAA(LS1c)를 거치는가다: TAA 결과는
// jitter가 빠진 자리에 있으므로 원점도 jitter 없는 행렬로 구한다. 아니면 jitter 포함이다(UE
// View.WorldToScreen). 둘이 어긋나면 방사 흐림이 어긋남을 키워 해 둘레 빛무리가 프레임마다 튄다.
ROCKS_RENDERER_API LightShaftParameters ComputeLightShaftParameters(const RenderView& view,
                                                                    const RenderLightDesc& light,
                                                                    uint32 downsampleFactor,
                                                                    bool temporal = false) noexcept;

// CPU 참조 영상이다(행 우선, texel rgb — 가림 pass는 x만 쓰고 yz는 1이다).
struct LightShaftImage {
    explicit LightShaftImage(Allocator& allocator) noexcept : texels(allocator) {
    }

    IntVec2 size;
    Array<Vec3d> texels;
};

// bilinear 표본이다(texel 중심 = (i + 0.5) ÷ 크기, 가장자리는 늘인다 — 셰이더 clamp 표본기).
ROCKS_RENDERER_API Vec3d SampleLightShaftImage(const LightShaftImage& image,
                                               const Vec2d& uv) noexcept;

// 다운샘플(가림 — UE DownsampleLightShaftsPixelMain OCCLUSION_TERM)이다. 두 다운샘플 모두 texel
// 중심 ±1/4 texel의 장면 texel 넷을 평균한다(UE는 점 표본 하나라 장면 반 픽셀 치우친다).
// sceneDepth는 view 사각형의 view 깊이(cm, 행 우선 sceneSize)다. 출력 x = max(평균 saturate(깊이 ×
// 역범위), edge)다. 오류: 크기 불일치·할당 실패.
ROCKS_RENDERER_API Result<void>
LightShaftDownsampleOcclusion(const LightShaftParameters& parameters, Span<const double> sceneDepth,
                              IntVec2 sceneSize, LightShaftImage& out) noexcept;

// 다운샘플(bloom)이다. sceneColor는 pre-exposure가 곱해진 장면 색이다. 오류: 크기 불일치·할당 실패.
ROCKS_RENDERER_API Result<void> LightShaftDownsampleBloom(const LightShaftParameters& parameters,
                                                          Span<const Vec3d> sceneColor,
                                                          Span<const double> sceneDepth,
                                                          IntVec2 sceneSize,
                                                          LightShaftImage& out) noexcept;

// bloom 미리 흐림 한 축이다(vertical이면 세로 — 다운샘플 뒤 가로·세로로 한 번씩, 40.5g절, UE에는
// 없다): 표준 편차 2 texel, 반지름 6 texel Gaussian(합 1)이고 가장자리는 늘인다. 방사 흐림은 광원
// 근처를 12배쯤 키우므로, 이것이 없으면 작고 밝은 해의 texel 하나하나가 화면에서 네모 격자로
// 보인다. 오류: 할당 실패. 예: LightShaftPrefilter(low, false, wide); LightShaftPrefilter(wide,
// true, smooth);
ROCKS_RENDERER_API Result<void> LightShaftPrefilter(const LightShaftImage& source, bool vertical,
                                                    LightShaftImage& out) noexcept;

// 방사 흐림 pass 하나다(UE BlurLightShaftsMain — 12 표본 평균, 벡터 = (원점 − uv) ×
// min(첫 pass 거리 × (0.4·12)^pass, 1)). 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> LightShaftRadialBlur(const LightShaftParameters& parameters,
                                                     uint32 passIndex, double firstPassDistance,
                                                     const LightShaftImage& source,
                                                     LightShaftImage& out) noexcept;

// 가림 마무리다(UE FinishOcclusionMain — lerp(어둡기, 1, x²)를 원점에서 멀수록 1로). 출력은
// (가림, 1, 1)이다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<void> LightShaftFinishOcclusion(const LightShaftParameters& parameters,
                                                          const LightShaftImage& source,
                                                          LightShaftImage& out) noexcept;

// 광선 축 TAA 한 texel이다(40.5h절 LS1c — 셰이더 TemporalAALightShaftPixel의 섞기): history를 이웃
// 다섯의 YCoCg 최소·최대로 자르고 현재 필터 값과 1/64로 섞는다(reset이면 현재 값). 색은 rgb다.
// 예: 정지 장면에서 history = 현재 값이면 결과도 같다.
ROCKS_RENDERER_API Vec3d LightShaftTemporalBlend(const Vec3d& filtered, const Vec3d& history,
                                                 Span<const Vec3d> neighbors, bool reset) noexcept;

} // namespace rocks::render
