// Splines 도구의 고르기 단추와 편집 명령의 시험이다(Docs/Design/Terrain 8.12.6절, 8.12.8절 TN10a5 —
// 에디터 데이터 빌드): 모두 고르기, 길을 따라 옮기기, 종류 바꾸기, 복사와 붙이기의 왕복, 자르기,
// 복제, 잘못된 글, 쓸 수 없는 때, 도구를 오가기, 크기 바꾸기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Object/NativeClass.h>
#include <Terrain/EditLayers/TerrainSplineLayer.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.generated.h>
#include <Terrain/Splines/TerrainSplinePoint.h>
#include <TerrainTools/Spline/TerrainSplineText.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TestSupport/Test.h>

#include "../Private/EditLayers/TerrainEditLayerEditing.h"
#include "../Private/Tools/Spline/TerrainSplineSelection.h"
#include "../Private/Tools/Spline/TerrainSplineStep.h"
#include "TerrainSplineModeTestSupport.h"

namespace rocks::test::terrain_editor::spline_command_tests_file {

using namespace spline_mode_support;
using editor::EditorModeEdit;
using editor::EditorModeEditState;
using Step = TerrainSplineStep;

namespace {

// 복제한 것이 옮겨지는 거리(cm)다.
constexpr Vec3d SplineCommandOffset(500.0, 500.0, 0.0);

struct SplineCommandScene : SplineModeScene {
    using SplineModeScene::SplineModeScene;

    EditorModeEditState State(EditorModeEdit edit) noexcept {
        return Mode()->EditCommandState(edit);
    }

    void Run(EditorModeEdit edit) noexcept {
        {
            EditorModeCall call(modes);
            call.Mode()->RunEditCommand(edit, *view);
        }

        CHECK(Settle());
    }

    bool Take(Step step) noexcept {
        Mode()->StepSplines(step);
        return Settle();
    }

    Guid AddSplineLayer() noexcept {
        const Guid made = Mode()->EditLayers().Create(ObjectTypeIdOf<TerrainSplineLayer>());
        CHECK(Settle());
        return made;
    }

    // 고른 것의 표시가 정확히 이 점들과 segment들인지다.
    bool ShowsParts(Span<const uint32> points, Span<const uint32> segments) noexcept {
        Array<ObjectHandle> wanted(TerrainAllocator());
        for (const uint32 point : points) {
            CHECK(wanted.TryPushBack(Point(point)));
        }

        for (const uint32 segment : segments) {
            CHECK(wanted.TryPushBack(Segment(segment)));
        }

        return ShowsExactly(wanted.View());
    }
};

} // namespace

TEST(TerrainSplineCommand_SelectsAll) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineCommandScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    editor::EditorLevelSession& levels = *scene.tools.setup.level.levels;
    InspectRequests requests(env.allocator);
    REQUIRE(levels.AddListener(requests));
    TerrainEditMode& mode = *scene.Mode();

