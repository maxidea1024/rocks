#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 편집 글자를 확정한 까닭이다(UE ETextCommit::OnEnter·OnUserMovedFocus·OnCleared —
// Docs/Design/UiToolkit 21.2절). Cleared는 Esc 취소다(제자리 편집이 원래 글자로 알린다 — 26.8절,
// 글자 상자는 Esc로 편집을 끝낼 때 지금 글자로 알린다). 값을 적용하지 않는 것이 관례다.
enum class TextCommitReason : uint8 {
    Enter,
    FocusLost,
    Cleared,
    // 끝 표지다(값 개수 — Widget 층 미러가 개수를 대조한다).
    Count
};

} // namespace rocks::ui
