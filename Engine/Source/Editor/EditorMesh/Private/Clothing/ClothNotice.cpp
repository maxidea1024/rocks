#include "ClothNotice.h"

#include <Core/Move.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr float ClothNoticeSeconds = 5.0f;

} // namespace

void ShowClothNotice(Allocator& allocator, AssetEditorWindow* window, Text&& text) noexcept {
    if (window == nullptr) {
        return;
    }

    ui::NotificationInfo notice(allocator);
    notice.text = Move(text);
    notice.expireDuration = ClothNoticeSeconds;
    notice.defaultState = ui::NotificationCompletionState::Fail;
    window->Notify(Move(notice), true);
}

} // namespace rocks::editor
