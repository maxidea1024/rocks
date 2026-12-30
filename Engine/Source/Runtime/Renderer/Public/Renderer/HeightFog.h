#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>
#include <RendererShaders/RendererShaderParameters.h>

// height fog의 view 상수 계산과 CPU 참조 평가다(Docs/Design/Renderer 28.2절 RS5a·28.8절 RS5g).
// 상수는 UE InitFogConstants(FogRendering.cpp:371–445)와 SetupSkyAtmosphere view
// 값(SceneRendering.cpp:1622· 1633)이고, 평가는 UE
// GetExponentialHeightFog(HeightFogCommon.ush:228–420 — 시작 거리·두 층·방향성 inscattering 켬, sky
// atmosphere 영향 켬(PROJECT_SUPPORT_SKY_ATMOSPHERE_AFFECTS_HEIGHFOG 1 — 하늘 ambient·대기 광원
// 둘), inscattering cubemap·볼륨 안개 끔)와 같은 식이다. GPU 셰이더
// /Engine/Private/Fog/HeightFog.rsh가 같은 상수로 같은 식을 돌리고 self-test가 둘을 비교한다.
//
// 사용 예(view마다 한 번, 픽셀 하나 참조):
//   render::HeightFogAtmosphereInputs atmosphere;  // 대기가 없으면 기본값
//   const HeightFogConstants constants =
//       render::ComputeHeightFogConstants(fog, cameraZ, sun, atmosphere);
//   const render::HeightFogSample sample = render::EvaluateHeightFog(
//       constants, cameraToReceiver, distantSkyLight);  // dst = rgb + dst × a
namespace rocks::render {

// 깊이가 원평면(하늘 — reversed-Z 0)인 픽셀의 안개 거리(cm)다(UE UE_OLD_WORLD_MAX — 28.2절).
inline constexpr double HeightFogSkyDistance = 2097152.0;
// 상수 fogDistances.w의 주 pass 숨김 값이다(44.5f절 VC6c1 — 0이면 그린다).
inline constexpr float HeightFogHiddenInView = 1.0f;
// 관측 높이를 층 높이 위로 이만큼까지만 둔다(UE MaxObserverHeightDifference 65536 — 정밀도 보호).
inline constexpr double HeightFogMaxObserverHeightDifference = 65536.0;
// 원점 접기 지수의 범위다(UE IEEE float 지수 −126+1 .. 127−1).
inline constexpr double HeightFogMinCollapsedPower = -125.0;
inline constexpr double HeightFogMaxCollapsedPower = 126.0;
// 방향성 exponent 범위다(UE FFogUniformParameters DirectionalInscatteringColor.w clamp).
inline constexpr double HeightFogMinDirectionalExponent = 0.000001;
inline constexpr double HeightFogMaxDirectionalExponent = 1000.0;
// 방향성 inscattering이 없을 때 시작 거리 칸 값이다(UE InscatteringLightDirection.w −1).
inline constexpr float HeightFogNoDirectionalInscattering = -1.0f;
// 안개 없는 상수의 방향성 exponent 칸 값이다(UE SetupDummyExponentialHeightFogUniformParameters
// DirectionalInscatteringColor.W −1).
inline constexpr float HeightFogNoDirectionalExponent = -1.0f;

// 균일 위상 함수 1/(4π)다(UE UniformPhaseFunction — 대기 영향 켬이면 대기 유무와 관계없이 방향성
// lobe에 곱한다, 28.8절).
inline constexpr double HeightFogUniformPhase = 1.0 / (4.0 * 3.14159265358979323846);

// 안개가 받는 sky atmosphere 몫이다(28.8절 RS5g — UE View.SkyAtmosphereHeightFogContribution·
// AtmosphereLightIlluminanceOnGroundPostTransmittance·AtmosphereLightDirection). 대기가 없으면
// 기본값(기여 0, 광원 없음 — UE도 대기가 없으면 기여 0·광원 1의 a 0)이다.
struct HeightFogAtmosphereInputs {
    // 대기 heightFogContribution(대기가 없으면 0)이다.
    double heightFogContribution = 0.0;
    // 대기 광원 0·1이 있는가, 지면 transmittance 뒤 조도(RenderLightTable::LightingColor와 같은
    // 값), 광원 쪽 world 단위 벡터다. 광원 0의 lobe 방향은 안개 sun 방향(UE는
    // AtmosphereLightDirection[0] — Rocks는 방향 override가 없어 같다)이다.
    bool lightPresent[RenderAtmosphereLightCount] = {};
    Vec3d lightIlluminanceOnGround[RenderAtmosphereLightCount];
    Vec3d lightDirection[RenderAtmosphereLightCount] = {Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 0.0, 1.0)};
};

