#include <EditorFramework/Notifications/EditorNotifications.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>

namespace rocks::editor {

void EditorNotifications::Attach(const SharedPtr<ui::NotificationList>& list,
                                 ShowLogAction&& showLog) noexcept {
    list_ = WeakPtr<ui::NotificationList>(list);
    showLog_ = Move(showLog);
}

void EditorNotifications::Detach() noexcept {
    list_ = {};
    showLog_ = {};
}

bool EditorNotifications::IsAttached() const noexcept {
    return list_.Lock().Get() != nullptr;
}

Result<SharedPtr<ui::NotificationItem>>
EditorNotifications::Add(ui::NotificationInfo&& info) noexcept {
    const SharedPtr<ui::NotificationList> list = list_.Lock();
    if (!list) {
        Log::Warning(LogEditorFramework,
                     "A notification was dropped because the shell window is not ready: {Text}",
                     info.text.SourcePattern());
        return Result<SharedPtr<ui::NotificationItem>>::Failure(ErrorCode::NotReady);
    }

    return list->AddNotification(Move(info));
}

bool EditorNotifications::AddShowLogLink(ui::NotificationInfo& info) noexcept {
    if (!showLog_.IsBound()) {
        Log::Warning(LogEditorFramework,
                     "The notification '{Text}' has no Show Log link because the shell is not "
                     "running",
                     info.text.SourcePattern());
        return false;
    }

    // 비운 글은 UE 기본 "Show Log"다(NotificationInfo).
    info.hyperlinkText = Text();
    info.onHyperlink = Delegate<void()>::CreateLambda([this]() noexcept { (void)ShowLog(); });
    return true;
}

bool EditorNotifications::ShowLog() noexcept {
    if (!showLog_.IsBound()) {
        Log::Warning(LogEditorFramework,
                     "Show Log was asked for but the shell is not running; the Output Log is not "
                     "opened");
        return false;
    }

    showLog_.Execute();
    return true;
}

} // namespace rocks::editor
