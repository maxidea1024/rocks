#include "ClothNotice.h"

#include <Core/Move.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr float ClothNoticeSeconds = 5.0f;

void ShowClothText(Allocator& allocator, AssetEditorWindow* window, Text&& text,
                   ui::NotificationCompletionState state, bool showLog) noexcept {
    if (window == nullptr) {
        return;
    }

    ui::NotificationInfo notice(allocator);
    notice.text = Move(text);
    notice.expireDuration = ClothNoticeSeconds;
    notice.defaultState = state;
    window->Notify(Move(notice), showLog);
}

} // namespace

void ShowClothNotice(Allocator& allocator, AssetEditorWindow* window, Text&& text) noexcept {
    ShowClothText(allocator, window, Move(text), ui::NotificationCompletionState::Fail, true);
}

void ShowClothInfo(Allocator& allocator, AssetEditorWindow* window, Text&& text,
                   bool showLog) noexcept {
    ShowClothText(allocator, window, Move(text), ui::NotificationCompletionState::None, showLog);
}

} // namespace rocks::editor
