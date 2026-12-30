#include "StreamingWorldTestSupport.h"

#include <Base/InitializerList.h>

// 셀 다시 올리기의 시험이다(Docs/Design/EngineRuntime 44.16절, 게임 네트워킹 6.50절):
// World::RequestLevelReload를 받은 셀을 다음 판정이 내렸다 다시 올린다.
namespace rocks::world_streaming_reload_tests_file {

using namespace streaming_world_test;

// 부탁한 자리에서는 내리지 않는다. 다음 프레임에 새 Level로 바뀌고, 부탁은 한 번만 쓴다.
TEST(WorldStreamingReload_ReplacesTheCellLevel) {
    StreamingScene scene({.cells = 2, .stacked = true});
    REQUIRE(scene.ready && scene.Frame());
    const ObjectHandle first = scene.streaming->CellLevel(0);
    const ObjectHandle other = scene.streaming->CellLevel(1);
    REQUIRE(!first.IsNull() && !other.IsNull());
    REQUIRE(scene.world->RequestLevelReload(first));
    // 거듭 부탁해도 한 번이다.
    REQUIRE(scene.world->RequestLevelReload(first));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.streaming->CellLevel(0) == first);
    CHECK(scene.control.cells[0].starts == 1);

    REQUIRE(scene.Frames(3));
    const ObjectHandle second = scene.streaming->CellLevel(0);
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(!second.IsNull() && second != first);
    CHECK(!scene.world->HasLevel(first));
    CHECK(scene.CellLevels() == 2);
    CHECK(scene.control.cells[0].starts == 2);
    CHECK(scene.streaming->Stats().activatedCells == 3);
    CHECK(scene.streaming->Stats().deactivatedCells == 1);
    // 다른 셀은 그대로다.
    CHECK(scene.streaming->CellLevel(1) == other);
    CHECK(scene.control.cells[1].starts == 1);

    // 새 Level도 다시 부탁할 수 있다.
    REQUIRE(scene.world->RequestLevelReload(second));
    REQUIRE(scene.Frames(2));
    CHECK(scene.streaming->CellLevel(0) != second);
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.control.cells[0].starts == 3);
}

// 옛 Level을 내리는 프레임에 준비를 건다. 준비가 늦어도 옛 Level은 돌아오지 않는다.
TEST(WorldStreamingReload_PreparesWhileTheOldLevelLeaves) {
    StreamingScene scene;
    REQUIRE(scene.ready && scene.Frame());
    const ObjectHandle first = scene.streaming->CellLevel(0);
    scene.control.instant = false;
    REQUIRE(scene.world->RequestLevelReload(first) && scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Loading);
    CHECK(scene.control.cells[0].starts == 2 && scene.control.cells[0].pending);
    CHECK(scene.streaming->CellLevel(0).IsNull());
    // 파괴를 요청한 프레임이 끝날 때까지는 레코드가 남는다.
    const auto leaving = scene.world->IsLevelPendingDestroy(first);
    CHECK(leaving && leaving.Value() && scene.CellLevels() == 0);

    scene.control.cells[0].ready = true;
    REQUIRE(scene.Frame());
    CHECK(!scene.world->HasLevel(first));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.CellLevels() == 1);
    CHECK(scene.control.cells[0].starts == 2 && scene.control.cells[0].cancels == 0);
}

// 그사이 바라는 것이 바뀌면 바뀐 쪽을 따른다. 부탁은 그 Level과 함께 사라진다.
TEST(WorldStreamingReload_FollowsWhatIsWanted) {
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.Frame());
    REQUIRE(scene.world->RequestLevelReload(scene.streaming->CellLevel(0)));
    scene.MoveTo(1);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(scene.control.cells[0].starts == 1);

    scene.MoveTo(0);
    REQUIRE(scene.Frames(3));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.control.cells[0].starts == 2);

    // 준비만 바라면 새로 준비해 두고 편입하지 않는다.
    REQUIRE(scene.world->RequestLevelReload(scene.streaming->CellLevel(0)));
    scene.provider.targetState = StreamingSourceTargetState::Loaded;
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Loaded);
    CHECK(scene.CellLevels() == 0);
    CHECK(scene.control.cells[0].starts == 3);
    scene.provider.targetState = StreamingSourceTargetState::Activated;
    REQUIRE(scene.Frames(3));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.control.cells[0].starts == 3);
}

