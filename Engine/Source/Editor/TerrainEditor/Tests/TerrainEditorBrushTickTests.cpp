// 스크립트 brush의 EditorTick과 프로그램을 다시 불러온 때의 시험이다(Docs/Design/Terrain 18.7절,
// 18.8절 — 에디터 데이터 빌드).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <TestSupport/Test.h>

#include "TerrainEditorBrushRunTestSupport.h"

namespace rocks::test::terrain_editor::brush_tick_tests_file {

namespace {

constexpr int32 TickRaise = 40;
constexpr uint32 TickMovingFrames = 8;

struct TickSeen {
    uint32 ticked = 0;
    double seconds = 0.0;
};

TickSeen TicksOf(BrushRunScene& scene, ObjectHandle brush) noexcept {
    TickSeen seen;
    scene.Change(brush, [&](TestTerrainBrush& value) noexcept {
        seen = {.ticked = value.ticked, .seconds = value.tickedSeconds};
    });
    return seen;
}

uint32 InitializedOf(BrushRunScene& scene, ObjectHandle brush) noexcept {
    uint32 initialized = 0;
    scene.Change(brush, [&](TestTerrainBrush& value) noexcept { initialized = value.initialized; });
    return initialized;
}

} // namespace

// 모든 brush가 지난 시간을 받는다. 열린 Transaction이 있으면 부르지 않고 다음에 합쳐 준다.
TEST(TerrainEditorBrushes_TickWaitsForOpenEdit) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle first = scene.AddRaise(OpsBase, TickRaise);
    const ObjectHandle second = scene.AddRaise(OpsBase, TickRaise, 1);
    scene.Brushes().TickBrushes(0.5);
    CHECK(TicksOf(scene, first).ticked == 1 && TicksOf(scene, first).seconds == 0.5);
    CHECK(TicksOf(scene, second).ticked == 1);

    auto opened = scene.editor.History().Begin("Edit");
    REQUIRE(opened);
    scene.Brushes().TickBrushes(0.25);
    CHECK(TicksOf(scene, first).ticked == 1);
    CHECK(scene.editor.History().Cancel(opened.Value()));
    scene.Brushes().TickBrushes(0.25);
    CHECK(TicksOf(scene, first).ticked == 2 && TicksOf(scene, first).seconds == 1.0);
}

// 실패한 brush만 멈추고 한 번 알린다. 다시 불러오거나 다시 해 보라고 하면 부른다.
TEST(TerrainEditorBrushes_FailedTickStopsUntilReload) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle broken = scene.AddRaise(OpsBase, TickRaise);
    const ObjectHandle good = scene.AddRaise(OpsBase, TickRaise, 1);
    scene.Change(broken, [](TestTerrainBrush& value) noexcept {
        value.tickError = ErrorCode::DependencyFailed;
    });
    scene.Brushes().TickBrushes(0.5);
    scene.Brushes().TickBrushes(0.5);
    CHECK(TicksOf(scene, broken).ticked == 1 && TicksOf(scene, good).ticked == 2);
    CHECK(scene.editor.EditorWarnings() == 1);

    scene.Brushes().RetryFailed();
    scene.Brushes().TickBrushes(0.5);
    CHECK(TicksOf(scene, broken).ticked == 2 && scene.editor.EditorWarnings() == 2);

    scene.Change(broken,
                 [](TestTerrainBrush& value) noexcept { value.tickError = ErrorCode::None; });
    scene.Brushes().TickBrushes(0.5);
    CHECK(TicksOf(scene, broken).ticked == 2);
    scene.Brushes().NoteReloaded();
    scene.Brushes().TickBrushes(0.5);
    scene.Brushes().TickBrushes(0.5);
    CHECK(TicksOf(scene, broken).ticked == 4 && scene.editor.EditorWarnings() == 2);
}

// EditorTick에서 옮긴 brush는 그 프레임의 견주기가 찾아 다시 그린다.
TEST(TerrainEditorBrushes_TickMovesBrush) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, TickRaise);
    scene.Settle();
    REQUIRE(scene.Rendered(brush) == 1);
    scene.Brushes().TickBrushes(0.5);
    scene.Settle();
    CHECK(scene.Rendered(brush) == 1);
    scene.Change(brush, [](TestTerrainBrush& value) noexcept { value.tickMove = 100.0; });
    scene.Brushes().TickBrushes(0.5);
    scene.Settle();
    CHECK(scene.Rendered(brush) == 2);
    CHECK(scene.IsFlat(BrushRunFlat + TickRaise) && scene.IsCurrent(1));
}

// 프레임마다 옮기는 brush의 결과도 들어간다. 멈추면 맞는 결과로 끝난다.
TEST(TerrainEditorBrushes_BrushMovingEveryFrameIsApplied) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, TickRaise);
    scene.Change(brush, [](TestTerrainBrush& value) noexcept { value.tickMove = 100.0; });
    const auto run = [&]() noexcept {
        for (uint32 frame = 0; frame < TickMovingFrames; ++frame) {
            scene.Brushes().TickBrushes(0.5);
            scene.Frame();
        }
    };
    run();
    CHECK(scene.IsFlat(BrushRunFlat + TickRaise));
    CHECK(scene.renderer.cancelled == 0 && scene.renderer.groups > 1);
    usize rows = 0;
    CHECK(scene.StaleKinds(rows) == TerrainMergeKind::Heightmap && rows == 1);

    // 프레임마다 다시 실패해도 한 번 알린다.
    scene.OnRender(brush, [](TestTerrainBrush&, const TerrainBrushLayer&) noexcept -> Result<void> {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    });
    run();
    CHECK(scene.Brushes().Failures().Size() == 1 && scene.editor.EditorWarnings() == 1);
    CHECK(scene.IsFlat(BrushRunFlat + TickRaise));

    scene.Raise(brush, TickRaise * 2);
    scene.Change(brush, [](TestTerrainBrush& value) noexcept { value.tickMove = 0.0; });
    scene.Brushes().RequestAll();
    scene.Settle();
    CHECK(scene.IsFlat(BrushRunFlat + TickRaise * 2) && scene.IsCurrent(1));
    CHECK(scene.Brushes().Failures().IsEmpty());
}

// 다시 불러와도 코드가 그대로면 그리지 않는다. 다음에 그릴 때는 Initialize부터 부른다.
TEST(TerrainEditorBrushes_ReloadInitializesAgain) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, TickRaise);
    scene.Settle();
    scene.Brushes().RequestAll();
    scene.Settle();
    REQUIRE(scene.Rendered(brush) == 2 && InitializedOf(scene, brush) == 1);
    scene.Brushes().NoteReloaded();
    scene.Settle();
    CHECK(scene.Rendered(brush) == 2);
    scene.Brushes().RequestAll();
    scene.Settle();
    CHECK(scene.Rendered(brush) == 3 && InitializedOf(scene, brush) == 2);
}

} // namespace rocks::test::terrain_editor::brush_tick_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
