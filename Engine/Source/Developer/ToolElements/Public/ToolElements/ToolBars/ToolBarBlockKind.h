#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 툴바 블록 종류다(Docs/Design/UiToolkit 32.4절 — UE SToolBarButtonBlock·SToolBarComboButtonBlock·
// SToolBarSeparatorBlock·SWidgetBlock). 넘침 메뉴는 종류마다 다른 메뉴 항목을 만든다(명령·버튼 →
// 항목, 토글 → 체크 항목, 콤보 → 하위 메뉴, 구분선 → 구분선, 위젯 → 위젯 항목).
enum class ToolBarBlockKind : uint8 {
    Button,
    Toggle,
    ComboButton,
    Widget,
    Separator,
    // 펼친 단추 묶음 뒤의 빈칸이다(폭은 스타일 raisedChildrenRightPadding).
    Spacer,
    // 남는 폭을 받아 뒤 블록을 오른쪽 끝으로 민다.
    Stretch
};

} // namespace rocks::ui
