#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 숫자 입력 확정 사유다(Docs/Design/UiToolkit 24.5절 — UE ECommitMethod·ETextCommit). Enter·
// FocusLost는 글자 입력 확정, Spin은 끌기 놓음, ArrowKey는 위아래 키다.
enum class SpinCommitReason : uint8 {
    Enter,
    FocusLost,
    Spin,
    ArrowKey,
    // 끝 표지다(값 개수 — Widget 층 미러가 개수를 대조한다).
    Count
};

} // namespace rocks::ui
