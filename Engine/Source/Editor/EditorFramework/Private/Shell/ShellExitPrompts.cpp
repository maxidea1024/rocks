#include "ShellExitPrompts.h"

#include "ShellLevels.h"
#include "ShellSaveContent.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <PlatformWindow/Window.h>
#include <UiWindowHost/Window/UiWindow.h>

namespace rocks::editor {

ShellExitPrompts::ShellExitPrompts(ShellLevels& levels, ShellSaveContent* content) noexcept
    : levels_(levels), content_(content) {
}

bool ShellExitPrompts::RequestExit() noexcept {
    if (exitConfirmed_) {
        return true;
    }

    const EditorLevelSession& session = levels_.Session();
    const bool levelDirty = session.IsOpen() && session.IsDirty();
    const bool contentDirty = content_ != nullptr && content_->HasDirty();
    if (!levelDirty && !contentDirty) {
        return true;
    }

    ShellExitPrompts* self = this;
    ConfirmDiscard(Continuation::CreateLambda([self]() noexcept {
        self->ConfirmExit();
        if (self->primary_ == nullptr) {
            Log::Error(LogEditorFramework, "The shell cannot close: no main window is attached");
            return;
        }

        self->primary_->NativeWindow().RequestClose();
    }));
    return false;
}

void ShellExitPrompts::ConfirmDiscard(Continuation&& next) noexcept {
    if (content_ == nullptr) {
        levels_.ConfirmDiscard(Move(next));
        return;
    }

    // 물음이 이미 열려 있으면 그 답을 기다리는 사슬을 덮어쓰지 않는다(ShellLevels::ConfirmDiscard와
    // 같은 규칙 — 프로젝트 바꾸기 물음 중 창 닫기가 바꾸기를 나가기로 바꾸지 않게).
    if (levels_.IsPrompting() || content_->IsPrompting()) {
        Log::Info(LogEditorFramework, "A save prompt is already open; the request is ignored");
        return;
    }

    // 레벨 물음 다음 Save Content다. 다음 할 일은 레벨 답까지 이 객체가 쥔다(레벨 물음을 취소하면
    // 다음 요청이 덮어쓴다).
    pending_ = Move(next);
    ShellExitPrompts* self = this;
    levels_.ConfirmDiscard(Continuation::CreateLambda(
        [self]() noexcept { self->content_->Confirm(Move(self->pending_)); }));
}

void ShellExitPrompts::ConfirmExit() noexcept {
    exitConfirmed_ = true;
    levels_.ConfirmExit();
}

} // namespace rocks::editor
