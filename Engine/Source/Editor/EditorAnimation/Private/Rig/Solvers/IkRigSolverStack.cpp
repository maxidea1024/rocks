#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigSolverStack.h"

#include "../../AssetName.h"
#include "../../EditorAnimationLog.h"
#include "../IkRigEdits.h"
#include "../IkRigIssueTexts.h"
#include "../IkRigState.h"
#include "IkRigSolverDragOperation.h"
#include "IkRigSolverRow.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/ClassPicker/ClassChoices.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRig/IkSolverDefinition.h>
#include <Input/InputTypes.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace ik_rig_solver_stack {

constexpr TextLiteral AddText = Loc("IkRigEditor.SolverStack.Add", "Add New Solver");
constexpr TextLiteral AddToolTip =
    Loc("IkRigEditor.SolverStack.AddToolTip", "Add a new IK solver to the rig.");

constexpr float RowHeight = 26.0f;
constexpr float BarPadding = 3.0f;

// 객체마다 하나뿐이고 차례를 바꿔도 그대로인 번호다.
uint64 KeyOf(ObjectHandle solver) noexcept {
    return (static_cast<uint64>(solver.slot) << 32) | solver.generation;
}

void WarnStack(const Result<void>& done, StringView action) noexcept {
    if (!done) {
        Log::Warning(LogEditorAnimation, "The solver stack could not {Action} ({Error})", action,
                     ErrorCodeName(done.Error()));
    }
}

} // namespace ik_rig_solver_stack

IkRigSolverStack::IkRigSolverStack(Allocator& allocator) noexcept
    : ui::Element(allocator), allocator_(allocator) {
}

IkRigSolverStack::~IkRigSolverStack() noexcept = default;

// ---- 짓기 ----

Result<void> IkRigSolverStack::Initialize(Args&& args) noexcept {
    if (column_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.state == nullptr || args.edits == nullptr || !args.shaper) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    Result<void> ready = BuildAddButton();
    ready = ready ? BuildList() : Move(ready);
    return ready ? BuildColumn() : Move(ready);
}

Result<void> IkRigSolverStack::BuildAddButton() noexcept {
    using namespace ik_rig_solver_stack;
    auto button = SharedPtr<ui::ActionButton>::TryMake(allocator_, allocator_, args_.shaper);
    if (!button) {
        return Result<void>::Failure(button.Error());
    }

    add_ = Move(button.Value());
    Result<void> ready = add_->Initialize(
        {.kind = ui::ActionButtonKind::Positive,
         .text = Text(AddText),
         .makeMenu = ui::MenuAnchor::MenuFactory::CreateRaw(this, &IkRigSolverStack::MakeAddMenu)});
    ready =
        ready ? ui::SetTextToolTip(*add_, allocator_, args_.shaper, Text(AddToolTip)) : Move(ready);
    // 메시가 없으면 더하지 않는다(UE).
    return ready ? add_->BindEnabled(Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return CanEdit() && args_.state->Mesh(); }))
                 : Move(ready);
}

Result<void> IkRigSolverStack::BuildList() noexcept {
    auto list = SharedPtr<ui::ListView>::TryMake(allocator_, allocator_,
                                                 static_cast<ui::TableRowSource&>(*this));
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    list_ = Move(list.Value());
    list_->SetSelectionMode(ui::ListSelectionMode::Multi);
    list_->SetOnSelectionChanged(
        Delegate<void(ui::SelectionCause)>::CreateLambda([this](ui::SelectionCause cause) noexcept {
            if (cause != ui::SelectionCause::Direct) {
                PushSelection();
            }
        }));
    // 이미 고른 것을 다시 누르면 세부 창이 솔버로 돌아온다.
    list_->SetOnItemClicked(
        Delegate<void(uint64)>::CreateLambda([this](uint64) noexcept { PushSelection(); }));
    list_->SetOnRowDragDetected(ui::ListView::RowDragHandler::CreateLambda(
        [this](uint64 key, const ui::PointerEvent&) noexcept { return BeginDrag(key); }));
    return list_->SetRowHeight(ik_rig_solver_stack::RowHeight);
}

Result<void> IkRigSolverStack::BuildColumn() noexcept {
    using namespace ik_rig_solver_stack;
    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator_, allocator_, ui::StackDirection::Vertical);
    if (!column) {
        return Result<void>::Failure(column.Error());
    }

    Result<void> ready = column.Value()->TryAddSlot(add_, {.before = BarPadding,
                                                           .after = BarPadding,
                                                           .crossBefore = BarPadding,
                                                           .alignment = ui::StackAlignment::Start});
    ready =
        ready ? column.Value()->TryAddSlot(list_, {.rule = ui::StackSizeRule::Fill}) : Move(ready);
    ready = ready ? TryAddChild(column.Value()) : Move(ready);
    if (ready) {
        column_ = Move(column.Value());
    }

    return ready;
}

