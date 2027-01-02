#include "ShellExitPrompts.h"

#include "ShellAssetEditors.h"
#include "ShellLevels.h"
#include "ShellSaveContent.h"
#include "ShellUnsavedWork.h"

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

    if (IsLeaveBlocked()) {
        return false;
    }

    // 치던 칸의 확정이 문서를 dirty로 만들 수 있어 저장할 것보다 먼저 본다.
    const bool unapplied = assetEditors_ != nullptr && assetEditors_->HasUnapplied();
    const EditorLevelSession& session = levels_.Session();
    const bool levelDirty = session.IsOpen() && session.IsDirty();
    const bool contentDirty = content_ != nullptr && content_->HasDirty();
    const bool unsavedWork = unsavedWork_ != nullptr && unsavedWork_->HasWork();
    if (!unapplied && !unsavedWork && !levelDirty && !contentDirty) {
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

bool ShellExitPrompts::IsPrompting() const noexcept {
    return levels_.IsPrompting() || (content_ != nullptr && content_->IsPrompting()) ||
           (assetEditors_ != nullptr && assetEditors_->IsPrompting()) ||
           (unsavedWork_ != nullptr && unsavedWork_->IsPrompting());
}

void ShellExitPrompts::ConfirmDiscard(Continuation&& next) noexcept {
    if (IsLeaveBlocked()) {
        return;
    }

    // 물음이 이미 열려 있으면 그 답을 기다리는 사슬을 덮어쓰지 않는다(ShellLevels::ConfirmDiscard와
    // 같은 규칙 — 프로젝트 바꾸기 물음 중 창 닫기가 바꾸기를 나가기로 바꾸지 않게).
    if (IsPrompting()) {
        Log::Info(LogEditorFramework, "A save prompt is already open; the request is ignored");
        return;
    }

    pendingDiscard_ = Move(next);
    if (assetEditors_ == nullptr) {
        ConfirmUnsavedWork();
        return;
    }

    ShellExitPrompts* self = this;
    assetEditors_->ConfirmClose(
        Continuation::CreateLambda([self]() noexcept { self->ConfirmUnsavedWork(); }));
}

void ShellExitPrompts::ConfirmUnsavedWork() noexcept {
    if (unsavedWork_ == nullptr) {
        ConfirmSave(Move(pendingDiscard_));
        return;
    }

    ShellExitPrompts* self = this;
    unsavedWork_->Confirm(Continuation::CreateLambda(
        [self]() noexcept { self->ConfirmSave(Move(self->pendingDiscard_)); }));
}

void ShellExitPrompts::ConfirmSave(Continuation&& next) noexcept {
    if (IsPrompting()) {
        Log::Info(LogEditorFramework, "A save prompt is already open; the request is ignored");
        return;
    }

    if (content_ == nullptr) {
        levels_.ConfirmDiscard(Move(next));
        return;
    }

    // 레벨과 에셋을 한 창에서 묻는다(UE SaveDirtyPackages).
    if (content_->OffersLevel()) {
        content_->Confirm(Move(next), SaveContentScope::LevelAndAssets);
        return;
    }

    // 저장할 수 없는(읽기 전용) 레벨은 따로 묻는다. 그 물음 다음 Save Content다. 다음 할 일은 레벨
    // 답까지 이 객체가 쥔다(레벨 물음을 취소하면 다음 요청이 덮어쓴다).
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