// 안개 한 점의 결과다: 섞기는 dst = color + dst × transmittance다(UE 블렌드 One·SrcAlpha).
struct HeightFogSample {
    Vec3d color;
    double transmittance = 1.0;
};

// 안개 없는 view의 상수를 만든다(UE SetupDummyExponentialHeightFogUniformParameters — 0에 방향성 두
// w 칸만 −1). 같은 식을 평가하는 pass(투명·sky capture)가 안개 없는 view에서도 이 상수를 받아
// 투과율 1·색 0을 낸다. 모든 칸이 0인 상수는 방향성 분기(w ≥ 0)를 열어 셰이더 pow(0, 0)이 NaN이
// 되므로 쓰지 않는다(32.6.17절).
// 상수식이라 안개 상수 멤버의 기본값으로 쓴다(직접 만든 view 결과도 NaN이 나지 않게).
constexpr HeightFogConstants NoHeightFogConstants() noexcept {
    HeightFogConstants constants{};
    constants.inscatteringLightDirection.w = HeightFogNoDirectionalInscattering;
    constants.directionalInscatteringColor.w = HeightFogNoDirectionalExponent;
    return constants;
}

// view 하나의 안개 상수를 만든다. fog.present가 거짓이면 NoHeightFogConstants()다.
// cameraZ는 카메라 world Z(cm), sun은 방향성 inscattering 광원(UE AtmosphereLights[0] 또는
// SimpleDirectionalLight — 없으면 nullptr)이다. atmosphere는 대기 몫(하늘 ambient 배율 =
// fog 배율 × 기여, 광원 몫 = 기여 × 지면 뒤 조도)이다. 직교 높이 보정
// (r.OrthoFogHeightAdjustment)은 하지 않는다(후속).
ROCKS_RENDERER_API HeightFogConstants ComputeHeightFogConstants(
    const RenderHeightFogDesc& fog, double cameraZ, const RenderLightDesc* sun,
    const HeightFogAtmosphereInputs& atmosphere) noexcept;

// view가 안개를 그리는가다(44.5f절 VC6c1 — UE IsExponentialFogRenderedInMain ∨
// RenderingReflectionCaptureMask): 주 pass에 그리거나 반사 capture view(sky light capture face
// 포함)다.
ROCKS_RENDERER_API bool HeightFogRenderedInView(const RenderHeightFogDesc& fog,
                                                bool reflectionCapture) noexcept;

// view 안개 상수에 주 pass 숨김 표지(fogDistances.w)를 넣는다. 숨김이면 셰이더·EvaluateHeightFog의
// 해석 안개와 셰이더 볼륨 안개 조회가 (0, 1)이다.
ROCKS_RENDERER_API void ApplyHeightFogVisibility(HeightFogConstants& constants,
                                                 const RenderHeightFogDesc& fog,
                                                 bool reflectionCapture) noexcept;

// 카메라 → 수신점 벡터(cm, world 축 — translated 위치와 같다)의 안개를 평가한다. 상수는
// ComputeHeightFogConstants 결과다(카메라 Z는 상수 fogDistances.z). distantSkyLight는 먼 하늘빛
// LUT 값(ComputeSkyDistantLight — 대기가 없으면 0)이다. 상수의 주 pass 숨김 표지가 켜졌으면 (0,
// 1)이다.
ROCKS_RENDERER_API HeightFogSample EvaluateHeightFog(const HeightFogConstants& constants,
                                                     const Vec3d& cameraToReceiver,
                                                     const Vec3d& distantSkyLight) noexcept;

} // namespace rocks::render
