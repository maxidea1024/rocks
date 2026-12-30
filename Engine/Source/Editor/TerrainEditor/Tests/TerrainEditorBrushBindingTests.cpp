// 에디터에서 새 스크립트 brush 붙이기의 시험이다(Docs/Design/Terrain 18.9절 — 에디터 데이터 빌드):
// 놓기와 붙이기가 undo 하나인지, 붙일 곳을 주는 함수, 문제 알림.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Delegate.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <TerrainEditor/TerrainEditorBrushBindings.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushBinding.h>
#include <TestSupport/Test.h>

#include "../../../Runtime/Terrain/Tests/TerrainBrushTestSupport.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::brush_binding_tests_file {

using editor::TransactionScope;

namespace {

// 처리기를 단 지형과 brush의 형이다.
struct BrushBindingScene {
    BrushBindingScene() noexcept
        : editor(OpsLayerCount, false, true),
          types(editor.scene.fixture.types, editor.scene.fixture.world),
          merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(),
                TerrainTestSplineModulation(), TerrainTestSplineMeshes()) {
        ready = editor.ready && merge.Attach().IsOk();
    }

    ~BrushBindingScene() {
        merge.Detach();
        // 편집 객체가 World를 빌린다. 형을 풀기 전에 World가 사라지므로 먼저 없앤다.
        editor.editing.Reset();
    }

    ObjectHandle Create() noexcept {
        auto brush = rocks::editor::SpawnActorRecorded<TestTerrainBrush>(editor.History(),
                                                                         editor.GetWorld());
        CHECK(brush);
        return brush ? brush.Value() : ObjectHandle{};
    }

    TerrainScriptBrushProblem Problem(ObjectHandle brush) noexcept {
        auto problem = TerrainScriptBrushBinding::Check(editor.GetWorld(), brush);
        CHECK(problem);
        return problem ? problem.Value() : TerrainScriptBrushProblem::Unbound;
    }

    Guid LayerOf(ObjectHandle brush) noexcept {
        Guid layer{};
        CHECK(editor.GetWorld().With<TerrainBrush>(
            brush, [&](TerrainBrush& value) noexcept { layer = value.EditLayer(); }));
        return layer;
    }

    EditorScene editor;
    TerrainBrushTypes types;
    OpsPaintTable paint;
    TerrainEditorMerge merge;
    bool ready = false;
};

} // namespace

// brush를 놓으면 같은 Transaction에서 설정하고 붙는다. undo 하나가 모두 되돌리고 redo가 그대로
// 살린다.
TEST(TerrainEditorBrushBinding_PlacesInOneTransaction) {
    BrushBindingScene scene;
    REQUIRE(scene.ready);
    editor::TransactionHistory& history = scene.editor.History();
    TerrainWorldSubsystem& subsystem = scene.editor.scene.Subsystem();
    const usize undoCount = history.UndoCount();
    ObjectHandle brush{};
    {
        TransactionScope scope(history, "Add Brush");
        brush = scene.Create();
        REQUIRE(!brush.IsNull());
        // 스크립트가 처음 놓일 때 끄는 값이다. undo와 redo를 지나도 남아야 한다.
        CHECK(scene.editor.GetWorld().With<TestTerrainBrush>(
            brush, [](TestTerrainBrush& value) noexcept { value.affectsHeight = false; }));
    }

    REQUIRE(history.UndoCount() == undoCount + 1);
    // placed는 저장하지 않는 멤버다. redo가 저장한 값으로 다시 만든 brush에서는 0이고, 0으로 남는
    // 것이 CallPlaced를 다시 부르지 않았다는 증거다.
    const auto isPlaced = [&](uint32 placedCalls) noexcept {
        CHECK(scene.Problem(brush) == TerrainScriptBrushProblem::None);
        CHECK(scene.LayerOf(brush) == OpsLayerGuid(OpsBase));
        CHECK(scene.editor.GetWorld().With<TestTerrainBrush>(
            brush, [placedCalls](TestTerrainBrush& value) noexcept {
                CHECK(value.placed == placedCalls);
                CHECK(value.IsPlaced() && !value.AffectsHeight());
            }));
    };
    isPlaced(1);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(subsystem.Brushes().IsEmpty());
        REQUIRE(history.Redo());
        REQUIRE(subsystem.Brushes().Size() == 1);
        isPlaced(0);
    }

    // 다른 편집은 이미 놓은 brush를 건드리지 않는다.
    {
        TransactionScope scope(history, "Add Brush");
        REQUIRE(!scene.Create().IsNull());
    }

    isPlaced(0);
    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);
}

// 붙일 곳을 주는 함수가 있으면 그곳에 붙는다. 비우면 다시 자리에서 고른다.
TEST(TerrainEditorBrushBinding_UsesPlaceSource) {
    BrushBindingScene scene;
    REQUIRE(scene.ready);
    editor::TransactionHistory& history = scene.editor.History();
    TerrainEditorBrushBindings& bindings = scene.merge.BrushBindings();
    bindings.SetPlaceSource(Delegate<TerrainScriptBrushPlace()>::CreateLambda(
        [owner = scene.editor.scene.owner]() noexcept {
            return TerrainScriptBrushPlace{.terrain = owner, .layer = OpsLayerGuid(OpsUpper)};
        }));
    ObjectHandle brush{};
    {
        TransactionScope scope(history, "Add Brush");
        brush = scene.Create();
        REQUIRE(!brush.IsNull());
    }

    CHECK(scene.LayerOf(brush) == OpsLayerGuid(OpsUpper));
    bindings.SetPlaceSource({});
    {
        TransactionScope scope(history, "Add Brush");
        brush = scene.Create();
        REQUIRE(!brush.IsNull());
    }

    CHECK(scene.LayerOf(brush) == OpsLayerGuid(OpsBase));
}

// 기록 없이 만든 brush는 붙지 않고, 문제는 한 번만 알린다. 고쳤다가 다시 생기면 다시 알린다.
TEST(TerrainEditorBrushBinding_ReportsOnce) {
    BrushBindingScene scene;
    REQUIRE(scene.ready);
    World& world = scene.editor.GetWorld();
    ObjectHandle brush{};
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        auto spawned = world.SpawnActor<TestTerrainBrush>();
        REQUIRE(spawned);
        brush = spawned.Value();
    }

    CHECK(scene.Problem(brush) == TerrainScriptBrushProblem::Unbound);
    TerrainEditorBrushBindings& bindings = scene.merge.BrushBindings();
    const uint32 warnings = scene.editor.EditorWarnings();
    bindings.ReportProblems();
    bindings.ReportProblems();
    CHECK(scene.editor.EditorWarnings() == warnings + 1);
    {
        TransactionScope scope(scene.editor.History(), "Assign Brush");
        auto bound = TerrainScriptBrushBinding::Bind(world, brush, {});
        REQUIRE(bound && bound.Value() == TerrainScriptBrushProblem::None);
    }

    bindings.ReportProblems();
    CHECK(scene.editor.EditorWarnings() == warnings + 1);
    REQUIRE(scene.editor.History().Undo());
    bindings.ReportProblems();
    CHECK(scene.editor.EditorWarnings() == warnings + 2);
}

} // namespace rocks::test::terrain_editor::brush_binding_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
