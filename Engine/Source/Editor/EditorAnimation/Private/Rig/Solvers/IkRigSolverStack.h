#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ActionButton;
class ListView;
class StackPanel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class IkRigEdits;
class IkRigSolverDragOperation;
class IkRigSolverRow;
class IkRigState;
struct IkRigSolverSnapshot;

// Solver Stack 탭의 내용이다(Docs/Design/IkRig 6.10절 — UE SIKRigSolverStack): 솔버를 더하는
// 메뉴와, 푸는 차례로 놓은 솔버의 목록. 고른 솔버는 IkRigSelection과 맞춘다. UI 스레드 전용이다.
//
// 사용 예(창):
//   auto stack = SharedPtr<IkRigSolverStack>::TryMake(allocator, allocator);
//   (void)stack.Value()->Initialize({.state = &state, .edits = &edits, .shaper = shaper});
//   stack.Value()->Update();    // 프레임마다, IkRigState::Update 뒤
//   stack.Value()->Release();   // state와 edits를 놓기 전
//
// 수명: 요소는 탭이 더 쥘 수 있다. Release 뒤에는 목록이 비고 아무 일도 하지 않는다.
class IkRigSolverStack final : public ui::Element, private ui::TableRowSource {
    ROCKS_UI_ELEMENT(IkRigSolverStack, ui::Element)

public:
    struct Args {
        IkRigState* state = nullptr;
        IkRigEdits* edits = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
    };

    explicit IkRigSolverStack(Allocator& allocator) noexcept;
    ~IkRigSolverStack() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당과 글자의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    void Release() noexcept;
    // rig나 고른 것이 바뀌었으면 목록을 맞춘다.
    void Update() noexcept;

    // 고른 솔버를 지우고 그 자리의 다음 것(없으면 앞의 것)을 고른다. Delete와 Backspace다.
    void RemoveSelected() noexcept;

    // ---- 행이 부른다 ----

    bool CanEdit() const noexcept;
    // 지금 목록에 없으면 null이다. 다음 Update까지 유효하다.
    const IkRigSolverSnapshot* FindSolver(uint64 key) const noexcept;
    // 검사가 알린 첫 잘못이다. 없으면 빈 Text다.
    Text ProblemOf(const IkRigSolverSnapshot& solver) const noexcept;
    void SetSolverEnabled(ObjectHandle solver, bool isEnabled) noexcept;
    void RemoveSolver(ObjectHandle solver) noexcept;
    // target의 위나 아래에 놓을 수 있는지다.
    ui::DragOverReply JudgeMove(const ui::DragEvent& event, uint64 target, bool isBelow) noexcept;
    bool DropMove(const ui::DragEvent& event, uint64 target, bool isBelow) noexcept;
    void LeaveDrop(const ui::DragEvent& event) noexcept;

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.shaper;
    }

    ui::ActionButton* AddButton() const noexcept;
    ui::ListView* List() const noexcept;
    // 배치된 행이다. 없으면 null이다.
    IkRigSolverRow* FindRow(ObjectHandle solver) const noexcept;

    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Optional<uint32> FindRootIndex(uint64 key) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

    Result<void> BuildAddButton() noexcept;
    Result<void> BuildList() noexcept;
    Result<void> BuildColumn() noexcept;
    Result<SharedPtr<ui::Element>> MakeAddMenu() noexcept;
    void AddSolver(TypeId type) noexcept;
    // solvers를 지운 뒤에 고를 솔버다. 남는 것이 없으면 null이다.
    ObjectHandle NextAfterRemoving(const Array<ObjectHandle>& solvers) const noexcept;
    // solvers를 지우고 NextAfterRemoving을 고른다.
    void RemoveAndSelect(const Array<ObjectHandle>& solvers) noexcept;
    ui::PointerReply BeginDrag(uint64 key) noexcept;
    Optional<uint32> MoveTarget(const IkRigSolverDragOperation& drag, uint64 target,
                                bool isBelow) const noexcept;
    // 목록에서 고른 것을 state에 적는다.
    void PushSelection() noexcept;
    // state에서 고른 것을 목록에 보인다.
    void PullSelection() noexcept;
    void RefreshRows() noexcept;

    Allocator& allocator_;
    Args args_{};
    SharedPtr<ui::ActionButton> add_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::StackPanel> column_;
    // 마지막으로 맞춘 rig와 고른 것의 번호다.
    uint64 seenRig_ = 0;
    uint64 seenSelection_ = 0;
    // 다음 Update가 보이게 할 새 솔버다.
    ObjectHandle revealed_{};
};

} // namespace rocks::editor
