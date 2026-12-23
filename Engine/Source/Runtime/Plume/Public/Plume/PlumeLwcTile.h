#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// tile 다시 정하기 문턱 기본값이다(UE fx.LWCTileRecache 기본 2.0 — Docs/Design/Plume/
// 08-Simulation/08.19-Pu5eSpaceAndBounds.ko.md 8.19.2절). PU12에서 CVar로 옮긴다.
inline constexpr float PlumeDefaultLwcTileRecache = 2.0f;

// RebaseOrResetSimulation이 재설정으로 바꾸는 tile 수 기본값이다(UE 프로젝트 설정
// LargeWorldCoordinateMaxTilesBeforeReset 기본 4).
inline constexpr int32 PlumeDefaultLwcMaxTilesBeforeReset = 4;

// 소유자 속도 계산의 "나이 0" 허용값이다(UE FMath::IsNearlyZero 기본 SMALL_NUMBER 1e-8).
inline constexpr float PlumeOwnerAgeNearlyZero = 1.0e-8f;

// 세계 위치 position(cm)이 속한 LWC tile이다(UE FLargeWorldRenderScalar::GetTileFor — 8.19.2절).
// 성분마다 floor(float(p / PlumeLwcTileSize + 0.5))다: double로 나누고 더한 뒤 float로 바꾸고 float
// floor를 한다. tile 중심에서 0.5 tile 넘게 움직이면 다음 tile이다.
//
// 사용 예:
//   const Vec3 tile = PlumeLwcTileFor(Vec3d(3.0e6, 0.0, -1.0e6)); // (1, 0, 0)
//
// 인자: position은 유한해야 한다(NaN이면 결과 성분도 NaN — 호출하는 쪽이 SetTransform에서 막는다).
ROCKS_PLUME_API Vec3 PlumeLwcTileFor(const Vec3d& position) noexcept;

} // namespace rocks