void IkRigSolverStack::Release() noexcept {
    if (args_.state == nullptr) {
        return;
    }

    args_.state = nullptr;
    args_.edits = nullptr;
    if (list_) {
        list_->SetOnSelectionChanged({});
        list_->SetOnItemClicked({});
        list_->SetOnRowDragDetected({});
        list_->Refresh();
    }

    if (add_) {
        add_->DisconnectMenu();
    }
}

// ---- 맞추기 ----

void IkRigSolverStack::Update() noexcept {
    if (args_.state == nullptr || !column_) {
        return;
    }

    if (seenRig_ != args_.state->Revision()) {
        seenRig_ = args_.state->Revision();
        // 같은 솔버의 행은 남는다.
        list_->RefreshItems();
        RefreshRows();
        seenSelection_ = 0;
    }

    if (seenSelection_ != args_.state->Selection().Revision()) {
        PullSelection();
    }

    if (!revealed_.IsNull()) {
        if (const Optional<uint32> index = FindRootIndex(ik_rig_solver_stack::KeyOf(revealed_))) {
            ik_rig_solver_stack::WarnStack(list_->ScrollIndexIntoView(*index), "show a solver");
        }

        revealed_ = {};
    }
}

void IkRigSolverStack::RefreshRows() noexcept {
    for (usize index = 0; index < list_->RowCount(); ++index) {
        auto* const row = ui::ElementCast<IkRigSolverRow>(list_->ChildAt(index));
        // 사라진 솔버의 행은 목록이 다음 배치에 거둔다.
        if (row != nullptr && FindSolver(row->Item().key) != nullptr) {
            ik_rig_solver_stack::WarnStack(row->Bind(row->Item()), "show a solver");
        }
    }
}

void IkRigSolverStack::PushSelection() noexcept {
    if (args_.state == nullptr) {
        return;
    }

    Array<ObjectHandle> picked(allocator_);
    for (const uint64 key : list_->SelectedKeys()) {
        const IkRigSolverSnapshot* const solver = FindSolver(key);
        if (solver != nullptr && !picked.TryPushBack(solver->object)) {
            return;
        }
    }

    ik_rig_solver_stack::WarnStack(args_.state->Selection().SetSolvers(picked.View()),
                                   "select the solvers");
    seenSelection_ = args_.state->Selection().Revision();
}

void IkRigSolverStack::PullSelection() noexcept {
    using namespace ik_rig_solver_stack;
    seenSelection_ = args_.state->Selection().Revision();
    const Span<const ObjectHandle> wanted = args_.state->Selection().Solvers();
    const Span<const uint64> shown = list_->SelectedKeys();
    bool isSame = wanted.Size() == shown.Size();
    for (const ObjectHandle solver : wanted) {
        isSame = isSame && list_->IsSelected(KeyOf(solver));
    }

    if (isSame) {
        return;
    }

    list_->ClearSelection();
    for (const ObjectHandle solver : wanted) {
        WarnStack(list_->SetItemSelection(KeyOf(solver), true), "select a solver");
    }
}

// ---- 편집 ----

bool IkRigSolverStack::CanEdit() const noexcept {
    return args_.state != nullptr && args_.state->CanEdit();
}

Result<SharedPtr<ui::Element>> IkRigSolverStack::MakeAddMenu() noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    if (args_.state == nullptr) {
        return Made::Failure(ErrorCode::NotReady);
    }

    auto context = ui::MenuContext::ForElement(allocator_, *add_, args_.shaper, *add_);
    Array<ClassChoice> choices(allocator_);
    Result<void> read =
        CollectClassChoices(args_.state->Args().packages->Registry().Types(),
                            ObjectTypeIdOf<IkSolverDefinition>(), ClassChoiceFilter(), choices);
    if (!context || !read) {
        return Made::Failure(!context ? context.Error() : read.Error());
    }

    ui::MenuBuilder menu(context.Value(), add_.Get());
    menu.BeginSection(Text(ik_rig_solver_stack::AddText));
    for (const ClassChoice& choice : choices) {
        menu.AddEntry(choice.name.Clone(),
                      {.execute = Delegate<void()>::CreateLambda(
                           [this, type = choice.type]() noexcept { AddSolver(type); }),
                       .toolTip = choice.help.Clone()});
    }

    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