// 게임이 먼저 내린 셀은 한 번만 다시 읽는다.
TEST(WorldStreamingReload_LevelRemovedByGameLoadsOnce) {
    StreamingScene scene;
    REQUIRE(scene.ready && scene.Frame());
    const ObjectHandle first = scene.streaming->CellLevel(0);
    REQUIRE(scene.world->RequestLevelReload(first));
    REQUIRE(scene.world->DestroyLevel(first));
    auto again = scene.world->RequestLevelReload(first);
    CHECK(!again && again.Error() == ErrorCode::Destroyed);
    REQUIRE(scene.Frames(4));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.control.cells[0].starts == 2);
    CHECK(scene.CellLevels() == 1);
}

// 셀이 아닌 Level은 맡는 곳이 없다.
TEST(WorldStreamingReload_LeavesOtherLevels) {
    StreamingScene scene;
    REQUIRE(scene.ready && scene.Frame());
    for (const ObjectHandle level : {scene.world->MainLevel(), scene.world->PersistentLevel()}) {
        auto asked = scene.world->RequestLevelReload(level);
        CHECK(!asked && asked.Error() == ErrorCode::NotFound);
    }

    REQUIRE(scene.Frames(2));
    CHECK(scene.control.cells[0].starts == 1);
}

// 다시 준비하지 못하면 그 셀은 Failed이고 옛 Level도 없다.
TEST(WorldStreamingReload_FailureLeavesNoLevel) {
    for (const bool atStart : {true, false}) {
        StreamingScene scene;
        REQUIRE(scene.ready && scene.Frame());
        const ObjectHandle first = scene.streaming->CellLevel(0);
        if (atStart) {
            scene.control.startError = ErrorCode::ShuttingDown;
        } else {
            scene.control.cells[0].error = ErrorCode::CorruptData;
        }

        REQUIRE(scene.world->RequestLevelReload(first) && scene.Frames(2));
        CHECK(scene.StateOf(0) == StreamingCellState::Failed);
        CHECK(scene.streaming->CellError(0) ==
              (atStart ? ErrorCode::ShuttingDown : ErrorCode::CorruptData));
        CHECK(scene.streaming->CellLevel(0).IsNull());
        CHECK(!scene.world->HasLevel(first) && scene.CellLevels() == 0);
    }
}

// 멈춘 World는 셀을 새로 고르지 않으므로 다시 움직일 때 바꾼다.
TEST(WorldStreamingReload_WaitsWhilePaused) {
    StreamingScene scene;
    REQUIRE(scene.ready && scene.Frame());
    const ObjectHandle first = scene.streaming->CellLevel(0);
    scene.world->SetPaused(true);
    REQUIRE(scene.world->RequestLevelReload(first) && scene.Frames(2));
    CHECK(scene.streaming->CellLevel(0) == first);
    scene.world->SetPaused(false);
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.streaming->CellLevel(0) != first);
}

// 막고 기다리면 그 안에서 내리고 다시 올린다.
TEST(WorldStreamingReload_FinishesInsideABlock) {
    StreamingScene scene;
    REQUIRE(scene.ready && scene.Frame());
    const ObjectHandle first = scene.streaming->CellLevel(0);
    scene.control.instant = false;
    REQUIRE(scene.world->RequestLevelReload(first));
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.streaming->CellLevel(0) != first && !scene.world->HasLevel(first));
    CHECK(scene.control.cells[0].starts == 2);
    CHECK(scene.streaming->Stats().unfinishedBlocks == 0);
}

// 소스를 보지 않는 서버의 World에서도 같다.
TEST(WorldStreamingReload_WorksWithoutSources) {
    StreamingScene scene({.cells = 3, .mode = WorldStreamingMode::AllCellsWithoutClientOnly});
    REQUIRE(scene.ready && scene.Frames(2));
    REQUIRE(scene.CellLevels() == 3);
    const ObjectHandle first = scene.streaming->CellLevel(1);
    REQUIRE(scene.world->RequestLevelReload(first) && scene.Frames(2));
    CHECK(scene.CellLevels() == 3);
    CHECK(scene.streaming->CellLevel(1) != first);
    CHECK(scene.control.cells[0].starts == 1);
    CHECK(scene.control.cells[1].starts == 2);
    CHECK(scene.control.cells[2].starts == 1);
}

} // namespace rocks::world_streaming_reload_tests_file
