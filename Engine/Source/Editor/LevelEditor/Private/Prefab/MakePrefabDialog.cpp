#include "MakePrefabDialog.h"

#include "../LevelEditorLog.h"
#include "../LevelScript/LevelScriptActorName.h"
#include "PrefabPivotPicker.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/EditorWorldSource.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/ComboButton.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace make_prefab_dialog_file {

namespace {

constexpr TextLiteral TitleText = Loc("LevelEditor.MakePrefab.Title", "New Prefab");
constexpr TextLiteral PivotTypeText = Loc("LevelEditor.MakePrefab.PivotType", "Pivot Type");
constexpr TextLiteral PivotActorText = Loc("LevelEditor.MakePrefab.PivotActor", "Pivot Actor");
constexpr TextLiteral NoActorText = Loc("LevelEditor.MakePrefab.NoActor", "None");
constexpr TextLiteral AlwaysShowText =
    Loc("LevelEditor.MakePrefab.AlwaysShow", "Always show dialog");
constexpr TextLiteral AlwaysShowToolTipText =
    Loc("LevelEditor.MakePrefab.AlwaysShow.ToolTip",
        "Show this dialog every time a prefab is created. Can be changed in Editor Preferences "
        "(Create Prefab).");

// 선택지의 차례가 PrefabPivotKind의 값이다.
constexpr TextLiteral PivotLabels[] = {
    Loc("LevelEditor.MakePrefab.Pivot.BottomCenter", "Bottom Center"),
    Loc("LevelEditor.MakePrefab.Pivot.Center", "Center"),
    Loc("LevelEditor.MakePrefab.Pivot.Actor", "Actor"),
    Loc("LevelEditor.MakePrefab.Pivot.WorldOrigin", "World Origin"),
};
constexpr StringView PivotOptions[] = {"BottomCenter", "Center", "Actor", "WorldOrigin"};

constexpr Vec4 CellPadding{2.0f, 2.0f, 2.0f, 2.0f};
// 단추 차례다(OK, Cancel).
constexpr usize OkButton = 0;

void WarnUpdate(const Result<void>& updated) noexcept {
    if (!updated) {
        Log::Warning(LogLevelEditor, "The create prefab dialog could not be updated ({Error})",
                     ErrorCodeName(updated.Error()));
    }
}

Result<void> AddRow(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper, ui::Grid& grid,
                    const Text& name, const SharedPtr<ui::Element>& value, uint32 row) noexcept {
    auto label = ui::MakePlainLabel(allocator, shaper, name, ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    auto added = grid.TryAddSlot(label.Value(), {.column = 0,
                                                 .row = row,
                                                 .padding = CellPadding,
                                                 .horizontal = ui::StackAlignment::Start,
                                                 .vertical = ui::StackAlignment::Center});
    if (!added) {
        return added;
    }

    return grid.TryAddSlot(
        value,
        {.column = 1, .row = row, .padding = CellPadding, .vertical = ui::StackAlignment::Center});
}

} // namespace

} // namespace make_prefab_dialog_file

using namespace make_prefab_dialog_file;

MakePrefabDialog::MakePrefabDialog(Allocator& allocator) noexcept : allocator_(allocator) {
}

MakePrefabDialog::~MakePrefabDialog() noexcept {
    reply_ = {};
    if (actor_) {
        actor_->DisconnectMenu();
    }

    // 창이 대화상자를 쥐므로 닫아야 사라진다. 닫힘은 이 객체에 알린 뒤 끝난다.
    if (dialog_ && dialog_->IsOpen()) {
        if (auto closed = dialog_->Close(); !closed) {
            Log::Warning(LogLevelEditor, "Could not close the create prefab dialog ({Error})",
                         ErrorCodeName(closed.Error()));
        }
    }
}

Result<void> MakePrefabDialog::MakePivotRows(const Args& args, ui::Grid& grid) noexcept {
    auto pivot = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, args.shaper);
    auto actor = SharedPtr<ui::ComboButton>::TryMake(allocator_, allocator_);
    auto name = ui::MakePlainLabel(allocator_, args.shaper, Text(NoActorText), ui::NormalFontSize);
    if (!pivot || !actor || !name) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = pivot.Value()->Initialize(
        {.options = PivotOptions,
         .selected = static_cast<int32>(args.options.pivot),
         .onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [this](int32 index, StringView, ui::SelectionCause) noexcept {
                 HandlePivotChanged(index);
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(
             [](usize index) noexcept { return Text(PivotLabels[index]); })});
    if (ready) {
        ready = actor.Value()->Construct({.content = name.Value(),
                                          .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(
                                              this, &MakePrefabDialog::MakeActorMenu),
                                          .focusMenuOnOpen = true});
    }

    if (ready) {
        ready = AddRow(allocator_, args.shaper, grid, Text(PivotTypeText), pivot.Value(), 0);
    }

    if (ready) {
        ready = AddRow(allocator_, args.shaper, grid, Text(PivotActorText), actor.Value(), 1);
    }

    if (ready) {
        pivot_ = Move(pivot.Value());
        actor_ = Move(actor.Value());
        actorName_ = Move(name.Value());
    }

    return ready;
}