    // 앞에 고른 것은 놓는다. Inspector에는 한 번 보인다.
    const usize undo = scene.Level().UndoCount();
    mode.SelectAllSplines(true);
    REQUIRE(scene.Settle());
    CHECK(scene.ShowsParts({}, {{0, 1}}) && requests.count == 1);
    CHECK(scene.Level().UndoCount() == undo + 1);
    // gizmo의 방식이 고른 것의 종류를 따른다.
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Scale);
    mode.SelectAllSplines(false);
    REQUIRE(scene.Settle());
    CHECK(scene.ShowsParts({{0, 1, 2}}, {}) && requests.count == 2);
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Translate);
    REQUIRE(scene.Undo());
    CHECK(scene.ShowsParts({}, {{0, 1}}));

    // 종류 바꾸기: segment의 두 끝 점, 점에 이어진 segment 모두다.
    REQUIRE(scene.Click(scene.AtSegment(1)));
    mode.SwitchSplineKind();
    REQUIRE(scene.Settle());
    CHECK(scene.ShowsParts({{1, 2}}, {}));
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Translate);
    mode.SwitchSplineKind();
    REQUIRE(scene.Settle());
    CHECK(scene.ShowsParts({}, {{0, 1}}));
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Scale);

    // 이어진 모두: 점은 점, segment는 segment다. 떨어진 점은 들지 않는다.
    REQUIRE(scene.Click(scene.At(SplineTestEmpty)));
    REQUIRE(scene.Click(scene.At(SplineTestEmpty), SplineTestControl) && scene.HasCounts(4, 2));
    REQUIRE(scene.Click(scene.AtPoint(0)));
    mode.SelectConnectedSplines();
    REQUIRE(scene.Settle());
    CHECK(scene.ShowsParts({{0, 1, 2}}, {}));
    REQUIRE(scene.Click(scene.AtSegment(0)));
    mode.SelectConnectedSplines();
    REQUIRE(scene.Settle());
    CHECK(scene.ShowsParts({}, {{0, 1}}));

    // 다른 도구에서는 아무 일도 없다.
    REQUIRE(mode.SetTool(TerrainToolKind::Select) && scene.Settle());
    CHECK(!mode.CanSelectSplines() && mode.SelectedSplines() == nullptr);
    mode.SelectAllSplines(false);
    CHECK(!mode.CanStepSplines(Step::First));
    CHECK(scene.HasNoLogs());
    levels.RemoveListener(requests);
}

TEST(TerrainSplineCommand_Steps) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineCommandScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(scene.Click(scene.At(SplineTestEmpty)));
    CHECK(!mode.CanStepSplines(Step::First) && !mode.CanStepSplines(Step::Next));

    REQUIRE(scene.Click(scene.AtPoint(0)));
    CHECK(!mode.CanStepSplines(Step::First) && !mode.CanStepSplines(Step::Previous));
    CHECK(mode.CanStepSplines(Step::Next) && mode.CanStepSplines(Step::Last));
    // 할 수 없는 것은 그대로다.
    const usize undo = scene.Level().UndoCount();
    REQUIRE(scene.Take(Step::Previous));
    CHECK(scene.ShowsParts({{0}}, {}) && scene.Level().UndoCount() == undo);
    REQUIRE(scene.Take(Step::Next));
    CHECK(scene.ShowsParts({{1}}, {}) && scene.Level().UndoCount() == undo + 1);
    REQUIRE(scene.Take(Step::AddNext));
    CHECK(scene.ShowsParts({{1, 2}}, {}));
    CHECK(!mode.CanStepSplines(Step::AddPrevious) && !mode.CanStepSplines(Step::Last));
    REQUIRE(scene.Take(Step::First));
    CHECK(scene.ShowsParts({{0}}, {}));
    REQUIRE(scene.Take(Step::Last));
    CHECK(scene.ShowsParts({{2}}, {}));

    // segment도 같다. 고치면 할 수 있는지도 다시 정한다.
    REQUIRE(scene.Click(scene.AtSegment(1)));
    CHECK(mode.CanStepSplines(Step::Previous) && !mode.CanStepSplines(Step::Next));
    // 사용자가 바꾼 방식도 새 segment를 고르면 Scale이 된다. 고르지 못하면 그대로다.
    scene.gizmo.mode = EditorViewportGizmoMode::Rotate;
    REQUIRE(scene.Take(Step::Next));
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Rotate);
    REQUIRE(scene.Take(Step::AddPrevious));
    CHECK(scene.ShowsParts({}, {{0, 1}}));
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Scale);
    REQUIRE(scene.Click(scene.AtPoint(1)));
    REQUIRE(scene.Edit(
        [](TerrainSplineEdit& edit) noexcept { return edit.DeleteSegment(1, false).IsOk(); }));
    REQUIRE(scene.Settle());
    CHECK(mode.CanStepSplines(Step::Previous) && !mode.CanStepSplines(Step::Next));
    CHECK(scene.HasNoLogs());
}

