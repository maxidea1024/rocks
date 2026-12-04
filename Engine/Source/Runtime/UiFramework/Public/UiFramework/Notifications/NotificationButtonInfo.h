#pragma once

#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Localization/Text.h>
#include <UiFramework/Notifications/NotificationCompletionState.h>

namespace rocks::ui {

// 알림 단추 하나다(Docs/Design/UiToolkit 41.2절 — UE FNotificationButtonInfo).
// - visibleIn이 있으면 그 상태에서만 보인다(UE 생성자 1 — 기본 Pending). 비우면 늘 보인다.
// - isVisible이 묶이면 visibleIn 대신 상태마다 묻는다(UE 생성자 2 FVisibilityDelegate).
// - isEnabled가 묶이면 상태마다 사용 가능을 묻는다(비면 늘 사용 가능).
// 누르면 onClicked다(알림을 닫지 않는다 — 닫으려면 콜백에서 Fadeout을 부른다, UE와 같다).
//
// 사용 예:
//   NotificationButtonInfo cancel{.text = Loc("Build.Cancel", "Cancel"),
//                                 .onClicked = Delegate<void()>::CreateLambda(...)};
struct NotificationButtonInfo {
    Text text{};
    // 비면 text다(UE ToolTip.IsSet() ? ToolTip : Text).
    Text toolTip{};
    Delegate<void()> onClicked{};
    Optional<NotificationCompletionState> visibleIn{NotificationCompletionState::Pending};
    Delegate<bool(NotificationCompletionState)> isVisible{};
    Delegate<bool(NotificationCompletionState)> isEnabled{};
};

} // namespace rocks::ui
