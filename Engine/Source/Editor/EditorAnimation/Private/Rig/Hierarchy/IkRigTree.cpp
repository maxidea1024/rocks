#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigTree.h"

#include "../../AssetName.h"
#include "../../EditorAnimationLog.h"
#include "../IkRigEdits.h"
#include "../IkRigSnapshot.h"
#include "../IkRigState.h"
#include "IkRigGoalDragOperation.h"
#include "IkRigHierarchyCommands.h"
#include "IkRigTreeRow.h"
#include "IkRigTreeSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonModel.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::editor {

namespace ik_rig_tree {

constexpr TextLiteral ElementText = Loc("IkRigEditor.Hierarchy.Element", "Rig Element");
constexpr TextLiteral ChainText = Loc("IkRigEditor.Hierarchy.Chain", "Retarget Chain");
// UE가 적은 두 열의 비율이다.
constexpr float ElementWeight = 0.7f;
constexpr float ChainWeight = 0.3f;

void WarnTree(const Result<void>& done, StringView action) noexcept {
    if (!done) {
        Log::Warning(LogEditorAnimation, "The IK rig hierarchy could not {Action} ({Error})",
                     action, ErrorCodeName(done.Error()));
    }
}

} // namespace ik_rig_tree

IkRigTree::IkRigTree(Allocator& allocator) noexcept
    : SkeletonTreeView(allocator), allocator_(allocator),
      rename_(PendingRowRename::FindEditor::CreateLambda([this](uint32) noexcept {
          const Optional<SkeletonItemRef> goal =
              Rig().RefOf({.kind = IkRigItemKind::Goal, .name = renaming_});
          const IkRigTreeRow* const row = goal ? FindRigRow(Rig().Model().Find(*goal)) : nullptr;
          return row != nullptr ? row->Editor() : nullptr;
      })) {
}

IkRigTree::~IkRigTree() noexcept {
    Disconnect();
    if (ui::TreeView* const list = List()) {
        list->SetOnItemDoubleClicked({});
        list->SetOnRowDragDetected({});
    }
}

Result<void> IkRigTree::Start(StartArgs&& args) noexcept {
    if (List() != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.state == nullptr || args.edits == nullptr || !args.source || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    start_ = Move(args);
    if (auto ready = Initialize({.source = start_.source,
                                 .shaper = start_.shaper,
                                 .platform = start_.platform,
                                 .nameText = Text(ik_rig_tree::ElementText),
                                 .nameWeight = ik_rig_tree::ElementWeight});
        !ready) {
        return ready;
    }

    List()->SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateRaw(this, &IkRigTree::ToggleExpansion));
    List()->SetOnRowDragDetected(ui::ListView::RowDragHandler::CreateLambda(
        [this](uint64 key, const ui::PointerEvent&) noexcept { return BeginDrag(key); }));
    return Result<void>::Success();
}

void IkRigTree::Disconnect() noexcept {
    SkeletonTreeView::Disconnect();
    if (List() != nullptr) {
        rename_.Cancel();
        CancelEditing();
    }
}

void IkRigTree::Release() noexcept {
    Disconnect();
    if (start_.source) {
        start_.source->Release();
    }

    start_.state = nullptr;
    start_.edits = nullptr;
    start_.commands.Reset();
    start_.clearSearch.Unbind();
}

// ---- 맞추기 ----

void IkRigTree::Update() noexcept {
    if (State() == nullptr || List() == nullptr) {
        return;
    }

    const uint64 items = Rig().ItemsRevision();
    const bool isRigNew = Rig().Update();
    const ObjectHandle solver = ShownSolver();
    if (!isRigNew && solver == shownSolver_) {
        return;
    }

    shownSolver_ = solver;
    // 행이 그대로여도 솔버가 움직이는 본은 달라질 수 있다.
    if (items == Rig().ItemsRevision() && shown_.hidesUnaffectedBones && isRigNew) {
        RefreshFilter();
    }

    RebindRows();
}

void IkRigTree::RebindRows() noexcept {
    if (List()->IsRefreshPending()) {
        return;
    }

    // 실패는 Bind가 Warning으로 남긴다.
    ForEachRow([](IkRigTreeRow& row) noexcept { (void)row.Bind(row.Item()); });
}

