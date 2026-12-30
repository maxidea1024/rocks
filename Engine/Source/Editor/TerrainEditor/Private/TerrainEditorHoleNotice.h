#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks {

namespace ui {
class NotificationItem;
} // namespace ui

namespace editor {
class EditorNotifications;
} // namespace editor

// 알림이 떠 있는 시간(초)이다(UE ExpireDuration, LandscapeEdit.cpp:603).
inline constexpr float TerrainHoleNoticeExpire = 5.0f;

// 구멍이 보이지 않는 이유를 셸 알림으로 띄운다(Docs/Design/Terrain 14.7.4절 TN5f2). 떠 있는
// 동안에는 하나만 둔다(UE ExistingNotification).
//
// 사용 예:
//   TerrainEditorHoleNotice notice(shell->Notifications());
//   notice.Show();
//
// 수명: notifications를 빌리고 그보다 먼저 부순다. 게임 스레드 전용이다.
class TerrainEditorHoleNotice final {
public:
    explicit TerrainEditorHoleNotice(editor::EditorNotifications& notifications) noexcept
        : notifications_(notifications) {
    }

    TerrainEditorHoleNotice(const TerrainEditorHoleNotice&) = delete;
    TerrainEditorHoleNotice& operator=(const TerrainEditorHoleNotice&) = delete;

    // 띄울 내용이다.
    static ui::NotificationInfo MakeInfo() noexcept;

    // 앞의 알림이 떠 있지 않으면 띄운다. 띄우지 못하면 알림 서비스가 Warning을 남기고 이
    // 알림은 버린다(구멍이 새로 생기면 다시 부른다).
    void Show() noexcept;

private:
    editor::EditorNotifications& notifications_;
    WeakPtr<ui::NotificationItem> shown_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
