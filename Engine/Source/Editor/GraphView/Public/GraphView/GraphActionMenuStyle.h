#pragma once

#include <Core/Math/Vector2.h>

namespace rocks::editor {

// 노드 생성 메뉴(GraphActionMenu)의 크기·여백이다(Docs/Design/NodeGraph 11.4.7절 GD-V49). 기본값은
// UE SGraphEditorActionMenu(크기 400×400 — WidthOverride·HeightOverride, 바탕 여백 5 —
// "Menu.Background" SBorder Padding)다. 바탕·외곽선은 활성 테마의 메뉴 스타일("Menu")을 쓴다(다른
// 메뉴와 같은 모양).
//
// 사용 예:
//   GraphActionMenuStyle style;
//   style.size = {480.0f, 520.0f};
//   menu->SetStyle(style);
struct GraphActionMenuStyle {
    // 메뉴 전체 크기다(논리 px).
    Vec2 size{400.0f, 400.0f};
    // 바탕 안쪽 여백이다(네 변 같음).
    float padding = 5.0f;
    // 검색 상자와 분류 나무 사이 간격이다.
    float searchGap = 4.0f;
    // 분류 나무 행 높이다.
    float rowHeight = 20.0f;
    // 행 안 칸 사이 간격이다(펼침 화살표 — 이름).
    float rowGap = 4.0f;

    bool operator==(const GraphActionMenuStyle&) const noexcept = default;
};

} // namespace rocks::editor
