#include "StreamingWorldTestSupport.h"

#include <Base/InitializerList.h>

// 셀 내리기를 미루는 자리와 HLOD 셀의 끄기·완료 질의 시험이다(Docs/Design/Hlod 6.4·6.6절).
namespace rocks::world_streaming_cell_hold_tests_file {

using namespace streaming_world_test;

// 묻는 것을 세고, 시험이 정한 대로 답한다.
class TestHold final : public IStreamingCellHold {
public:
    void OnStreamingStarted(World& world) noexcept override {
        ++starts;
        const auto* streaming = world.GetSubsystem<WorldStreamingSubsystem>();
        cellsAtStart = static_cast<uint32>(streaming->Cells().Size());
        stateAtStart = streaming->CellState(0);
    }

    void OnStreamingStopped(World& world) noexcept override {
        ++stops;
        const auto* streaming = world.GetSubsystem<WorldStreamingSubsystem>();
        cellsAtStop = static_cast<uint32>(streaming->Cells().Size());
        levelAtStop = streaming->CellLevel(0);
    }

    bool ShouldHold(World& world, uint32 cell) noexcept override {
        ++asks;
        lastCell = cell;
        CHECK(!world.GetSubsystem<WorldStreamingSubsystem>()->CellLevel(cell).IsNull());
        return holds;
    }

    void OnStreamingAdvanced(World&) noexcept override {
        ++advances;
        asksAtAdvance = asks;
    }

    bool holds = true;
    uint32 starts = 0;
    uint32 stops = 0;
    uint32 asks = 0;
    uint32 advances = 0;
    uint32 asksAtAdvance = 0;
    uint32 lastCell = MaxCells;
    uint32 cellsAtStart = 0;
    uint32 cellsAtStop = 0;
    StreamingCellState stateAtStart = StreamingCellState::Failed;
    ObjectHandle levelAtStop{};
};

// 쥔 셀은 그대로 남고 판정마다 다시 묻는다. 놓으면 그 프레임에 내려간다.
TEST(WorldStreamingCellHold_KeepsTheCellUntilReleased) {
    TestHold hold;
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.streaming->SetCellHold(&hold) && scene.Frame());
    CHECK(hold.asks == 0 && hold.advances == 1);
    const ObjectHandle level = scene.streaming->CellLevel(0);

    scene.MoveTo(1);
    REQUIRE(scene.Frames(3));
    CHECK(hold.asks == 3 && hold.lastCell == 0);
    // 내리기를 물은 뒤에 진행을 알린다.
    CHECK(hold.advances == 4 && hold.asksAtAdvance == 3);
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.streaming->CellLevel(0) == level);
    CHECK(scene.streaming->CellTarget(0) == StreamingCellTarget::Unloaded);
    CHECK(scene.streaming->IsCellHeld(0) && !scene.streaming->IsCellHeld(1));
    // 쥔 셀은 다른 셀의 편입을 막지 않는다.
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);

    hold.holds = false;
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(!scene.streaming->IsCellHeld(0));
    CHECK(scene.CellLevels() == 1);
    CHECK(scene.streaming->Stats().deactivatedCells == 1);
    REQUIRE(scene.Frame());
    CHECK(hold.asks == 4);
}

// 다시 바라게 되면 묻지 않고, 다시 읽지도 않는다.
TEST(WorldStreamingCellHold_WantedAgainKeepsTheLevel) {
    TestHold hold;
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.streaming->SetCellHold(&hold) && scene.Frame());
    const ObjectHandle level = scene.streaming->CellLevel(0);
    scene.MoveTo(1);
    REQUIRE(scene.Frame());
    CHECK(scene.streaming->IsCellHeld(0));

    scene.MoveTo(0);
    REQUIRE(scene.Frame());
    CHECK(!scene.streaming->IsCellHeld(0));
    CHECK(scene.streaming->CellLevel(0) == level);
    CHECK(scene.control.cells[0].starts == 1);
    // 이번에는 셀 1을 쥔다.
    CHECK(hold.lastCell == 1 && scene.streaming->IsCellHeld(1));
}