ObjectHandle IkRigTree::ShownSolver() const noexcept {
    const Span<const ObjectHandle> solvers =
        State() != nullptr ? State()->Selection().Solvers() : Span<const ObjectHandle>();
    return solvers.IsEmpty() ? ObjectHandle{} : solvers[0];
}

bool IkRigTree::CanEdit() const noexcept {
    return State() != nullptr && State()->CanEdit();
}

// ---- 열과 행 ----

Result<void> IkRigTree::AddColumns(ui::HeaderRow& row) noexcept {
    const auto added = row.AddColumn({.id = "RetargetChain",
                                      .label = Text(ik_rig_tree::ChainText),
                                      .width = ik_rig_tree::ChainWeight,
                                      .sortable = false});
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<SharedPtr<SkeletonTreeRowView>> IkRigTree::MakeRow(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<SkeletonTreeRowView>>;
    auto row = SharedPtr<IkRigTreeRow>::TryMake(allocator, allocator, *this);
    return row ? Made::Success(Move(row.Value())) : Made::Failure(row.Error());
}

IkRigTreeRow* IkRigTree::FindRigRow(uint32 item) const noexcept {
    return ui::ElementCast<IkRigTreeRow>(SkeletonTreeView::FindRow(item));
}

template <class Fn>
void IkRigTree::ForEachRow(Fn&& fn) const noexcept {
    for (usize index = 0; List() != nullptr && index < List()->RowCount(); ++index) {
        if (auto* const row = ui::ElementCast<IkRigTreeRow>(List()->ChildAt(index))) {
            fn(*row);
        }
    }
}

void IkRigTree::FillContextMenu(ui::MenuBuilder& menu) noexcept {
    if (start_.commands) {
        start_.commands->FillMenu(menu);
    }
}

bool IkRigTree::HasContextMenu() const noexcept {
    return start_.commands.Get() != nullptr;
}

void IkRigTree::PrepareRows() noexcept {
    // 고치던 목표가 없어졌을 수도 있으므로 먼저 버린다.
    CancelEditing();
}

void IkRigTree::ToggleExpansion(uint64 key) noexcept {
    ik_rig_tree::WarnTree(List()->SetExpandedRecursive(key, !List()->IsExpanded(key)),
                          "expand its rows");
}

// ---- 거르기 ----

void IkRigTree::SetTreeFilter(const IkRigTreeFilter& filter) noexcept {
    if (filter == shown_) {
        return;
    }

    shown_ = filter;
    if (State() != nullptr) {
        RefreshFilter();
    }
}

bool IkRigTree::IsItemHidden(uint32 item) const noexcept {
    const Optional<IkRigItem> rig = Rig().ItemAt(item);
    if (!rig) {
        return false;
    }

    const IkRigTreeKinds kinds = shown_.kinds;
    switch (rig->kind) {
    case IkRigItemKind::Bone:
        return kinds == IkRigTreeKinds::Goals || kinds == IkRigTreeKinds::BoneSettings ||
               (shown_.hidesUnaffectedBones && !Rig().Facts().IsConnected(*rig));
    case IkRigItemKind::BoneSettings:
        return kinds == IkRigTreeKinds::Bones || kinds == IkRigTreeKinds::Goals;
    case IkRigItemKind::Goal:
    case IkRigItemKind::GoalSettings:
        break;
    }

    return kinds == IkRigTreeKinds::Bones || kinds == IkRigTreeKinds::BoneSettings;
}

bool IkRigTree::Matches(Name name, StringView text) const noexcept {
    return ReadNameText(*State()->Args().packages, name).SourcePattern().Contains(text);
}

bool IkRigTree::IsItemFound(uint32 item, StringView text) const noexcept {
    const Optional<IkRigItem> rig = State() != nullptr ? Rig().ItemAt(item) : Optional<IkRigItem>();
    if (!rig) {
        return false;
    }

    if (Matches(rig->name, text)) {
        return true;
    }

    // 목표는 붙은 본의 이름으로도 찾는다.
    const IkRigSnapshot& snapshot = State()->Snapshot();
    const bool isGoal =
        rig->kind == IkRigItemKind::Goal || rig->kind == IkRigItemKind::GoalSettings;
    const usize goal = isGoal ? snapshot.goals.Find(rig->name) : snapshot.goals.Size();
    return goal < snapshot.goals.Size() && Matches(snapshot.goalBones[goal], text);
}

// ---- 이름 바꾸기 ----

void IkRigTree::BeginRename(Name goal, uint32 user) noexcept {
    const Optional<SkeletonItemRef> ref =
        CanEdit() ? Rig().RefOf({.kind = IkRigItemKind::Goal, .name = goal})
                  : Optional<SkeletonItemRef>();
    if (!ref) {
        return;
    }

    if (!Filter().IsVisible(Rig().Model().Find(*ref)) && IsSearching()) {
        ik_rig_tree::WarnTree(SetSearchText({}), "clear its search text");
        start_.clearSearch.ExecuteIfBound();
    }

    if (!Filter().IsVisible(Rig().Model().Find(*ref))) {
        SetTreeFilter({});
    }

    const uint32 item = Rig().Model().Find(*ref);
    RevealItem(item);
    renaming_ = goal;
    rename_.Begin(SharedList(), item, user);
}

bool IkRigTree::IsEditingName() const noexcept {
    bool isEditing = false;
    ForEachRow([&isEditing](IkRigTreeRow& row) noexcept {
        isEditing = isEditing || (row.Editor() != nullptr && row.Editor()->IsInEditMode());
    });
    return isEditing;
}

void IkRigTree::CancelEditing() noexcept {
    ForEachRow([](IkRigTreeRow& row) noexcept { row.CancelEditing(); });
}

ui::KeyReply IkRigTree::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 이름을 치는 동안의 키는 글의 것이다.
    if (!IsEditingName() && start_.commands && start_.commands->ProcessKey(key)) {
        return ui::KeyReply::Handled();
    }

    return SkeletonTreeView::OnKeyEvent(key);
}

