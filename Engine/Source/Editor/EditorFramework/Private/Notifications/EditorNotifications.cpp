#include <EditorFramework/Notifications/EditorNotifications.h>

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/TextContext.h>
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

namespace {

// 버린 알림의 글을 로그에 남긴다(27.5절 2 — 원문 문맥으로 푼 값, 풀지 못하면 원문 패턴).
void LogDroppedNotification(const Text& text, ErrorCode error) noexcept {
    auto shown = ResolveText(text, TextContextSnapshot::Source());
    const StringView visible = shown ? shown.Value().value.View() : text.SourcePattern();
    Log::Warning(LogEditorFramework, "A notification was dropped ({Error}): {Text}",
                 ErrorCodeName(error), visible);
}

} // namespace

Result<SharedPtr<ui::NotificationItem>>
EditorNotifications::Add(ui::NotificationInfo&& info) noexcept {
    // 버리는 길은 모두 여기서 Warning을 남긴다(STD93 — 부르는 쪽은 실패에 따로 로그하지 않는다).
    const SharedPtr<ui::NotificationList> list = list_.Lock();
    if (!list) {
        LogDroppedNotification(info.text, ErrorCode::NotReady);
        return Result<SharedPtr<ui::NotificationItem>>::Failure(ErrorCode::NotReady);
    }

    // AddNotification은 info를 옮기므로 글을 먼저 복제해 둔다(실패 로그용).
    const Text text = info.text.Clone();
    auto added = list->AddNotification(Move(info));
    if (!added) {
        LogDroppedNotification(text, added.Error());
    }

    return added;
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