// 준비만 바라는 셀도 쥔 동안에는 낮추지 않는다.
TEST(WorldStreamingCellHold_LowersToLoadedAfterRelease) {
    TestHold hold;
    StreamingScene scene;
    REQUIRE(scene.ready && scene.streaming->SetCellHold(&hold) && scene.Frame());
    scene.provider.targetState = StreamingSourceTargetState::Loaded;
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated && scene.streaming->IsCellHeld(0));
    CHECK(scene.control.cells[0].starts == 1);
    auto completed = scene.streaming->IsAllStreamingCompleted();
    CHECK(completed && completed.Value());

    hold.holds = false;
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Loaded);
    CHECK(scene.control.cells[0].starts == 2);
}

// 게임이 부탁한 기다리기는 묻지 않고 내린다. 엔진이 늦은 셀 때문에 거는 기다리기는 묻는다.
TEST(WorldStreamingCellHold_OnlySlowBlocksAsk) {
    for (const StreamingBlockScope scope :
         {StreamingBlockScope::AllCells, StreamingBlockScope::SlowCells}) {
        TestHold hold;
        StreamingScene scene({.cells = 2});
        REQUIRE(scene.ready && scene.streaming->SetCellHold(&hold) && scene.Frame());
        scene.MoveTo(1);
        REQUIRE(scene.world->BlockTillStreamed(scope));
        const bool asks = scope == StreamingBlockScope::SlowCells;
        CHECK((hold.asks != 0) == asks);
        CHECK((scene.StateOf(0) == StreamingCellState::Activated) == asks);
        CHECK(scene.streaming->IsCellHeld(0) == asks);
    }
}

// 다시 올리기를 부탁받은 Level은 낡은 것이라 쥐지 않는다.
TEST(WorldStreamingCellHold_ReloadDoesNotAsk) {
    TestHold hold;
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.streaming->SetCellHold(&hold) && scene.Frame());
    REQUIRE(scene.world->RequestLevelReload(scene.streaming->CellLevel(0)));
    scene.MoveTo(1);
    REQUIRE(scene.Frame());
    CHECK(hold.asks == 0);
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
}

// 게임이 쥔 셀의 Level을 직접 내리면 쥔 표시도 사라진다.
TEST(WorldStreamingCellHold_LevelRemovedByGame) {
    TestHold hold;
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.streaming->SetCellHold(&hold) && scene.Frame());
    scene.MoveTo(1);
    REQUIRE(scene.Frame());
    REQUIRE(scene.world->DestroyLevel(scene.streaming->CellLevel(0)));
    CHECK(!scene.streaming->IsCellHeld(0));
    REQUIRE(scene.Frame());
    CHECK(hold.asks == 1);
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
}

// 일시정지한 프레임에는 내리지 않으므로 묻지 않는다. 편입은 이어지므로 진행은 알린다.
TEST(WorldStreamingCellHold_PausedFramesOnlyAdvance) {
    TestHold hold;
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.streaming->SetCellHold(&hold) && scene.Frame());
    scene.world->SetPaused(true);
    scene.MoveTo(1);
    REQUIRE(scene.Frames(2));
    CHECK(hold.asks == 0 && hold.advances == 3);
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
}

// 맵을 시작할 때와 끝낼 때 한 번씩 알린다. 끝낼 때는 묻지 않고 모두 내린 뒤다.
TEST(WorldStreamingCellHold_FollowsTheMap) {
    TestHold hold;
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.streaming->SetCellHold(&hold));
    TestHold other;
    CHECK(scene.streaming->SetCellHold(&other).Error() == ErrorCode::AlreadyExists);
    CHECK(hold.starts == 0);
    REQUIRE(scene.Frame());
    CHECK(hold.starts == 1 && hold.cellsAtStart == 2);
    CHECK(hold.stateAtStart == StreamingCellState::Unloaded);

    REQUIRE(scene.world->DestroyLevel(scene.world->MainLevel()));
    CHECK(hold.stops == 0);
    REQUIRE(scene.Frame());
    CHECK(hold.stops == 1 && hold.cellsAtStop == 2 && hold.levelAtStop.IsNull());
    CHECK(hold.asks == 0 && hold.advances == 1);

    REQUIRE(scene.OpenMap());
    REQUIRE(scene.Frames(2));
    CHECK(hold.starts == 2 && hold.stops == 1);
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);

    // 도는 동안에는 뗄 수만 있다.
    REQUIRE(scene.streaming->SetCellHold(nullptr));
    CHECK(scene.streaming->SetCellHold(&other).Error() == ErrorCode::Busy);
    scene.MoveTo(1);
    REQUIRE(scene.Frame());
    CHECK(hold.asks == 0 && scene.StateOf(0) == StreamingCellState::Unloaded);
}

