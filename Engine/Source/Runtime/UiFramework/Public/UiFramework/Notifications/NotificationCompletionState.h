#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 알림의 완료 상태다(Docs/Design/UiToolkit 41.2절 — UE SNotificationItem::ECompletionState).
// Pending은 도는 throbber, Success는 초록 체크, Fail은 빨간 X다. 단추 보임·사용 가능이 이 상태를
// 따른다.
enum class NotificationCompletionState : uint8 {
    None,
    Pending,
    Success,
    Fail
};

} // namespace rocks::ui
