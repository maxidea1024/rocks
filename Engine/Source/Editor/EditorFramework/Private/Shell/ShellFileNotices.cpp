#include "ShellFileNotices.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Notifications/NotificationItem.h>

namespace rocks::editor {

ShellFileNotices::ShellFileNotices(Allocator& allocator, EditorCommands& commands,
                                   EditorNotifications& notifications,
                                   const ShellTexts& texts) noexcept
    : allocator_(allocator), commands_(commands), notifications_(notifications), texts_(texts) {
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
    Report(keyBindings_, ShellText::KeyBindingsSaveFailed, error);
}

void ShellFileNotices::ReportLayout(ErrorCode error) noexcept {
    Report(layout_, ShellText::LayoutSaveFailed, error);
}

void ShellFileNotices::OnCommandSetsChanged(EditorCommands&) noexcept {
}

void ShellFileNotices::OnKeyBindingsSaved(EditorCommands&, ErrorCode error) noexcept {
    ReportKeyBindings(error);
}

void ShellFileNotices::Report(UserFileFailureNotice& notice, ShellText text,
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
    info.text = Text::FromValue(texts_.Get(text));
    info.subText = Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = UserFileFailureExpire;
    (void)notifications_.AddShowLogLink(info);
    auto added = notifications_.Add(Move(info));
    // 목록이 없을 때(NotReady)는 Add가 Warning을 남겼다.
    if (!added && added.Error() != ErrorCode::NotReady) {
        Log::Warning(LogEditorFramework,
                     "The user file failure notification could not be shown ({Error})",
                     ErrorCodeName(added.Error()));
    }
}

} // namespace rocks::editor
