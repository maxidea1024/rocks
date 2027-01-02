#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Rig/Solvers/IkRigSolverDragOperation.h"
#include "../Private/Rig/Solvers/IkRigSolverRow.h"
#include "../Private/Rig/Solvers/IkRigSolverStack.h"
#include "IkRigListsTestBench.h"

#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Lists/ListView.h>

#include <Base/InitializerList.h>

// Solver Stack 탭의 시험이다(Docs/Design/IkRig 6.10절).
namespace ik_rig_solver_stack_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::ik_rig_lists_test_support;

namespace {

constexpr StringView AddMenu = "Full Body IK";

struct StackBench : RigListsBench {
    StackBench() noexcept {
        auto made = SharedPtr<IkRigSolverStack>::TryMake(screen.allocator, screen.allocator);
        ready = ready && made &&
                made.Value()->Initialize(
                    {.state = &state, .edits = &rigEdits, .shaper = screen.MakeShaper()});
        if (ready) {
            stack = made.Value();
            ready = screen.SetRoot(stack) && Frame();
        }
    }

    ~StackBench() noexcept {
        if (stack) {
            stack->Release();
        }

        state.Release();
    }

    bool Frame() noexcept {
        UpdateState();
        stack->Update();
        return screen.Paint();
    }

    // 이 차례로 솔버 셋을 더한다.
    bool AddThree() noexcept {
        first = rig.AddSolver<FullBodyIkSolverDefinition>();
        second = rig.AddSolver<LimbIkSolverDefinition>();
        third = rig.AddSolver<LimbIkSolverDefinition>();
        return Frame() && stack->FindRow(third) != nullptr;
    }

    bool Select(Span<const ObjectHandle> solvers) noexcept {
        return state.Selection().SetSolvers(solvers) && Frame();
    }

    bool IsOnlySelected(ObjectHandle solver) noexcept {
        return state.Selection().Solvers().Size() == 1 &&
               state.Selection().IsSolverSelected(solver);
    }

    bool IsStack(Span<const ObjectHandle> expected) noexcept {
        const Array<ObjectHandle>& slots = state.Snapshot().solverSlots;
        bool isSame = slots.Size() == expected.Size();
        for (usize index = 0; isSame && index < slots.Size(); ++index) {
            isSame = slots[index] == expected[index];
        }

        return isSame;
    }

    // solver의 행 위쪽이나 아래쪽이다.
    Vec2 Edge(ObjectHandle solver, bool isBelow) noexcept {
        const IkRigSolverRow* const row = stack->FindRow(solver);
        CHECK(row != nullptr);
        if (row == nullptr) {
            return {};
        }

        const ui::Geometry& shown = row->GetGeometry();
        return shown.render.Apply({shown.size.x * 0.5f, shown.size.y * (isBelow ? 0.9f : 0.1f)});
    }

    // solver의 행을 끌어 target의 위나 아래에 놓는다.
    bool DragTo(ObjectHandle solver, ObjectHandle target, bool isBelow) noexcept {
        const Vec2 from = Edge(solver, false);
        const Vec2 to = Edge(target, isBelow);
        return screen.Down(from) && screen.MoveTo(from + Vec2{0, 8}) && screen.MoveTo(to) &&
               screen.Up(to) && Frame();
    }

    SharedPtr<IkRigSolverStack> stack;
    ObjectHandle first;
    ObjectHandle second;
    ObjectHandle third;
};

} // namespace

TEST(EditorAnimation_IkRigSolverStack_AddsASolverFromTheMenuAndSelectsIt) {
    StackBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Choose(bench.stack->AddButton(), AddMenu) && bench.Frame());
    REQUIRE(bench.state.Snapshot().solvers.Size() == 1);
    const IkRigSolverSnapshot& solver = bench.state.Snapshot().solvers[0];
    CHECK(solver.type == ObjectTypeIdOf<FullBodyIkSolverDefinition>());
    CHECK(bench.IsOnlySelected(solver.object));
    CHECK(bench.state.Selection().Focus() == IkRigFocus::Solvers);
    CHECK(bench.stack->List()->SelectedKeys().Size() == 1);
    IkRigSolverRow* const row = bench.stack->FindRow(solver.object);
    REQUIRE(row != nullptr);
    CHECK(ShowsAs(row->TitleLabel()->BoundText(), "1 - Full Body IK"));
    CHECK(row->EnabledBox()->GetState() == ui::CheckState::Checked);
    // 목표가 없다는 것을 그 줄에 적는다.
    CHECK(!bench.stack->ProblemOf(solver).IsEmpty());
}

