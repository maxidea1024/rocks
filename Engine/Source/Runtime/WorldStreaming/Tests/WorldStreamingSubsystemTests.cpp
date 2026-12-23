#include "StreamingWorldTestSupport.h"

#include <Base/InitializerList.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <WorldStreaming/StreamingSourceChange.h>

// WorldStreamingSubsystem 시험이다(Docs/Design/WorldStreaming 4.1.2·4.4–4.6·4.11절, 5.5절 WS5).
namespace rocks::world_streaming_subsystem_tests_file {

using namespace streaming_world_test;

namespace {

constexpr uint64 Millisecond = 1000000;
constexpr uint64 DefaultFrameBudget = 5 * Millisecond;
constexpr uint32 DefaultMaxLoading = 4;

// 부를 때마다 step만큼 가는 시계다.
struct StepClock {
    static uint64 Now(void* context) noexcept {
        StepClock& clock = *static_cast<StepClock*>(context);
        clock.now += clock.step;
        return clock.now;
    }

    uint64 now = 0;
    uint64 step = 0;
};

} // namespace

TEST(WorldStreaming_ActivatesCellsAroundSource) {
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready);
    CHECK(scene.streaming->State() == WorldStreamingState::Starting);
    CHECK(scene.streaming->Cells().IsEmpty());
    REQUIRE(scene.Frame());

    // 판정·준비·편입이 한 프레임에 끝난다.
    CHECK(scene.streaming->State() == WorldStreamingState::Running);
    CHECK(scene.streaming->Cells().Size() == 2);
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.streaming->CellTarget(0) == StreamingCellTarget::Activated);
    const ObjectHandle level = scene.streaming->CellLevel(0);
    CHECK(scene.world->HasLevel(level));
    auto number = scene.world->GetLevelStreamingCell(level);
    CHECK(number && number.Value() == 0);
    auto asset = scene.world->GetLevelAsset(level);
    CHECK(asset && asset.Value() == MapAsset);

    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);
    CHECK(scene.streaming->CellTarget(1) == StreamingCellTarget::Unloaded);
    CHECK(scene.control.cells[1].starts == 0);
    // 표 밖의 번호다.
    CHECK(scene.StateOf(2) == StreamingCellState::Unloaded);
    CHECK(scene.streaming->CellLevel(2).IsNull());
}

TEST(WorldStreaming_LeavesOtherLevelsAlone) {
    StreamingScene scene({.cells = 1, .streaming = false});
    REQUIRE(scene.ready);
    REQUIRE(scene.Frames(2));
    CHECK(scene.streaming->State() == WorldStreamingState::Idle);
    CHECK(scene.streaming->Cells().IsEmpty());
    CHECK(scene.control.startCount == 0);
    // 쓰지 않은 공급자는 놓는다.
    CHECK(scene.control.sources == 0);
}

TEST(WorldStreaming_SwapsCellsWhenSourceMoves) {
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.Frame());
    const ObjectHandle first = scene.streaming->CellLevel(0);
    scene.MoveTo(1);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
    CHECK(scene.CellLevels() == 1);

    // 돌아오면 저장된 처음 상태의 새 Level이다.
    scene.MoveTo(0);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.streaming->CellLevel(0) != first);
    CHECK(!scene.world->HasLevel(first));
    CHECK(scene.streaming->Stats().activatedCells == 3);
    CHECK(scene.streaming->Stats().deactivatedCells == 2);
}

TEST(WorldStreaming_ReloadsCellRemovedByGame) {
    StreamingScene scene;
    REQUIRE(scene.ready && scene.Frame());
    const ObjectHandle first = scene.streaming->CellLevel(0);
    REQUIRE(scene.world->DestroyLevel(first));
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(scene.streaming->CellLevel(0).IsNull());
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.streaming->CellLevel(0) != first);
    CHECK(scene.CellLevels() == 1);
}

TEST(WorldStreaming_CancelsPrepareLeftBehind) {
    StreamingScene scene({.cells = 2});
    scene.control.instant = false;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Loading);
    scene.MoveTo(1);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(scene.control.cells[0].cancels == 1);
    CHECK(scene.StateOf(1) == StreamingCellState::Loading);
    CHECK(scene.streaming->Stats().cancelledPrepares == 1);
}