// 복사해 붙이면 같은 값의 새 객체가 더해지고 그것을 고른다. undo 하나다.
TEST(TerrainSplineCommand_CopyPaste) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineCommandScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    REQUIRE(scene.Click(scene.At(SplineTestEmpty)));
    CHECK(scene.State(EditorModeEdit::Copy) == EditorModeEditState::Skip);
    CHECK(scene.State(EditorModeEdit::Duplicate) == EditorModeEditState::Skip);
    // 모드가 켜진 동안 편집기의 자르기는 없다.
    CHECK(scene.State(EditorModeEdit::Cut) == EditorModeEditState::Halt);
    CHECK(scene.State(EditorModeEdit::Paste) == EditorModeEditState::Skip);

    // segment 하나에 두 끝 점이 따라온다.
    REQUIRE(scene.Click(scene.AtSegment(0)));
    CHECK(scene.State(EditorModeEdit::Copy) == EditorModeEditState::Process);
    const usize undo = scene.Level().UndoCount();
    scene.Run(EditorModeEdit::Copy);
    CHECK(TerrainSplineText::IsSplineText(ModeTestClipboard().View()));
    CHECK(scene.Level().UndoCount() == undo && scene.HasCounts(3, 2));
    CHECK(scene.State(EditorModeEdit::Paste) == EditorModeEditState::Process);
    scene.Run(EditorModeEdit::Paste);
    REQUIRE(scene.HasCounts(5, 3));
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Paste Terrain Splines"));
    CHECK(scene.ShowsParts({{3, 4}}, {{2}}));
    CHECK(scene.gizmo.mode == EditorViewportGizmoMode::Translate);
    const TerrainSplineNetwork pasted = scene.Network();
    for (const uint32 point : {0u, 1u}) {
        TerrainSplineNetwork left;
        TerrainSplineNetwork right;
        REQUIRE(left.points.TryPushBack(pasted.points[point]));
        REQUIRE(right.points.TryPushBack(pasted.points[point + 3]));
        CHECK(left.IsSame(right));
    }

    CHECK(pasted.segments[2].startPoint == 3 && pasted.segments[2].endPoint == 4);
    CHECK(pasted.segments[2].startTangentLength == pasted.segments[0].startTangentLength);
    REQUIRE(scene.Undo());
    CHECK(scene.HasCounts(3, 2) && scene.ShowsParts({}, {{0}}));

    // 복제는 옆으로 옮겨 붙이고 클립보드는 그대로다.
    ModeTestClipboard().Clear();
    REQUIRE(scene.Click(scene.AtPoint(2)));
    const Vec3d before = scene.Network().points[2].location;
    scene.Run(EditorModeEdit::Duplicate);
    REQUIRE(scene.HasCounts(4, 2));
    CHECK(IsSplineAt(scene.Network().points[3].location, before + SplineCommandOffset));
    CHECK(scene.Level().NextUndoTitle() == StringView("Duplicate Terrain Splines"));
    CHECK(scene.ShowsParts({{3}}, {}) && ModeTestClipboard().IsEmpty());
    CHECK(scene.HasNoLogs());
}

