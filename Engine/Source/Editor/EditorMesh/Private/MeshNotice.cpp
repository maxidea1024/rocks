#include "MeshNotice.h"

#include <Core/Move.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace mesh_notice_file {

namespace {

constexpr float MeshNoticeSeconds = 5.0f;

void ShowMeshNoticeText(Allocator& allocator, AssetEditorWindow* window, Text&& text,
                        ui::NotificationCompletionState state, bool showLog) noexcept {
    if (window == nullptr) {
        return;
    }

    ui::NotificationInfo notice(allocator);
    notice.text = Move(text);
    notice.expireDuration = MeshNoticeSeconds;
    notice.defaultState = state;
    window->Notify(Move(notice), showLog);
}

} // namespace

} // namespace mesh_notice_file

using namespace mesh_notice_file;

void ShowMeshNotice(Allocator& allocator, AssetEditorWindow* window, Text&& text) noexcept {
    ShowMeshNoticeText(allocator, window, Move(text), ui::NotificationCompletionState::Fail, true);
}

void ShowMeshInfo(Allocator& allocator, AssetEditorWindow* window, Text&& text,
                  bool showLog) noexcept {
    ShowMeshNoticeText(allocator, window, Move(text), ui::NotificationCompletionState::None,
                       showLog);
}

} // namespace rocks::editor
