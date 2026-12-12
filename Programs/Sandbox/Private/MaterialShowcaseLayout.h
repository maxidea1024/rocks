#pragma once

#include "MaterialShowcaseExhibits.h"

#include <Base/Types.h>

namespace sandbox {

// 머티리얼 쇼케이스 갤러리 배치다(Docs/Design/MaterialSystem 20.3절). 맵(MaterialShowcase.cpp)과
// 자동 투어(MaterialShowcaseTour.cpp — 20.12절)가 같은 값을 쓴다. 줄은 카메라에서 멀어지는 +X로,
// 칸은 +Y로 늘어선다. 한 줄에 주제가 둘이다(20.20절 — 왼쪽 반이 더 새 주제). 단위 cm.
namespace showcase_layout {

constexpr rocks::uint32 Rows = MaterialShowcaseRows;
constexpr rocks::uint32 Columns = MaterialShowcaseColumns;
// 주제 하나의 칸 수와 한 줄의 주제 수다.
constexpr rocks::uint32 ThemeColumns = MaterialShowcaseThemeColumns;
constexpr rocks::uint32 ThemesPerRow = Columns / ThemeColumns;
static_assert(Columns % ThemeColumns == 0, "a showcase row holds whole themes");
// 첫 줄 전시대 중심의 X다.
constexpr double FirstRowX = 300.0;
// 줄 사이 거리와 줄마다 올라가는 단 높이다(뒷줄 이름표가 앞줄 구체에 가리지 않게 — 12줄이 전경
// 화면에 들도록 60 cm, 20.13절).
constexpr double RowSpacing = 300.0;
constexpr double RowRise = 60.0;
constexpr double ColumnSpacing = 170.0;
// 한 줄 안 주제 사이에 더 두는 틈이다(주제가 갈려 보인다 — 20.20절).
constexpr double ThemeGap = 120.0;
// 한 줄 전시대의 Y 폭(양 끝 칸 중심 사이 + 칸 하나)이다.
constexpr double RowWidth = Columns * ColumnSpacing + (ThemesPerRow - 1) * ThemeGap;
// SM_ShowcasePedestal 높이와 SM_ShowcaseSphere 반지름이다(make_showcase.py의 m 값 × 100).
constexpr double PedestalHeight = 30.0;
constexpr double SphereRadius = 50.0;
// 단 위에서 잰 구체 중심 높이다.
constexpr double SphereCenterHeight = PedestalHeight + SphereRadius;
// 카메라 시작점(PlayerStart)이다: 앞줄 앞 위에서 여덟 줄·열여섯 칸이 다 보이게 내려다본다(20.20절).
constexpr double CameraX = -950.0;
constexpr double CameraZ = 1150.0;
constexpr double CameraPitchDegrees = -31.0;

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

// 칸 전시대 중심의 Y다(가운데가 0, 주제 사이 틈 포함).
constexpr double ColumnY(rocks::uint32 column) noexcept {
    const double theme = static_cast<double>(column / ThemeColumns);
    return ColumnSpacing * (static_cast<double>(column) - (Columns - 1) * 0.5) +
           ThemeGap * (theme - (ThemesPerRow - 1) * 0.5);
}

// 주제 theme(줄 안 0부터) 여덟 칸 가운데의 Y다.
constexpr double ThemeCenterY(rocks::uint32 theme) noexcept {
    return (ColumnY(theme * ThemeColumns) + ColumnY(theme * ThemeColumns + ThemeColumns - 1)) * 0.5;
}

} // namespace showcase_layout

} // namespace sandbox
