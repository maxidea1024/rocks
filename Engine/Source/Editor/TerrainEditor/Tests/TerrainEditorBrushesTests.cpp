// 스크립트 brush를 그려 결과를 지형에 넣는 일의 시험이다(Docs/Design/Terrain 18.6절, 18.7절 —
// 에디터 데이터 빌드): 차례, 멈춤, 실패와 다시 하기, 도는 동안의 변화, 취소, 갱신 요청. GPU 대신
// 메모리에 그린다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/Vector3.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Render/TerrainConsoleSettings.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>

#include "TerrainEditorBrushRunTestSupport.h"

namespace rocks::test::terrain_editor::brushes_tests_file {

namespace {

constexpr int32 BrushesRaise = 40;

} // namespace

// 놓은 brush가 돌아 결과가 그 layer 바로 뒤에 들어간다. 끝나면 더 돌지 않고 render target과 프레임
// 요구를 거둔다.
TEST(TerrainEditorBrushes_AppliesAndStops) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, BrushesRaise);
    TerrainWorldSubsystem& subsystem = scene.editor.scene.Subsystem();
    scene.Frame();
    // 결과를 기다리는 동안 앞의 모양이 보인다.
    CHECK(scene.renderer.IsDrawing() && scene.Brushes().IsBusy());
    CHECK(subsystem.WantsEditorFrame());
    CHECK(scene.IsFlat(BrushRunFlat));
    usize rows = 0;
    CHECK(scene.StaleKinds(rows) == TerrainMergeKind::Heightmap && rows == 1);
    CHECK(scene.Brushes().LastRun().targets == 0);
    scene.Settle();
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise));
    CHECK(scene.IsCurrent(1));
    CHECK(scene.Rendered(brush) == 1);
    const TerrainBrushRunTimes& times = scene.Brushes().LastRun();
    CHECK(times.targets == 1 && times.sizeX > 1 && times.sizeY > 1);
    CHECK(times.terrainGuid == OpsTerrainGuid() && times.layer == OpsLayerGuid(OpsBase));
    CHECK(scene.renderer.groups == 1 && scene.renderer.taken == 1);
    CHECK(scene.renderer.LiveCount() == 0);
    CHECK(!subsystem.WantsEditorFrame());
    scene.Change(brush, [](TestTerrainBrush& value) noexcept {
        CHECK(value.initialized == 1);
        CHECK(!value.seenInput.IsNull() && !value.seenOutput.IsNull());
        CHECK(value.seenInput != value.seenOutput);
    });
    for (uint32 frame = 0; frame < 3; ++frame) {
        scene.Frame();
    }

    CHECK(scene.renderer.groups == 1);
    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);
}

// 저장하고 다시 연 것처럼 처리기를 새로 달아도 맞는 결과는 다시 그리지 않는다.
TEST(TerrainEditorBrushes_KeepsResultsAfterReattach) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddRaise(OpsBase, BrushesRaise);
    scene.Settle();
    scene.merge.Detach();
    REQUIRE(scene.merge.Attach());
    scene.Settle();
    CHECK(scene.renderer.groups == 1);
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise) && scene.IsCurrent(1));
}

// 한 layer의 brush 둘은 차례대로 앞의 결과를 받고, 묶음은 하나다.
TEST(TerrainEditorBrushes_ChainsBrushesInOrder) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle second = scene.AddRaise(OpsBase, 0, 1);
    const ObjectHandle first = scene.AddRaise(OpsBase, BrushesRaise, 0);
    // 저장되는 값이 모두 같은 brush끼리는 차례를 바꿔도 다시 그리지 않는다. 자리로 구별한다.
    scene.Change(second, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetActorLocation(Vec3d(100.0, 0.0, 0.0)));
    });
    // 앞의 결과를 두 배로 한다. 차례가 바뀌면 값이 다르다.
    scene.OnRender(
        second,
        [&scene](TestTerrainBrush& value, const TerrainBrushLayer&) noexcept -> Result<void> {
            scene.renderer.DrawHeights(value.OutputTarget(),
                                       [](float height) noexcept { return height * 2.0f; });
            return Result<void>::Success();
        });
    scene.Settle();
    constexpr int32 middle = static_cast<int32>(TerrainHeightCodec::DefaultHeight);
    constexpr int32 base = static_cast<int32>(OpsBaseHeight) - middle;
    CHECK(scene.renderer.groups == 1);
    CHECK(scene.IsFlat(middle + (base + BrushesRaise) * 2 + BrushRunUpperOffset));

    // 차례를 바꾸면 다시 돈다.
    scene.Change(first, [](TestTerrainBrush& value) noexcept { CHECK(value.SetOrder(2)); });
    scene.Settle();
    CHECK(scene.renderer.groups == 2);
    CHECK(scene.IsFlat(middle + base * 2 + BrushesRaise + BrushRunUpperOffset));
}

