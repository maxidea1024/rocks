#include "ComponentTreeView.h"

#include "../InspectorLog.h"
#include "ComponentTreeHost.h"
#include "ComponentTreeRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Commands/HistoryMenuText.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextShaper.h>

// 컴포넌트 트리의 복제·이름 바꾸기·지우기·문맥 메뉴·키다(Docs/Design/RocksStrata 47.6.1절
// 8·9·12, 62.6절).
namespace rocks::editor {

namespace {

// 이름 검사 글이다(UE SSubobject_RowWidget::OnVerifyNameTextChanged).
constexpr TextLiteral ComponentNameTooLongText =
    Loc("Inspector.ComponentTree.Rename.TooLong", "The name is too long.");
constexpr TextLiteral ComponentNameTakenText =
    Loc("Inspector.ComponentTree.Rename.Taken", "This name is already in use.");

// 새 행이 배치되기를 기다리는 프레임 수다(접힌 부모·목록 밖이면 생기지 않는다).
constexpr uint32 ComponentRenameMaxFrames = 8;

void WarnComponentCommand(const CommandResult& result, StringView action) noexcept {
    if (!result.IsSuccess()) {
        Log::Warning(LogInspector,
                     "The component tree could not {Action} ({Status}, {Issue}, {Error})", action,
                     CommandStatusName(result.status), CommandIssueName(result.issue),
                     ErrorCodeName(result.error));
    }
}

} // namespace

Result<void> ComponentTreeView::BuildEditing() noexcept {
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!menu) {
        return Result<void>::Failure(menu.Error());
    }

    menu.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &ComponentTreeView::MakeContextMenu));
    if (auto added = TryAddChild(menu.Value()); !added) {
        return added;
    }

    contextMenu_ = menu.Value();
    tree_->SetOnRowDragDetected(ui::ListView::RowDragHandler::CreateLambda(
        [this](uint64 key, const ui::PointerEvent&) noexcept { return BeginDrag(key); }));
    // 편집기 선택이 아니라 누른 것에 맞춘다 — 잠긴 탭은 편집기 선택과 다른 것을 보인다.
    tree_->SetOnItemDoubleClicked(Delegate<void(uint64)>::CreateLambda([this](uint64 key) noexcept {
        if (const uint32 index = model_.FindByKey(key); index != ComponentTreeNoItem) {
            host_->FrameObject(model_.Item(index).object);
        }
    }));
    return MapCommands();
}