TEST(TerrainSplineCommand_Cuts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineCommandScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    REQUIRE(scene.Click(scene.AtPoint(2)));

    // 클립보드에 넣지 못하면 지우지 않는다.
    const usize undo = scene.Level().UndoCount();
    IsModeTestClipboardBusy() = true;
    scene.Run(EditorModeEdit::Cut);
    CHECK(scene.HasCounts(3, 2) && scene.Level().UndoCount() == undo);
    CHECK(scene.tools.setup.EditorErrors() == 1);
    IsModeTestClipboardBusy() = false;

    scene.Run(EditorModeEdit::Cut);
    CHECK(scene.HasCounts(2, 1) && scene.ShowsNone());
    CHECK(scene.Level().UndoCount() == undo + 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Cut Terrain Splines"));
    scene.Run(EditorModeEdit::Paste);
    CHECK(scene.HasCounts(3, 1) && scene.ShowsParts({{2}}, {}));

    // 두 이웃을 이을 수 있는 점은 지우기처럼 묻는다. 그때도 이미 복사했다.
    REQUIRE(scene.Undo() && scene.Undo() && scene.HasCounts(3, 2));
    REQUIRE(scene.Click(scene.AtPoint(1)));
    ModeTestClipboard().Clear();
    scene.Run(EditorModeEdit::Cut);
    CHECK(scene.splineQuestion.count == 1 && scene.HasCounts(3, 2));
    CHECK(TerrainSplineText::IsSplineText(ModeTestClipboard().View()));
    CHECK(scene.tools.setup.EditorErrors() == 1);
}

// 손상되어 복사할 수 없는 것이 섞이면 자르지 않는다. 복사는 나머지만 한다.
TEST(TerrainSplineCommand_KeepsDamaged) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineCommandScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    REQUIRE(scene.Click(scene.AtPoint(0)));
    REQUIRE(scene.Click(scene.AtPoint(2), SplineTestShift));
    REQUIRE(scene.tools.setup.GetWorld().With<TerrainSplinePoint>(
        scene.Point(2), [](TerrainSplinePoint& point) noexcept { point.width = -1.0f; }));

    const usize undo = scene.Level().UndoCount();
    ModeTestClipboard().Clear();
    scene.Run(EditorModeEdit::Cut);
    CHECK(scene.HasCounts(3, 2) && scene.Level().UndoCount() == undo);
    CHECK(ModeTestClipboard().IsEmpty() && scene.tools.setup.EditorWarnings() == 2);
    scene.Run(EditorModeEdit::Copy);
    CHECK(TerrainSplineText::IsSplineText(ModeTestClipboard().View()));
    CHECK(scene.tools.setup.EditorWarnings() == 3 && scene.tools.setup.EditorErrors() == 0);
}

// 다른 글은 편집기의 붙이기로 넘기고, 읽을 수 없는 spline의 글은 아무것도 바꾸지 않는다.
TEST(TerrainSplineCommand_BadClipboard) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineCommandScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    REQUIRE(ModeTestClipboard().TryAssign("Begin Map"));
    CHECK(scene.State(EditorModeEdit::Paste) == EditorModeEditState::Skip);

    const usize undo = scene.Level().UndoCount();
    REQUIRE(ModeTestClipboard().TryAssign(
        "{\"terrainSplines\": 99, \"points\": [], \"segments\": []}"));
    CHECK(scene.State(EditorModeEdit::Paste) == EditorModeEditState::Process);
    scene.Run(EditorModeEdit::Paste);
    CHECK(scene.HasCounts(2, 1) && scene.Level().UndoCount() == undo);
    CHECK(scene.tools.setup.EditorErrors() == 1 && scene.ShowsParts({{1}}, {}));
}

// 고칠 수 없으면 까닭을 알린다. 복사는 된다.
TEST(TerrainSplineCommand_Blocked) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineCommandScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceRoad());
    const Guid layer = scene.AddSplineLayer();
    REQUIRE(!(layer == Guid{}));
    {
        const editor::TransactionScope scope(scene.Level(), "Lock");
        REQUIRE(
            SetTerrainEditLayerLocked(scene.tools.setup.GetWorld(), scene.Owner(), layer, true));
    }

    REQUIRE(scene.Settle());
    scene.Run(EditorModeEdit::Copy);
    CHECK(TerrainSplineText::IsSplineText(ModeTestClipboard().View()) && scene.blocks.IsEmpty());
    usize blocked = 0;
    for (const EditorModeEdit edit :
         {EditorModeEdit::Cut, EditorModeEdit::Paste, EditorModeEdit::Duplicate}) {
        CHECK(scene.State(edit) == EditorModeEditState::Process);
        scene.Run(edit);
        ++blocked;
        REQUIRE(scene.blocks.Size() == blocked);
        CHECK(scene.blocks[blocked - 1] == TerrainEditBlock::SplinesLocked);
    }

    scene.Mode()->FlipSplineSegments(*scene.view);
    CHECK(scene.HasCounts(2, 1) && scene.blocks.Size() == blocked + 1);
    CHECK(scene.HasNoLogs());
}