// 메뉴에는 만들 수 있는 솔버만 있다. 추상인 바탕은 없다.
TEST(EditorAnimation_IkRigSolverStack_TheMenuListsOnlySolversThatCanBeMade) {
    StackBench bench;
    REQUIRE(bench.ready && bench.stack->AddButton()->Open() && bench.screen.Paint());
    ui::Element* const menu = bench.stack->AddButton()->MenuContent();
    for (const StringView name : {StringView("Full Body IK"), StringView("Limb IK"),
                                  StringView("Pole IK"), StringView("Body Mover IK"),
                                  StringView("Set Transform IK"), StringView("Stretch Limb IK")}) {
        CHECK(BlendWindowBench::FindRow(menu, name) != nullptr);
    }

    CHECK(BlendWindowBench::FindRow(menu, "Ik Solver Definition") == nullptr);
    bench.stack->AddButton()->Close();
}

TEST(EditorAnimation_IkRigSolverStack_NeedsAMeshToAddASolver) {
    StackBench bench;
    REQUIRE(bench.ready && IsUsable(*bench.stack->AddButton()));
    REQUIRE(bench.rig.Edits().SetPreviewMesh({}) && bench.Frame());
    CHECK(!IsUsable(*bench.stack->AddButton()));
}

TEST(EditorAnimation_IkRigSolverStack_ClickingARowSelectsItsSolver) {
    StackBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    REQUIRE(bench.screen.Click(bench.Edge(bench.second, false)) && bench.Frame());
    CHECK(bench.IsOnlySelected(bench.second));

    // 세부 창이 에셋을 보이는 동안 같은 줄을 누르면 솔버로 돌아온다.
    bench.state.Selection().ShowAsset();
    REQUIRE(bench.Frame() && bench.screen.Click(bench.Edge(bench.second, false)));
    CHECK(bench.state.Selection().Focus() == IkRigFocus::Solvers);

    // 다른 탭이 고른 것도 목록에 보인다.
    const ObjectHandle both[] = {bench.first, bench.third};
    REQUIRE(bench.Select(both));
    CHECK(bench.stack->List()->SelectedKeys().Size() == 2);
    CHECK(bench.state.Selection().Solvers().Size() == 2);
}

TEST(EditorAnimation_IkRigSolverStack_TheCheckTurnsTheSolverOff) {
    StackBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    const usize records = bench.rig.History().UndoCount();
    REQUIRE(Press(bench.stack->FindRow(bench.second)->EnabledBox()) && bench.Frame());
    CHECK(!bench.state.Snapshot().FindSolver(bench.second)->isEnabled);
    CHECK(bench.stack->FindRow(bench.second)->EnabledBox()->GetState() ==
          ui::CheckState::Unchecked);
    CHECK(bench.rig.History().UndoCount() == records + 1);
    REQUIRE(bench.rig.Undo() && bench.Frame());
    CHECK(bench.stack->FindRow(bench.second)->EnabledBox()->GetState() == ui::CheckState::Checked);
}

TEST(EditorAnimation_IkRigSolverStack_RemovingSelectsTheNextSolver) {
    StackBench bench;
    REQUIRE(bench.ready && bench.AddThree() &&
            bench.Select(Span<const ObjectHandle>(&bench.second, 1)));
    REQUIRE(bench.screen.app.SetFocus(0, *bench.stack->List()));
    REQUIRE(bench.Press(input::Key::Delete) && bench.Frame());
    const ObjectHandle left[] = {bench.first, bench.third};
    CHECK(bench.IsStack(left) && bench.IsOnlySelected(bench.third));

    // 마지막을 지우면 앞의 것을 고른다.
    REQUIRE(bench.Press(input::Key::Backspace) && bench.Frame());
    CHECK(bench.IsStack(Span<const ObjectHandle>(&bench.first, 1)) &&
          bench.IsOnlySelected(bench.first));
    REQUIRE(Press(bench.stack->FindRow(bench.first)->RemoveButton()) && bench.Frame());
    CHECK(bench.IsStack({}) && bench.state.Selection().Solvers().IsEmpty());
}