TEST(WorldStreaming_KeepsLoadedCellOutOfWorld) {
    StreamingScene scene;
    scene.provider.targetState = StreamingSourceTargetState::Loaded;
    REQUIRE(scene.ready && scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Loaded);
    CHECK(scene.streaming->CellTarget(0) == StreamingCellTarget::Loaded);
    CHECK(scene.CellLevels() == 0);

    // 이미 준비한 것을 그대로 편입한다.
    scene.provider.targetState = StreamingSourceTargetState::Activated;
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.control.cells[0].starts == 1);
}

TEST(WorldStreaming_DropsLoadedCell) {
    StreamingScene scene;
    scene.provider.targetState = StreamingSourceTargetState::Loaded;
    REQUIRE(scene.ready && scene.Frame());
    scene.provider.count = 0;
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(scene.streaming->Stats().droppedCells == 1);
    CHECK(scene.control.cells[0].cancels == 0);
}

TEST(WorldStreaming_PreparesAgainWhenCellStepsDown) {
    StreamingScene scene;
    REQUIRE(scene.ready && scene.Frame());
    const ObjectHandle first = scene.streaming->CellLevel(0);
    scene.control.instant = false;
    scene.provider.targetState = StreamingSourceTargetState::Loaded;
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Loading);
    CHECK(scene.streaming->CellLevel(0).IsNull());
    CHECK(scene.CellLevels() == 0);
    scene.control.cells[0].ready = true;
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Loaded);
    CHECK(!scene.world->HasLevel(first));
    CHECK(scene.control.cells[0].starts == 2);
}

TEST(WorldStreaming_LimitsConcurrentPrepares) {
    StreamingScene scene({.cells = 6, .stacked = true});
    scene.control.instant = false;
    REQUIRE(scene.ready && scene.Frames(2));
    CHECK(scene.control.PendingCount() == DefaultMaxLoading);
    // 값이 모두 같으면 셀 번호 순이다.
    for (uint32 cell = 0; cell < DefaultMaxLoading; ++cell) {
        CHECK(scene.control.started[cell] == cell);
    }

    scene.control.cells[2].ready = true;
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(2) == StreamingCellState::Activated);
    // 빈자리는 다음 판정이 채운다.
    REQUIRE(scene.Frame());
    CHECK(scene.control.PendingCount() == DefaultMaxLoading);
    CHECK(scene.StateOf(4) == StreamingCellState::Loading);
    CHECK(scene.StateOf(5) == StreamingCellState::Unloaded);
}

// 한도가 차 있으면 활성을 바라는 셀이 먼저다. 로드만 바라는 셀은 번호가 작아도 나중이다.
TEST(WorldStreaming_PreparesActiveCellsFirst) {
    constexpr uint32 LoadedCells = 3;
    StreamingScene scene({.cells = MaxCells, .split = LoadedCells});
    scene.control.instant = false;
    scene.provider.count = 2;
    scene.provider.firstLoads = true;
    scene.provider.places[1] = Vec3d(CellSpacing, 0.0, 0.0);
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.control.PendingCount() == DefaultMaxLoading);
    for (uint32 index = 0; index < DefaultMaxLoading; ++index) {
        CHECK(scene.control.started[index] == LoadedCells + index);
    }

    // 빈자리는 남은 활성 셀이 먼저 채우고, 활성 셀이 없을 때 로드 셀이 채운다.
    scene.control.cells[LoadedCells].ready = true;
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(MaxCells - 1) == StreamingCellState::Loading);
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    scene.control.cells[LoadedCells + 1].ready = true;
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Loading);
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);
    CHECK(scene.control.cells[0].priority == LoadPriority::Low);
    CHECK(scene.control.cells[MaxCells - 1].priority == LoadPriority::Normal);
}

// 편입에 실패한 셀은 Failed이고 World에 흔적이 없다. 놓았다가 다시 바라면 다시 읽는다.
TEST(WorldStreaming_FailsCellThatCannotJoinWorld) {
    StreamingScene scene({.cells = 2, .stacked = true});
    scene.control.sharedBody = true;
    REQUIRE(scene.ready && scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.StateOf(1) == StreamingCellState::Failed);
    CHECK(scene.streaming->CellError(1) == ErrorCode::AlreadyExists);
    CHECK(scene.streaming->CellLevel(1).IsNull());
    CHECK(scene.CellLevels() == 1);
    CHECK(scene.control.cells[1].starts == 1);
    CHECK(scene.streaming->Stats().failedCells == 1);

    scene.control.sharedBody = false;
    scene.MoveTo(1);
    REQUIRE(scene.Frame());
    CHECK(scene.CellLevels() == 0);
    scene.MoveTo(0);
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
}

