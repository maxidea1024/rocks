#include "ShellFileNotices.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral KeyBindingsSaveFailedText =
    Loc("Shell.Notification.KeyBindingsSaveFailed", "Keyboard shortcuts could not be saved");
constexpr TextLiteral LayoutSaveFailedText =
    Loc("Shell.Notification.LayoutSaveFailed", "The panel layout could not be saved");

} // namespace

ShellFileNotices::ShellFileNotices(Allocator& allocator, EditorCommands& commands,
                                   EditorNotifications& notifications) noexcept
    : allocator_(allocator), commands_(commands), notifications_(notifications) {
}

ShellFileNotices::~ShellFileNotices() noexcept {
    if (attached_) {
        commands_.RemoveListener(*this);
    }
}

Result<void> ShellFileNotices::Attach() noexcept {
    if (attached_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (auto added = commands_.AddListener(*this); !added) {
        return added;
    }

    attached_ = true;
    return Result<void>::Success();
}

void ShellFileNotices::ReportKeyBindings(ErrorCode error) noexcept {
    Report(keyBindings_, KeyBindingsSaveFailedText, error);
}

void ShellFileNotices::ReportLayout(ErrorCode error) noexcept {
    Report(layout_, LayoutSaveFailedText, error);
}

void ShellFileNotices::OnCommandSetsChanged(EditorCommands&) noexcept {
}

void ShellFileNotices::OnKeyBindingsSaved(EditorCommands&, ErrorCode error) noexcept {
    ReportKeyBindings(error);
}

void ShellFileNotices::Report(UserFileFailureNotice& notice, const Text& text,
                              ErrorCode error) noexcept {
    if (error == ErrorCode::None) {
        notice.OnSuccess();
        return;
    }

    // 연달아 실패하면 처음만 알린다(원인 Warning은 저장하는 쪽이 매번 남긴다).
    if (!notice.OnFailure()) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = text.Clone();
    info.subText = Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = UserFileFailureExpire;
    (void)notifications_.AddShowLogLink(info);
    // 띄우지 못하면(Add가 원인 Warning을 남겼다) 막음을 풀어 다음 실패를 다시 알린다 — 보이지
    // 않은 알림 때문에 그 뒤 실패가 가려지지 않게.
    if (!notifications_.Add(Move(info))) {
        notice.OnSuccess();
    }
}

} // namespace rocks::editor
