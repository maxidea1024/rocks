#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::inspector_test_fixture {

// 알림 목록을 단 창이다.
struct NoticeWindow {
    NoticeWindow(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper) noexcept
        : app(allocator) {
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto made =
            SharedPtr<ui::NotificationList>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!overlay || !made || !overlay.Value()->TryAddChild(made.Value())) {
            return;
        }

        list = made.Value();
        app.SetRoot(overlay.Value());
        app.SetNotificationList(list);
        app.BeginFrame();
        notifications.Attach(list, {});
        ready = true;
    }

    ~NoticeWindow() {
        notifications.Detach();
        app.Shutdown();
    }

    // 마지막 알림의 두 줄이 이 글이고 실패 표시인지다. 알림 수도 함께 본다.
    bool LastIs(usize count, StringView text, StringView subText) const noexcept {
        if (list->Count() != count || count == 0) {
            return false;
        }

        const ui::NotificationItem* item = list->Item(count - 1);
        return item->TextElement()->GetText() == text &&
               item->SubTextLabel()->GetText() == subText &&
               item->GetCompletionState() == ui::NotificationCompletionState::Fail;
    }

    ui::Application app;
    editor::EditorNotifications notifications;
    SharedPtr<ui::NotificationList> list;
    bool ready = false;
};

} // namespace rocks::inspector_test_fixture

#endif
