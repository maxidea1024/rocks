#pragma once

#include "../Tools/FoliageEditNotice.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks {

namespace editor {

class EditorNotifications;

} // namespace editor

// notice를 셸 알림에 띄울 모양으로 만든다. 자세한 까닭이 로그에 있는 것이면 로그를 여는 링크가
// 달린다. 띄우는 것은 부르는 쪽의 일이다.
//
// 사용 예:
//   (void)notifications.Add(
//       MakeFoliageNotification({.kind = FoliageEditNoticeKind::EditFailed}, notifications));
ui::NotificationInfo MakeFoliageNotification(const FoliageEditNotice& notice,
                                             editor::EditorNotifications& notifications) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
