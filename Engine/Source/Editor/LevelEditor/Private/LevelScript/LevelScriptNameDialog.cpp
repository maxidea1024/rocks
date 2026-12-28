#include "LevelScriptNameDialog.h"

#include "../LevelEditorLog.h"
#include "LevelScriptNames.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace level_script_name_dialog_file {

namespace {

constexpr TextLiteral TitleText =
    Loc("LevelEditor.LevelScript.Create.Title", "Create Level Script");
constexpr TextLiteral NameText = Loc("LevelEditor.LevelScript.Create.Name", "Name:");
constexpr TextLiteral PackageText = Loc("LevelEditor.LevelScript.Create.Package", "Package:");
constexpr TextLiteral CreateText = Loc("LevelEditor.LevelScript.Create.Create", "Create");
constexpr TextLiteral EmptyNameText =
    Loc("LevelEditor.LevelScript.Create.EmptyName", "Enter a name.");
constexpr TextLiteral BadNameText =
    Loc("LevelEditor.LevelScript.Create.BadName",
        "Use only English letters and digits. The name and each folder must start with a capital "
        "letter.");

constexpr TextLiteral FieldTitleText =
    Loc("LevelEditor.LevelScript.AddReference.Title", "Add Reference to Level Script");
constexpr TextLiteral AddText = Loc("LevelEditor.LevelScript.AddReference.Add", "Add");
constexpr TextLiteral BadFieldNameText =
    Loc("LevelEditor.LevelScript.AddReference.BadName",
        "Use only English letters and digits. The name must start with a capital letter.");

constexpr float DialogWidth = 420.0f;
constexpr float NoteGap = 10.0f;
constexpr Vec4 CellPadding{2.0f, 2.0f, 2.0f, 2.0f};
// 단추 차례다(확인, Cancel).
constexpr usize CreateButton = 0;

} // namespace

} // namespace level_script_name_dialog_file

using namespace level_script_name_dialog_file;

LevelScriptNameDialog::LevelScriptNameDialog(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

LevelScriptNameDialog::~LevelScriptNameDialog() noexcept {
    reply_ = {};
    if (name_ && name_->IsInitialized()) {
        name_->Editor().SetOnTextChanged({});
        name_->Editor().SetOnTextCommitted({});
    }

    // 창이 대화상자를 쥐므로 닫아야 사라진다. 닫힘은 이 객체에 알린 뒤 끝난다.
    if (dialog_ && dialog_->IsOpen()) {
        if (auto closed = dialog_->Close(); !closed) {
            Log::Warning(LogLevelEditor, "Could not close the level script dialog: {Error}",
                         ErrorCodeName(closed.Error()));
        }
    }
}

Result<void> LevelScriptNameDialog::AddRow(ui::Grid& grid, const Args& args, const Text& label,
                                           const SharedPtr<ui::Element>& field,
                                           uint32 row) const noexcept {
    auto name = ui::MakePlainLabel(allocator_, args.shaper, label, ui::NormalFontSize);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto added = grid.TryAddSlot(name.Value(), {.column = 0,
                                                .row = row,
                                                .padding = CellPadding,
                                                .horizontal = ui::StackAlignment::Start,
                                                .vertical = ui::StackAlignment::Center});
    if (!added) {
        return added;
    }

    return grid.TryAddSlot(
        field,
        {.column = 1, .row = row, .padding = CellPadding, .vertical = ui::StackAlignment::Center});
}

Result<SharedPtr<ui::Element>> LevelScriptNameDialog::MakePackageCell(const Args& args) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (args.packages.Size() == 1) {
        auto label = ui::MakePlainLabel(allocator_, args.shaper, Text::FromValue(args.packages[0]),
                                        ui::NormalFontSize);
        return label ? Made::Success(label.Value()) : Made::Failure(label.Error());
    }

    auto combo = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, args.shaper);
    if (!combo) {
        return Made::Failure(combo.Error());
    }

    if (auto ready = combo.Value()->Initialize({.options = args.packages, .selected = 0}); !ready) {
        return Made::Failure(ready.Error());
    }

    package_ = combo.Value();
    return Made::Success(package_);
}

Result<SharedPtr<ui::Element>> LevelScriptNameDialog::MakeContent(const Args& args) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto size = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    auto lines = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto grid = SharedPtr<ui::Grid>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, args.shaper,
                                                        args.platform, false);
    if (!size || !lines || !grid || !name) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = name.Value()->Initialize(args.name, ui::NormalFontSize);
    if (ready) {
        ready = grid.Value()->SetColumnFill(1, 1.0f);
    }

    if (ready) {
        ready = AddRow(*grid.Value(), args, Text(NameText), name.Value(), 0);
    }

    if (ready && args.kind == LevelScriptNameKind::File) {
        auto package = MakePackageCell(args);
        ready = package ? AddRow(*grid.Value(), args, Text(PackageText), package.Value(), 1)
                        : Result<void>::Failure(package.Error());
    }

    if (ready) {
        ready = lines.Value()->SetSpacing(NoteGap);
    }

    if (ready && !args.note.IsEmpty()) {
        auto note = ui::MakePlainLabel(allocator_, args.shaper, args.note, ui::NormalFontSize);
        ready = note ? note.Value()->SetWrapping(DialogWidth, text::TextAlignment::Left)
                     : Result<void>::Failure(note.Error());
        if (ready) {
            ready = lines.Value()->TryAddSlot(note.Value(), ui::Auto);
        }
    }

    if (ready) {
        ready = lines.Value()->TryAddSlot(grid.Value(), ui::Auto);
    }

    if (ready) {
        ready = size.Value()->SetWidthOverride(DialogWidth);
    }

    if (ready) {
        ready = size.Value()->TryAddChild(lines.Value());
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    name_ = Move(name.Value());
    return Made::Success(size.Value());
}

