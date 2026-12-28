#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderView.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/TerrainDrawItem.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 물체별 반투명 그림자의 CPU 설정이다(Docs/Design/Renderer 52.12절 TLV6c1 — UE FProjectedShadowInfo
// bTranslucentShadow: ShadowSetup.cpp SetupPerObjectProjection·CreatePerObjectProjectedShadow
// :3540–3712, DirectionalLightComponent.cpp·LocalLightSceneProxy.cpp
// GetPerObjectProjectedShadowInitializer, ShadowRendering.cpp GetWorldToShadowMatrix,
// ShadowProjectionCommon.ush CalculateTranslucencyShadowingDensity,
// TranslucentShadowDepthShaders.usf MainOpacityPS). 장치 없이 계산만 하고 렌더러가 프레임마다
// 그림자 목록·atlas 배치를 만든다.
//
// 투영 규약: 광원 기저(axisX, axisY, axisZ — axisZ는 빛이 나아가는 방향)와 원점에서 directional은
// 직교 clip = (dot(p − o, X)/R, dot(p − o, Y)/R, ·, 1), local은 원근 clip = (x·c, y·c, ·, z)다(z =
// dot(p − o, Z)). 깊이는 rasterizer 깊이가 아니라 varying의 선형 정규화 깊이 d = (z − MinSubjectZ)
// ÷ (MaxSubjectZ − MinSubjectZ)다(UE는 local에서 원근 z ÷ MinSubjectZ — Rocks는 두 종류 모두 선형,
// 52.12절 TLV6c 차이). 타일은 안쪽 해상도 + 2·ShadowBorder이고 둘레 border는 같은 투영의 바깥이다.
//
// 사용 예(렌더러가 그림자 광원 × 반투명 인스턴스마다):
//   render::TranslucentShadowSetup setup;
//   if (render::MakeTranslucentShadowProjection(light, bounds.origin, bounds.sphereRadius, setup))
//   {
//       const auto size = render::ComputeTranslucentShadowResolution(screenRadius, light,
//       settings);
//       ...
//   }
namespace rocks::render {

// 장면 atlas 수 상한(52.12절 TLV6c1 — 넘으면 그 그림자를 빼고 Warning 한 번)이다.
inline constexpr uint32 TranslucentShadowMaxAtlases = 4;
// atlas 한 장의 Fourier 계수 surface 수(UE NumTranslucencyShadowSurfaces — RGBA16F 둘)다.
inline constexpr uint32 TranslucentShadowSurfaceCount = 2;
// 물체별 불투명 그림자 크기를 나누는 값(UE GetTranslucentShadowDownsampleFactor)이다.
inline constexpr uint32 TranslucentShadowDownsampleFactor = 2;
// local 광원이 물체에 이만큼(× 구 반지름) 가까우면 광원을 뒤로 민다(UE ShadowRadiusMultiplier 1.1).
inline constexpr double TranslucentShadowRadiusMultiplier = 1.1;
// local 투영의 near 하한(UE MinLightW 0.1 cm)이다.
inline constexpr double TranslucentShadowMinLightW = 0.1;
// Fourier 항 수와 ringing 억제(UE RingingSuppressionFactor 1·NumTermsForRingingSuppression 8)다.
inline constexpr uint32 TranslucentShadowFourierTerms = 3;
inline constexpr double TranslucentShadowRingingFactor = 1.0;
inline constexpr double TranslucentShadowRingingTerms = 8.0;
// 깊이 pass의 밀도 하한(UE max(1 − 밀도, 1e-5))이다.
inline constexpr double TranslucentShadowMinTransmission = 1.0e-5;

// 물체별 반투명 그림자 하나다(광원 × 인스턴스).
struct TranslucentShadowSetup {
    // 장면 광원 테이블 행과 장면 인스턴스 행이다. 시전하는 것이 지형이면 terrainRow가 지형 테이블
    // 행이고 instanceRow는 뜻이 없다(45.2.12절 TNR1d2).
    uint32 lightRow = 0;
    uint32 instanceRow = 0;
    uint32 terrainRow = NoTerrainRow;
    // 인스턴스나 지형의 GPU Scene 행(셰이더 varyings.instanceIndex와 맞춘다 — self-shadow, 52.12절
    // TLV6c3)이다. 없으면 NoGpuSceneRow다. 인스턴스 묶음은 첫 행이고, 이어지는 gpuRowCount개가 이
    // 그림자를 드리운 인스턴스다(55.5절 RSI3a).
    uint32 gpuRow = NoGpuSceneRow;
    uint32 gpuRowCount = 1;
    // directional(직교)인가다.
    bool orthographic = true;
    // world 공간 투영 원점(directional: 경계 구 중심, local: 광원 위치 — 너무 가까우면 뒤로 민
    // 위치)과 기저다.
    Vec3d origin;
    Vec3d axisX{1.0, 0.0, 0.0};
    Vec3d axisY{0.0, 1.0, 0.0};
    Vec3d axisZ{0.0, 0.0, 1.0};
    // directional: 반폭(구 반지름 cm). local: cot(반화각) = 1 ÷ 실루엣 반지름(UE Scales).
    double halfWidth = 1.0;
    double cotHalfFov = 1.0;
    // subject 깊이 범위(origin 기준 axisZ cm — UE MinSubjectZ·MaxSubjectZ, 폭 1 이상)다.
    double minSubjectZ = 0.0;
    double maxSubjectZ = 1.0;
    // 인스턴스 local → world의 최대 축 scale(UE LocalToWorld.GetScaleVector().GetMax() — 머티리얼
    // 시작 offset이 local 거리다)이다.
    double maxAxisScale = 1.0;
    // 안쪽 해상도와 타일 한 변(+ 2·border)이다.
    uint32 innerResolution = 0;
    uint32 tileResolution = 0;
    // 해상도 fade alpha(UE FadeAlphas — view들 가운데 최대)다.
    float fadeAlpha = 1.0f;
    // atlas 번호·타일 왼쪽 위(texel)와 배치 여부다.
    uint32 atlas = 0;
    uint32 atlasX = 0;
    uint32 atlasY = 0;
    bool placed = false;
};

// 광원과 경계 구(center, radius — world cm)에서 투영을 채운다(UE
// GetPerObjectProjectedShadowInitializer·SetupPerObjectProjection을 구 맞춤으로): directional은 구
// 중심 원점·반폭 R·깊이 [−R, R], local은 광원 → 구 중심 방향 원근(실루엣 반지름 = min(R ÷ √(d² −
// R²), 1), d ≤ 1.1·R이면 광원을 중심에서 1.1·R 뒤로 밀고 실루엣 1)·깊이 [max(d − R, 0.1), d +
// R]이다. 해상도 칸은 건드리지 않는다. 반지름이 양수가 아니거나 방향을 못 정하면 거짓이다.
ROCKS_RENDERER_API bool MakeTranslucentShadowProjection(const RenderLightDesc& light,
                                                        const Vec3d& center, double radius,
                                                        TranslucentShadowSetup& setup) noexcept;

// 행렬의 최대 축 scale(축 상 길이의 최대 — UE FMatrix::GetScaleVector().GetMax())이다.
ROCKS_RENDERER_API double TranslucentShadowMaxAxisScale(const Mat4d& localToWorld) noexcept;

// 깊이 pass의 시작 offset 배율(UE StartOffset × 최대 축 scale ÷ (MaxSubjectZ − MinSubjectZ)의
// 머티리얼 값 뺀 부분)이다: maxAxisScale ÷ (maxSubjectZ − minSubjectZ).
ROCKS_RENDERER_API double
TranslucentShadowStartOffsetScale(const TranslucentShadowSetup& setup) noexcept;

// 경계 구의 view 화면 반지름(픽셀 — UE ScreenScale × R ÷ max(거리, 1))이다.
ROCKS_RENDERER_API double TranslucentShadowScreenRadius(const RenderView& view, const Vec3d& center,
                                                        double radius) noexcept;

// 화면 반지름(view들 가운데 최대)에서 안쪽 해상도와 fade를 낸다(UE CreatePerObjectProjectedShadow
// :3540–3712): 미보정 = 화면 반지름 × texelsPerPixel, 보정 = ClampShadowResolution(배율,
// maxResolution − 2·border), fade = CalculateShadowFadeAlpha(보정)(ShadowMinFadeAlpha 이하면 안쪽
// 0), 불투명 크기 = 2^(⌈log2 max(보정, minResolution)⌉ − 1)을 maxResolution − 2·border로 자른 값,
// 안쪽 = 그 ÷ 2를 [1, atlasSize − 2·border]로 자른 값이다.
ROCKS_RENDERER_API LocalShadowResolution
ComputeTranslucentShadowResolution(double screenRadius, float resolutionScale, uint32 atlasSize,
                                   const ShadowSettings& settings) noexcept;

// 그림자 공간의 한 점이다: 안쪽 정규화 좌표(안쪽 사각형이 [−1, 1] — y 위쪽)와 선형 정규화 깊이다.
struct TranslucentShadowPoint {
    double x = 0.0;
    double y = 0.0;
    double depth = 0.0;
    // local 투영에서 광원 뒤(w ≤ 0)면 거짓이다.
    bool valid = false;
};

// world 점을 그림자 공간으로 보낸다(시험·CPU 참조 — 셰이더는 PackTranslucentShadowData 행을 쓴다).
ROCKS_RENDERER_API TranslucentShadowPoint
TranslucentShadowProject(const TranslucentShadowSetup& setup, const Vec3d& worldPoint) noexcept;

// 그림자들을 atlas들에 놓는다(목록 순서 — 큰 타일부터, 같으면 목록 순서, 한 장 안은 줄 단위 선반).
// 자리가 없으면 새 atlas를 열고 TranslucentShadowMaxAtlases를 넘으면 placed = false다. 성공 값은 쓴
// atlas 수다. 오류: 할당 실패.
ROCKS_RENDERER_API Result<uint32> PackTranslucentShadowAtlases(Allocator& allocator,
                                                               Span<TranslucentShadowSetup> shadows,
                                                               uint32 atlasSize) noexcept;

// 그림자 하나의 GPU 데이터 float4 수다: 0–2 translated world → 타일 clip x·y·w 행(clip = dot(p,
// 행.xyz) + 행.w), 3 선형 정규화 깊이 행, 4 atlas uv 사상(u 배율, u offset, v 배율, v offset — uv =
// clip.xy/w·배율 + offset), 5 표본 uv 범위(안쪽 사각형 — u min, v min, u max, v max), 6 (광원
// 진행 방향 — UE GetDirection = −RenderLightDesc::direction, directional이면 1 아니면 0), 7 (광원
// 색 × fade ÷ π, fade), 8 (atlas 번호, 광원 행, GPU Scene 행 수, 첫 GPU Scene 행 — 없으면
// −1)이다. 색은 부르는 쪽이 준 desc.color다(렌더러는 대기 태양 transmittance를 곱한 LightingColor를
// 준다 — UE GetSunIlluminanceAccountingForSkyAtmospherePerPixelTransmittance).
inline constexpr uint32 TranslucentShadowFloat4Count = 9;

// 배치된 그림자 하나의 GPU 데이터를 view 카메라 기준으로 묶는다.
ROCKS_RENDERER_API void PackTranslucentShadowData(const TranslucentShadowSetup& setup,
                                                  const RenderLightDesc& light,
                                                  const Vec3d& cameraLocation, uint32 atlasSize,
                                                  shader::ShaderFloat4* out) noexcept;

// 한 texel의 Fourier 계수(UE MainOpacityPS 출력 — RT0 = (I, I·cos 2πk·d), RT1 = (0, I·sin
// 2πk·d))다.
struct TranslucentShadowCoefficients {
    double cos0[4] = {};
    double sin1[4] = {};
};

// 깊이 d(정규화)의 밀도 층 하나를 더한다(덧셈 blend와 같다): I = −2·log(max(1 − 밀도, 1e-5)).
ROCKS_RENDERER_API void
AccumulateTranslucentShadowLayer(TranslucentShadowCoefficients& coefficients, double density,
                                 double depth) noexcept;

// 깊이 d에서 광원까지의 밀도다(UE CalculateTranslucencyShadowingDensity): c0.x·d/2 + Σ sin(2πk·d)·
// c0[k]·s_k + Σ (1 − cos(2πk·d))·s1[k]·s_k(s_k = exp(−(k/8)²) ÷ 2πk).
ROCKS_RENDERER_API double
TranslucentShadowDensity(const TranslucentShadowCoefficients& coefficients, double depth) noexcept;

// 깊이 d의 투과(saturate(exp(−밀도)) — UE CalculateTranslucencyShadowing)다.
ROCKS_RENDERER_API double
TranslucentShadowTransmission(const TranslucentShadowCoefficients& coefficients,
                              double depth) noexcept;

} // namespace rocks::render
