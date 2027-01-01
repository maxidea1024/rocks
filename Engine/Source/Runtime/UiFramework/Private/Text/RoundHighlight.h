#pragma once

namespace rocks::ui {

// 글자 높이만 덮는 둥근 바탕(LabelDecoration::highlightRadius)의 치수다(Docs/Design/UiToolkit
// 27.8c절).

// 바탕이 글자의 양 끝 밖으로 내미는 폭이다.
inline constexpr float RoundHighlightReach = 3.0f;
// 글을 놓을 때 바탕을 두르는 글자의 양 끝에 비우는 폭이다. 내민 바탕이 옆 글자에 닿지 않는다.
inline constexpr float RoundHighlightSpace = RoundHighlightReach + 1.0f;

} // namespace rocks::ui