Result<void> ComponentTreeView::MapCommands() noexcept {
    const EditorCommands* shell = host_->ShellCommands();
    const ui::CommandSet* generic =
        shell != nullptr ? shell->FindSet(GenericCommandSetName) : nullptr;
    if (generic == nullptr) {
        Log::Warning(LogInspector, "The component tree has no Generic command set; the Duplicate, "
                                   "Delete and Rename keys are unavailable");
        return Result<void>::Success();
    }

    auto list =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *generic, shell->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    auto mapped = list.Value()->Map(
        GenericRenameCommand,
        {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
             if (picked_.Size() == 1) {
                 BeginRename(picked_[0], CommandUser());
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept { return CanRename(); })});
    if (mapped) {
        mapped = list.Value()->Map(
            GenericDeleteCommand,
            {.execute = Delegate<void()>::CreateLambda([this]() noexcept { DeletePicked(); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([this]() noexcept { return CanDelete(); })});
    }

    if (mapped) {
        mapped = list.Value()->Map(
            GenericDuplicateCommand,
            {.execute = Delegate<void()>::CreateLambda([this]() noexcept { DuplicatePicked(); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([this]() noexcept { return CanDuplicate(); })});
    }

    if (mapped) {
        commands_ = Move(list.Value());
    }

    return mapped;
}

uint32 ComponentTreeView::CommandUser() const noexcept {
    const ui::Application* application = ui::Application::Find(*this);
    return application != nullptr ? application->LastInputUser() : 0;
}

bool ComponentTreeView::CanRename() const noexcept {
    if (host_ == nullptr || !host_->CanEdit() || picked_.Size() != 1) {
        return false;
    }

    const uint32 index = model_.FindByObject(picked_[0]);
    return index != ComponentTreeNoItem && model_.Item(index).renamable;
}

bool ComponentTreeView::CanDelete() const noexcept {
    if (host_ == nullptr || !host_->CanEdit() || picked_.IsEmpty()) {
        return false;
    }

    const ComponentEditTarget target = host_->EditTarget();
    return target.IsValid() && ComponentActions::CanDelete(*target.world, picked_.View());
}

void ComponentTreeView::DeletePicked() noexcept {
    if (!CanDelete()) {
        return;
    }

    // 문서 알림이 picked_를 바꾼다 — 넘기는 목록은 사본이다.
    Array<ObjectHandle> components(allocator_);
    if (!components.TryAppend(picked_.View())) {
        Log::Warning(LogInspector, "The components to delete could not be listed");
        return;
    }

    const ComponentEditTarget target = host_->EditTarget();
    WarnComponentCommand(
        ComponentActions::Delete(target, target.document->Revision(), components.View()),
        "delete the selected components");
}

bool ComponentTreeView::CanDuplicate() const noexcept {
    if (host_ == nullptr || !host_->CanEdit() || picked_.IsEmpty()) {
        return false;
    }

    const ComponentEditTarget target = host_->EditTarget();
    return target.IsValid() && ComponentActions::CanDuplicate(*target.world, picked_.View());
}

void ComponentTreeView::DuplicatePicked() noexcept {
    if (!CanDuplicate()) {
        return;
    }

    // 문서 알림이 picked_를 바꾼다 — 넘기는 목록은 사본이다.
    Array<ObjectHandle> components(allocator_);
    if (!components.TryAppend(picked_.View())) {
        Log::Warning(LogInspector, "The components to duplicate could not be listed");
        return;
    }

    host_->DuplicateComponents(components.View());
}

bool ComponentTreeView::IsOnlyPicked(uint64 key) const noexcept {
    return CanRename() && model_.Item(model_.FindByObject(picked_[0])).key == key;
}

bool ComponentTreeView::ValidateName(uint64 key, StringView text, Text& error) noexcept {
    const uint32 index = model_.FindByKey(key);
    const ComponentEditTarget target =
        host_ != nullptr ? host_->EditTarget() : ComponentEditTarget{};
    if (index == ComponentTreeNoItem || !target.IsValid()) {
        return false;
    }

    auto issue =
        ComponentActions::ValidateLabel(allocator_, *target.world, model_.Item(index).object, text);
    if (!issue) {
        Log::Warning(LogInspector, "A component name could not be checked ({Error})",
                     ErrorCodeName(issue.Error()));
        return false;
    }

    switch (issue.Value()) {
    case ComponentLabelIssue::None:
        return true;
    case ComponentLabelIssue::TooLong:
        error = Text(ComponentNameTooLongText);
        return false;
    case ComponentLabelIssue::Taken:
        error = Text(ComponentNameTakenText);
        return false;
    }

    return false;
}

void ComponentTreeView::CommitName(uint64 key, StringView shown, StringView text,
                                   ui::TextCommitReason reason) noexcept {
    // 취소는 원래 글로 온다. 이름이 빈 컴포넌트는 타입 이름을 보이므로, 바꾸지 않은 글을 이름으로
    // 적지 않는다.
    const uint32 index = model_.FindByKey(key);
    if (reason == ui::TextCommitReason::Cleared || text == shown || index == ComponentTreeNoItem ||
        host_ == nullptr || !host_->CanEdit()) {
        return;
    }

    const ComponentEditTarget target = host_->EditTarget();
    if (target.IsValid()) {
        WarnComponentCommand(ComponentActions::Rename(target, target.document->Revision(),
                                                      model_.Item(index).object, text),
                             "rename a component");
    }
}

ComponentTreeRow* ComponentTreeView::RowFor(uint64 key) const noexcept {
    for (usize index = 0; tree_ && index < tree_->ChildCount(); ++index) {
        auto* row = ui::ElementCast<ComponentTreeRow>(tree_->ChildAt(index));
        if (row != nullptr && row->Key() == key) {
            return row;
        }
    }

    return nullptr;
}

uint64 ComponentTreeView::RowKeyAt(Vec2 window) const noexcept {
    for (usize index = 0; tree_ && index < tree_->ChildCount(); ++index) {
        const auto* row = ui::ElementCast<ComponentTreeRow>(tree_->ChildAt(index));
        if (row != nullptr && row->GetGeometry().Contains(window)) {
            return row->Key();
        }
    }

    return 0;
}

void ComponentTreeView::BeginRename(ObjectHandle component, uint32 user) noexcept {
    const uint32 index = model_.FindByObject(component);
    if (index == ComponentTreeNoItem || !model_.Item(index).renamable || host_ == nullptr ||
        !host_->CanEdit()) {
        return;
    }

    StartPendingRow(component, true, user);
}

void ComponentTreeView::RevealComponent(ObjectHandle component) noexcept {
    if (model_.FindByObject(component) != ComponentTreeNoItem) {
        StartPendingRow(component, false, 0);
    }
}

void ComponentTreeView::StartPendingRow(ObjectHandle component, bool rename, uint32 user) noexcept {
    pendingRename_ = component;
    pendingRenameOpens_ = rename;
    pendingRenameUser_ = user;
    pendingRenameFrames_ = 0;
    if (frameTimer_) {
        return;
    }

    ui::Application* application = ui::Application::Find(*this);
    const SharedPtr<ui::Element> self =
        Parent() ? Parent()->FindChild(this) : SharedPtr<ui::Element>{};
    auto timer = application != nullptr && self
                     ? application->StartFrameTimer(
                           self, Delegate<void(double)>::CreateLambda(
                                     [this](double) noexcept { RunPendingRename(); }))
                     : Result<SharedPtr<ui::UiTimer>>::Failure(ErrorCode::NotReady);
    if (!timer) {
        Log::Warning(LogInspector, "The new component could not be shown ({Error})",
                     ErrorCodeName(timer.Error()));
        pendingRename_.Reset();
        return;
    }

    frameTimer_ = Move(timer.Value());
}

void ComponentTreeView::StopPendingRename() noexcept {
    pendingRename_.Reset();
    // 타이머 콜백 안에서 놓아도 된다(다음 프레임부터 멈춘다).
    frameTimer_.Reset();
}

void ComponentTreeView::RunPendingRename() noexcept {
    const uint32 index =
        pendingRename_ ? model_.FindByObject(*pendingRename_) : ComponentTreeNoItem;
    if (index == ComponentTreeNoItem) {
        StopPendingRename();
        return;
    }

    const uint64 key = model_.Item(index).key;
    if (!tree_->IsRefreshPending()) {
        if (const auto line = tree_->FindIndex(key)) {
            // 목록 밖이면 스크롤한 다음 배치에서 행이 생긴다.
            (void)tree_->ScrollIndexIntoView(line.Value());
            if (!pendingRenameOpens_) {
                StopPendingRename();
                return;
            }
        }

        if (ComponentTreeRow* row = RowFor(key); row != nullptr && row->Editor() != nullptr) {
            const uint32 user = pendingRenameUser_;
            StopPendingRename();
            row->Editor()->EnterEditingMode(user);
            return;
        }
    }

    if (++pendingRenameFrames_ > ComponentRenameMaxFrames) {
        Log::Warning(LogInspector, "Component #{Slot} has no visible row", pendingRename_->slot);
        StopPendingRename();
    }
}

bool ComponentTreeView::CanStep(bool undo) const noexcept {
    const ComponentEditTarget target = host_->EditTarget();
    if (!target.IsValid() || !host_->CanEdit()) {
        return false;
    }

    const TransactionHistory& history = target.document->History();
    return undo ? history.CanUndo().allowed : history.CanRedo().allowed;
}

void ComponentTreeView::Step(bool undo) noexcept {
    const ComponentEditTarget target = host_->EditTarget();
    if (!target.IsValid()) {
        return;
    }

    const CommandHeader header{.document = target.document->Id()};
    WarnComponentCommand(undo ? target.commands->Undo(header) : target.commands->Redo(header),
                         undo ? StringView("undo") : StringView("redo"));
}

ui::MenuAnchor* ComponentTreeView::ContextMenu() const noexcept {
    return contextMenu_.Get();
}

Result<SharedPtr<ui::Element>> ComponentTreeView::MakeContextMenu() noexcept {
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *contextMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    ui::KeyChord undoKey;
    ui::KeyChord redoKey;
    if (commands_) {
        // UE의 차례다(FComponentEditorUtils::FillComponentContextMenuOptions).
        menu.AddCommand(GenericDuplicateCommand, *commands_);
        menu.AddCommand(GenericDeleteCommand, *commands_);
        menu.AddCommand(GenericRenameCommand, *commands_);
        menu.AddSeparator();
        undoKey = CommandShortcut(*commands_, GenericUndoCommand);
        redoKey = CommandShortcut(*commands_, GenericRedoCommand);
    }

    const EditDocument* document = host_->EditTarget().document;
    menu.AddEntry(
        UndoMenuText(document),
        {.execute = Delegate<void()>::CreateLambda([this]() noexcept { Step(true); }),
         .canExecute = Delegate<bool()>::CreateLambda([this]() noexcept { return CanStep(true); })},
        undoKey);
    menu.AddEntry(RedoMenuText(document),
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept { Step(false); }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return CanStep(false); })},
                  redoKey);
    auto panel = menu.MakePanel();
    return panel ? Result<SharedPtr<ui::Element>>::Success(panel.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(panel.Error());
}

bool ComponentTreeView::KeepsKey(const ui::KeyChord& chord) const noexcept {
    if (!commands_ || picked_.IsEmpty()) {
        return false;
    }

    const Guid treeCommands[] = {GenericDuplicateCommand, GenericDeleteCommand,
                                 GenericRenameCommand};
    for (const Guid& id : treeCommands) {
        if (const ui::CommandInfo* info = commands_->Definitions().Find(id)) {
            const ui::CommandChords chords = commands_->Bindings().Chords(*info);
            if (chord == chords.primary || chord == chords.secondary) {
                return true;
            }
        }
    }

    return false;
}

ui::KeyReply ComponentTreeView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 트리 명령이 먼저이고, 받지 않은 키는 레벨 viewport로 간다(37장 STD276 — W·E·R·F 등).
    if (host_ != nullptr && key.input.type == input::InputEventType::KeyDown &&
        ((commands_ && commands_->Process(key.chord, key.input.repeat)) || KeepsKey(key.chord) ||
         host_->ProcessLevelKey(key.chord, key.input.repeat))) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply ComponentTreeView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!contextMenu_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    // 행이 아닌 빈 자리는 메뉴를 열지 않는다(47.6.1절 12).
    const uint64 key = RowKeyAt(event.position);
    if (key == 0) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Up) {
        if (!tree_->IsSelected(key)) {
            PickOnly(key);
        }

        ui::AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            if (auto opened = contextMenu_->OpenAt(inverse.Apply(event.position), event.userId,
                                                   ui::FocusCause::Pointer);
                !opened) {
                Log::Warning(LogInspector, "The component menu could not be opened ({Error})",
                             ErrorCodeName(opened.Error()));
            }
        }
    }

    return {.handled = true};
}

} // namespace rocks::editor
