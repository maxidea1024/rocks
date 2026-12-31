// 고르는 도구와 한 번에 끝나는 일의 시험이다(Docs/Design/Foliage 11.7절, 11.8절, 11.14절 FL3a4):
// 집기, 올가미, gizmo, 지우기, 바닥에 붙이기, 틀린 것 찾기, 채우기의 물음.
#include "../../FoliageTools/Tests/FoliageFillTestSupport.h"
#include "FoliageToolTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <Foliage/Display/FoliageInstancedStaticMeshComponent.h>

namespace rocks::test::foliage_tool_selection_tests_file {

namespace {

using namespace rocks::test::foliage_fill;
using namespace rocks::test::foliage_tools_support;
using editor::EditorViewportGizmoPart;

constexpr FoliageToolInput Control{.isControl = true};
constexpr FoliageToolInput Shift{.isShift = true};

// 화면에 보이는 식생 하나다.
struct ShownPlant {
    ObjectHandle component;
    int32 instance = -1;
    FoliageInstanceKey key;
};

// 처음 칸의 처음 묶음에서 index 번째로 보이는 것이다. 없으면 component가 null이다.
ShownPlant PlantAt(StrokeBench& bench, int32 index) noexcept {
    ShownPlant shown;
    CHECK(bench.surface.rig.Settle() && bench.surface.rig.Tick());
    const Array<FoliageInstanceKey> keys = AllKeys(bench);
    Array<ObjectHandle> components(FoliageAllocator());
    if (keys.IsEmpty() ||
        !bench.surface.rig.Foliage().AppendComponents(keys[0].cell, keys[0].block, components) ||
        components.IsEmpty()) {
        CHECK(!keys.IsEmpty() && !components.IsEmpty());
        return shown;
    }

    const auto place = bench.surface.rig.Foliage().FindInstance(components[0], index);
    CHECK(place);
    if (place) {
        shown = {.component = components[0],
                 .instance = index,
                 .key = {place->cell, place->block, place->id}};
    }

    return shown;
}

} // namespace

// 누른 것 하나만 고르고, Ctrl이면 켜고 끄고, 빈 곳은 비운다. 고르기도 되돌리기다.
TEST(FoliageEditor_PickSelectsPlants) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench);
    REQUIRE(rig.editor.Paint(*bench.grass, 0.0, 0.0) == BrushCount);
    const ShownPlant first = PlantAt(bench, 0);
    const ShownPlant second = PlantAt(bench, 1);
    FoliageToolSession& session = *rig.session;
    session.SetTool(FoliageToolKind::Select);
    CHECK(!session.Press(RayAt(0.0, 0.0), {}) && !session.FindBrush(RayAt(0.0, 0.0)));

    session.Pick(first.component, first.instance, {});
    session.Pick(second.component, second.instance, {});
    CHECK(session.Selection().Count() == 1 && session.Selection().Contains(second.key));
    session.Pick(first.component, first.instance, Control);
    CHECK(session.Selection().Count() == 2);
    session.Pick(second.component, second.instance, Control);
    CHECK(session.Selection().Count() == 1 && session.Selection().Contains(first.key));
    session.Pick({}, -1, Control);
    CHECK(session.Selection().Count() == 1);
    session.Pick({}, -1, {});
    CHECK(session.Selection().IsEmpty());
    CHECK(rig.editor.Undo() && session.Selection().Contains(first.key));

    session.Actions().SelectAll();
    CHECK(session.Selection().Count() == BrushCount);
    CHECK(session.Cancel() && session.Selection().IsEmpty() && !session.Cancel());
}

// 올가미는 닿은 것을 더하고 Shift면 뺀다. 누름 하나가 되돌리기 하나고, Esc는 처음으로 돌린다.
TEST(FoliageEditor_LassoSelectsUnderTheBrush) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0, 0.0, 1000.0);
    ToolRig rig(bench);
    REQUIRE(rig.editor.Paint(*bench.grass, 0.0, 0.0) == BrushCount);
    REQUIRE(rig.editor.Paint(*bench.grass, 500.0, 0.0) == BrushCount);
    FoliageToolSession& session = *rig.session;
    session.SetTool(FoliageToolKind::Lasso);
    REQUIRE(session.Press(RayAt(0.0, 0.0), {}));
    CHECK(session.Selection().Count() == BrushCount);
    session.Drag(RayAt(500.0, 0.0), {});
    rig.Tick();
    CHECK(session.Selection().Count() == BrushCount * 2);
    session.EndPress();
    CHECK(rig.editor.Undo() && session.Selection().IsEmpty());
    CHECK(rig.editor.Redo() && session.Selection().Count() == BrushCount * 2);

    CHECK(rig.Click(0.0, 0.0, Shift) && session.Selection().Count() == BrushCount);
    REQUIRE(session.Press(RayAt(500.0, 0.0), Shift));
    CHECK(session.Selection().IsEmpty() && session.Cancel());
    CHECK(session.Selection().Count() == BrushCount);
    session.EndPress();
    CHECK(session.Selection().Count() == BrushCount);

    // 꺼진 타입은 고르지 않는다.
    CHECK(session.Cancel() && session.Types().SetEnabled(bench.type.asset, false));
    CHECK(rig.Click(0.0, 0.0) && session.Selection().IsEmpty());
    CHECK(rig.Heard(FoliageEditNoticeKind::NoTypes) == 1);
}