// ---- 끌기 ----

ui::PointerReply IkRigTree::BeginDrag(uint64 key) noexcept {
    const Optional<IkRigItem> item = Rig().ItemAt(Keys().ItemOf(key));
    // 목표 하나만 옮긴다(UE).
    if (!item || item->kind != IkRigItemKind::Goal || !CanEdit() ||
        State()->Selection().Items().Size() != 1) {
        return {};
    }

    auto drag = SharedPtr<IkRigGoalDragOperation>::TryMake(allocator_, start_.shaper,
                                                           State()->Args().rig, item->name);
    if (!drag) {
        ik_rig_tree::WarnTree(Result<void>::Failure(drag.Error()), "drag a goal");
        return {};
    }

    drag.Value()->SetLabel(ReadNameText(*State()->Args().packages, item->name));
    return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
}

ui::DragOverReply IkRigTree::DragOverRow(uint64 key, const ui::DragEvent& event) noexcept {
    auto* const drag = ui::DragOperationCast<IkRigGoalDragOperation>(event.operation.Get());
    if (drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    const Optional<IkRigItem> item = Rig().ItemAt(Keys().ItemOf(key));
    const bool canDrop = item && item->kind == IkRigItemKind::Bone && CanEdit() &&
                         drag->Rig() == State()->Args().rig;
    const ui::DragOverReply verdict =
        canDrop ? ui::DragOverReply::Accept : ui::DragOverReply::Unhandled;
    drag->SetVerdict(verdict);
    return verdict;
}

bool IkRigTree::DropOnRow(uint64 key, const ui::DragEvent& event) noexcept {
    if (DragOverRow(key, event) != ui::DragOverReply::Accept) {
        return false;
    }

    const auto* const drag = ui::DragOperationCast<IkRigGoalDragOperation>(event.operation.Get());
    // 실패는 편집이 알린다.
    (void)Edits()->SetGoalBone(drag->Goal(), Rig().ItemAt(Keys().ItemOf(key))->name);
    return true;
}

void IkRigTree::LeaveRow(const ui::DragEvent& event) noexcept {
    if (auto* const drag = ui::DragOperationCast<IkRigGoalDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
