// render target 주고받기의 기다림 시험이다(Docs/Design/Terrain 17.8절 — 에디터 데이터 빌드): 읽는
// 중인 에셋, 열린 Transaction, 그동안 닫힌 레벨과 사라진 지형과 layer, 시작된 Tryout, 떨어진 셸.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Error.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/EditableContent.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainEditLayerOps.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "TerrainTargetTestSupport.h"

namespace rocks::test::terrain_editor::target_wait_tests_file {

using namespace target_support;

namespace {

using Operation = TerrainTargetOperation;

constexpr uint32 PatternFirst = 25000;
constexpr uint32 PatternStep = 11;
constexpr int32 WaitFrames = 3;
constexpr uint64 ReadOnlyLevelId = 5731;
constexpr StringView ReadOnlyLevelPath = "/Engine/Maps/TargetReadOnly";

struct WaitScene : TargetScene {
    using TargetScene::TargetScene;

    // 지형과 크기가 같은 render target에 값을 담는다.
    bool StartWait(AssetEnv& env) noexcept {
        if (!StartTargets(env)) {
            return false;
        }

        store.Add(TargetId, PixelFormat::RGBA8Unorm, OpsSide, OpsSide);
        pattern = Pattern<uint16>(OpsSide, OpsSide, PatternFirst, PatternStep);
        Fill(*store.Find(TargetId), pattern);
        return true;
    }

    // 결과를 기다리는 가져오기다.
    bool StartReading(TerrainTargetRequest&& request) noexcept {
        capture.Clear();
        store.readFrames = WaitFrames;
        const auto started = transfer.Start(Move(request));
        Update();
        return started && transfer.IsBusy() && store.pending;
    }

    // 도는 요청이 까닭을 남기고 끝났고, 잡은 것이 없는지다.
    bool Stopped(StringView reason) noexcept {
        Update();
        return !transfer.IsBusy() && !Succeeded() && Said(reason) && store.Users() == 0 &&
               !store.pending;
    }

    TerrainHeightImage pattern;
};

} // namespace

// 에셋과 값을 기다리는 동안은 아무것도 바꾸지 않고, 그동안의 요청은 거절한다.
TEST(TerrainTargetWait_WaitsForAssetAndValues) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitScene scene(env);
    REQUIRE(scene.StartWait(env));
    CHECK(!scene.transfer.IsBusy());
    scene.Update();
    CHECK(scene.capture.out.IsEmpty() && scene.capture.err.IsEmpty());

    scene.store.loadFrames = WaitFrames;
    scene.store.readFrames = WaitFrames;
    REQUIRE(scene.transfer.Start(TargetScene::Request(Operation::ImportHeights)));
    // 콘솔 명령 안에서는 아무것도 하지 않는다.
    CHECK(scene.transfer.IsBusy() && scene.store.Users() == 0);
    const TerrainHeightImage before = scene.Heights(OpsBase);
    for (int32 frame = 0; frame < 2 * WaitFrames; ++frame) {
        scene.Update();
        REQUIRE(scene.transfer.IsBusy() && scene.store.Users() == 1);
        CHECK(IsSame(scene.Heights(OpsBase), before));
        CHECK(scene.transfer.Start(TargetScene::Request(Operation::ExportHeights)).Error() ==
              ErrorCode::Busy);
    }

    scene.Update();
    CHECK(!scene.transfer.IsBusy() && scene.Succeeded() && scene.store.Users() == 0);
    CHECK(IsSame(scene.Heights(OpsBase), scene.pattern));
}

