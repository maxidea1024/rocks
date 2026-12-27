#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Renderer/SubsurfaceTiles.h>

// 화면 공간 산란 setup·분리형 합성곱의 CPU 쪽이다(Docs/Design/Renderer 32.8.4절 RS9b3b — UE
// PostProcessSubsurface.usf SetupIndirectCS·MainIndirectDispatchCS의 강제 분리형 갈래,
// SeparableSSS.ush SSSSBlurPS). 렌더러가 CS 상수(커널 열·방향·입력 범위)를 이 함수로 정하고, 시험이
// GPU 결과의 기준으로 쓴다. 픽셀 식은 셰이더 SubsurfaceSeparable.rsf와 같고 double로 계산한다(깊이
// 잡음만 GPU와 같은 float 식).
//
// 사용 예(시험 — 산란 텍스처 한 픽셀):
//   render::SubsurfaceSeparableSettings settings;
//   settings.viewport = render::ComputeSubsurfaceViewport(rectMin, renderSize, extent, halfRes);
//   settings.kernel = render::SubsurfaceKernelForSampleSet(view.subsurfaceSampleSet);
//   const Vec4d setup = render::SubsurfaceSetupPixel(scene, settings, pos);
//   const Vec4d one = render::SubsurfaceSeparablePixel(setupImage, scene, atlas, settings, false,
//   pos,
//                                                     nullptr);
namespace rocks::render {

// 분리형 커널의 atlas 열 범위다(중심 + 양의 절반 표본).
struct SubsurfaceKernelRange {
    uint32 column = 0;
    uint32 count = 0;
};

// 표본 집합(UE r.SSS.SampleSet — 0: Kernel2 6, 1: Kernel1 9, 2: Kernel0 13)의 커널 열이다. 2보다
// 크면 2로 자른다(UE Clamp).
ROCKS_RENDERER_API SubsurfaceKernelRange SubsurfaceKernelForSampleSet(uint32 sampleSet) noexcept;

// 산란 상수 SSSScaleZ = 투영 M[0][0] × 산란 배율이다(UE GetSubsurfaceCommonParameters
// SubsurfaceParams.y — 깊이 차 가중).
ROCKS_RENDERER_API double SubsurfaceScaleZ(double projection00, double subsurfaceScale) noexcept;

// 분리형 방향(UV)이다: 가로 (1, 0) × 1024, 세로 (0, 1) × 1024 × (extent.x ÷ extent.y), 둘 다 ×
// 입력 viewport.x ÷ extent.x다(UE MainIndirectDispatchCS — SUBSURFACE_RADIUS_SCALE).
ROCKS_RENDERER_API Vec2d SubsurfaceSeparableDirection(const SubsurfaceViewport& viewport,
                                                      bool vertical) noexcept;

// 산란 텍스처 viewport의 bilinear UV 범위(min x·y, max x·y — (min + 0.5) ÷ extent, (max − 0.5) ÷
// extent, UE UVViewportBilinearMin·Max)다.
ROCKS_RENDERER_API Vec4d SubsurfaceInputBilinearRange(const SubsurfaceViewport& viewport) noexcept;

// FullRes setup 깊이 잡음 [0, 1)이다(UE InterleavedGradientNoise(Pos, StateFrameIndexMod8) — GPU와
// 같은 float 식, 정수 픽셀 좌표).
ROCKS_RENDERER_API float SubsurfaceDepthNoise(IntVec2 pixel, uint32 frameIndexMod8) noexcept;

// RGBA 텍스처 한 장(행 우선, extent.x × extent.y 칸)이다.
struct SubsurfaceImage {
    Span<const Vec4d> texels;
    IntVec2 extent;
};

// 텍스처 표본이다: bilinear면 (uv × extent − 0.5)의 2×2 가중(가장자리 texel로 자름), 아니면 point
// floor(uv × extent)다. 분리형은 UV를 먼저 viewport 안쪽으로 자르므로 Border 색이 들어오지 않는다.
ROCKS_RENDERER_API Vec4d SampleSubsurfaceImage(const SubsurfaceImage& image, Vec2d uv,
                                               bool bilinear) noexcept;

// 장면 해상도 texel 하나의 산란 입력이다: SubsurfaceProfile인가, 조명 pass 뒤 장면 색(a = 확산 몫
// 휘도), 선형 깊이, GBuffer D r(profile 인코딩)·a(opacity), GBuffer A의 정규화한 world 법선(Burley
// bilateral 가중 — 32.9절 RS9b4)이다.
struct SubsurfaceSceneTexel {
    bool profile = false;
    Vec4d color;
    double depth = 0.0;
    double profileEncoded = 0.0;
    double opacity = 0.0;
    // GBuffer D의 g·b·a다. profileEncoded가 화소별 산란의 번호일 때만 읽는다
    // (SubsurfacePerPixel.h).
    Vec3d scatterCode;
    Vec3d normal;
};

struct SubsurfaceSceneView {
    Span<const SubsurfaceSceneTexel> texels;
    IntVec2 extent;
};

// profile atlas readback이다(행 우선, width × rows texel — 해독 전 값).
struct SubsurfaceAtlasView {
    Span<const Vec4d> texels;
    uint32 width = 0;
    uint32 rows = 0;
};

// setup·분리형 한 view의 설정이다.
struct SubsurfaceSeparableSettings {
    SubsurfaceViewport viewport;
    // 장면 view 사각형(장면 끝 bilinear UV — HalfRes 표본 자르기)이다.
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    bool halfRes = true;
    uint32 frameIndexMod8 = 0;
    double sssScaleX = 0.0;
    double sssScaleZ = 0.0;
    SubsurfaceKernelRange kernel;
    bool bilinear = true;
};

// setup 한 픽셀(산란 텍스처 pos)이다(UE SetupIndirectCS main — passthrough는 알파를 mask로 바꾼다).
// HalfRes: 장면 표본 넷의 rgb 평균(가중 = profile), 알파 = 유효 표본 깊이 평균이다. FullRes: rgb =
// 확산 몫, 알파 = 깊이 + 잡음 × 깊이 ÷ 1024다. profile 픽셀이 없으면 0이다.
ROCKS_RENDERER_API Vec4d SubsurfaceSetupPixel(const SubsurfaceSceneView& scene,
                                              const SubsurfaceSeparableSettings& settings,
                                              IntVec2 pos) noexcept;

// 분리형 한 픽셀의 표본 이력이다(시험의 모호 판정): 장면 GBuffer point 읽기가 texel 경계(정수에서
// SubsurfaceSceneTexelBoundaryEpsilon 안)에서 서로 다른 값(profile 여부·D r·D a)의 두 texel
// 사이였는가, bilinear 표본의 2×2 footprint가 mask(깊이 > 0)를 섞었는가, footprint 안 양의 깊이
// 폭의 최댓값이다. 균일 입력 판정(시험 sanity — 32.8.4절)용으로 mask > 0인 이웃 표본 rgb와 중심
// rgb의 상대 차 최댓값, 그런 이웃 가운데 다른 profile(경계 tint)이 있었는가도 남긴다.
struct SubsurfaceSeparableTrace {
    bool sceneTexelBoundary = false;
    bool footprintMaskMixed = false;
    double footprintDepthSpread = 0.0;
    double tapColorDeviation = 0.0;
    bool tapTinted = false;
};

// 장면 texel 경계 판정의 폭(UV × extent의 소수부가 0에서 이만큼 안)이다. float UV의 반올림 오차보다
// 넉넉하다.
inline constexpr double SubsurfaceSceneTexelBoundaryEpsilon = 1.0e-4;

// 분리형 한 픽셀이다(UE SSSSBlurPS — 가로·세로, 세로는 출력 알파를 mask로). input은 setup(가로)
// 또는 SubpassOne(세로)이고 extent는 산란 extent다. trace가 있으면 표본 이력을 채운다.
ROCKS_RENDERER_API Vec4d SubsurfaceSeparablePixel(const SubsurfaceImage& input,
                                                  const SubsurfaceSceneView& scene,
                                                  const SubsurfaceAtlasView& atlas,
                                                  const SubsurfaceSeparableSettings& settings,
                                                  bool vertical, IntVec2 pos,
                                                  SubsurfaceSeparableTrace* trace) noexcept;

// 재합성(32.8.5절 RS9b3c — UE SubsurfaceRecombinePS)이 읽는 profile 값이다: Tint(atlas 열 0
// rgb)와 ProfileRadiusScale(Kernel2 마지막 표본 a × SubsurfaceKernelTableMaxA — 재합성 PS는
// SUBSURFACE_QUALITY가 없어 UE도 늘 Kernel2다). 행은 GBuffer D r의 번호이고 atlas 밖이면 행 0이다.
// 화소별 산란은 Tint가 1이고 반지름을 GBuffer D의 거리에서 구한다.
struct SubsurfaceRecombineProfile {
    Vec3d tint;
    double radiusScale = 0.0;
    // HalfRes 섞기 비율에 곱하는 반경 배율(SubsurfaceFullResLerp의 pixelRadiusScale)이다. profile은
    // GBuffer D a이고 화소별 산란은 1이다.
    double opacity = 0.0;
};

ROCKS_RENDERER_API SubsurfaceRecombineProfile SubsurfaceRecombineProfileOf(
    const SubsurfaceAtlasView& atlas, const SubsurfaceSceneTexel& texel) noexcept;

// HalfRes 재합성의 산란 반경(산란 텍스처 픽셀 × 2 — HalfRes에서 장면 픽셀 단위, UE
// ComputeFullResLerp의 PixelSizeRadius)이다:
// finalStep = sssScaleX ÷ depth × 1024 × profileRadiusScale, 결과 = finalStep ÷ (0.5 ÷
// scatterExtentX)다. depth는 장면 선형 깊이(> 0), scatterExtentX는 산란 텍스처 extent x다.
ROCKS_RENDERER_API double SubsurfacePixelSizeRadius(double profileRadiusScale, double sssScaleX,
                                                    double depth, double scatterExtentX) noexcept;

// HalfRes 재합성 섞기 비율 [0, 1]이다(UE ComputeFullResLerp): saturate(SubsurfacePixelSizeRadius −
// 4) × saturate(pixelRadiusScale × 10)다. pixelRadiusScale은 GBuffer D a(opacity)다.
ROCKS_RENDERER_API double SubsurfaceFullResLerp(double profileRadiusScale, double pixelRadiusScale,
                                                double sssScaleX, double depth,
                                                double scatterExtentX) noexcept;

// 재합성 profile 한 픽셀의 rgb다(UE SubsurfaceRecombinePS): color는 조명 pass 뒤 장면 색(a = 확산
// 몫 휘도), scatter는 SubpassTwo 표본(rgba), lerp는 LerpFactor(Bypass 0, FullRes 1, HalfRes
// SubsurfaceFullResLerp)다. 확산 몫 D = rgb × DF(DF = L > 0 ? saturate(a ÷ L) : 0), 반사 몫 S =
// rgb × (1 − DF), SSS = scatter.rgb ÷ max(scatter.a, 1e-5)이고 결과는 (D + (SSS − D) × tint ×
// lerp) × storedBaseColor + S다. 채널의 tint × lerp가 0이면 그 채널은 SSS를 쓰지 않는다(Bypass 식과
// 같은 값).
ROCKS_RENDERER_API Vec3d SubsurfaceRecombineColor(const Vec4d& color, const Vec3d& storedBaseColor,
                                                  const Vec4d& scatter, const Vec3d& tint,
                                                  double lerp) noexcept;

} // namespace rocks::render
