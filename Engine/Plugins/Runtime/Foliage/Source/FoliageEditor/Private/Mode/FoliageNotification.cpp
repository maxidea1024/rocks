#include "FoliageNotification.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageEditText.h"

#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Foliage/FoliageAllocator.h>

namespace rocks {

namespace {

bool HasLoggedReason(FoliageEditNoticeKind kind) noexcept {
    return kind == FoliageEditNoticeKind::EditFailed ||
           kind == FoliageEditNoticeKind::TypeNotCreated ||
           kind == FoliageEditNoticeKind::SpawnerNotCreated ||
           kind == FoliageEditNoticeKind::TypesBroken;
}

} // namespace

ui::NotificationInfo MakeFoliageNotification(const FoliageEditNotice& notice,
                                             editor::EditorNotifications& notifications) noexcept {
    ui::NotificationInfo info(FoliageAllocator());
    info.text = FoliageEditNoticeText(notice);
    if (IsFoliageEditFailure(notice.kind)) {
        info.defaultState = ui::NotificationCompletionState::Fail;
    }

    if (HasLoggedReason(notice.kind)) {
        (void)notifications.AddShowLogLink(info);
    }

    return info;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
