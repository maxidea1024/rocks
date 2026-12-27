#include "MorphTargetRenameDialog.h"

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace morph_target_rename_dialog_file {

namespace {

constexpr TextLiteral TitleText = Loc("MorphTargets.Rename.Title", "Rename Morph target");
constexpr TextLiteral CurrentNameText = Loc("MorphTargets.Rename.CurrentName", "Current Name:");
constexpr TextLiteral NewNameText = Loc("MorphTargets.Rename.NewName", "New Name:");
constexpr TextLiteral RenameButtonText = Loc("MorphTargets.Rename.Button", "Rename");

// UE SRenameMorphTargetDialog의 폭과 칸 여백이다.
constexpr float DialogWidth = 320.0f;
constexpr Vec4 CellPadding{2.0f, 2.0f, 2.0f, 2.0f};
// 단추 차례다(Rename, Cancel).
constexpr usize RenameButton = 0;

} // namespace

} // namespace morph_target_rename_dialog_file

using namespace morph_target_rename_dialog_file;

MorphTargetRenameDialog::MorphTargetRenameDialog(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

MorphTargetRenameDialog::~MorphTargetRenameDialog() noexcept {
    reply_ = {};
    if (box_ && box_->IsInitialized()) {
        box_->Editor().SetOnTextChanged({});
        box_->Editor().SetOnTextCommitted({});
    }

    // 창이 대화상자를 쥐므로 닫아야 사라진다. 닫힘은 이 객체에 알린 뒤 끝난다.
    if (dialog_ && dialog_->IsOpen()) {
        if (auto closed = dialog_->Close(); !closed) {
            Log::Warning(LogEditorMesh, "Could not close the rename dialog: {Error}",
                         ErrorCodeName(closed.Error()));
        }
    }
}

Result<SharedPtr<ui::Element>> MorphTargetRenameDialog::MakeContent(const Args& args) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto size = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto grid = SharedPtr<ui::Grid>::TryMake(allocator_, allocator_);
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, args.shaper,
                                                       args.platform, false);
    if (!size || !grid || !box) {
        return ElementResult::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = box.Value()->Initialize(args.name, ui::NormalFontSize);
    if (ready) {
        ready = grid.Value()->SetColumnFill(1, 1.0f);
    }

    const auto addLabel = [&](const Text& text, uint32 column, uint32 row) noexcept {
        auto label = ui::MakePlainLabel(allocator_, args.shaper, text, ui::NormalFontSize);
        return label ? grid.Value()->TryAddSlot(label.Value(),
                                                {.column = column,
                                                 .row = row,
                                                 .padding = CellPadding,
                                                 .horizontal = ui::StackAlignment::Start,
                                                 .vertical = ui::StackAlignment::Center})
                     : Result<void>::Failure(label.Error());
    };
    if (ready) {
        ready = addLabel(Text(CurrentNameText), 0, 0);
    }

    if (ready) {
        ready = addLabel(Text::FromValue(args.name), 1, 0);
    }

    if (ready) {
        ready = addLabel(Text(NewNameText), 0, 1);
    }

    if (ready) {
        ready = grid.Value()->TryAddSlot(box.Value(), {.column = 1,
                                                       .row = 1,
                                                       .padding = CellPadding,
                                                       .vertical = ui::StackAlignment::Center});
    }

    if (ready) {
        ready = size.Value()->SetWidthOverride(DialogWidth);
    }

    if (ready) {
        ready = size.Value()->TryAddChild(grid.Value());
    }

    if (!ready) {
        return ElementResult::Failure(ready.Error());
    }

    box_ = Move(box.Value());
    return ElementResult::Success(size.Value());
}

Result<void> MorphTargetRenameDialog::Show(Args&& args) noexcept {
    if (!args.shaper || !args.check.IsBound() || !args.reply.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (dialog_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto content = MakeContent(args);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, args.shaper);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    ui::CustomDialogButton buttons[] = {
        {.text = Text(RenameButtonText),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = Text(ui::CommonText::Cancel), .role = ui::CustomDialogButtonRole::Cancel}};
    auto ready = dialog.Value()->Initialize({.title = Text(TitleText),
                                             .content = content.Value(),
                                             .buttons = buttons,
                                             .useScrollBox = false});
    if (ready) {
        ready = dialog.Value()->Show(args.from, ui::CustomDialog::ClosedCallback::CreateRaw(
                                                    this, &MorphTargetRenameDialog::HandleClosed));
    }

    if (!ready) {
        return ready;
    }

    dialog_ = Move(dialog.Value());
    check_ = Move(args.check);
    reply_ = Move(args.reply);
    box_->Editor().SetOnTextChanged(
        Delegate<void(StringView)>::CreateRaw(this, &MorphTargetRenameDialog::HandleNameChanged));
    box_->Editor().SetOnTextCommitted(Delegate<void(StringView, ui::TextCommitReason)>::CreateRaw(
        this, &MorphTargetRenameDialog::HandleCommitted));
    // 바로 칠 수 있게 이름 칸이 초점을 받는다. 글은 모두 골라진다.
    if (ui::Application* const app = ui::Application::Find(*box_)) {
        if (auto focused = app->SetFocus(0, *box_); !focused) {
            Log::Debug(LogEditorMesh, "The new name could not take focus: {Error}",
                       ErrorCodeName(focused.Error()));
        }
    }

    return Result<void>::Success();
}

bool MorphTargetRenameDialog::Verify(StringView name) noexcept {
    const Text problem = check_.Execute(name);
    if (auto shown = box_->SetError(problem); !shown) {
        Log::Warning(LogEditorMesh, "The name error could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    if (auto enabled = dialog_->SetButtonEnabled(RenameButton, problem.IsEmpty()); !enabled) {
        Log::Warning(LogEditorMesh, "The rename button could not be updated: {Error}",
                     ErrorCodeName(enabled.Error()));
    }

    return problem.IsEmpty();
}

void MorphTargetRenameDialog::HandleNameChanged(StringView name) noexcept {
    (void)Verify(name);
}

void MorphTargetRenameDialog::HandleCommitted(StringView name,
                                              ui::TextCommitReason reason) noexcept {
    // 초점이 단추로 옮겨 간 것은 확정이 아니다.
    if (reason != ui::TextCommitReason::Enter || !dialog_->IsOpen() || !Verify(name)) {
        return;
    }

    if (auto pressed = dialog_->PressButton(RenameButton); !pressed) {
        Log::Warning(LogEditorMesh, "The rename could not be confirmed: {Error}",
                     ErrorCodeName(pressed.Error()));
    }
}

void MorphTargetRenameDialog::HandleClosed(int32 button) noexcept {
    // 답을 받은 쪽이 이 객체를 놓을 수 있다. 쓸 것을 먼저 꺼낸다.
    Reply reply = Move(reply_);
    if (!reply.IsBound()) {
        return;
    }

    String name(allocator_);
    bool renamed = button == static_cast<int32>(RenameButton);
    if (renamed) {
        if (auto copied = name.TryAssign(box_->Editor().GetText()); !copied) {
            Log::Warning(LogEditorMesh, "The new name could not be read: {Error}",
                         ErrorCodeName(copied.Error()));
            renamed = false;
        }
    }

    reply.Execute(renamed, name.View());
}

ui::CustomDialog* MorphTargetRenameDialog::Dialog() const noexcept {
    return dialog_.Get();
}

ui::EditableTextBox* MorphTargetRenameDialog::NameBox() const noexcept {
    return box_.Get();
}

} // namespace rocks::editor
