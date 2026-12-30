#include "StreamingWorldTestSupport.h"

#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>

// 스트리밍 셀을 막고 기다리기와 늦은 스트리밍 등급의 시험이다(Docs/Design/WorldStreaming
// 4.7.3·4.7.4절, 5.5절 WS6).
namespace rocks::world_streaming_block_tests_file {

using namespace streaming_world_test;

namespace {

// WorldStreamingSubsystem.cpp의 MaxStreamingBlockPasses와 같다.
constexpr uint32 MaxPasses = 16;

// 셀 Level이 들어올 때마다 시험이 정한 일을 한다. 게임의 Actor hook이 소스나 맵을 바꾸는 자리다.
struct AdoptionProbe {
    explicit AdoptionProbe(StreamingScene& streamingScene,
                           void (*onAdopted)(StreamingScene&, uint32) noexcept) noexcept
        : scene(streamingScene), action(onAdopted) {
        added = scene.world->AddLevelListener(&OnLevel, this).IsOk();
    }

    ~AdoptionProbe() {
        if (added) {
            CHECK(scene.world->RemoveLevelListener(&OnLevel, this));
        }
    }

    static void OnLevel(void* owner, World& world, ObjectHandle level,
                        LevelChange change) noexcept {
        AdoptionProbe& self = *static_cast<AdoptionProbe*>(owner);
        const auto cell = world.GetLevelStreamingCell(level);
        if (change != LevelChange::Adopted || !cell || cell.Value() == NoStreamingCell) {
            return;
        }

        ++self.adoptions;
        self.action(self.scene, static_cast<uint32>(cell.Value()));
    }

    StreamingScene& scene;
    void (*action)(StreamingScene&, uint32) noexcept;
    uint32 adoptions = 0;
    bool added = false;
};

bool RequestsBlock(StreamingScene& scene, StreamingBlockScope scope) noexcept {
    const Optional<StreamingBlockScope> requested = scene.world->RequestedStreamingBlock();
    return requested && requested.Value() == scope;
}

} // namespace

// 첫 프레임 전에도 맵을 시작하고 바라는 셀을 모두 넣는다(맵을 연 직후의 자리다).
TEST(WorldStreamingBlock_FinishesEveryWantedCell) {
    StreamingScene scene({.cells = 6, .stacked = true});
    scene.control.instant = false;
    REQUIRE(scene.ready);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.streaming->State() == WorldStreamingState::Running);
    // 동시 로드 한도(4)를 두지 않는다.
    CHECK(scene.CellLevels() == 6);
    CHECK(scene.control.finishes == 6);
    for (uint32 cell = 0; cell < 6; ++cell) {
        CHECK(scene.StateOf(cell) == StreamingCellState::Activated);
        CHECK(scene.control.cells[cell].starts == 1);
        CHECK(scene.control.cells[cell].priority == LoadPriority::Critical);
    }

    CHECK(scene.streaming->Stats().blocks == 1);
    CHECK(scene.streaming->Stats().unfinishedBlocks == 0);
    auto completed = scene.streaming->IsAllStreamingCompleted();
    CHECK(completed && completed.Value());
}

TEST(WorldStreamingBlock_RaisesPreparesAlreadyRunning) {
    StreamingScene scene({.cells = 2, .stacked = true});
    scene.control.instant = false;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.control.cells[0].priority == LoadPriority::Normal);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.control.cells[0].priority == LoadPriority::Critical);
    CHECK(scene.control.cells[0].starts == 1);
    CHECK(scene.CellLevels() == 2);
}

TEST(WorldStreamingBlock_SlowCellsWaitOnlyForBlockingGrids) {
    StreamingScene scene({.cells = 2, .stacked = true, .blocking = true});
    scene.control.instant = false;
    REQUIRE(scene.ready && scene.Frame());
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::SlowCells));
    CHECK(scene.StateOf(0) == StreamingCellState::Loading);
    CHECK(scene.control.cells[0].priority == LoadPriority::Normal);
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
    CHECK(scene.control.finishes == 1);
}