// gizmo의 끌기 하나가 되돌리기 하나다. Alt면 사본을 옮기고 고른 것도 사본이 된다.
TEST(FoliageEditor_GizmoMovesTheSelection) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench);
    REQUIRE(rig.editor.Paint(*bench.grass, 0.0, 0.0) == BrushCount);
    FoliageToolSession& session = *rig.session;
    session.SetTool(FoliageToolKind::Select);
    CHECK(!session.Gizmo().Frame(editor::EditorViewportGizmoSpace::World));
    CHECK(!session.Gizmo().Begin(EditorViewportGizmoPart::TranslateX, {}));

    const ShownPlant plant = PlantAt(bench, 0);
    session.Pick(plant.component, plant.instance, {});
    const Vec3d before = PlaceOf(rig.Current(), plant.key);
    const auto frame = session.Gizmo().Frame(editor::EditorViewportGizmoSpace::World);
    REQUIRE(frame && (frame->origin - before).Length() < Tolerance);
    REQUIRE(session.Gizmo().Begin(EditorViewportGizmoPart::TranslateX, {}));
    CHECK(session.Gizmo().Apply({.translation = Vec3d(10.0, 0.0, 0.0)}));
    // 크기가 0인 걸음은 앞 걸음을 남긴다.
    CHECK(session.Gizmo().Apply({.scale = Vec3d::Zero()}) && session.Gizmo().IsDragging());
    CHECK(session.Gizmo().Apply({.translation = Vec3d(25.0, 0.0, 0.0)}));
    session.Gizmo().End();
    CHECK(session.Selection().Count() == 1 && !rig.editor.History().IsOpen());
    const Vec3d moved = PlaceOf(rig.Current(), session.Selection().Keys()[0]);
    CHECK((moved - before - Vec3d(25.0, 0.0, 0.0)).Length() < Tolerance);
    CHECK(rig.editor.Undo());
    CHECK((PlaceOf(rig.Current(), plant.key) - before).Length() < Tolerance);

    REQUIRE(session.Gizmo().Begin(EditorViewportGizmoPart::TranslateX, {.alt = true}));
    CHECK(session.Gizmo().Apply({.translation = Vec3d(0.0, 30.0, 0.0)}));
    // 원본이 아니라 사본을 따라간다.
    const auto dragged = session.Gizmo().Frame(editor::EditorViewportGizmoSpace::World);
    CHECK(dragged && (dragged->origin - before - Vec3d(0.0, 30.0, 0.0)).Length() < Tolerance);
    session.Gizmo().End();
    CHECK(rig.Count() == BrushCount + 1 && !session.Selection().Contains(plant.key));
    CHECK(rig.editor.Undo() && rig.Count() == BrushCount);
    CHECK(session.Selection().Contains(plant.key));

    // 끌다 말면 사본까지 없어진다.
    REQUIRE(session.Gizmo().Begin(EditorViewportGizmoPart::TranslateX, {.alt = true}));
    CHECK(session.Cancel() && !session.Gizmo().IsDragging() && rig.Count() == BrushCount);
}

// 고른 것을 지우고, 되돌리면 다시 골라져 있다.
TEST(FoliageEditor_RemoveKeepsTheSelectionForUndo) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench);
    REQUIRE(rig.editor.Paint(*bench.grass, 0.0, 0.0) == BrushCount);
    FoliageToolSession& session = *rig.session;
    session.SetTool(FoliageToolKind::Lasso);
    session.Actions().SelectAll();
    session.Actions().RemoveSelected();
    CHECK(rig.Count() == 0 && !session.Actions().HasPresentSelection());
    CHECK(rig.editor.Undo() && rig.Count() == BrushCount);
    CHECK(session.Actions().HasPresentSelection() && session.Selection().Count() == BrushCount);

    rig.canEditLevel = false;
    session.Actions().RemoveSelected();
    CHECK(rig.Count() == BrushCount && rig.Heard(FoliageEditNoticeKind::ReadOnlyLevel) == 1);
}

// 바닥을 내린 뒤 붙이면 모두 내려간다. 바닥이 없으면 그 수를 알린다.
TEST(FoliageEditor_SnapFindsTheGround) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0, 0.0, 1000.0);
    const ObjectHandle high = bench.surface.AddPlate(300.0);
    ToolRig rig(bench);
    rig.Load();
    REQUIRE(rig.Click(0.0, 0.0) && rig.Count() == BrushCount);
    CHECK(rig.Current().DestroyComponent(high) && bench.surface.rig.Tick());
    FoliageToolSession& session = *rig.session;
    session.SetTool(FoliageToolKind::Select);
    session.Actions().SnapSelected();
    CHECK(!session.Actions().NeedsTick()); // 고른 것이 없다
    session.Actions().SelectAll();
    session.Actions().SnapSelected();
    constexpr int32 MaxFrames = 16;
    for (int32 frame = 0; frame < MaxFrames && session.NeedsTick(); ++frame) {
        rig.Tick();
    }

    CHECK(!session.NeedsTick() && rig.notices.IsEmpty());
    for (const FoliageFoundInstance& found : bench.Find(Vec3d::Zero(), 100000.0)) {
        CHECK(IsNear(found.position.z, 0.0) && session.Selection().Contains(found.key));
    }
}