// 붓을 누르고 있으면 뗄 때까지 넣지 않는다.
TEST(TerrainTargetWait_WaitsForOpenTransaction) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitScene scene(env);
    REQUIRE(scene.StartWait(env));
    const usize undo = scene.History().UndoCount();
    {
        auto drag = scene.History().BeginToken("Drag");
        REQUIRE(drag && scene.History().IsOpen());
        REQUIRE(scene.transfer.Start(TargetScene::Request(Operation::ImportHeights)));
        for (int32 frame = 0; frame < WaitFrames; ++frame) {
            scene.Update();
            CHECK(scene.transfer.IsBusy() && !scene.store.pending);
        }

        CHECK(!IsSame(scene.Heights(OpsBase), scene.pattern));
    }

    REQUIRE(!scene.History().IsOpen());
    scene.Update();
    CHECK(!scene.transfer.IsBusy() && scene.Succeeded());
    CHECK(IsSame(scene.Heights(OpsBase), scene.pattern));
    CHECK(scene.History().UndoCount() == undo + 1);
}

// 병합한 값은 Transaction이 닫혀야 끝낼 수 있다. 한 layer의 값은 기다리지 않는다.
TEST(TerrainTargetWait_ExportWaitsForOpenTransaction) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitScene scene(env);
    REQUIRE(scene.StartWait(env));
    {
        auto drag = scene.History().BeginToken("Drag");
        REQUIRE(drag && scene.History().IsOpen());
        CHECK(scene.Run(TargetScene::Request(Operation::ExportHeights, "Base")));
        scene.store.Find(TargetId)->calls.Clear();
        scene.capture.Clear();
        REQUIRE(scene.transfer.Start(TargetScene::Request(Operation::ExportHeights)));
        for (int32 frame = 0; frame < WaitFrames; ++frame) {
            scene.Update();
            CHECK(scene.transfer.IsBusy() && scene.store.Find(TargetId)->calls.IsEmpty());
        }
    }

    REQUIRE(!scene.History().IsOpen());
    scene.Update();
    CHECK(!scene.transfer.IsBusy() && scene.Succeeded());
    CHECK(IsSame(TargetScene::HeightsOf(*scene.store.Find(TargetId)), scene.MergedHeights()));
}

// 읽기 전용 레벨에는 넣지 않는다.
TEST(TerrainTargetWait_RefusesReadOnlyLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitScene scene(env);
    REQUIRE(scene.StartWait(env));
    REQUIRE(scene.level.MakeLevel(env, ReadOnlyLevelPath, ReadOnlyLevelId));
    EditorPackageSet& set = scene.Packages();
    REQUIRE(set.Open(FixedId(ReadOnlyLevelId)));
    const auto marked = editor::MarkReadOnlyContent(set, FixedId(ReadOnlyLevelId));
    REQUIRE(marked && marked.Value());
    REQUIRE(scene.level.levels->Close(true));
    REQUIRE(scene.level.levels->Open(FixedId(ReadOnlyLevelId)));
    CHECK(!scene.Run(TargetScene::Request(Operation::ImportHeights)));
    CHECK(scene.Said("the level is read-only") && scene.store.Users() == 0);
    // 내보내기는 받는다. 이 레벨에는 지형이 없다.
    CHECK(!scene.Run(TargetScene::Request(Operation::ExportHeights)));
    CHECK(!scene.Said("read-only"));
}

TEST(TerrainTargetWait_StopsWhenLevelCloses) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitScene scene(env);
    REQUIRE(scene.StartWait(env));
    REQUIRE(scene.level.SaveSettled());
    REQUIRE(scene.StartReading(TargetScene::Request(Operation::ImportHeights)));
    // 같은 레벨을 다시 열어도 앞의 것이 아니다.
    REQUIRE(scene.level.levels->Close(true) && scene.OpenLevel());
    CHECK(scene.Stopped("the level was closed before it finished"));
    CHECK(scene.store.cancels == 1);
    CHECK(!IsSame(scene.Heights(OpsBase), scene.pattern));

    REQUIRE(scene.StartReading(TargetScene::Request(Operation::ImportHeights)));
    REQUIRE(scene.level.levels->Close(true));
    CHECK(scene.Stopped("the level was closed before it finished"));
    CHECK(!scene.Run(TargetScene::Request(Operation::ImportHeights)) &&
          scene.Said("no level is open"));
}

