#pragma once

#include "MaterialShowcaseExhibits.h"

#include <Base/Types.h>

namespace sandbox {

// 머티리얼 쇼케이스 갤러리 배치다(Docs/Design/MaterialSystem 20.3절). 맵(MaterialShowcase.cpp)과
// 자동 투어(MaterialShowcaseTour.cpp — 20.12절)가 같은 값을 쓴다. 줄은 카메라에서 멀어지는 +X로,
// 칸은 +Y로 늘어선다. 단위 cm.
namespace showcase_layout {

constexpr rocks::uint32 Rows = MaterialShowcaseRows;
constexpr rocks::uint32 Columns = MaterialShowcaseColumns;
// 첫 줄 전시대 중심의 X다.
constexpr double FirstRowX = 300.0;
// 줄 사이 거리와 줄마다 올라가는 단 높이다(뒷줄 이름표가 앞줄 구체에 가리지 않게 — 12줄이 전경
// 화면에 들도록 60 cm, 20.13절).
constexpr double RowSpacing = 300.0;
constexpr double RowRise = 60.0;
constexpr double ColumnSpacing = 170.0;
// SM_ShowcasePedestal 높이와 SM_ShowcaseSphere 반지름이다(make_showcase.py의 m 값 × 100).
constexpr double PedestalHeight = 30.0;
constexpr double SphereRadius = 50.0;
// 단 위에서 잰 구체 중심 높이다.
constexpr double SphereCenterHeight = PedestalHeight + SphereRadius;
// 카메라 시작점(PlayerStart)이다: 앞줄 앞 위에서 열두 줄이 다 보이게 내려다본다.
constexpr double CameraX = -560.0;
constexpr double CameraZ = 900.0;
constexpr double CameraPitchDegrees = -25.0;

// 도입 터널(20.14절 — SM_Cube 상자로 짓는다)이다: 안쪽 폭·높이·길이, 벽·천장·안쪽 끝 막음의 두께,
// 바닥 판 두께다. 축은 +X이고 출구는 카메라 시작점 뒤 TunnelExitBehindCamera에 있다.
constexpr double TunnelWidth = 500.0;
constexpr double TunnelHeight = 400.0;
constexpr double TunnelLength = 2400.0;
constexpr double TunnelWallThickness = 40.0;
constexpr double TunnelFloorThickness = 2.0;
constexpr double TunnelExitBehindCamera = 200.0;
constexpr double TunnelExitX = CameraX - TunnelExitBehindCamera;
constexpr double TunnelInnerEndX = TunnelExitX - TunnelLength;

// 줄 전시대 중심의 X다.
constexpr double RowX(rocks::uint32 row) noexcept {
    return FirstRowX + RowSpacing * row;
}

// 줄 단의 윗면 높이다.
constexpr double RowBase(rocks::uint32 row) noexcept {
    return RowRise * row;
}

// 칸 전시대 중심의 Y다(가운데가 0).
constexpr double ColumnY(rocks::uint32 column) noexcept {
    return ColumnSpacing * (static_cast<double>(column) - (Columns - 1) * 0.5);
}

} // namespace showcase_layout

} // namespace sandbox
