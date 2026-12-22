#pragma once

#include <Core/Math/Color.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiCore/Styles/ButtonStyle.h>
#include <UiCore/Styles/ComboBoxStyle.h>

namespace rocks::ui {

class StyleSet;

} // namespace rocks::ui

namespace rocks::editor {

// 홈 화면 스타일이다(Docs/Design/RocksStrata 43.4.1절 3 — UE StarshipStyle.cpp `HomeScreen.*`
// 8689–8717행). 단추 스타일은 StrataStyle에 UE 키 이름으로 등록하고(AddHomeScreenStyles), 부품은
// Button::SetThemeStyle로 찾는다. 등록이 없으면 아래 함수의 값이다.
namespace HomeStyleKeys {

inline constexpr StringView CreateNewProjectButton = "HomeScreen.CreateNewProjectButton";
inline constexpr StringView MyFolderButton = "HomeScreen.MyFolderButton";
inline constexpr StringView SeeAllProjectsButton = "HomeScreen.SeeAllProjectsButton";
inline constexpr StringView ComboButton = "HomeScreen.ComboButton";

} // namespace HomeStyleKeys

// 홈 화면 치수다(논리 픽셀 — UE SHomeScreen·SProjectBrowser 값).
// 구획 단추 높이(SHomeScreen SectionButtonCheckBoxHeight)다.
inline constexpr float HomeSectionButtonHeight = 28.0f;
// 왼쪽 열 여백(ToolPanel.GroupBorder 칸 Padding)이다.
inline constexpr float HomeLeftColumnPadding = 8.0f;
// 왼쪽 열 폭이다. UE는 맨 아래 소셜 줄이 열 폭을 정한다: 여백 46 + 단추 다섯 × (아이콘 20 + SButton
// 기본 내용 여백 4·4 + 칸 여백 4·4) + 여백 46 + GroupBorder 여백 8·8 = 288(SHomeScreen 405–444행,
// CreateSocialMediaButtons). Rocks는 소셜 줄이 없어 그 폭을 고정한다(43.4.1절 3).
inline constexpr float HomeLeftColumnWidth = 46.0f + 5.0f * (20.0f + 8.0f + 8.0f) + 46.0f + 16.0f;
// 로고 칸(HomeScreen.UnrealLogo 99×120)과 위아래 여백이다.
inline constexpr float HomeLogoWidth = 99.0f;
inline constexpr float HomeLogoHeight = 120.0f;
inline constexpr float HomeLogoPadding = 32.0f;
// 단추 아이콘 크기와 아이콘·글 간격이다.
inline constexpr float HomeButtonIconSize = 16.0f;
inline constexpr float HomeButtonIconGap = 8.0f;
// 단추 글 크기(HomeScreen.Font.NewAndCreateButton Regular 11)다.
inline constexpr float HomeButtonFontSize = 11.0f;
// 기본 글 크기(HomeScreen.Font.DefaultSize·DefaultBoldSize 12)다.
inline constexpr float HomeDefaultFontSize = 12.0f;
// Recent Projects 머리 글 크기(HomeScreen.Font.RecentProject Bold 18)다.
inline constexpr float HomeRecentHeaderFontSize = 18.0f;
// 오른쪽 구획 가로 칸 비율이다(0.125 / 0.75 / 0.125).
inline constexpr float HomeSideSpacerWeight = 0.125f;
inline constexpr float HomeCenterWeight = 0.75f;
// See all projects 단추 위젯 내용 여백(스타일 여백 (0,4)에 더한다 — 실제 (16,12))이다.
inline constexpr float HomeSeeAllHorizontalPadding = 16.0f;
inline constexpr float HomeSeeAllVerticalPadding = 8.0f;
// 타일 판 반경·안 여백과 목록 칸 여백·높이(GetRecentProjectListWidget)다.
inline constexpr float HomeTilePanelRadius = 16.0f;
inline constexpr float HomeTilePanelPadding = 24.0f;
inline constexpr float HomeTileListPadding = 8.0f;
inline constexpr float HomeTileListHeight = 172.0f;
// "Load on Startup" 구획의 좌우 여백, 글과 콤보 사이, 콤보 아래 여백이다(371·375행).
inline constexpr float HomeStartupHorizontalPadding = 16.0f;
inline constexpr float HomeStartupComboTop = 8.0f;
inline constexpr float HomeStartupComboBottom = 36.0f;

// 고정 색(테마를 따르지 않는 UE COLOR 값 — sRGB)이다.
// 뿌리 바탕(SHomeScreen 133행 #101014)이다.
LinearColor HomeBackgroundColor() noexcept;
// 타일 판 바탕(HomeScreen.RecentProjects.Background #FFFFFF0D)이다.
LinearColor HomeTilePanelColor() noexcept;

// UE 단추 스타일 값이다(프로그램 끝까지 사는 값 — ButtonStyleSource).
const ui::ButtonStyle& HomeCreateNewProjectButtonStyle() noexcept;
const ui::ButtonStyle& HomeMyFolderButtonStyle() noexcept;
const ui::ButtonStyle& HomeSeeAllProjectsButtonStyle() noexcept;
// "Load on Startup" 콤보 모양이다(UE HomeScreen.ComboButton, 내용 여백 (0,2)).
const ui::ComboBoxStyle& HomeComboButtonStyle() noexcept;

// styles에 홈 화면 단추·콤보 스타일을 넣는다(AddStrataStyles가 부른다). 오류: 할당 실패.
Result<void> AddHomeScreenStyles(ui::StyleSet& styles) noexcept;

} // namespace rocks::editor
