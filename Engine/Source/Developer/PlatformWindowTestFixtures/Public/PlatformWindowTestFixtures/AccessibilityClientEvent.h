#pragma once

#include <Base/Types.h>

namespace rocks::platform::testing {

// 접근성 클라이언트가 기다릴 수 있는 이벤트다(Docs/Design/UiToolkit 53.14.7절). 대상 요소는
// 이름으로 가린다.
enum class AccessibilityClientEvent : uint8 {
    StructureChanged,
    NameChanged,
    ValueChanged,
    ToggleChanged,
    ExpansionChanged,
    EnabledChanged,
    Selected,
    MenuOpened,
    ToolTipOpened,
    // 편집 칸의 글과 그 선택(caret)이다.
    TextChanged,
    TextSelectionChanged,
    FocusChanged,
    // AnnounceAccessibility의 문구다. 이름 자리에 문구가 온다.
    Announcement
};

} // namespace rocks::platform::testing
