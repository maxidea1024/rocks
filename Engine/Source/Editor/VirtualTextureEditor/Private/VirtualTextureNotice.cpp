// 가상 텍스처 편집의 알림(Docs/Design/VirtualTexture 9.1.1절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VirtualTextureEditorAllocator.h"
#include "VirtualTextureEditorLog.h"
#include "VirtualTextureNotice.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Localization/TextContext.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

// 읽을 만큼 보이는 시간이다(초).
constexpr float NoticeExpire = 5.0f;

} // namespace

void ShowVirtualTextureNotice(EditorNotifications& notifications, Text&& message,
                              bool hasLogDetails) noexcept {
    if (!message.IsValid()) {
        return;
    }

    // 로그는 언어 설정을 따르지 않는다.
    if (auto shown = ResolveText(message, TextContextSnapshot::Source())) {
        Log::Warning(LogVirtualTextureEditor, "{Message}", shown.Value().value.View());
    }

    ui::NotificationInfo info(VirtualTextureEditorAllocator());
    info.text = Move(message);
    info.expireDuration = NoticeExpire;
    info.defaultState = ui::NotificationCompletionState::Fail;
    if (hasLogDetails) {
        (void)notifications.AddShowLogLink(info);
    }

    (void)notifications.Add(Move(info));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
