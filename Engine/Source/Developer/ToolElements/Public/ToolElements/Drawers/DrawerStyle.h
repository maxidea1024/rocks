#pragma once

#include <Core/Math/Vector4.h>
#include <Core/Optional.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

// 서랍이 미끄러져 나오는 가장자리다(UE ETabDrawerOpenDirection). 몸체의 길이(extent)는 그
// 가장자리에서 안쪽으로 잰 크기다 — Bottom은 높이, Left·Right는 폭이다.
enum class DrawerEdge : uint8 {
    Bottom,
    Left,
    Right
};

// 서랍 몸체의 처음 길이 비율이다(덮개 높이에 대한 몫 — UE SWidgetDrawer::OpenDrawer 0.33).
inline constexpr float DrawerInitialFraction = 0.33f;
// 서랍 몸체의 최대 길이 비율이다(UE OpenDrawer 0.90).
inline constexpr float DrawerMaxFraction = 0.9f;
// 서랍 몸체의 최소 길이다(논리 픽셀 — 끌어 줄여도 내용 머리와 몇 줄은 보인다).
inline constexpr float DrawerMinExtent = 120.0f;
// 몸체 옆(왼쪽·오른쪽)과 위 여백이다(UE OpenDrawer Padding(10, 20, 10, 상태 표시줄 높이)).
inline constexpr float DrawerSideInset = 10.0f;
inline constexpr float DrawerFarInset = 20.0f;
// 몸체 그림자가 그려질 몸체 밖 여백이다(왼쪽·위·오른쪽 — 기본 그림자 흐림 범위 3σ를 담는다).
inline constexpr float DrawerShadowMargin = 16.0f;
// 기본 그림자다(UE StatusBar.DrawerShadow 대응 — 위로 조금, 부드럽게).
inline constexpr float DrawerShadowBlur = 8.0f;
inline constexpr float DrawerShadowOffsetY = -2.0f;
inline constexpr float DrawerShadowAlpha = 0.5f;
// 몸체 바로 바깥의 길이를 바꾸는 띠 두께다(UE SDrawerOverlay ExpanderSize 5).
inline constexpr float DrawerResizeHandle = 5.0f;
// 열고 닫는 애니메이션 시간이다(초 — UE SDrawerOverlay FCurveSequence(0, 0.15, QuadOut)).
inline constexpr double DrawerAnimationSeconds = 0.15;
// 사이드바 서랍의 최대 폭 비율이다(UE STabSidebar::OpenDrawerInternal 0.5).
inline constexpr float SidebarDrawerMaxFraction = 0.5f;
// 몸체 둥근 모서리 반경이다(UE StatusBar.DrawerBackground FSlateRoundedBoxBrush(Panel, 5)).
inline constexpr float DrawerCornerRadius = 5.0f;
// 몸체 외곽선 두께다.
inline constexpr float DrawerOutlineWidth = 1.0f;
// 단추 줄 단추 사이 간격과 아이콘·글자 간격이다(UE MakeStatusBarDrawerButton 여백 2).
inline constexpr float DrawerButtonSpacing = 2.0f;
inline constexpr float DrawerButtonIconGap = 4.0f;
// 단추 아이콘 크기다(UE 16).
inline constexpr float DrawerButtonIconSize = 16.0f;

// 서랍 모양이다(Docs/Design/RocksStrata 20.10절 STD158 — UE StatusBar.DrawerBackground·
// DrawerShadow·StatusBar.StatusBarButton). 기본값은 DefaultDrawerStyle이다.
struct DrawerStyle {
    // 몸체 바탕이다(둥근 Panel 상자와 그림자 — 그림자 범위는 shadowMargin 안이어야 잘리지 않는다).
    StyleBrush background{};
    // 내용 위에 그리는 몸체 외곽선이다(UE Docking.Sidebar.Border).
    StyleBrush outline{};
    // 몸체 안 여백이다(내용 둘레).
    Vec4 padding{};
    // 몸체가 나오는 가장자리다.
    DrawerEdge edge = DrawerEdge::Bottom;
    // 몸체 여백이다: sideInset은 가장자리를 따라가는 축의 양 끝(Bottom이면 왼쪽·오른쪽), farInset은
    // 가장자리 맞은편(Bottom이면 위)이다. shadowMargin은 그림자가 그려질 몸체 밖 여백이다(가장자리
    // 쪽은 넓히지 않는다).
    float sideInset = DrawerSideInset;
    float farInset = DrawerFarInset;
    float shadowMargin = DrawerShadowMargin;
    // 길이 비율·최소 길이·크기 조절 띠·애니메이션 시간이다.
    float initialFraction = DrawerInitialFraction;
    float maxFraction = DrawerMaxFraction;
    float minExtent = DrawerMinExtent;
    float resizeHandle = DrawerResizeHandle;
    double seconds = DrawerAnimationSeconds;
    // 크기 조절 띠를 올리거나 끌 때의 강조 brush다(UE SDrawerOverlay 손잡이 강조).
    StyleBrush handleHighlight{};
    // 단추 줄 단추 모양·간격이다(UE StatusBar.StatusBarButton — 바탕 없는 단추).
    ButtonStyle button{};
    float buttonSpacing = DrawerButtonSpacing;
    float iconGap = DrawerButtonIconGap;
    float iconSize = DrawerButtonIconSize;
    // 단추·곁 요소마다 두르는 구획이다(BarSection — Docs/Design/RocksStrata 44.4.3 1). 비우면 구획
    // 없이 단추만 선다. 구획이 있으면 칸 사이 간격은 buttonSpacing 대신 sectionMargin이 만든다.
    // sectionPadding은 곁 요소의 안쪽 여백이다(단추는 자기 여백이 있어 0이다).
    Optional<StyleBrush> section{};
    Vec4 sectionMargin{};
    Vec4 sectionPadding{};
};

// 기본 서랍 모양이다(UE 값 — Panel 색 둥근 5, 아래로 퍼지는 그림자, Simple 단추에서 세로 여백을 뺀
// 단추). 상태 표시줄이 한 줄이라 단추 세로 여백이 없다.
ROCKS_TOOLELEMENTS_API DrawerStyle DefaultDrawerStyle() noexcept;

// 독 영역 사이드바 탭의 서랍 모양이다(Docs/Design/RocksStrata 44.4.4절 — UE STabDrawer). 여백 없이
// 독 영역 높이를 다 쓰고, 폭은 독 영역의 반까지다. 둥근 모서리는 사이드바 반대쪽만이다. edge는
// Left나 Right다.
ROCKS_TOOLELEMENTS_API DrawerStyle DefaultSidebarDrawerStyle(DrawerEdge edge) noexcept;

} // namespace rocks::ui