// 막지 않는 격자의 셀은 준비가 끝나 있어도 정해진 자리(다음 프레임)에서 들어온다.
TEST(WorldStreamingBlock_SlowCellsLeaveOtherPreparedCells) {
    StreamingScene scene({.cells = 2, .stacked = true, .blocking = true});
    scene.provider.targetState = StreamingSourceTargetState::Loaded;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Loaded);
    scene.provider.targetState = StreamingSourceTargetState::Activated;
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::SlowCells));
    CHECK(scene.StateOf(0) == StreamingCellState::Loaded);
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
}

TEST(WorldStreamingBlock_LoadedTargetStaysOutOfWorld) {
    StreamingScene scene;
    scene.provider.targetState = StreamingSourceTargetState::Loaded;
    scene.control.instant = false;
    REQUIRE(scene.ready);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.StateOf(0) == StreamingCellState::Loaded);
    CHECK(scene.CellLevels() == 0);
}

// 들어온 셀의 Actor가 단 소스가 고르는 셀까지 기다린다.
TEST(WorldStreamingBlock_FollowsSourcesOfAdoptedCells) {
    StreamingScene scene({.cells = 2});
    scene.control.instant = false;
    REQUIRE(scene.ready);
    scene.provider.places[1] = Vec3d(CellSpacing, 0.0, 0.0);
    AdoptionProbe probe(
        scene, [](StreamingScene& streaming, uint32) noexcept { streaming.provider.count = 2; });
    REQUIRE(probe.added);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
    CHECK(probe.adoptions == 2);
    CHECK(scene.streaming->Stats().blocks == 1);
}

// 프레임 판정이 그대로 쓸 만큼 작은 움직임도 기다리기에서는 새 자리로 고른다.
TEST(WorldStreamingBlock_SeesSmallMoves) {
    StreamingScene scene;
    // 로드 범위(2000) 바로 밖이다.
    scene.provider.places[0].x = -2100.0;
    REQUIRE(scene.ready && scene.Frame());
    scene.provider.places[0].x = -1800.0;
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
}

// 셀마다 소스를 다른 셀로 보내면 끝나지 않으므로 횟수로 끊는다. 다시 바라는 셀은 옛 Level을
// 정리하고 넣는다.
TEST(WorldStreamingBlock_StopsWhenCellsKeepChanging) {
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready);
    AdoptionProbe probe(scene, [](StreamingScene& streaming, uint32 cell) noexcept {
        streaming.MoveTo(cell == 0 ? 1 : 0);
    });
    REQUIRE(probe.added);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(probe.adoptions == MaxPasses);
    CHECK(scene.streaming->Stats().unfinishedBlocks == 1);
    CHECK(scene.CellLevels() == 1);
}

// 내려가는 셀을 같은 자리에서 다시 바라면 옛 Level이 사라진 뒤에 새 Level이 들어온다.
TEST(WorldStreamingBlock_ReplacesLeavingLevel) {
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.Frame());
    const ObjectHandle first = scene.streaming->CellLevel(0);
    scene.MoveTo(1);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
    // 옛 Level은 아직 파괴를 기다린다.
    CHECK(scene.world->HasLevel(first));
    scene.MoveTo(0);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(!scene.world->HasLevel(first));
    CHECK(scene.CellLevels() == 1);
}

TEST(WorldStreamingBlock_DoesNotWaitForFailedCell) {
    StreamingScene scene({.cells = 2, .stacked = true});
    scene.control.cells[0].error = ErrorCode::CorruptData;
    REQUIRE(scene.ready);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.StateOf(0) == StreamingCellState::Failed);
    CHECK(scene.streaming->CellError(0) == ErrorCode::CorruptData);
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
    CHECK(scene.control.finishes == 2);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.control.finishes == 2);
}

// 지금 기다릴 수 없으면 준비는 그대로 이어지고 셀은 실패하지 않는다.
TEST(WorldStreamingBlock_LeavesCellsItCannotWaitFor) {
    StreamingScene scene;
    scene.control.instant = false;
    scene.control.finishError = ErrorCode::WrongContext;
    REQUIRE(scene.ready);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.StateOf(0) == StreamingCellState::Loading);
    CHECK(scene.streaming->Stats().failedCells == 0);
    scene.control.cells[0].ready = true;
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.control.cells[0].starts == 1);
}