Result<SharedPtr<ui::Element>> MakePrefabDialog::MakeContent(const Args& args) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto grid = SharedPtr<ui::Grid>::TryMake(allocator_, allocator_);
    if (!grid) {
        return Made::Failure(grid.Error());
    }

    auto ready = grid.Value()->SetColumnFill(1, 1.0f);
    if (ready) {
        ready = MakePivotRows(args, *grid.Value());
    }

    return ready ? Made::Success(grid.Value()) : Made::Failure(ready.Error());
}

Result<void> MakePrefabDialog::Show(Args&& args) noexcept {
    if (!args.shaper || !args.reply.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (dialog_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    source_ = &args.source;
    types_ = args.types;
    shaper_ = args.shaper;
    options_ = args.options;
    auto content = MakeContent(args);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    auto always = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto label =
        ui::MakePlainLabel(allocator_, args.shaper, Text(AlwaysShowText), ui::SmallFontSize);
    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, args.shaper);
    if (!always || !label || !dialog) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = always.Value()->AddLabel(label.Value());
    if (ready) {
        ready = always.Value()->SetState(options_.alwaysShowDialog ? ui::CheckState::Checked
                                                                   : ui::CheckState::Unchecked);
    }

    if (ready) {
        ready = ui::SetTextToolTip(*always.Value(), allocator_, args.shaper,
                                   Text(AlwaysShowToolTipText));
    }

    if (!ready) {
        return ready;
    }

    alwaysShow_ = always.Value();
    ui::CustomDialogButton buttons[] = {
        {.text = Text(ui::CommonText::Ok),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true},
        {.text = Text(ui::CommonText::Cancel), .role = ui::CustomDialogButtonRole::Cancel}};
    ready = dialog.Value()->Initialize({.title = Text(TitleText),
                                        .content = content.Value(),
                                        .buttons = buttons,
                                        .beforeButtons = alwaysShow_,
                                        .useScrollBox = false});
    if (ready) {
        ready = dialog.Value()->Show(args.from, ui::CustomDialog::ClosedCallback::CreateRaw(
                                                    this, &MakePrefabDialog::HandleClosed));
    }

    if (!ready) {
        return ready;
    }

    dialog_ = Move(dialog.Value());
    reply_ = Move(args.reply);
    Refresh();
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> MakePrefabDialog::MakeActorMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto picker =
        SharedPtr<PrefabPivotPicker>::TryMake(allocator_, allocator_, *source_, types_, shaper_);
    if (!picker) {
        return Made::Failure(picker.Error());
    }

    auto ready = picker.Value()->Initialize(Delegate<void(ObjectHandle)>::CreateLambda(
        [this](ObjectHandle chosen) noexcept { PickPivotActor(chosen); }));
    return ready ? Made::Success(picker.Value()) : Made::Failure(ready.Error());
}

void MakePrefabDialog::PickPivotActor(ObjectHandle actor) noexcept {
    options_.pivotActor = actor;
    if (actor_ && actor_->IsOpen()) {
        actor_->Close();
    }

    Refresh();
}

void MakePrefabDialog::HandlePivotChanged(int32 index) noexcept {
    if (index < 0) {
        return;
    }

    options_.pivot = static_cast<PrefabPivotKind>(index);
    Refresh();
}

void MakePrefabDialog::Refresh() noexcept {
    if (!dialog_) {
        return;
    }

    const bool usesActor = options_.pivot == PrefabPivotKind::Actor;
    Text shown{NoActorText};
    World* const world = source_->GetWorld();
    if (!options_.pivotActor.IsNull() && world != nullptr) {
        String name(allocator_);
        if (ReadActorName(*world, options_.pivotActor, name)) {
            shown = Text::FromValue(name.View());
        } else {
            // 그사이 사라진 Actor다.
            options_.pivotActor = {};
        }
    }

    WarnUpdate(ui::BindPlainLabel(*actorName_, shaper_, shown, ui::NormalFontSize));
    actor_->SetEnabled(usesActor);
    WarnUpdate(dialog_->SetButtonEnabled(OkButton, !usesActor || !options_.pivotActor.IsNull()));
}

void MakePrefabDialog::HandleClosed(int32 button) noexcept {
    // 답을 받은 쪽이 이 객체를 놓을 수 있다. 쓸 것을 먼저 꺼낸다.
    Reply reply = Move(reply_);
    if (!reply.IsBound()) {
        return;
    }

    MakePrefabOptions options = options_;
    options.alwaysShowDialog = alwaysShow_->GetState() == ui::CheckState::Checked;
    reply.Execute(button == static_cast<int32>(OkButton), options);
}

ui::CustomDialog* MakePrefabDialog::Dialog() const noexcept {
    return dialog_.Get();
}

ui::TextComboBox* MakePrefabDialog::PivotBox() const noexcept {
    return pivot_.Get();
}

ui::ComboButton* MakePrefabDialog::ActorButton() const noexcept {
    return actor_.Get();
}

ui::CheckBox* MakePrefabDialog::AlwaysShowBox() const noexcept {
    return alwaysShow_.Get();
}

} // namespace rocks::editor
