// 지형 Manage 도구의 누름 시험이다(Docs/Design/Terrain 7.9.8절 — 에디터 데이터 빌드): 고르기와
// 빼기, 더하기, 지우기, undo와 redo, 취소, 지형을 벗어난 끌기, 바뀐 것이 없는 누름, 다른 편집이
// 열려 있을 때.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorFramework/Rendering/SceneViewElements.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainComponentOps.h>
#include <TestSupport/Test.h>

#include "../Private/Tools/TerrainAddTool.h"
#include "../Private/Tools/TerrainDeleteTool.h"
#include "../Private/Tools/TerrainSelectTool.h"
#include "../Private/Tools/TerrainToolStroke.h"
#include "TerrainToolTestSupport.h"

namespace rocks::test::terrain_editor::tool_stroke_tests_file {

using namespace tool_support;

namespace {

// 도구 하나를 first에서 눌러 path를 지나 놓는다. 걸음마다 적용한다.
bool StrokeCells(ToolScene& scene, TerrainTool& tool, IntVec2 first,
                 Span<const IntVec2> path) noexcept {
    TerrainToolStroke stroke(*scene.target);
    const Optional<TerrainToolHit> hit = tool.Locate(*scene.target, ToolScene::CellRay(first));
    if (!hit || !stroke.Begin(tool, *hit, 1)) {
        return false;
    }

    for (const IntVec2 key : path) {
        stroke.AddRay(ToolScene::CellRay(key));
        stroke.Apply();
    }

    stroke.End();
    return !stroke.IsActive();
}

} // namespace

TEST(TerrainEditorTools_SelectAddsAndUndoes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));
    // 지형을 놓아 수정된 레벨을 저장하고 시작한다.
    REQUIRE(scene.setup.level.SaveSettled() && !scene.setup.LevelDirty());
    TransactionHistory& history = scene.setup.History();
    const usize undos = history.UndoCount();
    const uint64 revision = scene.setup.Revision();

    TerrainSelectTool tool;
    const IntVec2 path[] = {IntVec2(2, 0), IntVec2(2, 1)};
    REQUIRE(StrokeCells(scene, tool, IntVec2(0, 0), path));
    CHECK(scene.Selection().ComponentCount() == 4);
    CHECK(scene.IsSelected(IntVec2(0, 0)) && scene.IsSelected(IntVec2(1, 0)));
    CHECK(scene.IsSelected(IntVec2(2, 0)) && scene.IsSelected(IntVec2(2, 1)));
    CHECK(history.UndoCount() == undos + 1);

    REQUIRE(history.Undo());
    CHECK(scene.Selection().ComponentCount() == 0);
    REQUIRE(history.Redo());
    CHECK(scene.Selection().ComponentCount() == 4);

    // 선택은 레벨의 내용이 아니다.
    CHECK(scene.setup.Revision() == revision);
    CHECK(!scene.setup.LevelDirty());
    CHECK(scene.setup.EditorErrors() == 0 && scene.setup.EditorWarnings() == 0);
}

TEST(TerrainEditorTools_SelectRemovesFromSelected) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle chosen[] = {scene.Component(IntVec2(0, 0)), scene.Component(IntVec2(1, 0)),
                                   scene.Component(IntVec2(2, 1))};
    REQUIRE(scene.Selection().SetComponents(chosen));

    // 고른 칸에서 시작하면 끝까지 뺀다. 고르지 않은 칸은 그대로다.
    TerrainSelectTool tool;
    const IntVec2 path[] = {IntVec2(2, 0)};
    REQUIRE(StrokeCells(scene, tool, IntVec2(0, 0), path));
    CHECK(scene.Selection().ComponentCount() == 1 && scene.IsSelected(IntVec2(2, 1)));
    REQUIRE(scene.setup.History().Undo());
    CHECK(scene.Selection().ComponentCount() == 3);
}