// 끝냈다고 하고 결과를 내지 않는 공급자다. 셀은 실패로 끝나고 준비를 거둔다.
TEST(WorldStreamingBlock_FailsCellFinishedWithoutResult) {
    StreamingScene scene;
    scene.control.instant = false;
    scene.control.finishesWithoutResult = true;
    REQUIRE(scene.ready);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.StateOf(0) == StreamingCellState::Failed);
    CHECK(scene.streaming->CellError(0) == ErrorCode::NotReady);
    CHECK(scene.control.cells[0].cancels == 1);
    CHECK(scene.control.PendingCount() == 0);
}

// 명시한 기다리기는 일시정지 중에도 셀을 고르고 넣는다.
TEST(WorldStreamingBlock_WorksWhilePaused) {
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.Frame());
    scene.world->SetPaused(true);
    scene.MoveTo(1);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
}

TEST(WorldStreamingBlock_IgnoresMapsWithoutStreaming) {
    StreamingScene scene({.cells = 1, .streaming = false});
    REQUIRE(scene.ready);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.streaming->State() == WorldStreamingState::Idle);
    CHECK(scene.streaming->Stats().blocks == 0);
    CHECK(scene.control.startCount == 0);
}

// 들어온 셀이 맵을 내리면 나머지 셀을 넣지 않고 끝낸다.
TEST(WorldStreamingBlock_StopsWhenMapLeaves) {
    StreamingScene scene({.cells = 3, .stacked = true, .hooked = true});
    REQUIRE(scene.ready && scene.world->BeginPlay());
    MapRemover remover(*scene.world);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(remover.awakes == 1 && remover.removed);
    CHECK(scene.streaming->State() == WorldStreamingState::Idle);
    REQUIRE(scene.Frame());
    CHECK(scene.CellLevels() == 0);
    CHECK(scene.control.sources == 0);
}

TEST(WorldStreamingBlock_LoadsEveryCellOnServer) {
    StreamingScene scene({.cells = 3, .mode = WorldStreamingMode::AllCellsWithoutClientOnly});
    scene.provider.count = 0;
    scene.control.instant = false;
    REQUIRE(scene.ready);
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(scene.CellLevels() == 3);
}

TEST(WorldStreamingPerformance_FollowsDistance) {
    struct Case {
        double x;
        StreamingPerformance expected;
    };
    // 셀은 x 0에서 시작하고 로드 범위는 2000이다. 기준 비율은 0.25다.
    const Case cases[] = {
        {0.0, StreamingPerformance::Immediate},
        {-400.0, StreamingPerformance::Critical},
        {-600.0, StreamingPerformance::Slow},
        {-1200.0, StreamingPerformance::Good},
    };
    for (const Case& item : cases) {
        StreamingScene scene;
        scene.control.instant = false;
        scene.provider.places[0].x = item.x;
        REQUIRE(scene.ready && scene.Frame());
        CHECK(scene.StateOf(0) == StreamingCellState::Loading);
        CHECK(scene.streaming->Performance() == item.expected);
        // 막지 않는 격자다.
        CHECK(!scene.world->RequestedStreamingBlock());

        // 셀이 들어오면 거리와 무관하게 Good이다.
        scene.control.cells[0].ready = true;
        REQUIRE(scene.Frame());
        CHECK(scene.streaming->Performance() == StreamingPerformance::Good);
    }
}

// 셀이 들어오기 전에는 조금씩 다가가도 지금 거리로 등급을 매긴다.
TEST(WorldStreamingPerformance_FollowsSmallMovesWhileLoading) {
    struct Step {
        double x;
        StreamingPerformance expected;
        bool blocks;
    };
    // 한 걸음은 판정을 다시 쓰는 거리(400)보다 짧다.
    const Step steps[] = {
        {-780.0, StreamingPerformance::Slow, false},
        {-390.0, StreamingPerformance::Critical, true},
        {0.0, StreamingPerformance::Immediate, true},
    };
    StreamingScene scene({.cells = 1, .blocking = true});
    scene.control.instant = false;
    scene.provider.blockOnSlowLoading = true;
    REQUIRE(scene.ready);
    for (const Step& step : steps) {
        scene.provider.places[0].x = step.x;
        REQUIRE(scene.Frame());
        CHECK(scene.StateOf(0) == StreamingCellState::Loading);
        CHECK(scene.streaming->Performance() == step.expected);
        CHECK(RequestsBlock(scene, StreamingBlockScope::SlowCells) == step.blocks);
    }
}