// 멈추면 기다리던 붙이기는 버리고, 끌던 것은 남긴다.
TEST(FoliageEditor_SuspendDropsWaitingWork) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    ToolRig rig(bench);
    REQUIRE(rig.editor.Paint(*bench.grass, 0.0, 0.0) == BrushCount);
    FoliageToolSession& session = *rig.session;
    session.SetTool(FoliageToolKind::Select);
    session.Actions().SelectAll();
    session.Actions().SnapSelected();
    REQUIRE(session.Actions().NeedsTick());
    session.Suspend();
    CHECK(!session.Actions().NeedsTick());

    REQUIRE(session.Gizmo().Begin(EditorViewportGizmoPart::TranslateX, {}));
    CHECK(session.NeedsTick() && session.Gizmo().Apply({.translation = Vec3d(25.0, 0.0, 0.0)}));
    session.Suspend();
    CHECK(!session.Gizmo().IsDragging() && !rig.editor.History().IsOpen());
    CHECK(rig.editor.History().CanUndo().allowed && !session.Gizmo().Apply({}));
}

// 메시가 없는 액터는 까닭을 알리고, 읽지 못한 메시는 기다리라고 알린다. Shift면 그 위의 것을
// 지운다.
TEST(FoliageEditor_FillCoversTheClickedActor) {
    FillBench bench;
    ToolRig rig(bench);
    rig.types.Edit(GrassType, &FillDense);
    FoliageToolSession& session = *rig.session;
    session.SetTool(FoliageToolKind::Fill);
    const ObjectHandle actor = bench.AddFloor<StaticMeshComponent>(PlainFloor);
    session.Types().Update();
    rig.Load();
    session.Pick({}, -1, {});
    CHECK(rig.notices.IsEmpty());
    session.Pick(bench.surface.AddBox(Vec3d::Zero(), Vec3d(5.0, 5.0, 5.0)), -1, {});
    CHECK(rig.Heard(FoliageEditNoticeKind::NothingToFill) == 1);
    REQUIRE(!actor.IsNull() && bench.surface.rig.Settle());
    session.Pick(bench.floor, -1, {});
    CHECK(IsFull(rig.Count()) && rig.question.count == 0 && rig.notices.Size() == 1);
    CHECK(rig.editor.Undo() && rig.Count() == 0 && rig.editor.Redo() && IsFull(rig.Count()));
    session.Pick(bench.floor, -1, Shift);
    CHECK(rig.Count() == 0 && rig.editor.Undo() && IsFull(rig.Count()));
}

// 채울 수가 많으면 먼저 묻고, 그러겠다고 해야 놓는다. 도구가 사라진 뒤의 답은 버린다.
TEST(FoliageEditor_FillAsksFirstWhenItIsMany) {
    constexpr double Stretch = 10.0; // 바닥이 100배 넓다
    FillBench bench;
    ToolRig rig(bench);
    rig.types.Edit(GrassType, &FillDense);
    (void)bench.AddFloor<StaticMeshComponent>(
        PlainFloor, Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(Stretch, Stretch, 1.0)));
    REQUIRE(bench.surface.rig.Settle());
    rig.Load();
    FoliageToolSession& session = *rig.session;
    session.SetTool(FoliageToolKind::Fill);
    session.Pick(bench.floor, -1, {});
    REQUIRE(rig.question.count == 1 && rig.Count() == 0);
    CHECK(rig.question.plants > FoliageToolSession::MaxUnaskedFill);
    CHECK(math::Abs(static_cast<double>(rig.question.plants) - FloorCount * 100.0) < 100.0);
    CHECK(!rig.editor.History().IsOpen() && !rig.editor.History().CanUndo().allowed);

    // 답하기 전에 밀도를 낮췄다. 묻는 동안에는 도구를 계속 쓸 수 있다.
    rig.types.Edit(GrassType, [](FoliageTypeStaticMesh& type) noexcept { type.density = 70.0f; });
    // Tryout 중의 답은 버린다.
    rig.canEditLevel = false;
    rig.question.accept.Execute();
    CHECK(rig.Count() == 0 && rig.notices.IsEmpty());
    rig.canEditLevel = true;
    rig.question.accept.Execute();
    CHECK(IsFull(rig.Count()));

    rig.types.Edit(GrassType, &FillDense);
    session.Pick(bench.floor, -1, {});
    REQUIRE(rig.question.count == 2);
    const usize before = rig.Count();
    rig.session.Reset();
    rig.question.accept.Execute();
    CHECK(rig.Count() == before);
}

} // namespace rocks::test::foliage_tool_selection_tests_file
#endif
