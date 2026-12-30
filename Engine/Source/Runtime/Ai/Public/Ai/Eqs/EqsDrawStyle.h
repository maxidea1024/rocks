#pragma once

#include <Ai/Eqs/EqsHighlightMode.h>

namespace rocks {

// EqsDrawComponent가 질의의 기록을 그리는 방법이다(Docs/Design/AiRuntime 16.3절).
//
// 사용 예:
//   component.Show(record, EqsDrawStyle{.highlightMode = EqsHighlightMode::Best5Pct});
struct EqsDrawStyle {
    EqsHighlightMode highlightMode = EqsHighlightMode::All;
    bool drawLabels = true;
    // 걸러진 item도 그린다.
    bool drawFailedItems = true;
    // 편집 World에서 고르지 않은 Actor의 것도 그린다. EqsDrawComponent::drawOnlyWhenSelected보다
    // 앞선다.
    bool drawUnselected = false;

    bool operator==(const EqsDrawStyle&) const = default;
};

} // namespace rocks