TEST(TerrainEditorTools_AddExtendsTerrain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));
    TransactionHistory& history = scene.setup.History();
    const usize undos = history.UndoCount();

    // (4, 0)은 (3, 0)을 더한 뒤에야 이어진다.
    TerrainAddTool tool;
    const IntVec2 path[] = {IntVec2(4, 0)};
    REQUIRE(StrokeCells(scene, tool, IntVec2(3, 0), path));
    CHECK(scene.ComponentCount() == ToolSceneCount + 2);
    CHECK(!scene.Component(IntVec2(3, 0)).IsNull() && !scene.Component(IntVec2(4, 0)).IsNull());
    CHECK(history.UndoCount() == undos + 1);
    CHECK(!scene.setup.Subsystem().HasMergeRequests(scene.guid));
    CHECK(scene.setup.LevelDirty());

    REQUIRE(history.Undo());
    CHECK(scene.ComponentCount() == ToolSceneCount);
    REQUIRE(history.Redo());
    CHECK(scene.ComponentCount() == ToolSceneCount + 2);
    CHECK(scene.setup.EditorErrors() == 0 && scene.setup.EditorWarnings() == 0);
}

TEST(TerrainEditorTools_AddCells) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));

    // 있는 칸은 빼고, 이어지는 칸은 순서와 상관없이 담고, 떨어진 칸은 뺀다.
    const IntVec2 keys[] = {IntVec2(4, 0), IntVec2(3, 0), IntVec2(1, 1), IntVec2(9, 9)};
    Array<IntVec2> cells(TerrainAllocator());
    REQUIRE(TerrainAddTool::FindAddableCells(*scene.target, keys, cells));
    REQUIRE(cells.Size() == 2);
    CHECK(cells[0] == IntVec2(3, 0) && cells[1] == IntVec2(4, 0));

    // 더할 수 있는 칸 위에는 테두리를 그리고, 지형 위에는 그리지 않는다.
    TerrainAddTool tool;
    editor::SceneViewElements outline(TerrainAllocator());
    const IntVec2 free[] = {IntVec2(3, 0)};
    REQUIRE(tool.AppendElements(*scene.target, free, outline));
    CHECK(!outline.IsEmpty());
    editor::SceneViewElements none(TerrainAllocator());
    const IntVec2 used[] = {IntVec2(1, 1)};
    REQUIRE(tool.AppendElements(*scene.target, used, none));
    CHECK(none.IsEmpty());
}

TEST(TerrainEditorTools_DeleteUnderBrush) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));
    TransactionHistory& history = scene.setup.History();
    const usize undos = history.UndoCount();
    const ObjectHandle first = scene.Component(IntVec2(0, 0));

    TerrainDeleteTool tool;
    const IntVec2 path[] = {IntVec2(1, 0)};
    REQUIRE(StrokeCells(scene, tool, IntVec2(0, 0), path));
    CHECK(scene.ComponentCount() == ToolSceneCount - 2);
    CHECK(history.UndoCount() == undos + 1);

    REQUIRE(history.Undo());
    CHECK(scene.ComponentCount() == ToolSceneCount);
    CHECK(scene.Component(IntVec2(0, 0)) == first);
    REQUIRE(history.Redo());
    CHECK(scene.ComponentCount() == ToolSceneCount - 2);
    CHECK(scene.setup.EditorErrors() == 0 && scene.setup.EditorWarnings() == 0);
}

TEST(TerrainEditorTools_DeleteSelectedOnce) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle chosen[] = {scene.Component(IntVec2(0, 0)), scene.Component(IntVec2(1, 0))};
    REQUIRE(scene.Selection().SetComponents(chosen));

    // 고른 것만 지운다. 누른 칸과 끌어 지나간 칸은 남는다.
    TerrainDeleteTool tool;
    const IntVec2 path[] = {IntVec2(1, 1), IntVec2(0, 1)};
    REQUIRE(StrokeCells(scene, tool, IntVec2(2, 1), path));
    CHECK(scene.ComponentCount() == ToolSceneCount - 2);
    CHECK(scene.Component(IntVec2(0, 0)).IsNull() && scene.Component(IntVec2(1, 0)).IsNull());
    CHECK(scene.Selection().ComponentCount() == 0);

    // 되돌리면 component와 선택이 함께 돌아온다.
    REQUIRE(scene.setup.History().Undo());
    CHECK(scene.ComponentCount() == ToolSceneCount);
    CHECK(scene.Selection().ComponentCount() == 2);
    CHECK(scene.IsSelected(IntVec2(0, 0)) && scene.IsSelected(IntVec2(1, 0)));
    REQUIRE(scene.setup.History().Redo());
    CHECK(scene.ComponentCount() == ToolSceneCount - 2);
    CHECK(scene.Selection().ComponentCount() == 0);
}