TEST(WorldStreaming_RetriesFailedCellOnlyAfterRelease) {
    StreamingScene scene({.cells = 2});
    scene.control.cells[0].error = ErrorCode::CorruptData;
    REQUIRE(scene.ready && scene.Frames(3));
    CHECK(scene.StateOf(0) == StreamingCellState::Failed);
    CHECK(scene.streaming->CellError(0) == ErrorCode::CorruptData);
    CHECK(scene.control.cells[0].starts == 1);
    CHECK(scene.streaming->Stats().failedCells == 1);

    scene.control.cells[0].error = ErrorCode::None;
    scene.MoveTo(1);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(scene.streaming->CellError(0) == ErrorCode::None);
    // 다른 셀은 실패와 무관하다.
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
    scene.MoveTo(0);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
}

TEST(WorldStreaming_FailsCellThatCannotStart) {
    StreamingScene scene;
    scene.control.startError = ErrorCode::ShuttingDown;
    REQUIRE(scene.ready && scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Failed);
    CHECK(scene.streaming->CellError(0) == ErrorCode::ShuttingDown);
    CHECK(scene.streaming->Stats().failedCells == 1);
    CHECK(scene.streaming->Stats().startedPrepares == 0);
}

TEST(WorldStreaming_RejectsLevelOfAnotherCell) {
    StreamingScene scene;
    scene.control.numberOffset = 1;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Failed);
    CHECK(scene.streaming->CellError(0) == ErrorCode::InvalidArgument);
    CHECK(scene.CellLevels() == 0);
}

TEST(WorldStreaming_SpreadsAdoptionOverFrames) {
    StreamingScene scene({.cells = 3, .stacked = true});
    StepClock clock;
    clock.step = DefaultFrameBudget;
    REQUIRE(scene.ready);
    scene.streaming->SetClock(&StepClock::Now, &clock);
    for (uint32 frame = 1; frame <= 3; ++frame) {
        REQUIRE(scene.Frame());
        CHECK(scene.CellLevels() == frame);
    }

    CHECK(scene.streaming->Stats().adoptBudgetStops == 2);
    CHECK(scene.StateOf(2) == StreamingCellState::Activated);
}

TEST(WorldStreaming_SharesFrameTimeWithPreparation) {
    StreamingScene scene({.cells = 3, .stacked = true});
    StepClock clock;
    clock.step = 1;
    REQUIRE(scene.ready);
    scene.streaming->SetClock(&StepClock::Now, &clock);
    // 준비가 프레임 시간을 다 썼어도 하나는 편입한다.
    scene.control.lastPrepare = DefaultFrameBudget;
    REQUIRE(scene.Frame());
    CHECK(scene.control.budget == DefaultFrameBudget);
    CHECK(scene.CellLevels() == 1);

    // 편입할 셀이 기다리면 준비에는 반만 준다.
    scene.control.lastPrepare = 0;
    REQUIRE(scene.Frame());
    CHECK(scene.control.budget == DefaultFrameBudget / 2);
    CHECK(scene.CellLevels() == 3);
    REQUIRE(scene.Frame());
    CHECK(scene.control.budget == DefaultFrameBudget);
}

TEST(WorldStreaming_FinishesOnlyStartedWorkWhilePaused) {
    StreamingScene scene({.cells = 2});
    scene.control.instant = false;
    REQUIRE(scene.ready && scene.Frame());
    scene.world->SetPaused(true);
    scene.MoveTo(1);
    scene.control.cells[0].ready = true;
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.control.cells[1].starts == 0);

    scene.world->SetPaused(false);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(scene.StateOf(1) == StreamingCellState::Loading);
}

TEST(WorldStreaming_ReusesSelectionForSmallMoves) {
    StreamingScene scene;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.streaming->Stats().selections == 1);
    scene.provider.places[0].x = StreamingSourceMoveThreshold * 0.5;
    REQUIRE(scene.Frame());
    CHECK(scene.streaming->Stats().selections == 1);
    CHECK(scene.streaming->Stats().reusedSelections == 1);
    scene.provider.places[0].x = StreamingSourceMoveThreshold * 1.5;
    REQUIRE(scene.Frame());
    CHECK(scene.streaming->Stats().selections == 2);
}

