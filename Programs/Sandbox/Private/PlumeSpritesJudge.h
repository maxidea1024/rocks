#pragma once

#include "PlumeSpritesShot.h"

namespace sandbox {

// plume-sprites 레벨 검사의 화면 판정이다(Docs/Design/Plume/10-Renderers/
// 10.20-Pu6eSandboxScene.ko.md 10.20.4절 단계 표). 효과 자리(PlumeSpritesScene.h)를 그 화면의
// 카메라로 화면 사각형에 옮기고, 그 안의 입자 픽셀(배경색과 색 거리 기준 이상)을 센다. 배경색은
// 화면 위쪽 띠(벽만 보이는 자리)의 평균이다.
//
// 벽이 파란 기운의 단색이라 색은 절대값으로 보지 않고 두 화면을 견준다(붉은 정도 = 입자 픽셀의
// r − b 평균).
//
// 모두 통과면 참이다. 실패면 Error로 단계·화면 사각형·기대·실제를 남기고 거짓이다. 화면이 비었거나
// 크기가 맞지 않으면(IsComplete 거짓) 그 까닭으로 실패다.

// 정지: 배경 띠가 고르고, PS_SpriteBasic 자리에 주황 입자 픽셀이 있고, Basic과 DepthSort 사이
// 빈자리는 배경이다.
bool JudgePlumeSpritesStill(const PlumeSpritesShot& still) noexcept;

// 깊이 정렬: 카메라 A(−X — 빨강 묶음이 가깝다)에서 본 DepthSort 자리가 카메라 B(+X — 파랑 묶음이
// 가깝다)에서 본 것보다 붉다.
bool JudgePlumeSpritesDepthSort(const PlumeSpritesShot& cameraA,
                                const PlumeSpritesShot& cameraB) noexcept;

// 렌더러 순서: OrderHint 자리의 붉은 정도가 두 카메라에서 같고(order hint 1인 파랑이 늘 위),
// 카메라 A에서 빨강이 위인 DepthSort 자리보다 덜 붉다.
bool JudgePlumeSpritesOrderHint(const PlumeSpritesShot& cameraA,
                                const PlumeSpritesShot& cameraB) noexcept;

// 카메라 이동: 카메라가 +Y(오른쪽)로 옮겨 간 뒤 입자 픽셀의 무게중심이 왼쪽으로 옮겨 갔다.
bool JudgePlumeSpritesMove(const PlumeSpritesShot& before, const PlumeSpritesShot& after) noexcept;

// 많은 입자: PS_SpriteMany 자리의 입자 픽셀 비율이 범위 안이고 초록이다.
bool JudgePlumeSpritesMany(const PlumeSpritesShot& many) noexcept;

} // namespace sandbox
