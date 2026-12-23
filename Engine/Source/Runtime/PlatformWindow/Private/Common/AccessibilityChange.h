#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 두 스냅샷 사이에서 도구에 알릴 변화의 종류다(Docs/Design/UiToolkit 53.14.5절). 값의 순서가 알리는
// 순서다: 구조 → 속성 → 글 → 선택 → 열림 → 초점. 초점 알림을 받은 도구가 이미 새 트리를 보게 한다.
enum class AccessibilityChangeKind : uint8 {
    // 이 노드 아래의 구조가 바뀌었다(스냅샷 비교 하나에 많아야 하나 — 바뀐 곳들의 공통 조상).
    Children,
    Name,
    Description,
    Enabled,
    ReadOnly,
    Toggle,
    Expansion,
    Value,
    // 편집 칸의 글(AccessibilityNode::document)이 바뀌었다.
    Text,
    // 고른 글이나 caret이 바뀌었다.
    TextSelection,
    // 목록에서 이 항목만 골라졌다.
    Selected,
    AddedToSelection,
    RemovedFromSelection,
    MenuOpened,
    // 메뉴와 툴팁의 노드는 이미 없으므로 node는 창 노드다.
    MenuClosed,
    ToolTipOpened,
    ToolTipClosed,
    Focus
};

struct AccessibilityChange {
    AccessibilityChangeKind kind = AccessibilityChangeKind::Children;
    // 새 스냅샷에 있는 노드의 번호다.
    uint32 node = 0;

    friend constexpr bool operator==(const AccessibilityChange&,
                                     const AccessibilityChange&) noexcept = default;
};

} // namespace rocks::platform
