#include "OutlinerView.h"

#include "OutlinerMenus.h"
#include "OutlinerRow.h"
#include "OutlinerViewWarnings.h"

#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiFramework/Lists/TreeView.h>
#include <LevelEditor/LevelEditorIds.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Outliner 본체의 편집 부분이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md 24.5절 세부 11):
// 선택 동기, 이름 바꾸기·지우기, 문맥 메뉴(Undo·Redo), 키·오른쪽 버튼.
namespace rocks::editor {

namespace {

// 이름 편집 오류다(UE FActorTreeItem::ValidateLabel — 24.5절 세부 11).
constexpr TextLiteral EmptyNameText = Loc("Outliner.Rename.Empty", "The name cannot be empty");
constexpr TextLiteral LongNameText = Loc("Outliner.Rename.TooLong", "The name is too long");

// 문맥 메뉴 글이다(Undo·Redo는 셸 Edit 메뉴와 같다).
constexpr TextLiteral RenameText = Loc("Outliner.Menu.Rename", "Rename");
constexpr TextLiteral DeleteText = Loc("Outliner.Menu.Delete", "Delete");
constexpr TextLiteral UndoText = Loc("Outliner.Menu.Undo", "Undo");
constexpr TextLiteral UndoTitleText = Loc("Outliner.Menu.UndoTitle", "Undo {Title}");
constexpr TextLiteral RedoText = Loc("Outliner.Menu.Redo", "Redo");
constexpr TextLiteral RedoTitleText = Loc("Outliner.Menu.RedoTitle", "Redo {Title}");

// 기록부 다음 제목이 있으면 "Undo <제목>", 없으면 "Undo"다(셸 메뉴와 같다).
Text OutlinerStepText(const TextLiteral& plain, const TextLiteral& titled,
                      StringView title) noexcept {
    if (title.IsEmpty()) {
        return plain;
    }

    return Text::Format(titled, {{"Title", Text::FromValue(title)}});
}

} // namespace

OutlinerEditTarget OutlinerView::Target() const noexcept {
    WorldDocument* document = session_.Document();
    return OutlinerEditTarget{.allocator = &allocator_,
                              .world = session_.GetWorld(),
                              .document = document,
                              .commands = document != nullptr ? &session_.Commands() : nullptr,
                              .structure =
                                  document != nullptr ? &session_.StructureCommands() : nullptr};
}

bool OutlinerView::SelectedActors(Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    if (!tree_) {
        return true;
    }

    for (const uint64 key : tree_->SelectedKeys()) {
        const uint32 index = model_.FindByKey(key);
        if (index != OutlinerNoItem && !out.TryPushBack(model_.Item(index).actor)) {
            Log::Warning(LogLevelEditor, "The Outliner selection could not be listed");
            return false;
        }
    }

    return true;
}

bool OutlinerView::DocumentSelectionKeys(Array<uint64>& out) const noexcept {
    out.Clear();
    if (document_ == nullptr || !tree_) {
        return true;
    }

    for (const ObjectHandle actor : document_->Selection().Elements()) {
        const uint32 index = model_.FindByActor(actor);
        if (index == OutlinerNoItem) {
            continue;
        }

        // 접힌 부모 아래·검색 밖은 트리에 보일 행이 없다 — 표시하지 않는다(세부 11).
        const uint64 key = model_.Item(index).key;
        if (!tree_->FindIndex(key)) {
            continue;
        }

        if (!out.TryPushBack(key)) {
            Log::Warning(LogLevelEditor, "The Outliner could not list the level selection");
            return false;
        }
    }

    return true;
}

void OutlinerView::OnTreeSelectionChanged() noexcept {
    if (syncingSelection_) {
        return;
    }

    UpdateFooter();
    if (document_ == nullptr || !session_.IsOpen()) {
        return;
    }

    Array<ObjectHandle> actors(allocator_);
    if (!SelectedActors(actors)) {
        SyncTreeSelection();
        return;
    }

    const CommandResult result = OutlinerActions::Select(Target(), actors.View());
    if (result.status != CommandStatus::Success) {
        WarnOutlinerCommand(result, "select the actors");
        SyncTreeSelection();
    }
}

void OutlinerView::SyncTreeSelection() noexcept {
    if (!tree_) {
        return;
    }

    Array<uint64> wanted(allocator_);
    if (!DocumentSelectionKeys(wanted)) {
        return;
    }

    bool same = wanted.Size() == tree_->SelectedKeys().Size();
    for (usize i = 0; same && i < wanted.Size(); ++i) {
        same = tree_->IsSelected(wanted[i]);
    }

    if (same) {
        return;
    }

    syncingSelection_ = true;
    tree_->ClearSelection();
    for (const uint64 key : wanted) {
        WarnOutlinerFailure(tree_->SetItemSelection(key, true), "show a selected actor");
    }

    syncingSelection_ = false;
    UpdateFooter();
}

void OutlinerView::RevealKey(uint64 key) noexcept {
    if (!tree_) {
        return;
    }

    // 거른 목록에 없거나 접힌 부모 아래면 보일 행이 없다 — 실패가 아니다.
    if (auto found = tree_->FindIndex(key)) {
        WarnOutlinerFailure(tree_->ScrollIndexIntoView(found.Value()), "scroll to an actor");
    }
}

OutlinerRow* OutlinerView::RowFor(uint64 key) const noexcept {
    if (!tree_) {
        return nullptr;
    }

    for (usize i = 0; i < tree_->ChildCount(); ++i) {
        auto* row = ui::ElementCast<OutlinerRow>(tree_->ChildAt(i));
        if (row != nullptr && row->Key() == key) {
            return row;
        }
    }

    return nullptr;
}

uint64 OutlinerView::RowKeyAt(Vec2 window) const noexcept {
    if (!tree_) {
        return OutlinerNoItem;
    }

    for (usize i = 0; i < tree_->ChildCount(); ++i) {
        auto* row = ui::ElementCast<OutlinerRow>(tree_->ChildAt(i));
        if (row != nullptr && row->GetGeometry().Contains(window)) {
            return row->Key();
        }
    }

    return OutlinerNoItem;
}

bool OutlinerView::ValidateName(StringView text, Text& error) noexcept {
    switch (OutlinerActions::ValidateLabel(text)) {
    case OutlinerLabelIssue::None:
        return true;
    case OutlinerLabelIssue::Empty:
        error = EmptyNameText;
        return false;
    case OutlinerLabelIssue::TooLong:
        error = LongNameText;
        return false;
    }

    return false;
}

void OutlinerView::CommitRename(uint64 key, StringView text, ui::TextCommitReason reason) noexcept {
    // 취소(Esc·검사 실패)는 원래 이름으로 온다 — 바꿀 것이 없다.
    if (reason == ui::TextCommitReason::Cleared) {
        return;
    }

    const uint32 index = model_.FindByKey(key);
    WorldDocument* document = session_.Document();
    if (index == OutlinerNoItem || document == nullptr) {
        return;
    }

    const CommandResult result =
        OutlinerActions::Rename(Target(), document->Revision(), model_.Item(index).actor, text);
    if (result.status != CommandStatus::Success) {
        // 행이 입력한 글을 보이고 있다 — 다시 만들어 모델 이름으로 되돌린다.
        WarnOutlinerCommand(result, "rename the actor");
        ScheduleRebuild(false);
        return;
    }

    // 정렬 규칙대로 다시 놓인 항목이 보이게 한다(다시 만들기 뒤 — 같은 프레임 타이머).
    pendingReveal_ = key;
    ScheduleRebuild(false);
}

void OutlinerView::BeginRename(uint32 user, bool deferred) noexcept {
    if (!tree_ || tree_->SelectedKeys().Size() != 1) {
        return;
    }

    const uint64 key = tree_->SelectedKeys()[0];
    if (model_.FindByKey(key) == OutlinerNoItem) {
        return;
    }

    RevealKey(key);
    OutlinerRow* row = deferred ? nullptr : RowFor(key);
    if (row != nullptr) {
        row->Label()->EnterEditingMode(user);
        return;
    }

    // 메뉴가 닫혀 초점이 돌아온 뒤·스크롤로 행이 생긴 뒤에 연다.
    pendingRename_ = key;
    pendingRenameUser_ = user;
    pendingRenameFrames_ = 0;
    if (auto started = StartFrameWork(); !started) {
        WarnOutlinerFailure(started, "defer the rename");
        pendingRename_.Reset();
    }
}

void OutlinerView::DeleteSelection() noexcept {
    WorldDocument* document = session_.Document();
    Array<ObjectHandle> actors(allocator_);
    if (document == nullptr || !SelectedActors(actors) || actors.IsEmpty()) {
        return;
    }

    WarnOutlinerCommand(OutlinerActions::Delete(Target(), document->Revision(), actors.View()),
                        "delete the actors");
}

Result<void> OutlinerView::OpenContextMenu(Vec2 local, uint32 user) noexcept {
    if (!contextMenu_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    menuUser_ = user;
    return contextMenu_->OpenAt(local, user, ui::FocusCause::Pointer);
}

bool OutlinerView::CanStep(bool undo) const noexcept {
    const WorldDocument* document = session_.Document();
    if (document == nullptr) {
        return false;
    }

    return undo ? document->History().CanUndo().allowed : document->History().CanRedo().allowed;
}

void OutlinerView::Step(bool undo) noexcept {
    WorldDocument* document = session_.Document();
    if (document == nullptr) {
        return;
    }

    const CommandHeader header{.requestId = ++requestId_, .document = document->Id()};
    WarnOutlinerCommand(undo ? session_.Commands().Undo(header) : session_.Commands().Redo(header),
                        undo ? StringView("undo") : StringView("redo"));
}

Result<SharedPtr<ui::Element>> OutlinerView::MakeContextMenu() noexcept {
    if (menus_ == nullptr) {
        Log::Warning(LogLevelEditor, "The Outliner context menu needs the shell menu registry");
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *contextMenu_);
    if (!context) {
        return Result<SharedPtr<ui::Element>>::Failure(context.Error());
    }

    // 등록부의 Outliner 문맥 메뉴를 이 본체를 문맥 객체로 채운다(25장 STD82).
    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    MenuFillContext fill;
    Result<void> filled = fill.Add(*this);
    if (filled) {
        filled = menus_->Fill(OutlinerContextMenuName, menu, fill);
    }

    if (!filled) {
        Log::Warning(LogLevelEditor, "The Outliner context menu could not be filled ({Error})",
                     ErrorCodeName(filled.Error()));
        return Result<SharedPtr<ui::Element>>::Failure(filled.Error());
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<ui::Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(panel.Value());
}

void OutlinerView::FillMenuSection(OutlinerMenuSection section, ui::MenuBuilder& menu) noexcept {
    OutlinerView* self = this;
    if (section == OutlinerMenuSection::ActorEdit) {
        const uint32 user = menuUser_;
        menu.AddEntry(RenameText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self, user]() noexcept { self->BeginRename(user, true); }),
                       .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                           return self->tree_ && self->tree_->SelectedKeys().Size() == 1;
                       })},
                      ui::KeyChord{input::Key::F2});
        menu.AddEntry(DeleteText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [self]() noexcept { self->DeleteSelection(); }),
                       .canExecute = Delegate<bool()>::CreateLambda([self]() noexcept {
                           return self->tree_ && !self->tree_->SelectedKeys().IsEmpty();
                       })},
                      ui::KeyChord{input::Key::Delete});
        return;
    }

    const WorldDocument* document = session_.Document();
    const StringView undoTitle = document != nullptr ? document->History().NextUndoTitle() : "";
    const StringView redoTitle = document != nullptr ? document->History().NextRedoTitle() : "";
    menu.AddEntry(
        OutlinerStepText(UndoText, UndoTitleText, undoTitle),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Step(true); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanStep(true); })});
    menu.AddEntry(
        OutlinerStepText(RedoText, RedoTitleText, redoTitle),
        {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Step(false); }),
         .canExecute =
             Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanStep(false); })});
}