TEST(WorldStreaming_KeepsSelectionWhenSourcesFail) {
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.Frame());
    scene.MoveTo(1);
    scene.provider.error = ErrorCode::OutOfMemory;
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);
    CHECK(scene.streaming->Stats().failedSelections == 2);
    scene.provider.error = ErrorCode::None;
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
}

TEST(WorldStreaming_WaitsForFirstSelection) {
    StreamingScene scene;
    scene.provider.error = ErrorCode::OutOfMemory;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.streaming->State() == WorldStreamingState::Running);
    CHECK(scene.control.startCount == 0);
    scene.provider.error = ErrorCode::None;
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
}

TEST(WorldStreaming_IgnoresInvalidSource) {
    StreamingScene scene({.cells = 2});
    scene.provider.count = 2;
    scene.provider.places[0].x = platform::PlatformMath::QuietNaN<double>();
    scene.provider.places[1] = Vec3d(CellSpacing, 0.0, 0.0);
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
    CHECK(scene.streaming->Stats().rejectedSources == 1);
}

TEST(WorldStreaming_FollowsInitialLayerState) {
    for (const WorldLayerState state :
         {WorldLayerState::Unloaded, WorldLayerState::Loaded, WorldLayerState::Activated}) {
        StreamingScene scene({.cells = 2, .stacked = true, .layered = true, .layerState = state});
        REQUIRE(scene.ready && scene.Frame());
        CHECK(scene.StateOf(0) == StreamingCellState::Activated);
        const StreamingCellState expected =
            state == WorldLayerState::Unloaded ? StreamingCellState::Unloaded
            : state == WorldLayerState::Loaded ? StreamingCellState::Loaded
                                               : StreamingCellState::Activated;
        CHECK(scene.StateOf(1) == expected);
    }
}

TEST(WorldStreaming_PrioritizesPrepares) {
    StreamingScene scene;
    scene.control.instant = false;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.control.cells[0].priority == LoadPriority::Normal);
    scene.provider.priority = StreamingSourcePriority::High;
    REQUIRE(scene.Frame());
    CHECK(scene.control.cells[0].priority == LoadPriority::High);
    scene.provider.targetState = StreamingSourceTargetState::Loaded;
    REQUIRE(scene.Frame());
    CHECK(scene.control.cells[0].priority == LoadPriority::Low);
    CHECK(scene.control.cells[0].starts == 1);
}

TEST(WorldStreaming_FailsOnBadCellTable) {
    StreamingScene scene({.cells = 1, .grid = 3});
    REQUIRE(scene.ready && scene.Frames(2));
    CHECK(scene.streaming->State() == WorldStreamingState::Failed);
    CHECK(scene.streaming->Cells().IsEmpty());
    CHECK(scene.control.startCount == 0);
    CHECK(scene.control.sources == 0);
    // 주 Level은 그대로 남는다.
    CHECK(!scene.world->MainLevel().IsNull());
}

// 조명을 다시 구워도 맵은 그대로 있다(Docs/Design/Ignis 14.16.3절).
TEST(WorldStreaming_KeepsCellsWhenLightingChanges) {
    StreamingScene scene;
    REQUIRE((scene.ready && scene.Frames(2)));
    REQUIRE(scene.StateOf(0) == StreamingCellState::Activated);
    REQUIRE(scene.world->SetLevelLightingData(scene.world->MainLevel(), AssetId{Guid{1, 2}}));
    CHECK(scene.streaming->State() == WorldStreamingState::Running);
    REQUIRE(scene.Frames(2));
    CHECK(scene.streaming->State() == WorldStreamingState::Running);
    CHECK((scene.StateOf(0) == StreamingCellState::Activated && scene.CellLevels() == 1));
}

TEST(WorldStreaming_StopsWithMainLevel) {
    StreamingScene scene;
    REQUIRE(scene.ready && scene.Frame());
    REQUIRE(scene.world->DestroyLevel(scene.world->MainLevel()));
    CHECK(scene.streaming->State() == WorldStreamingState::Idle);
    REQUIRE(scene.Frame());
    CHECK(scene.CellLevels() == 0);
    CHECK(scene.streaming->Cells().IsEmpty());
    CHECK(scene.control.sources == 0);

    // 같은 맵을 다시 연다.
    REQUIRE(scene.OpenMap());
    REQUIRE(scene.Frames(2));
    CHECK(scene.streaming->State() == WorldStreamingState::Running);
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.CellLevels() == 1);
}