TEST(TerrainTargetWait_StopsWhenTerrainChanges) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitScene scene(env);
    REQUIRE(scene.StartWait(env));
    // 고른 edit layer가 사라지면 맨 아래 layer에 넣지 않는다.
    REQUIRE(scene.StartReading(TargetScene::Request(Operation::ImportHeights, "Upper")));
    scene.store.readFrames = 0;
    {
        auto unrecorded = scene.History().BeginUnrecorded();
        TerrainDiscardChangeSink sink;
        REQUIRE(unrecorded && DeleteTerrainEditLayer(scene.GetWorld(), scene.spawned.owner,
                                                     OpsLayerGuid(OpsUpper), sink));
    }

    CHECK(scene.Stopped("no longer has the edit layer 'Upper'"));
    CHECK(!IsSame(scene.Heights(OpsBase), scene.pattern));

    // 고른 칠 layer가 사라졌다.
    REQUIRE(scene.StartReading(TargetScene::Request(Operation::ImportWeights, "Base", "Rock")));
    scene.store.readFrames = 0;
    {
        auto unrecorded = scene.History().BeginUnrecorded();
        const auto rock = scene.names.TryFind("Rock");
        const auto stone = scene.names.TryIntern("Stone");
        // 이름을 바꾸면 layer info가 떨어진다.
        REQUIRE(unrecorded && rock && stone &&
                RenameTerrainTargetLayer(scene.GetWorld(), scene.spawned.owner, rock.Value(),
                                         stone.Value()));
    }

    CHECK(scene.Stopped("no longer has the paint layer 'Rock'"));

    REQUIRE(scene.StartReading(TargetScene::Request(Operation::ImportHeights)));
    scene.store.readFrames = 0;
    {
        auto unrecorded = scene.History().BeginUnrecorded();
        REQUIRE(unrecorded && scene.GetWorld().DestroyActor(scene.spawned.owner));
    }

    // 없앤 Actor는 프레임 끝에 사라진다.
    REQUIRE(scene.GetWorld().Settle());
    CHECK(scene.Stopped("is no longer in the level"));
}

TEST(TerrainTargetWait_StopsForTryout) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitScene scene(env);
    REQUIRE(scene.StartWait(env));
    REQUIRE(scene.StartReading(TargetScene::Request(Operation::ImportHeights)));
    scene.isTryout = true;
    CHECK(scene.Stopped("cannot run during Tryout"));
    CHECK(!scene.Run(TargetScene::Request(Operation::ExportHeights)) &&
          scene.Said("cannot run during Tryout"));
    scene.isTryout = false;
    CHECK(scene.Run(TargetScene::Request(Operation::ImportHeights)));
}

// 장면이 없으면 시작하지 않고, 기다리는 중에 사라지면 멈춘다.
TEST(TerrainTargetWait_NeedsSceneRenderer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitScene scene(env);
    REQUIRE(scene.StartWait(env));
    scene.store.isReady = false;
    CHECK(!scene.Run(TargetScene::Request(Operation::ExportHeights)) &&
          scene.Said("need the scene renderer"));
    scene.store.isReady = true;
    REQUIRE(scene.StartReading(TargetScene::Request(Operation::ImportHeights)));
    scene.store.isReady = false;
    CHECK(scene.Stopped("need the scene renderer"));
}

// 셸이 떨어지면 도는 것을 그만두고 모두 놓는다.
TEST(TerrainTargetWait_Detaches) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WaitScene scene(env);
    REQUIRE(scene.StartWait(env));
    REQUIRE(scene.Run(TargetScene::Request(Operation::ExportHeights)));
    CHECK(scene.store.Users() == 1);
    REQUIRE(scene.StartReading(TargetScene::Request(Operation::ImportHeights)));
    CHECK(scene.store.Users() == 2);
    scene.transfer.Detach();
    CHECK(!scene.transfer.IsBusy() && scene.store.Users() == 0 && scene.store.cancels == 1);
    CHECK(scene.Said("closing the project"));
    scene.capture.Clear();
    scene.transfer.Detach();
    CHECK(scene.capture.err.IsEmpty());
}

} // namespace rocks::test::terrain_editor::target_wait_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
