#pragma once

#include "MaterialSceneShadingModels.h"

#include <Core/Math/Rotator.h>
#include <RenderData/RenderLightDesc.h>

// 장면 I 투과 프레임(Docs/Design/Renderer 32.6.19절 RS9b2c1 directional, 32.7절 RS9b2c2 spot·point,
// 32.7.6절 point 퇴화 축 — subsurface profile 투과)의 시험 값과 대조다. 간접광 프레임 뒤에 sky
// light를 끄고 얇은 profile 판과 투과 광원 하나를 더한 프레임을 경우(TransmissionCase*)마다 읽고,
// directional은 같은 광원의 투과를 끈 프레임도 읽는다. 판 앞면(카메라 쪽 local −X 면)은 광원
// 반대쪽이라 확산·반사가 0이고 투과만 남는다.
// - 켬: 산란 끔 Deferred view 장면 색이 CPU 투과(× preExposure)와 채널 2/255 + 3% 안이고, 산란 켬
//   Deferred view의 조명 pass 뒤 색이 같은 값, 알파가 Luminance(투과) × preExposure, 재합성 뒤 색이
//   GPU 조명 pass 값에 CPU 재합성(저장 base color)을 건 값과 같다. CPU 투과가 보이는 픽셀이
//   view마다 64 이상이고 해독 광학 깊이가 경우마다 정한 범위 안이어야 한다(공허한 통과 방지). point
//   퇴화 축 경우는 표본 → 광원 방향이 Z축과 거의 평행한(대체 축 갈래) 대조 픽셀도 하한 이상이어야
//   한다.
// - 음성: Forward+ view(UE FORWARD_SHADING — 투과 없음)와 directional 끔 프레임의 모든 view는
// 0이다. CPU는 셰이더가 읽은 광원 데이터(그림자 view 데이터 — 렌더러 view의 forwardLightData)로
// 그림자 view를 고르고, 표본 texel마다 그림자 pass의 저장 깊이를 판·큐브 상자 교차로 재현한다(광원
// 쪽 첫 면 선형 깊이, directional·spot은 + 상수 bias + 면 slope × slope bias — point 면은 저장
// 깊이에 bias가 없다, D16 반올림 — 경계에 걸리면 두 값 모두 허용). 판은 광원 쪽 면이 그림자 깊이
// 축에 수직이 되게 놓는다(저장 깊이가 texel과 무관). 대조 픽셀은 면 경계에서 화면 2 픽셀 이상
// 안쪽이고 모든 표본 texel과 그 ±2 texel 이웃이 판의 광원 쪽 면에 맞는 픽셀이다. GBuffer D가 없는
// 형식(GLES·GL core)은 Deferred view의 profile 그리기가 빠지므로 Forward+ 음성만 본다.
namespace sandbox {

// 경우의 판 변 배율(큐브 메시 — directional 60 cm, 나머지 100 cm 정사각)과 자리(Place offset —
// point 퇴화 축 경우는 카메라 가까이 아래 (150, 0, −120), 나머지 (400, 0, 0))다.
double SubsurfaceTransmissionPlateExtent(rocks::uint32 transmissionCase) noexcept;
rocks::Vec3d SubsurfaceTransmissionPlatePosition(rocks::uint32 transmissionCase) noexcept;

// 두께 계단 경우(32.7.7절)의 판 B(M_ProfileTransmission — SP_Transmission)다: 두께 2 cm, 변·회전은
// 그 경우의 판 A와 같고 자리(Place offset)는 (400, 32, 0)이다.
inline constexpr double SubsurfaceTransmissionPlateBThickness = 0.02;
inline constexpr double SubsurfaceTransmissionPlateBPosition[3] = {400.0, 32.0, 0.0};

// 경우의 판 두께(큐브 메시 local X 배율 — directional·spot 1 cm, point 0.2 cm: UE point 광학 깊이는
// 두께 × 10이라 1 cm면 상한에 걸려 투과가 0이다)다.
double SubsurfaceTransmissionPlateThickness(rocks::uint32 transmissionCase) noexcept;

// 경우의 판 회전이다: directional은 local +X(두께 축)가 광원 쪽(광원 쪽 면 ⟂ 빛 축), spot·point는
// 회전 없음(광원이 판 +X 쪽 — 면 축 −X에 광원 쪽 면이 수직), point 퇴화 축은 local +X가 −Z(윗면이
// 카메라를, 아랫면이 아래 광원을 본다 — 면 축 −Z)다. 기울면 저장 깊이가 texel마다 계단이 돼 point
// 표본 결과가 표본 위치에 민감했다(측정 — 32.6.19절 리뷰 반영).
rocks::Rotator<double> SubsurfaceTransmissionPlateRotation(rocks::uint32 transmissionCase) noexcept;

// 경우의 투과 광원이다. directional은 광원 쪽 (1, 0.15, 0.5)(판 뒤 반투명 큐브 위로 지나간다), 색
// (6, 5.6, 5)다. spot·point는 판 world 자리 plateWorldPosition에서 +X로 150 cm, point 퇴화 축은
// −Z로 300 cm(판 가운데 근처 표본 → 광원 방향 |d.z| > 0.999 — 32.6.13절 대체 축)이고, 감쇠 반경 400
// cm, 역제곱, 색은 directional 색 × (거리² + 1)(판에서 directional과 같은 세기)이며, spot은 −X를
// 향한 원뿔(안 20°, 밖 30°)이다. 모두 그림자 켬(사용자 bias 기본값)이고 transmission이 거짓이면
// 투과 끔이다.
rocks::render::RenderLightDesc SubsurfaceTransmissionLight(rocks::uint32 transmissionCase,
                                                           const rocks::Vec3d& plateWorldPosition,
                                                           bool transmission) noexcept;

// cascade 전환 경우(32.7.8절)의 directional 광원 desc에 단 둘·전환 비율·그림자 거리를 넣는다: 판
// 가운데 view 깊이 plateViewDepth(cm)가 0단 전환 구간 가운데에 오는 거리다(ComputeCsmCascades·
// CsmSplitDistance 식 — nearPlane은 view 가까운 평면, settings는 렌더러 그림자 설정).
void SetSubsurfaceTransmissionCascades(rocks::render::RenderLightDesc& desc, double plateViewDepth,
                                       double nearPlane,
                                       const rocks::render::ShadowSettings& settings) noexcept;

// 투과 축소 위치(셰이더 SubsurfaceShrunkPosition의 CPU 짝 — view 공간 해법)가 UE 그대로의 화면 위치
// 재구성(ScreenPosition에서 NS × view 법선을 빼고 역투영)과 같은지 본다(32.6.19절 리뷰 반영 — 기운
// view, 비대칭·jitter 투영, 큰 NS, 비스듬한 법선). 장치와 무관한 CPU 시험이다.
void CheckSubsurfaceShrunkPositionGolden(ShadingModelSceneCheck check) noexcept;

// point 투과 표본(셰이더 PointLightOpticalDepth의 CPU 짝)이 UE 식 그대로(TransmissionThickness.ush
// CalculateEncodedOpticalDepth 점광원판·CalcCubemapVectorAndFaceIndex — 표본 → 광원 방향으로 읽는
// 거울 cube)와 같은지 본다(32.7.9절): 표본 방향 = −SamplePos, 표본마다 면(하드웨어 주축 — 동점
// 제외), 중심 면, 중심 면 수신 깊이. 면 경계·세 면 모서리 둘레 방향이다. 장치와 무관한 CPU
// 시험이다.
void CheckPointCrossFaceGolden(ShadingModelSceneCheck check) noexcept;

// 투과 프레임을 대조한다(장면 I만 — 다른 장면은 아무것도 하지 않는다).
void CheckSubsurfaceTransmission(const char* label, const ShadingModelSceneReadback& run,
                                 ShadingModelSceneCheck check) noexcept;

} // namespace sandbox