// 고르지 않은 줄의 단추는 고른 것을 바꾸지 않는다.
TEST(EditorAnimation_IkRigSolverStack_TheButtonRemovesOnlyItsOwnRow) {
    StackBench bench;
    REQUIRE(bench.ready && bench.AddThree() &&
            bench.Select(Span<const ObjectHandle>(&bench.first, 1)));
    REQUIRE(Press(bench.stack->FindRow(bench.third)->RemoveButton()) && bench.Frame());
    const ObjectHandle left[] = {bench.first, bench.second};
    CHECK(bench.IsStack(left) && bench.IsOnlySelected(bench.first));
}

TEST(EditorAnimation_IkRigSolverStack_DraggingARowChangesTheOrder) {
    StackBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    const usize records = bench.rig.History().UndoCount();
    REQUIRE(bench.DragTo(bench.first, bench.second, true));
    const ObjectHandle down[] = {bench.second, bench.first, bench.third};
    CHECK(bench.IsStack(down));
    CHECK(bench.rig.History().UndoCount() == records + 1);
    REQUIRE(bench.DragTo(bench.third, bench.second, false));
    const ObjectHandle up[] = {bench.third, bench.second, bench.first};
    CHECK(bench.IsStack(up));
    CHECK(ShowsAs(bench.stack->FindRow(bench.third)->TitleLabel()->BoundText(), "1 - Limb IK"));
}

// 차례가 그대로인 자리에는 놓지 못하고 선도 없다.
TEST(EditorAnimation_IkRigSolverStack_ADropThatChangesNothingIsRefused) {
    StackBench bench;
    REQUIRE(bench.ready && bench.AddThree());
    auto drag = SharedPtr<IkRigSolverDragOperation>::TryMake(
        bench.screen.allocator, bench.screen.MakeShaper(), bench.rig.Asset(RigId), bench.first);
    auto stranger = SharedPtr<IkRigSolverDragOperation>::TryMake(
        bench.screen.allocator, bench.screen.MakeShaper(), bench.rig.Asset(RigMeshId), bench.first);
    REQUIRE(drag && stranger);
    IkRigSolverRow& next = *bench.stack->FindRow(bench.second);
    ui::DragEvent event{.pointer = {ui::PointerEventType::Move, bench.Edge(bench.second, false)},
                        .modifiers = {},
                        .operation = drag.Value()};
    CHECK(next.OnDragOver(event) == ui::DragOverReply::Unhandled && !next.DropLine());
    CHECK(!next.OnDrop(event));
    event.pointer.position = bench.Edge(bench.second, true);
    CHECK(next.OnDragOver(event) == ui::DragOverReply::Accept);
    CHECK(next.DropLine() == Optional<bool>(true));
    next.OnDragLeave(event);
    CHECK(!next.DropLine());

    // 다른 rig의 솔버는 받지 않는다.
    event.operation = stranger.Value();
    CHECK(next.OnDragOver(event) == ui::DragOverReply::Unhandled && !next.OnDrop(event));
}

TEST(EditorAnimation_IkRigSolverStack_DoesNothingAfterRelease) {
    StackBench bench;
    REQUIRE(bench.ready && bench.AddThree() &&
            bench.Select(Span<const ObjectHandle>(&bench.first, 1)));
    bench.stack->Release();
    REQUIRE(bench.screen.Paint());
    CHECK(bench.stack->List()->RowCount() == 0);
    CHECK(!IsUsable(*bench.stack->AddButton()));
    bench.stack->Update();
    bench.stack->RemoveSelected();
    bench.stack->RemoveSolver(bench.first);
    bench.UpdateState();
    CHECK(bench.state.Snapshot().solvers.Size() == 3);
}

} // namespace ik_rig_solver_stack_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