// 층을 끄고 기다리는 게임은 쥔 셀을 기다리지 않는다.
TEST(WorldStreamingCellHold_LayerReadinessSkipsHeldCells) {
    TestHold hold;
    StreamingScene scene({.cells = 2, .stacked = true, .layered = true});
    REQUIRE(scene.ready && scene.streaming->SetCellHold(&hold) && scene.world->BeginPlay());
    REQUIRE(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Activated, false));
    REQUIRE(scene.Frames(2));
    REQUIRE(scene.StateOf(1) == StreamingCellState::Activated);
    REQUIRE(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Unloaded, false));
    CHECK(scene.streaming->CellLayerTarget(1) == StreamingCellTarget::Unloaded);
    CHECK(scene.streaming->CellLayerTarget(0) == StreamingCellTarget::Activated);
    REQUIRE(scene.Frame());
    CHECK(scene.streaming->IsCellHeld(1));
    auto hidden = scene.streaming->QueryLayer(LayerAsset);
    REQUIRE(hidden);
    CHECK(hidden.Value().cells == 0 && hidden.Value().IsCompleted());
}

// 끈 HLOD 셀은 내려가고 완료 질의에서도 빠진다. 다시 켜면 돌아오고, 맵이 바뀌어도 설정이 남는다.
TEST(WorldStreamingHlodCells_CanBeTurnedOff) {
    StreamingScene scene({.cells = 2, .stacked = true, .hlod = true});
    REQUIRE(scene.ready && scene.Frame());
    REQUIRE(scene.StateOf(1) == StreamingCellState::Activated);
    scene.streaming->SetHlodCellsEnabled(false);
    CHECK(scene.streaming->CellLayerTarget(1) == StreamingCellTarget::Unloaded);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    auto completed = scene.streaming->IsAllStreamingCompleted();
    CHECK(completed && completed.Value());

    REQUIRE(scene.world->DestroyLevel(scene.world->MainLevel()));
    REQUIRE(scene.Frame() && scene.OpenMap() && scene.Frames(2));
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);

    scene.streaming->SetHlodCellsEnabled(true);
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
}

// 읽지 못한 HLOD 셀은 순간 이동과 층의 완료를 막지 않는다. 보통 셀의 실패는 그대로 막는다.
TEST(WorldStreamingHlodCells_FailureDoesNotBlockCompletion) {
    for (const bool hlod : {false, true}) {
        StreamingScene scene({.cells = 2, .stacked = true, .layered = true, .hlod = hlod});
        scene.control.cells[1].error = ErrorCode::CorruptData;
        REQUIRE(scene.ready && scene.world->BeginPlay());
        REQUIRE(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Activated, false));
        REQUIRE(scene.Frames(2));
        REQUIRE(scene.StateOf(1) == StreamingCellState::Failed);

        auto all = scene.streaming->IsAllStreamingCompleted();
        CHECK(all && all.Value() == hlod);
        StreamingSource source(scene.allocator);
        source.location = scene.provider.places[0];
        auto place = scene.streaming->QueryStreaming(Span<const StreamingSource>(&source, 1));
        REQUIRE(place);
        CHECK(place.Value().IsCompleted() == hlod);
        CHECK(place.Value().cells == (hlod ? 1u : 2u));
        CHECK(place.Value().failedCells == (hlod ? 0u : 1u));
        auto layer = scene.streaming->QueryLayer(LayerAsset);
        REQUIRE(layer);
        CHECK(layer.Value().IsCompleted() == hlod);
        CHECK(layer.Value().failedCells == (hlod ? 0u : 1u));
        // 실패는 셀의 상태로 남는다.
        CHECK(scene.streaming->CellError(1) == ErrorCode::CorruptData);
    }
}

} // namespace rocks::world_streaming_cell_hold_tests_file