TEST(TerrainEditorTools_CancelRestoresEverything) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));
    TransactionHistory& history = scene.setup.History();
    const usize undos = history.UndoCount();
    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(scene.setup.GetWorld(), scene.guid, before));

    TerrainSelectTool select;
    TerrainAddTool add;
    TerrainDeleteTool remove;
    TerrainTool* const tools[] = {&select, &add, &remove};
    for (TerrainTool* tool : tools) {
        TerrainToolStroke stroke(*scene.target);
        const IntVec2 from = tool == &add ? IntVec2(3, 1) : IntVec2(2, 1);
        const Optional<TerrainToolHit> hit = tool->Locate(*scene.target, ToolScene::CellRay(from));
        REQUIRE(hit && stroke.Begin(*tool, *hit, 1));
        stroke.AddRay(ToolScene::CellRay(IntVec2(from.x, 0)));
        stroke.Apply();
        stroke.Cancel();
        CHECK(!stroke.IsActive());
        Array<PartsValues> after(TerrainAllocator());
        REQUIRE(PartsRead(scene.setup.GetWorld(), scene.guid, after));
        CHECK(PartsSame(before, after, true));
        CHECK(scene.Selection().ComponentCount() == 0);
        CHECK(history.UndoCount() == undos);
        CHECK(!history.IsOpen());
    }
}

TEST(TerrainEditorTools_StrokeSkipsGaps) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));

    // 지형 밖을 지나면 다시 들어온 자리부터 잇는다. (1, 0)은 지나지 않았다.
    TerrainSelectTool tool;
    const IntVec2 path[] = {IntVec2(1, -3), IntVec2(2, 0)};
    REQUIRE(StrokeCells(scene, tool, IntVec2(0, 0), path));
    CHECK(scene.Selection().ComponentCount() == 2);
    CHECK(scene.IsSelected(IntVec2(0, 0)) && scene.IsSelected(IntVec2(2, 0)));

    // 한 프레임에 모인 자리도 같다.
    REQUIRE(scene.setup.History().Undo());
    TerrainToolStroke stroke(*scene.target);
    const Optional<TerrainToolHit> hit =
        tool.Locate(*scene.target, ToolScene::CellRay(IntVec2(0, 0)));
    REQUIRE(hit && stroke.Begin(tool, *hit, 1));
    stroke.AddRay(ToolScene::CellRay(IntVec2(1, -3)));
    stroke.AddRay(ToolScene::CellRay(IntVec2(2, 0)));
    CHECK(stroke.HasPending());
    stroke.End();
    CHECK(scene.Selection().ComponentCount() == 2);
}

TEST(TerrainEditorTools_AddDoesNotDependOnFrames) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));

    // 한 프레임에 두 칸을 더 지난다. (5, 0)은 (4, 0)을 더한 뒤에야 더할 수 있는 칸이다.
    TerrainAddTool tool;
    TerrainToolStroke stroke(*scene.target);
    const Optional<TerrainToolHit> hit =
        tool.Locate(*scene.target, ToolScene::CellRay(IntVec2(3, 0)));
    REQUIRE(hit && stroke.Begin(tool, *hit, 1));
    stroke.AddRay(ToolScene::CellRay(IntVec2(4, 0)));
    stroke.AddRay(ToolScene::CellRay(IntVec2(5, 0)));
    stroke.End();
    CHECK(scene.ComponentCount() == ToolSceneCount + 3);
    CHECK(!scene.Component(IntVec2(5, 0)).IsNull());
    REQUIRE(scene.setup.History().Undo());
    CHECK(scene.ComponentCount() == ToolSceneCount);
}

