#pragma once

#include <UiCore/StyleSet.h>

namespace rocks::editor {

// Strata 전용 스타일 집합 이름이다(Docs/Design/RocksStrata 16.13절). 부모는 도구 스타일
// 집합(EditorStyleName)이라 없는 키는 거기서 찾는다(UE 에디터 모듈이 자기 FSlateStyleSet을 두는
// 것과 같다).
inline constexpr StringView StrataStyleName = "StrataStyle";

// StrataStyle의 키다. 셸과 Editor 모듈 부품이 등록부의 FindStyle로 읽는다.
namespace StrataStyleKeys {

// 상태 표시줄 줄 바탕(StyleBrush — Background, 구획 사이 틈이 구분선으로 보인다,
// Docs/Design/RocksStrata 44.4.3 1)이다.
inline constexpr StringView StatusBarBackground = "Strata.StatusBar.Background";
// 상태 표시줄 높이(float — UE SStatusBar 32, 논리 픽셀)다.
inline constexpr StringView StatusBarHeight = "Strata.StatusBar.Height";
// 상태 표시줄 구획 바탕(StyleBrush — UE "StatusBar.Background" = FSlateColorBrush(Panel),
// StarshipCoreStyle.cpp:1977)·바깥 여백·안쪽 여백(Vec4 — 왼·위·오른·아래)이다.
inline constexpr StringView StatusBarSectionBackground = "Strata.StatusBar.Section.Background";
inline constexpr StringView StatusBarSectionMargin = "Strata.StatusBar.Section.Margin";
inline constexpr StringView StatusBarSectionPadding = "Strata.StatusBar.Section.Padding";
// 상태 표시줄 진행 영역 폭(float — UE SStatusBarProgressArea 300, Docs/Design/RocksStrata
// 28장)이다.
inline constexpr StringView StatusBarProgressWidth = "Strata.StatusBar.Progress.Width";
// 진행 영역 막대 높이(float — UE SStatusBarProgressWidget 8)다.
inline constexpr StringView StatusBarProgressBarHeight = "Strata.StatusBar.Progress.BarHeight";
// 진행 영역 글과 막대 사이(float — UE 4)다.
inline constexpr StringView StatusBarProgressSpacing = "Strata.StatusBar.Progress.Spacing";
// 진행 창(Docs/Design/RocksStrata 28장 STD102 — UE SSlowTaskWidget) 바탕(StyleBrush — UE
// "Brushes.Header")이다.
inline constexpr StringView ProgressWindowBackground = "Strata.ProgressWindow.Background";
// 진행 창 내용 폭(float — UE FixedWidth 600)이다.
inline constexpr StringView ProgressWindowWidth = "Strata.ProgressWindow.Width";
// 진행 창 안쪽 여백(Vec4 — UE FixedPaddingH 24 사방)이다.
inline constexpr StringView ProgressWindowPadding = "Strata.ProgressWindow.Padding";
// 진행 창 주 막대·보조 막대 높이(float — UE MainBarHeight 12·SecondaryBarHeight 3)다.
inline constexpr StringView ProgressWindowMainBarHeight = "Strata.ProgressWindow.MainBarHeight";
inline constexpr StringView ProgressWindowSecondaryBarHeight =
    "Strata.ProgressWindow.SecondaryBarHeight";
// 빈 패널 안내 글자의 여백(Vec4)이다.
inline constexpr StringView PanelHintPadding = "Strata.Panel.Hint.Padding";

} // namespace StrataStyleKeys

// styles에 Strata 값을 넣고 부모를 EditorStyleName으로 둔다. 오류는 할당 실패(그때까지 넣은 값은
// 남는다 — 실패한 집합은 등록하지 않는다).
//
// 사용 예:
//   auto set = SharedPtr<ui::StyleSet>::TryMake(allocator, allocator);
//   if (auto added = AddStrataStyles(*set.Value()); added) {
//       (void)registry.Register(StrataStyleName, set.Value());
//   }
ROCKS_EDITORFRAMEWORK_API Result<void> AddStrataStyles(ui::StyleSet& styles) noexcept;

} // namespace rocks::editor