// 아래 layer의 결과가 바뀌면 위 layer의 단도 돈다. 위의 것만 바뀌면 아래는 그대로다.
TEST(TerrainEditorBrushes_RunsLowerStagesFirst) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle upper = scene.AddRaise(OpsUpper, 7);
    const ObjectHandle lower = scene.AddRaise(OpsBase, BrushesRaise);
    scene.Settle();
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise + 7) && scene.IsCurrent(2));
    CHECK(scene.Rendered(lower) == 1 && scene.Rendered(upper) == 1);
    scene.Change(upper, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetActorLocation(Vec3d(100.0, 0.0, 0.0)));
    });
    scene.Settle();
    CHECK(scene.Rendered(lower) == 1 && scene.Rendered(upper) == 2);
    scene.Raise(lower, BrushesRaise * 2);
    scene.Change(lower, [](TestTerrainBrush& value) noexcept { value.RequestUpdate(); });
    scene.Settle();
    CHECK(scene.Rendered(lower) == 2 && scene.Rendered(upper) == 3);
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise * 2 + 7) && scene.IsCurrent(2));
}

// brush를 숨기거나 없애면 결과가 사라지고 아무것도 그리지 않는다.
TEST(TerrainEditorBrushes_RemovesResultsOfGoneBrushes) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, BrushesRaise);
    scene.Settle();
    scene.Change(brush,
                 [](TestTerrainBrush& value) noexcept { CHECK(value.SetBrushVisible(false)); });
    scene.Settle();
    CHECK(scene.IsFlat(BrushRunFlat) && scene.IsCurrent(0));
    CHECK(scene.renderer.groups == 1);
    scene.Change(brush,
                 [](TestTerrainBrush& value) noexcept { CHECK(value.SetBrushVisible(true)); });
    scene.Settle();
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise) && scene.IsCurrent(1));
    CHECK(scene.renderer.groups == 2);
    REQUIRE(scene.GetWorld().DestroyActor(brush));
    REQUIRE(scene.GetWorld().Settle());
    scene.Settle();
    CHECK(scene.IsFlat(BrushRunFlat) && scene.IsCurrent(0));
}

// 스크립트가 실패하면 앞의 결과가 남고 한 번 알린다. 상태가 바뀌거나 요청이 와야 다시 한다. 입력만
// 바뀐 것으로는 하지 않는다.
TEST(TerrainEditorBrushes_KeepsResultWhenScriptFails) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, BrushesRaise);
    scene.Settle();
    scene.OnRender(brush, [](TestTerrainBrush&, const TerrainBrushLayer&) noexcept -> Result<void> {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    });
    scene.Change(brush, [](TestTerrainBrush& value) noexcept { value.RequestUpdate(); });
    scene.Settle();
    const Span<const TerrainBrushFailure> failures = scene.Brushes().Failures();
    REQUIRE(failures.Size() == 1);
    CHECK(failures[0].brush == brush && failures[0].layer == OpsLayerGuid(OpsBase));
    CHECK(failures[0].reason == TerrainBrushFailureReason::Script);
    CHECK(failures[0].error == ErrorCode::DependencyFailed);
    CHECK(scene.renderer.cancelled == 1 && scene.renderer.LiveCount() == 0);
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise));
    CHECK(scene.editor.EditorWarnings() == 1);
    const uint32 rendered = scene.Rendered(brush);
    // 앞 결과에 입력의 차이를 더한 임시 값이 보인다.
    scene.SetBase(static_cast<uint16>(OpsBaseHeight + 10));
    scene.Settle();
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise + 10));
    CHECK(scene.Rendered(brush) == rendered && scene.editor.EditorWarnings() == 1);
    usize rows = 0;
    CHECK(scene.StaleKinds(rows) == TerrainMergeKind::Heightmap);

    // 고친 뒤 옮기면 다시 돈다.
    scene.Raise(brush, BrushesRaise);
    scene.Change(brush, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetActorLocation(Vec3d(0.0, 100.0, 0.0)));
    });
    scene.Settle();
    CHECK(scene.Brushes().Failures().IsEmpty());
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise + 10) && scene.IsCurrent(1));
}