TEST(WorldStreamingPerformance_FailedCellIsNotRated) {
    StreamingScene scene;
    scene.control.cells[0].error = ErrorCode::CorruptData;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Failed);
    CHECK(scene.streaming->Performance() == StreamingPerformance::Good);
}

TEST(WorldStreamingPerformance_RequestsBlockWhenLate) {
    StreamingScene scene({.cells = 2, .stacked = true, .blocking = true});
    scene.control.instant = false;
    scene.provider.blockOnSlowLoading = true;
    REQUIRE(scene.ready && scene.Frame());
    REQUIRE(RequestsBlock(scene, StreamingBlockScope::SlowCells));
    // 엔진이 World Tick 뒤에 하는 일이다(Engine::BlockRequestedStreaming).
    REQUIRE(scene.world->BlockTillStreamed(StreamingBlockScope::SlowCells));
    CHECK(!scene.world->RequestedStreamingBlock());
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);

    // 남은 셀은 막지 않는 격자의 것이라 늦어도 기다리지 않는다.
    REQUIRE(scene.Frame());
    CHECK(scene.streaming->Performance() == StreamingPerformance::Immediate);
    CHECK(!scene.world->RequestedStreamingBlock());
}

TEST(WorldStreamingPerformance_NeedsBlockingSource) {
    StreamingScene scene({.cells = 1, .blocking = true});
    scene.control.instant = false;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.streaming->Performance() == StreamingPerformance::Immediate);
    CHECK(!scene.world->RequestedStreamingBlock());
}

// 일시정지 중에는 기준이 바뀌어도 등급을 다시 매기지 않는다.
TEST(WorldStreamingPerformance_IsNotRatedWhilePaused) {
    rocks::test::config::ConfigFixture settings;
    StreamingScene scene({.cells = 1, .blocking = true, .settings = &settings.Context()});
    scene.control.instant = false;
    scene.provider.blockOnSlowLoading = true;
    scene.provider.places[0].x = -1200.0;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.streaming->Performance() == StreamingPerformance::Good);
    scene.world->SetPaused(true);
    for (const StringView name :
         {StringView("world_streaming.slow_ratio"), StringView("world_streaming.block_ratio")}) {
        REQUIRE(
            settings.Context().AddAssignment(config::ConfigLayer::Console, "test", name, "0.7"));
    }

    REQUIRE(settings.Context().Sync());
    REQUIRE(scene.Frame());
    CHECK(scene.streaming->Performance() == StreamingPerformance::Good);
    CHECK(!scene.world->RequestedStreamingBlock());
    scene.world->SetPaused(false);
    REQUIRE(scene.Frame());
    CHECK(scene.streaming->Performance() == StreamingPerformance::Critical);
    CHECK(RequestsBlock(scene, StreamingBlockScope::SlowCells));
}

TEST(WorldStreamingPerformance_FollowsSettings) {
    rocks::test::config::ConfigFixture settings;
    StreamingScene scene({.cells = 1, .blocking = true, .settings = &settings.Context()});
    scene.control.instant = false;
    scene.provider.blockOnSlowLoading = true;
    scene.provider.places[0].x = -1200.0;
    REQUIRE(scene.ready);
    const auto assign = [&settings](StringView name, StringView value) noexcept {
        return settings.Context()
                   .AddAssignment(config::ConfigLayer::Console, "test", name, value)
                   .IsOk() &&
               settings.Context().Sync().IsOk();
    };
    REQUIRE(scene.Frame());
    CHECK(scene.streaming->Performance() == StreamingPerformance::Good);
    // 거리 비율은 0.6이다.
    REQUIRE(assign("world_streaming.slow_ratio", "0.7"));
    REQUIRE(scene.Frame());
    CHECK(scene.streaming->Performance() == StreamingPerformance::Critical);
    CHECK(!scene.world->RequestedStreamingBlock());

    REQUIRE(assign("world_streaming.block_ratio", "0.7"));
    REQUIRE(assign("world_streaming.block_on_slow", "false"));
    REQUIRE(scene.Frame());
    CHECK(!scene.world->RequestedStreamingBlock());
    REQUIRE(assign("world_streaming.block_on_slow", "true"));
    REQUIRE(scene.Frame());
    CHECK(RequestsBlock(scene, StreamingBlockScope::SlowCells));
}

} // namespace rocks::world_streaming_block_tests_file