// 셀을 편입하는 도중에 주 Level을 내리면 남은 셀을 편입하지 않고, 이미 편입한 셀은 다음 프레임에
// 내린다.
TEST(WorldStreaming_StopsAdoptingWhenMapLeaves) {
    StreamingScene scene({.cells = 2, .stacked = true, .hooked = true});
    REQUIRE(scene.ready && scene.world->BeginPlay());
    MapRemover remover(*scene.world);
    REQUIRE(scene.Frame());
    CHECK(remover.awakes == 1);
    CHECK(remover.removed);
    CHECK(scene.streaming->State() == WorldStreamingState::Idle);
    REQUIRE(scene.Frame());
    CHECK(remover.awakes == 1);
    CHECK(scene.CellLevels() == 0);
    CHECK(scene.streaming->Cells().IsEmpty());
    CHECK(scene.control.sources == 0);
}

TEST(WorldStreaming_ReplacesMainLevelBetweenFrames) {
    StreamingScene scene;
    REQUIRE(scene.ready && scene.Frame());
    const ObjectHandle first = scene.streaming->CellLevel(0);
    REQUIRE(scene.world->DestroyLevel(scene.world->MainLevel()));
    REQUIRE(scene.world->Settle());
    REQUIRE(scene.OpenMap());
    CHECK(scene.streaming->State() == WorldStreamingState::Starting);
    // 앞 맵의 셀은 이 프레임에 내리고, 정리된 다음 프레임에 새 맵의 셀을 편입한다.
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Loaded);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.streaming->CellLevel(0) != first);
    CHECK(scene.CellLevels() == 1);
}

TEST(WorldStreaming_ReleasesPreparedCellsForRegeneration) {
    StreamingScene scene(
        {.cells = 2, .stacked = true, .layered = true, .layerState = WorldLayerState::Loaded});
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.StateOf(1) == StreamingCellState::Loaded);
    REQUIRE(scene.world->NotifyRegenerationPrepare());
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    // 셀 Level과 Actor를 그 자리에서 회수한다.
    CHECK(!scene.world->Objects().HasPendingReclaim());
    CHECK(scene.world->Objects().LastGcReport().reclaimed >= 2);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(1) == StreamingCellState::Loaded);
    CHECK(scene.control.cells[1].starts == 2);
    CHECK(scene.control.cells[0].starts == 1);
}

// 실패한 셀은 다시 읽지 않지만, 스크립트를 다시 읽으면 클래스가 바뀌므로 다시 해 본다.
TEST(WorldStreaming_RetriesFailedCellsAfterRegeneration) {
    StreamingScene scene;
    scene.control.cells[0].error = ErrorCode::CorruptData;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Failed);
    scene.control.cells[0].error = ErrorCode::None;
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Failed);
    CHECK(scene.control.cells[0].starts == 1);

    REQUIRE(scene.world->NotifyRegenerationPrepare());
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(scene.streaming->CellError(0) == ErrorCode::None);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.control.cells[0].starts == 2);
}

TEST(WorldStreaming_ShutsDownInEveryState) {
    for (const bool instant : {false, true}) {
        for (const StreamingSourceTargetState target :
             {StreamingSourceTargetState::Loaded, StreamingSourceTargetState::Activated}) {
            StreamingScene scene;
            scene.control.instant = instant;
            scene.provider.targetState = target;
            REQUIRE(scene.ready && scene.Frame());
        }
    }

    // 실패한 셀이 있다.
    {
        StreamingScene scene;
        scene.control.cells[0].error = ErrorCode::CorruptData;
        REQUIRE(scene.ready && scene.Frame());
        CHECK(scene.StateOf(0) == StreamingCellState::Failed);
    }

    // 내린 셀의 Level이 파괴를 기다리고, 같은 셀을 다시 준비해 두었다.
    {
        StreamingScene scene;
        REQUIRE(scene.ready && scene.Frame());
        scene.provider.targetState = StreamingSourceTargetState::Loaded;
        REQUIRE(scene.Frame());
        CHECK(scene.StateOf(0) == StreamingCellState::Loaded);
        scene.provider.targetState = StreamingSourceTargetState::Activated;
        REQUIRE(scene.Frame());
        REQUIRE(scene.world->DestroyLevel(scene.streaming->CellLevel(0)));
        CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    }

    // 시작하기 전에 끝난다.
    StreamingScene unstarted;
    CHECK(unstarted.ready);
}

TEST(WorldStreaming_ChecksCellSource) {
    StreamingScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.streaming->UseCellSource({}).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::world_streaming_subsystem_tests_file