// 거절된 그리기는 "그리지 않음"이 아니라 실패다. 여럿이면 어느 brush인지 안다. 입력에 그리는 것도
// 거절이다.
TEST(TerrainEditorBrushes_NamesBrushOfRefusedDraw) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddRaise(OpsBase, BrushesRaise, 0);
    const ObjectHandle wrong = scene.AddRaise(OpsBase, 0, 1);
    scene.OnRender(
        wrong,
        [&scene](TestTerrainBrush& value, const TerrainBrushLayer&) noexcept -> Result<void> {
            scene.renderer.DrawHeights(value.InputTarget(),
                                       [](float height) noexcept { return height; });
            return Result<void>::Success();
        });
    scene.Settle();
    REQUIRE(scene.Brushes().Failures().Size() == 1);
    CHECK(scene.Brushes().Failures()[0].brush == wrong);
    CHECK(scene.Brushes().Failures()[0].reason == TerrainBrushFailureReason::Draw);
    CHECK(scene.IsFlat(BrushRunFlat));
    // 다시 해 보게 하면 한 번 더 돈다.
    scene.Raise(wrong, 1);
    scene.Brushes().RetryFailed();
    scene.Settle();
    CHECK(scene.Brushes().Failures().IsEmpty());
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise + 1));
}

// 묶음의 실패, 수가 아닌 높이, 만들지 못한 render target이다.
TEST(TerrainEditorBrushes_ReportsOtherFailures) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, BrushesRaise);
    const auto failure = [&]() noexcept {
        const Span<const TerrainBrushFailure> failures = scene.Brushes().Failures();
        CHECK(failures.Size() == 1 && failures[0].brush == brush);
        return failures.Size() == 1 ? failures[0] : TerrainBrushFailure{};
    };
    scene.Frame();
    REQUIRE(scene.renderer.IsDrawing());
    scene.renderer.Complete(ErrorCode::UnsupportedCapability);
    scene.Settle();
    CHECK(failure().reason == TerrainBrushFailureReason::Draw);
    CHECK(failure().error == ErrorCode::UnsupportedCapability);
    CHECK(scene.renderer.groups == 1 && scene.renderer.LiveCount() == 0);

    scene.OnRender(
        brush,
        [&scene](TestTerrainBrush& value, const TerrainBrushLayer&) noexcept -> Result<void> {
            scene.renderer.DrawHeights(value.OutputTarget(), [](float) noexcept {
                return platform::PlatformMath::QuietNaN<float>();
            });
            return Result<void>::Success();
        });
    scene.Brushes().RequestAll();
    scene.Settle();
    CHECK(failure().reason == TerrainBrushFailureReason::Value);

    scene.renderer.createError = ErrorCode::InvalidArgument;
    scene.Brushes().RequestAll();
    scene.Settle();
    CHECK(failure().reason == TerrainBrushFailureReason::Target);
    CHECK(scene.editor.EditorWarnings() == 3);
    CHECK(scene.IsFlat(BrushRunFlat));
}

// 장치를 잃으면 조용히 다시 하고, 되풀이되면 새 연결을 기다린다.
TEST(TerrainEditorBrushes_WaitsForConnectionAfterLoss) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddRaise(OpsBase, BrushesRaise);
    uint32 frames = 0;
    for (; frames < BrushRunMaxFrames && (frames == 0 || scene.Brushes().IsBusy()); ++frames) {
        scene.renderer.Complete(ErrorCode::Destroyed);
        scene.merge.Tick();
    }

    CHECK(frames < BrushRunMaxFrames);
    CHECK(scene.renderer.groups == 4 && !scene.Brushes().IsBusy());
    CHECK(scene.Brushes().Failures().IsEmpty() && scene.editor.EditorWarnings() == 0);
    ++scene.renderer.connection;
    scene.Settle();
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise) && scene.IsCurrent(1));

    // 그릴 수 없는 동안에는 낡음만 적고 프레임을 요구하지 않는다.
    scene.renderer.isReady = false;
    scene.SetBase(static_cast<uint16>(OpsBaseHeight + 10));
    scene.Settle();
    usize rows = 0;
    CHECK(scene.StaleKinds(rows) == TerrainMergeKind::Heightmap);
    CHECK(!scene.editor.scene.Subsystem().WantsEditorFrame());
    scene.renderer.isReady = true;
    scene.Settle();
    CHECK(scene.IsCurrent(1));
}

