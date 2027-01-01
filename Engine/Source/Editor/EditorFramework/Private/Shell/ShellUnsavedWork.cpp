#include "ShellUnsavedWork.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/UnsavedWorkExtension.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral UnsavedWorkTitleText = Loc("Shell.UnsavedWork.Title", "Save Changes");
constexpr TextLiteral UnsavedWorkDontSaveText = Loc("Shell.UnsavedWork.DontSave", "Don''t Save");

} // namespace

ShellUnsavedWork::ShellUnsavedWork(Allocator& allocator, ShellExtensions& extensions,
                                   SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), extensions_(extensions), shaper_(Move(shaper)) {
}

ShellUnsavedWork::~ShellUnsavedWork() noexcept = default;

void ShellUnsavedWork::AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept {
    anchor_ = anchor;
}

void ShellUnsavedWork::DetachWindow() noexcept {
    pending_ = {};
    dialog_.Reset();
    anchor_.Reset();
}

bool ShellUnsavedWork::HasWork() const noexcept {
    return extensions_.NextUnsavedWork(0) != 0;
}

bool ShellUnsavedWork::IsPrompting() const noexcept {
    return dialog_ && dialog_->IsOpen();
}

ui::CustomDialog* ShellUnsavedWork::Dialog() const noexcept {
    return IsPrompting() ? dialog_.Get() : nullptr;
}

void ShellUnsavedWork::Confirm(Continuation&& next) noexcept {
    if (IsPrompting()) {
        Log::Info(LogEditorFramework, "A save prompt is already open; the request is ignored");
        return;
    }

    pending_ = Move(next);
    AskNext(0);
}

void ShellUnsavedWork::AskNext(uint64 after) noexcept {
    const uint64 asked = extensions_.NextUnsavedWork(after);
    const UnsavedWorkExtension* work = extensions_.FindUnsavedWork(asked);
    if (work == nullptr) {
        Continuation next = Move(pending_);
        next.ExecuteIfBound();
        return;
    }

    if (!anchor_) {
        // 물을 창이 없으면 버리지 않는다.
        Log::Error(LogEditorFramework, "The save prompt has no window; the request is canceled");
        pending_ = {};
        return;
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    Result<void> shown = dialog ? Result<void>::Success() : Result<void>::Failure(dialog.Error());
    SharedPtr<ui::TextLabel> body;
    if (shown) {
        auto label =
            ui::MakePlainLabel(allocator_, shaper_, work->question.Execute(), ui::NormalFontSize);
        if (label) {
            body = label.Value();
        } else {
            shown = Result<void>::Failure(label.Error());
        }
    }

    if (shown) {
        Text title = work->title.IsEmpty() ? Text(UnsavedWorkTitleText) : work->title.Clone();
        ui::CustomDialogButton cancel{.text = ui::CommonText::Cancel,
                                      .role = ui::CustomDialogButtonRole::Cancel};
        if (work->confirm.IsEmpty()) {
            // 순서가 UnsavedWorkButton이다.
            ui::CustomDialogButton buttons[] = {{.text = ui::CommonText::Save,
                                                 .role = ui::CustomDialogButtonRole::Confirm,
                                                 .primary = true},
                                                {.text = UnsavedWorkDontSaveText},
                                                Move(cancel)};
            shown = dialog.Value()->Initialize(
                {.title = Move(title), .content = body, .buttons = buttons});
        } else {
            // 첫 단추가 Save의 자리다.
            ui::CustomDialogButton buttons[] = {{.text = work->confirm.Clone(),
                                                 .role = ui::CustomDialogButtonRole::Confirm,
                                                 .primary = true},
                                                Move(cancel)};
            shown = dialog.Value()->Initialize(
                {.title = Move(title), .content = body, .buttons = buttons});
        }
    }

    if (shown) {
        dialog_ = dialog.Value();
        ShellUnsavedWork* self = this;
        // 단추가 둘이면 둘째는 Don't Save가 아니라 Cancel이다.
        const bool confirms = !work->confirm.IsEmpty();
        shown = dialog_->Show(
            *anchor_, ui::CustomDialog::ClosedCallback::CreateLambda([self, asked, confirms](
                                                                         int32 result) noexcept {
                self->HandleClosed(asked, confirms && result != 0
                                              ? static_cast<int32>(UnsavedWorkButton::Cancel)
                                              : result);
            }));
    }

    if (!shown) {
        // 묻지 못한 일은 버리지 않는다.
        Log::Warning(LogEditorFramework, "The save prompt could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
        dialog_.Reset();
        pending_ = {};
    }
}

void ShellUnsavedWork::HandleClosed(uint64 asked, int32 result) noexcept {
    if (result == static_cast<int32>(UnsavedWorkButton::Save)) {
        // 묻는 동안 토큰을 놓았으면 저장할 것도 없다.
        const UnsavedWorkExtension* work = extensions_.FindUnsavedWork(asked);
        if (work != nullptr) {
            const StringView owner = work->owner;
            if (auto saved = work->save.Execute(); !saved) {
                Log::Warning(LogEditorFramework,
                             "The unsaved work of {Owner} could not be saved ({Error}); the editor "
                             "stays open",
                             owner, ErrorCodeName(saved.Error()));
                pending_ = {};
                return;
            }
        }
    } else if (result != static_cast<int32>(UnsavedWorkButton::DontSave)) {
        Log::Info(LogEditorFramework, "The save prompt was canceled");
        pending_ = {};
        return;
    }

    AskNext(asked);
}

} // namespace rocks::editor