Result<void> LevelScriptNameDialog::Show(Args&& args) noexcept {
    const bool field = args.kind == LevelScriptNameKind::Field;
    if (!args.shaper || !args.reply.IsBound() || args.packages.IsEmpty() != field) {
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
        {.text = field ? Text(AddText) : Text(CreateText),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = Text(ui::CommonText::Cancel), .role = ui::CustomDialogButtonRole::Cancel}};
    auto ready =
        dialog.Value()->Initialize({.title = field ? Text(FieldTitleText) : Text(TitleText),
                                    .content = content.Value(),
                                    .buttons = buttons,
                                    .useScrollBox = false});
    if (ready) {
        ready = dialog.Value()->Show(args.from, ui::CustomDialog::ClosedCallback::CreateRaw(
                                                    this, &LevelScriptNameDialog::HandleClosed));
    }

    if (!ready) {
        return ready;
    }

    dialog_ = Move(dialog.Value());
    reply_ = Move(args.reply);
    kind_ = args.kind;
    name_->Editor().SetOnTextChanged(
        Delegate<void(StringView)>::CreateRaw(this, &LevelScriptNameDialog::HandleNameChanged));
    name_->Editor().SetOnTextCommitted(Delegate<void(StringView, ui::TextCommitReason)>::CreateRaw(
        this, &LevelScriptNameDialog::HandleCommitted));
    // 처음 이름도 쓸 수 없으면 확인 단추를 끈다.
    (void)Verify(name_->Editor().GetText());
    // 바로 칠 수 있게 이름 칸이 초점을 받는다. 글은 모두 골라진다.
    if (ui::Application* const app = ui::Application::Find(*name_)) {
        if (auto focused = app->SetFocus(0, *name_); !focused) {
            Log::Debug(LogLevelEditor, "The level script name could not take focus: {Error}",
                       ErrorCodeName(focused.Error()));
        }
    }

    return Result<void>::Success();
}

bool LevelScriptNameDialog::Verify(StringView name) noexcept {
    Text problem;
    if (name.IsEmpty()) {
        problem = Text(EmptyNameText);
    } else {
        // 바꿀 것이 없는 이름이 바른 이름이다.
        LevelScriptNameDraft draft(allocator_);
        const bool field = kind_ == LevelScriptNameKind::Field;
        auto made = field ? MakeLevelScriptName(name, LevelScriptFieldPrefix, draft)
                          : MakeLevelScriptPath(name, draft);
        if (!made) {
            Log::Warning(LogLevelEditor, "The level script name could not be checked: {Error}",
                         ErrorCodeName(made.Error()));
        }

        if (!made || draft.needsReview || draft.text.View() != name) {
            problem = field ? Text(BadFieldNameText) : Text(BadNameText);
        }
    }

    if (auto shown = name_->SetError(problem); !shown) {
        Log::Warning(LogLevelEditor, "The level script name error could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    if (auto enabled = dialog_->SetButtonEnabled(CreateButton, problem.IsEmpty()); !enabled) {
        Log::Warning(LogLevelEditor,
                     "The confirm button of the level script dialog could not be updated: {Error}",
                     ErrorCodeName(enabled.Error()));
    }

    return problem.IsEmpty();
}

void LevelScriptNameDialog::HandleNameChanged(StringView name) noexcept {
    (void)Verify(name);
}

void LevelScriptNameDialog::HandleCommitted(StringView name, ui::TextCommitReason reason) noexcept {
    // 초점이 단추로 옮겨 간 것은 확정이 아니다.
    if (reason != ui::TextCommitReason::Enter || !dialog_->IsOpen() || !Verify(name)) {
        return;
    }

    if (auto pressed = dialog_->PressButton(CreateButton); !pressed) {
        Log::Warning(LogLevelEditor, "The level script could not be confirmed: {Error}",
                     ErrorCodeName(pressed.Error()));
    }
}

void LevelScriptNameDialog::HandleClosed(int32 button) noexcept {
    // 답을 받은 쪽이 이 객체를 놓을 수 있다. 쓸 것을 먼저 꺼낸다.
    Reply reply = Move(reply_);
    if (!reply.IsBound()) {
        return;
    }

    String name(allocator_);
    bool created = button == static_cast<int32>(CreateButton);
    if (created) {
        if (auto copied = name.TryAssign(name_->Editor().GetText()); !copied) {
            Log::Warning(LogLevelEditor, "The level script name could not be read: {Error}",
                         ErrorCodeName(copied.Error()));
            created = false;
        }
    }

    const int32 selected = package_ ? package_->SelectedIndex() : 0;
    reply.Execute(created, name.View(), selected < 0 ? 0 : static_cast<usize>(selected));
}

ui::CustomDialog* LevelScriptNameDialog::Dialog() const noexcept {
    return dialog_.Get();
}

ui::EditableTextBox* LevelScriptNameDialog::NameBox() const noexcept {
    return name_.Get();
}

ui::TextComboBox* LevelScriptNameDialog::PackageBox() const noexcept {
    return package_.Get();
}

} // namespace rocks::editor