// 도는 동안 brush가 바뀌면 부른 때의 결과를 넣고 다시 돈다. 지워지거나 하나가 더해지면 버린다.
TEST(TerrainEditorBrushes_KeepsResultOfChangedBrush) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, BrushesRaise);
    scene.Frame();
    REQUIRE(scene.renderer.IsDrawing());
    scene.Raise(brush, BrushesRaise * 2);
    scene.Change(brush, [](TestTerrainBrush& value) noexcept {
        CHECK(value.SetActorLocation(Vec3d(100.0, 0.0, 0.0)));
    });
    scene.Settle();
    CHECK(scene.renderer.groups == 2);
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise * 2) && scene.IsCurrent(1));

    // brush가 늘면 앞의 결과에는 그것이 없다.
    scene.Brushes().RequestAll();
    scene.Frame();
    REQUIRE(scene.renderer.IsDrawing());
    const ObjectHandle second = scene.AddRaise(OpsBase, BrushesRaise, 1);
    scene.Frame();
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise * 2));
    scene.Settle();
    CHECK(scene.renderer.groups == 4);
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise * 3) && scene.IsCurrent(1));
    REQUIRE(scene.GetWorld().DestroyActor(second));
    REQUIRE(scene.GetWorld().Settle());
    scene.Settle();
    REQUIRE(scene.renderer.groups == 5);

    scene.Brushes().RequestAll();
    scene.Frame();
    REQUIRE(scene.renderer.IsDrawing());
    REQUIRE(scene.GetWorld().DestroyActor(brush));
    REQUIRE(scene.GetWorld().Settle());
    scene.Settle();
    CHECK(scene.IsFlat(BrushRunFlat) && scene.IsCurrent(0));
    CHECK(scene.renderer.groups == 6 && scene.renderer.LiveCount() == 0);
}

// 도는 동안 입력만 바뀌면 결과를 넣고 다시 돈다.
TEST(TerrainEditorBrushes_StoresResultOfOldInput) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, BrushesRaise);
    scene.Frame();
    REQUIRE(scene.renderer.IsDrawing());
    scene.SetBase(static_cast<uint16>(OpsBaseHeight + 10));
    scene.Settle();
    CHECK(scene.Rendered(brush) == 2);
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise + 10) && scene.IsCurrent(1));
}

// 열린 Transaction이 있으면 시작하지도 넣지도 않는다.
TEST(TerrainEditorBrushes_WaitsForOpenTransaction) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddRaise(OpsBase, BrushesRaise);
    {
        editor::TransactionScope scope(scene.editor.History(), "Hold");
        scene.Frame();
        CHECK(scene.renderer.groups == 0);
    }

    scene.Frame();
    REQUIRE(scene.renderer.IsDrawing());
    {
        editor::TransactionScope scope(scene.editor.History(), "Hold");
        scene.Frame();
        CHECK(scene.IsFlat(BrushRunFlat) && scene.Brushes().IsBusy());
    }

    scene.Settle();
    CHECK(scene.renderer.groups == 1);
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise) && scene.IsCurrent(1));
}

// 취소하면 render target을 놓고, 다음 프레임이 처음부터 다시 한다. 요청도 잃지 않는다.
TEST(TerrainEditorBrushes_RestartsAfterCancel) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, BrushesRaise);
    scene.Settle();
    scene.Raise(brush, BrushesRaise * 2);
    scene.Brushes().RequestAll();
    scene.Frame();
    REQUIRE(scene.renderer.IsDrawing());
    scene.Brushes().Cancel();
    CHECK(!scene.renderer.IsDrawing() && scene.renderer.LiveCount() == 0);
    CHECK(!scene.editor.scene.Subsystem().WantsEditorFrame());
    scene.Settle();
    CHECK(scene.renderer.groups == 3);
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise * 2) && scene.IsCurrent(1));
}