TEST(TerrainEditorTools_CanceledElsewhereEndsQuietly) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));
    TransactionHistory& history = scene.setup.History();
    const usize undos = history.UndoCount();

    // Tryout 시작처럼 다른 쪽이 열린 Transaction을 취소한다. 남은 자리는 버린다.
    TerrainSelectTool select;
    TerrainAddTool add;
    TerrainTool* tools[] = {&select, &add};
    const IntVec2 starts[] = {IntVec2(0, 0), IntVec2(3, 0)};
    for (usize index = 0; index < 2; ++index) {
        TerrainToolStroke stroke(*scene.target);
        const Optional<TerrainToolHit> hit =
            tools[index]->Locate(*scene.target, ToolScene::CellRay(starts[index]));
        REQUIRE(hit && stroke.Begin(*tools[index], *hit, 1));
        REQUIRE(history.IsOpen());
        const uint64 id = history.OpenId();
        REQUIRE(history.Cancel(id));
        stroke.OnTransactionEnded(id + 1);
        CHECK(!stroke.HasPending());
        stroke.OnTransactionEnded(id);
        CHECK(stroke.HasPending());
        stroke.AddRay(ToolScene::CellRay(IntVec2(1, 0)));
        stroke.Apply();
        CHECK(!stroke.IsActive() && !stroke.HasPending());
        CHECK(!history.IsOpen() && history.UndoCount() == undos);
        CHECK(scene.Selection().ComponentCount() == 0);
        CHECK(scene.ComponentCount() == ToolSceneCount);
    }

    CHECK(scene.setup.EditorErrors() == 0 && scene.setup.EditorWarnings() == 0);
}

TEST(TerrainSelectionStep_SkipsRemovedComponents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));
    TransactionHistory& history = scene.setup.History();

    TerrainSelectTool tool;
    const IntVec2 path[] = {IntVec2(1, 0)};
    REQUIRE(StrokeCells(scene, tool, IntVec2(0, 0), path));
    REQUIRE(StrokeCells(scene, tool, IntVec2(2, 1), {}));
    CHECK(scene.Selection().ComponentCount() == 3);
    {
        // 기록 없이 하나를 없앤다. 앞 단계의 목록에는 그 handle이 남는다.
        auto scope = history.BeginUnrecorded();
        REQUIRE(scope);
        TerrainDiscardChangeSink sink;
        const ObjectHandle removed[] = {scene.Component(IntVec2(0, 0))};
        REQUIRE(RemoveTerrainComponents(scene.setup.GetWorld(), scene.guid, removed, sink));
    }

    REQUIRE(history.Undo());
    CHECK(scene.Selection().ComponentCount() == 1 && scene.IsSelected(IntVec2(1, 0)));
    REQUIRE(history.Redo());
    CHECK(scene.Selection().ComponentCount() == 2 && scene.IsSelected(IntVec2(2, 1)));
    CHECK(scene.setup.EditorErrors() == 0);
}

TEST(TerrainEditorTools_NothingChangedLeavesNoUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.setup.level.SaveSettled() && !scene.setup.LevelDirty());
    const usize undos = scene.setup.History().UndoCount();

    TerrainAddTool tool;
    const IntVec2 path[] = {IntVec2(2, 1)};
    REQUIRE(StrokeCells(scene, tool, IntVec2(0, 0), path));
    CHECK(scene.ComponentCount() == ToolSceneCount);
    CHECK(scene.setup.History().UndoCount() == undos);
    CHECK(!scene.setup.LevelDirty());
}

TEST(TerrainEditorTools_BusyHistoryRefuses) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolScene scene(env);
    REQUIRE(scene.Start(env));
    TransactionHistory& history = scene.setup.History();
    {
        editor::TransactionScope other(history, "Other Edit");
        REQUIRE(other.IsOpen());
        TerrainAddTool tool;
        (void)StrokeCells(scene, tool, IntVec2(3, 0), {});
        CHECK(scene.ComponentCount() == ToolSceneCount);
        // 남의 Transaction은 닫거나 취소하지 않는다.
        CHECK(history.IsOpen());
    }

    CHECK(scene.setup.EditorWarnings() > 0);
}

} // namespace rocks::test::terrain_editor::tool_stroke_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
