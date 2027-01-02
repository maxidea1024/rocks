#pragma once

#include "BakeMaterialWarpCases.h"

#include <Core/Math/Vector3.h>

// 구름 용도의 WARP 대조다: CPU는 BakeCloudSupply, GPU는 IgnisCloudEvalPass.rsf다
// (Docs/Design/Ignis 14.13.4절). 픽셀 칸의 앞 세 칸이 볼륨 표본점이다: float 0–2 관측 위치 기준
// 위치, 3 그림자 거리, 4–6 고도·층 안 고도·정규 고도, 7 건너뛰기 반지름, 8–11 보수 밀도다.
namespace rocks::bake_material_warp {

// 구름 표본점 값의 첫 float다.
inline constexpr uint32 WarpCloudPlaceFloat = 0;
inline constexpr uint32 WarpCloudShadowFloat = 3;
inline constexpr uint32 WarpCloudAltitudeFloat = 4;
inline constexpr uint32 WarpCloudSkippingFloat = 7;
inline constexpr uint32 WarpCloudDensityFloat = 8;
// 구름 경우의 관측 위치(cm — float의 정밀도를 넘는 값)다.
inline constexpr Vec3d WarpCloudCamera{1234567.6875, -7654321.125, 300.5};

extern const WarpPass WarpCloudPass;

// 구름 용도의 공급 경우다. 연산을 덮는 경우가 아니므로 덮기 표에 넣지 않는다.
Span<const WarpCase> WarpCloudCases() noexcept;

} // namespace rocks::bake_material_warp