// RenderLayer 안에서 갱신을 요청하거나 스스로 옮기는 brush도 멈춘다.
TEST(TerrainEditorBrushes_SelfChangingBrushStops) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, 0);
    scene.OnRender(brush,
                   [](TestTerrainBrush& value, const TerrainBrushLayer&) noexcept -> Result<void> {
                       value.RequestUpdate();
                       return value.SetActorLocation(value.ActorLocation() + Vec3d(1.0, 0.0, 0.0));
                   });
    scene.Settle();
    CHECK(scene.Rendered(brush) == 1 && scene.IsCurrent(1));
    scene.Frame();
    CHECK(scene.Rendered(brush) == 1);
}

// 지형을 옮기면 Initialize부터 다시 부른다.
TEST(TerrainEditorBrushes_InitializesAgainWhenTerrainMoves) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, BrushesRaise);
    scene.Settle();
    scene.Brushes().RequestAll();
    scene.Settle();
    scene.Change(brush, [](TestTerrainBrush& value) noexcept {
        CHECK(value.rendered == 2 && value.initialized == 1);
    });
    REQUIRE(scene.GetWorld().With<Actor>(scene.editor.scene.owner, [](Actor& actor) noexcept {
        CHECK(actor.SetActorLocation(Vec3d(500.0, 0.0, 0.0)));
    }));
    scene.Settle();
    scene.Change(brush, [](TestTerrainBrush& value) noexcept {
        CHECK(value.rendered == 3 && value.initialized == 2);
    });
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise) && scene.IsCurrent(1));
}

// 지형 하나의 단이 실패해도 다른 지형의 단은 돈다. 지형은 돌아가며 고른다.
TEST(TerrainEditorBrushes_FailureKeepsOtherTerrains) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    constexpr Guid OtherGuid{0x4f54484552ull, 2};
    OpsSpawned other;
    REQUIRE(OpsSpawnTerrain(scene.GetWorld(), scene.editor.scene.fixture.names, OpsLayerCount,
                            false, {}, other, OtherGuid));
    const ObjectHandle broken = scene.AddRaise(OpsBase, BrushesRaise);
    auto ref = scene.GetWorld().MakeEntityRef(TerrainAllocator(), other.owner);
    REQUIRE(ref);
    scene.Change(broken,
                 [&](TestTerrainBrush& value) noexcept { CHECK(value.SetTerrain(ref.Value())); });
    scene.OnRender(broken,
                   [](TestTerrainBrush&, const TerrainBrushLayer&) noexcept -> Result<void> {
                       return Result<void>::Failure(ErrorCode::DependencyFailed);
                   });
    (void)scene.AddRaise(OpsBase, BrushesRaise);
    scene.Settle();
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise) && scene.IsCurrent(1));
    const Span<const TerrainBrushFailure> failures = scene.Brushes().Failures();
    REQUIRE(failures.Size() == 1);
    CHECK(failures[0].terrainGuid == OtherGuid && failures[0].brush == broken);
    CHECK(failures[0].reason == TerrainBrushFailureReason::Script);
}

// 콘솔 명령은 맞는 결과도 다시 그린다. 한 번 부르면 한 번 돈다.
TEST(TerrainEditorBrushes_ConsoleCommandRunsAgain) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    REQUIRE(terrain::RegisterTerrainConsoleSettings(settings.Context()));
    REQUIRE((settings.Context().Sync() && settings.Context().CompleteStartup()));
    BrushRunScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle brush = scene.AddRaise(OpsBase, BrushesRaise);
    scene.Settle();
    scene.Raise(brush, BrushesRaise * 2);
    scene.Brushes().RunCommands();
    scene.Settle();
    CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise) && scene.Rendered(brush) == 1);
    REQUIRE(settings.Context().ExecuteConsoleLine("terrain.update_brushes", nullptr));
    REQUIRE(settings.Context().Sync());
    for (uint32 repeat = 0; repeat < 2; ++repeat) {
        scene.Brushes().RunCommands();
        scene.Settle();
        CHECK(scene.IsFlat(BrushRunFlat + BrushesRaise * 2) && scene.Rendered(brush) == 2);
    }
}

} // namespace rocks::test::terrain_editor::brushes_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