ui::KeyReply OutlinerView::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyDown && session_.IsOpen()) {
        if (key.input.key == input::Key::F2) {
            BeginRename(key.user, false);
            return ui::KeyReply::Handled();
        }

        if (key.input.key == input::Key::Delete) {
            DeleteSelection();
            return ui::KeyReply::Handled();
        }
    }

    return Element::OnKeyEvent(key);
}

ui::PointerReply OutlinerView::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    // 문맥 메뉴는 트리 영역(행·빈 자리)에서만 연다 — 검색 줄·열 머리는 제 메뉴가 있다(UE
    // SSceneOutliner OnContextMenuOpening이 트리에 걸린다).
    if (!tree_ || !session_.IsOpen() || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up) ||
        !tree_->GetGeometry().Contains(event.position)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Up) {
        // 누른 행이 선택돼 있지 않으면 그것만 고른다(UE 오른쪽 누름 선택 — 문서 선택도 바뀐다).
        const uint64 key = RowKeyAt(event.position);
        if (key != OutlinerNoItem && !tree_->IsSelected(key)) {
            tree_->ClearSelection();
            WarnOutlinerFailure(tree_->SetItemSelection(key, true), "select the pressed actor");
        }

        ui::AffineTransform2D inverse;
        if (GetGeometry().render.TryInverse(inverse)) {
            WarnOutlinerFailure(OpenContextMenu(inverse.Apply(event.position), event.userId),
                                "open the context menu");
        }
    }

    return {.handled = true};
}

} // namespace rocks::editor