// spline layer의 줄은 Splines 도구와 마지막에 쓴 편집 도구 사이를 오간다. 그 layer를 고른다.
TEST(TerrainSplineCommand_TogglesTool) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineCommandScene scene(env);
    REQUIRE(scene.StartSplines(env));
    TerrainEditMode& mode = *scene.Mode();
    const Guid standard = mode.EditLayer();
    const Guid splines = scene.AddSplineLayer();
    REQUIRE(!(splines == Guid{}) && !(standard == splines));
    mode.SetEditLayer(standard);
    mode.ToggleSplinesTool(splines);
    REQUIRE(scene.Settle());
    CHECK(mode.ToolMode() == TerrainToolMode::Sculpt && mode.Tool() != TerrainToolKind::Splines);
    CHECK(mode.EditLayer() == splines);

    REQUIRE(mode.SetToolMode(TerrainToolMode::Paint) && scene.Settle());
    mode.ToggleSplinesTool(splines);
    CHECK(mode.Tool() == TerrainToolKind::Splines && scene.Settle());
    mode.ToggleSplinesTool(splines);
    CHECK(mode.ToolMode() == TerrainToolMode::Paint && scene.Settle());

    // 다른 layer면 편집 도구로 갈 뿐이고, 없는 layer면 그대로다.
    REQUIRE(mode.SetTool(TerrainToolKind::Splines) && scene.Settle());
    mode.ToggleSplinesTool(Guid{1, 2});
    CHECK(mode.Tool() == TerrainToolKind::Splines && mode.EditLayer() == splines);
    mode.ToggleSplinesTool(standard);
    REQUIRE(scene.Settle());
    CHECK(mode.ToolMode() == TerrainToolMode::Paint && mode.EditLayer() == standard);
    CHECK(scene.HasNoLogs());
}

// 크기를 바꾸면 새 지형에 같은 자리의 spline이 있고, undo 하나로 옛것이 돌아온다.
TEST(TerrainSplineCommand_FollowsResize) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SplineCommandScene scene(env);
    REQUIRE(scene.StartSplines(env) && scene.PlaceBend());
    const ObjectHandle old = scene.Point(0);
    const Vec3d places[] = {scene.WorldOf(0), scene.WorldOf(1), scene.WorldOf(2)};
    TerrainEditMode& mode = *scene.Mode();
    const Guid before = mode.TerrainGuid();
    REQUIRE(mode.SetTool(TerrainToolKind::Resize) && scene.Settle());
    REQUIRE(mode.Settings().SetResizeSections(15, 1, "Test"));
    const usize undo = scene.Level().UndoCount();
    mode.ApplyResize();
    REQUIRE(scene.Settle() && !mode.HasResizeFailed());
    CHECK(!(mode.TerrainGuid() == before) && scene.Level().UndoCount() == undo + 1);

    // 옛 점은 사라졌다. 도구는 새 점을 다룬다.
    REQUIRE(mode.SetTool(TerrainToolKind::Splines) && scene.Settle());
    scene.tools.guid = mode.TerrainGuid();
    REQUIRE(scene.HasCounts(3, 2));
    CHECK(scene.Point(0) != old && mode.SelectedSplines()->IsEmpty());
    for (uint32 point = 0; point < 3; ++point) {
        CHECK(IsSplineAt(scene.WorldOf(point), places[point]));
    }

    REQUIRE(scene.Click(scene.AtPoint(1)));
    CHECK(scene.ShowsParts({{1}}, {}));

    while (scene.Level().UndoCount() > undo) {
        REQUIRE(scene.Undo());
    }

    scene.tools.guid = before;
    REQUIRE(scene.HasCounts(3, 2));
    CHECK(mode.TerrainGuid() == before && IsSplineAt(scene.WorldOf(2), places[2]));
    REQUIRE(scene.Redo());
    scene.tools.guid = mode.TerrainGuid();
    CHECK(scene.HasCounts(3, 2) && IsSplineAt(scene.WorldOf(1), places[1]));
    CHECK(scene.HasNoLogs());
}

} // namespace rocks::test::terrain_editor::spline_command_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
