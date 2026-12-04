#pragma once

#include <UiCore/StyleSet.h>

namespace rocks::editor {

// Strata 전용 스타일 집합 이름이다(Docs/Design/RocksStrata 16.13절). 부모는 도구 스타일
// 집합(EditorStyleName)이라 없는 키는 거기서 찾는다(UE 에디터 모듈이 자기 FSlateStyleSet을 두는
// 것과 같다).
inline constexpr StringView StrataStyleName = "StrataStyle";

// StrataStyle의 키다. 셸과 Editor 모듈 부품이 등록부의 FindStyle로 읽는다.
namespace StrataStyleKeys {

// 상태 표시줄 바탕(StyleBrush — UE "StatusBar.Background" = FSlateColorBrush(Panel),
// StarshipCoreStyle.cpp:1977)이다.
inline constexpr StringView StatusBarBackground = "Strata.StatusBar.Background";
// 상태 표시줄 안쪽 여백(Vec4 — 왼·위·오른·아래, 논리 픽셀)이다.
inline constexpr StringView StatusBarPadding = "Strata.StatusBar.Padding";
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