void IkRigSolverStack::AddSolver(TypeId type) noexcept {
    if (args_.edits == nullptr) {
        return;
    }

    // 실패는 IkRigEdits가 알린다.
    if (const auto made = args_.edits->AddSolver(type)) {
        const ObjectHandle solver = made.Value();
        ik_rig_solver_stack::WarnStack(
            args_.state->Selection().SetSolvers(Span<const ObjectHandle>(&solver, 1)),
            "select the new solver");
        revealed_ = solver;
    }
}

void IkRigSolverStack::SetSolverEnabled(ObjectHandle solver, bool isEnabled) noexcept {
    if (args_.edits != nullptr && !args_.edits->SetSolverEnabled(solver, isEnabled)) {
        // 쓰지 못했으면 체크를 되돌린다.
        RefreshRows();
    }
}

ObjectHandle
IkRigSolverStack::NextAfterRemoving(const Array<ObjectHandle>& solvers) const noexcept {
    ObjectHandle before;
    bool isPast = false;
    for (const IkRigSolverSnapshot& solver : args_.state->Snapshot().solvers) {
        if (solvers.Contains(solver.object)) {
            isPast = true;
        } else if (isPast) {
            return solver.object;
        } else {
            before = solver.object;
        }
    }

    return before;
}

void IkRigSolverStack::RemoveAndSelect(const Array<ObjectHandle>& solvers) noexcept {
    // 실패는 IkRigEdits가 알린다.
    const ObjectHandle next = NextAfterRemoving(solvers);
    if (args_.edits->RemoveSolvers(solvers.View())) {
        ik_rig_solver_stack::WarnStack(args_.state->Selection().SetSolvers(
                                           Span<const ObjectHandle>(&next, next.IsNull() ? 0 : 1)),
                                       "select the next solver");
    }
}

void IkRigSolverStack::RemoveSolver(ObjectHandle solver) noexcept {
    if (args_.edits == nullptr) {
        return;
    }

    // 고르지 않은 줄을 지우면 고른 것은 그대로다.
    const Span<const ObjectHandle> selected = args_.state->Selection().Solvers();
    if (selected.Size() != 1 || !(selected[0] == solver)) {
        (void)args_.edits->RemoveSolvers(Span<const ObjectHandle>(&solver, 1));
        return;
    }

    RemoveSelected();
}

void IkRigSolverStack::RemoveSelected() noexcept {
    if (!CanEdit() || args_.state->Selection().Solvers().IsEmpty()) {
        return;
    }

    // 지우는 동안 고른 것이 바뀌지 않게 복사한다.
    Array<ObjectHandle> removed(allocator_);
    if (auto copied = removed.TryAppend(args_.state->Selection().Solvers()); !copied) {
        ik_rig_solver_stack::WarnStack(copied, "remove the solvers");
        return;
    }

    RemoveAndSelect(removed);
}

