#pragma once

#include "MaterialSceneShadingModels.h"

#include <Core/Math/Rotator.h>
#include <RenderData/RenderLightDesc.h>

// 장면 I 투과 프레임(Docs/Design/Renderer 32.6.19절 RS9b2c1 — subsurface profile 투과)의 시험 값과
// 대조다. 간접광 프레임 뒤에 sky light를 끄고 얇은 profile 판과 투과 directional을 더한
// 프레임(켬)과 같은 광원의 투과를 끈 프레임(끔)을 읽는다. 판 앞면(카메라 쪽 −X 면)은 광원
// 반대쪽이라 확산·반사가 0이고 투과만 남는다.
// - 켬: 산란 끔 Deferred view 장면 색이 CPU 투과(× preExposure)와 채널 2/255 + 3% 안이고, 산란 켬
//   Deferred view의 조명 pass 뒤 색이 같은 값, 알파가 Luminance(투과) × preExposure, 재합성 뒤 색이
//   GPU 조명 pass 값에 CPU 재합성(저장 base color)을 건 값과 같다. CPU 투과가 보이는 픽셀이
//   view마다 MinimumTransmissionPixels 이상이어야 한다(공허한 통과 방지).
// - 음성: Forward+ view(UE FORWARD_SHADING — 투과 없음)와 끔 프레임의 모든 view는 0이다.
// CPU는 셰이더가 읽은 광원 데이터(그림자 view 데이터 — 렌더러 view의 forwardLightData)로 단을
// 고르고, 표본 texel마다 그림자 pass의 저장 깊이를 판·큐브 상자 교차로 재현한다(광원 쪽 첫 면 선형
// 깊이 + 상수 bias + 면 slope × slope bias). 대조 픽셀은 면 경계에서 화면 2 픽셀 이상 안쪽이고 모든
// 표본 texel과 그 ±2 texel 이웃이 판의 광원 쪽 면에 맞는 픽셀이다. GBuffer D가 없는 형식(GLES·GL
// core)은 Deferred view의 profile 그리기가 빠지므로 Forward+ 음성만 본다.
namespace sandbox {

// 판(큐브 메시 배율 — 두께 1 cm, 60 cm 정사각)과 자리다.
inline constexpr double SubsurfaceTransmissionPlateScale[3] = {0.01, 0.6, 0.6};
inline constexpr double SubsurfaceTransmissionPlatePosition[3] = {400.0, 0.0, 0.0};

// 판 회전이다: local +X(두께 축)가 광원 쪽이다. 광원 쪽 면이 빛 축에 수직이라 저장 깊이가 texel과
// 무관하고 slope bias가 0이다(기울면 저장 깊이가 texel마다 계단이 돼 point 표본 결과가 표본 위치에
// 민감했다 — 측정, 32.6.19절 리뷰 반영).
rocks::Rotator<double> SubsurfaceTransmissionPlateRotation() noexcept;

// 투과 프레임의 directional 광원이다(광원 쪽 (1, 0.15, 0.5) — 판 뒤 반투명 큐브 위로 지나간다, 색
// (6, 5.6, 5), 그림자 켬). transmission이 거짓이면 같은 광원의 투과 끔이다.
rocks::render::RenderLightDesc SubsurfaceTransmissionLight(bool transmission) noexcept;

// 투과 축소 위치(셰이더 SubsurfaceShrunkPosition의 CPU 짝 — view 공간 해법)가 UE 그대로의 화면 위치
// 재구성 (ScreenPosition에서 NS × view 법선을 빼고 역투영)과 같은지 본다(32.6.19절 리뷰 반영 — 기운
// view, 비대칭·jitter 투영, 큰 NS, 비스듬한 법선). 장치와 무관한 CPU 시험이다.
void CheckSubsurfaceShrunkPositionGolden(ShadingModelSceneCheck check) noexcept;

// 투과 켬·끔 프레임을 대조한다(장면 I만 — 다른 장면은 아무것도 하지 않는다).
void CheckSubsurfaceTransmission(const char* label, const ShadingModelSceneReadback& run,
                                 ShadingModelSceneCheck check) noexcept;

} // namespace sandbox