ui::KeyReply IkRigSolverStack::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    const bool isRemove =
        key.input.key == input::Key::Delete || key.input.key == input::Key::Backspace;
    if (isRemove && key.input.type == input::InputEventType::KeyDown && args_.state != nullptr &&
        !args_.state->Selection().Solvers().IsEmpty()) {
        RemoveSelected();
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

// ---- 차례 바꾸기 ----

ui::PointerReply IkRigSolverStack::BeginDrag(uint64 key) noexcept {
    const IkRigSolverSnapshot* const solver = FindSolver(key);
    // 하나만 옮긴다(UE).
    if (solver == nullptr || !CanEdit() || list_->SelectedKeys().Size() != 1) {
        return {};
    }

    auto drag = SharedPtr<IkRigSolverDragOperation>::TryMake(
        allocator_, args_.shaper, args_.state->Args().rig, solver->object);
    if (!drag) {
        ik_rig_solver_stack::WarnStack(Result<void>::Failure(drag.Error()), "drag a solver");
        return {};
    }

    drag.Value()->SetLabel(solver->title.Clone());
    return ui::PointerReply{.handled = true, .beginDrag = drag.Value()};
}

Optional<uint32> IkRigSolverStack::MoveTarget(const IkRigSolverDragOperation& drag, uint64 target,
                                              bool isBelow) const noexcept {
    const IkRigSolverSnapshot* const beside = FindSolver(target);
    if (beside == nullptr || !CanEdit() || !(drag.Rig() == args_.state->Args().rig)) {
        return {};
    }

    // 빈 칸이 있어도 맞게 에셋의 번호로 센다.
    const Array<ObjectHandle>& slots = args_.state->Snapshot().solverSlots;
    const usize from = slots.Find(drag.Solver());
    if (from >= slots.Size()) {
        return {};
    }

    // 끼울 자리다. 자기를 빼면 뒤의 자리는 하나씩 당겨진다.
    const usize slot = slots.Find(beside->object) + (isBelow ? 1 : 0);
    const usize to = slot > from ? slot - 1 : slot;
    return to != from ? Optional<uint32>(static_cast<uint32>(to)) : Optional<uint32>();
}

ui::DragOverReply IkRigSolverStack::JudgeMove(const ui::DragEvent& event, uint64 target,
                                              bool isBelow) noexcept {
    auto* const drag = ui::DragOperationCast<IkRigSolverDragOperation>(event.operation.Get());
    if (drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    const ui::DragOverReply verdict = MoveTarget(*drag, target, isBelow)
                                          ? ui::DragOverReply::Accept
                                          : ui::DragOverReply::Unhandled;
    drag->SetVerdict(verdict);
    return verdict;
}

bool IkRigSolverStack::DropMove(const ui::DragEvent& event, uint64 target, bool isBelow) noexcept {
    const auto* const drag = ui::DragOperationCast<IkRigSolverDragOperation>(event.operation.Get());
    const Optional<uint32> to =
        drag != nullptr ? MoveTarget(*drag, target, isBelow) : Optional<uint32>();
    return to && args_.edits->MoveSolver(drag->Solver(), *to).IsOk();
}

void IkRigSolverStack::LeaveDrop(const ui::DragEvent& event) noexcept {
    if (auto* const drag = ui::DragOperationCast<IkRigSolverDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

// ---- 행 ----

const IkRigSolverSnapshot* IkRigSolverStack::FindSolver(uint64 key) const noexcept {
    const Optional<uint32> index = FindRootIndex(key);
    return index ? &args_.state->Snapshot().solvers[*index] : nullptr;
}

Text IkRigSolverStack::ProblemOf(const IkRigSolverSnapshot& solver) const noexcept {
    const usize slot = args_.state->Snapshot().solverSlots.Find(solver.object);
    for (const IkRigIssue& issue : args_.state->Issues()) {
        if (issue.solver == slot) {
            return IkRigIssueText(issue.kind);
        }
    }

    for (const IkRigBindIssue& issue : args_.state->BindIssues()) {
        if (issue.solver == slot) {
            return IkRigProblemText(IkBindIssueText(issue.issue),
                                    ReadNameText(*args_.state->Args().packages, issue.name));
        }
    }

    return Text();
}

uint32 IkRigSolverStack::RootCount() const noexcept {
    return args_.state != nullptr ? static_cast<uint32>(args_.state->Snapshot().solvers.Size()) : 0;
}

uint64 IkRigSolverStack::RootKey(uint32 index) const noexcept {
    return ik_rig_solver_stack::KeyOf(args_.state->Snapshot().solvers[index].object);
}

Optional<uint32> IkRigSolverStack::FindRootIndex(uint64 key) const noexcept {
    for (uint32 index = 0; index < RootCount(); ++index) {
        if (RootKey(index) == key) {
            return index;
        }
    }

    return {};
}

Result<SharedPtr<ui::Element>> IkRigSolverStack::CreateRow(Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto row = SharedPtr<IkRigSolverRow>::TryMake(allocator, allocator, *this);
    if (!row) {
        return Made::Failure(row.Error());
    }

    const Result<void> ready = row.Value()->Initialize();
    return ready ? Made::Success(Move(row.Value())) : Made::Failure(ready.Error());
}

Result<void> IkRigSolverStack::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return static_cast<IkRigSolverRow&>(row).Bind(item);
}

IkRigSolverRow* IkRigSolverStack::FindRow(ObjectHandle solver) const noexcept {
    for (usize index = 0; list_ && index < list_->RowCount(); ++index) {
        auto* const row = ui::ElementCast<IkRigSolverRow>(list_->ChildAt(index));
        if (row != nullptr && row->Solver() == solver) {
            return row;
        }
    }

    return nullptr;
}

ui::ActionButton* IkRigSolverStack::AddButton() const noexcept {
    return add_.Get();
}

ui::ListView* IkRigSolverStack::List() const noexcept {
    return list_.Get();
}

// ---- 배치 ----

Vec2 IkRigSolverStack::ComputeDesiredSize(float) const noexcept {
    return column_ ? column_->GetDesiredSize() : Vec2{};
}

Result<void> IkRigSolverStack::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    return column_ ? column_->ArrangeIfNeeded(
                         geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}))
                   : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
