#include "LevelCellLoadTestSupport.h"

#include <World/Streaming/StreamingSource.h>
#include <World/Streaming/IStreamingSourceProvider.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

// 쿠킹한 맵의 셀을 WorldStreamingSubsystem이 읽고 내리는 시험이다(Docs/Design/WorldStreaming
// 4.1.2절·5.5절 WS5): 셀 표와 에셋 lease가 LevelAsset과 LevelLoader에서 온다.
namespace rocks::level_cell_streaming_tests_file {

using namespace level_cell_load_test;

namespace {

// 소스가 자기 셀 하나만 고르는 로드 범위다.
constexpr int32 NearRange = 500;
constexpr uint32 CellCount = 3;

class PointSource final : public IStreamingSourceProvider {
public:
    Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override {
        StreamingSource source(out.GetAllocator());
        source.location = location;
        source.targetState = targetState;
        return out.TryPushBack(Move(source));
    }

    ObjectHandle StreamingSourceOwner() const noexcept override {
        return {};
    }

    Vec3d location = FirstPlace;
    StreamingSourceTargetState targetState = StreamingSourceTargetState::Activated;
};

CellSceneOptions StreamingOptions() noexcept {
    CellSceneOptions options;
    options.loadingRange = NearRange;
    options.streaming = true;
    return options;
}

// 맵을 주 Level로 연 스트리밍 World다.
struct StreamedMap {
    explicit StreamedMap(const char* name, const CellSceneOptions& options) noexcept
        : scene(name, options) {
        if (!scene.ready) {
            return;
        }

        streaming = scene.world->GetSubsystem<WorldStreamingSubsystem>();
        first = static_cast<uint32>(scene.CellAt(FirstCellX));
        bare = static_cast<uint32>(scene.CellAt(BareCellX));
        ready = streaming != nullptr && scene.world->AddStreamingSourceProvider(source).IsOk() &&
                Open();
    }

    bool Open() noexcept {
        LevelLoadOptions load;
        load.main = true;
        auto prepared = scene.loader->PrepareLevelNow(scene.Map(), load);
        return prepared && AdoptPreparedLevel(*scene.world, Move(prepared.Value())).IsOk();
    }

    // cell이 state가 될 때까지 프레임을 진행한다.
    bool RunUntil(uint32 cell, StreamingCellState state) noexcept {
        for (uint32 round = 0; round < LoadRounds; ++round) {
            if (!scene.rig.Settle() || !scene.world->Tick(TickSeconds)) {
                return false;
            }

            if (streaming->CellState(cell) == state) {
                return true;
            }
        }

        return false;
    }

    PointSource source;
    CellLoadScene scene;
    WorldStreamingSubsystem* streaming = nullptr;
    uint32 first = 0;
    uint32 bare = 0;
    bool ready = false;
};

} // namespace

TEST(LevelCellStreaming_StreamsCookedCells) {
    StreamedMap map("cell-streaming", StreamingOptions());
    REQUIRE(map.ready);
    REQUIRE(map.RunUntil(map.first, StreamingCellState::Activated));
    CHECK(map.streaming->State() == WorldStreamingState::Running);
    CHECK(map.streaming->Cells().Size() == CellCount);
    CHECK(map.streaming->CellState(map.bare) == StreamingCellState::Unloaded);
    const ObjectHandle level = map.streaming->CellLevel(map.first);
    CHECK(ActorCount(*map.scene.world, level) == 1);
    CHECK(map.scene.rig.IsLoaded(BaseId));

    // 에셋은 셀 Level과 함께 놓인다.
    map.source.location = BarePlace;
    REQUIRE(map.RunUntil(map.bare, StreamingCellState::Activated));
    CHECK(map.streaming->CellState(map.first) == StreamingCellState::Unloaded);
    REQUIRE(map.scene.world->Settle());
    REQUIRE(map.scene.rig.Settle());
    CHECK(!map.scene.world->HasLevel(level));
    CHECK(!map.scene.rig.IsLoaded(BaseId));

    // 다시 읽는다.
    map.source.location = SecondPlace;
    const uint32 second = static_cast<uint32>(map.scene.CellAt(SecondCellX));
    REQUIRE(map.RunUntil(second, StreamingCellState::Activated));
    CHECK(map.scene.rig.IsLoaded(BaseId));
}

// 층 종류는 쿠킹한 레벨이 싣는다. 런타임은 층 에셋을 읽지 않는다.
TEST(LevelCellStreaming_FollowsCookedLayer) {
    CellSceneOptions options = StreamingOptions();
    options.nightLayer = true;
    StreamedMap map("cell-streaming-layer", options);
    REQUIRE(map.ready);
    REQUIRE(map.RunUntil(map.first, StreamingCellState::Activated));
    const AssetId night = FixedId(NightId);
    auto state = map.streaming->GetEffectiveLayerState(night);
    CHECK(state && state.Value() == WorldLayerState::Unloaded);
    map.source.location = BarePlace;
    REQUIRE(map.scene.world->Tick(TickSeconds));
    CHECK(map.streaming->CellTarget(map.bare) == StreamingCellTarget::Unloaded);

    REQUIRE(map.streaming->SetLayerState(night, WorldLayerState::Activated, false));
    REQUIRE(map.RunUntil(map.bare, StreamingCellState::Activated));
    CHECK(!map.scene.rig.IsLoaded(NightId));
    // 쿠킹이 적은 표지를 World가 가진다(Docs/Design/Navigation 8.7.1절).
    auto base = map.scene.world->IsLevelBaseNavigation(map.streaming->CellLevel(map.bare));
    CHECK(base && !base.Value());
}

TEST(LevelCellStreaming_CancelsCookedPrepare) {
    StreamedMap map("cell-streaming-cancel", StreamingOptions());
    REQUIRE(map.ready);
    // 에셋 관리자가 돌기 전이라 준비가 걸려 있다.
    REQUIRE(map.scene.world->Tick(TickSeconds));
    CHECK(map.streaming->CellState(map.first) == StreamingCellState::Loading);
    map.source.location = BarePlace;
    REQUIRE(map.scene.world->Tick(TickSeconds));
    CHECK(map.streaming->CellState(map.first) == StreamingCellState::Unloaded);
    CHECK(map.streaming->Stats().cancelledPrepares == 1);
    REQUIRE(map.RunUntil(map.bare, StreamingCellState::Activated));
    CHECK(!map.scene.rig.IsLoaded(BaseId));
}

TEST(LevelCellStreaming_ReportsMissingAsset) {
    CellSceneOptions options = StreamingOptions();
    options.withBase = false;
    StreamedMap map("cell-streaming-missing", options);
    REQUIRE(map.ready);
    REQUIRE(map.RunUntil(map.first, StreamingCellState::Failed));
    CHECK(map.streaming->CellError(map.first) == ErrorCode::NotFound);
    // 에셋이 없는 셀은 읽는다.
    map.source.location = BarePlace;
    CHECK(map.RunUntil(map.bare, StreamingCellState::Activated));
}

// 맵을 연 자리에서 바로 기다리면 에셋까지 읽은 셀이 들어온다. 없는 에셋의 셀은 실패로 끝난다.
TEST(LevelCellStreaming_BlocksForCookedCells) {
    StreamedMap map("cell-streaming-block", StreamingOptions());
    REQUIRE(map.ready);
    REQUIRE(map.scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(map.streaming->CellState(map.first) == StreamingCellState::Activated);
    CHECK(map.scene.rig.IsLoaded(BaseId));

    CellSceneOptions options = StreamingOptions();
    options.withBase = false;
    StreamedMap missing("cell-streaming-block-missing", options);
    REQUIRE(missing.ready);
    REQUIRE(missing.scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(missing.streaming->CellState(missing.first) == StreamingCellState::Failed);
    CHECK(missing.streaming->CellError(missing.first) == ErrorCode::NotFound);
}

// 동기 구간을 열 엔진이 없는데 프레임 안이면 기다리지 못한다. 셀은 이어서 들어온다.
TEST(LevelCellStreaming_KeepsCellWhenItCannotWait) {
    StreamedMap map("cell-streaming-frame", StreamingOptions());
    REQUIRE(map.ready);
    map.scene.inFrame = true;
    REQUIRE(map.scene.world->BlockTillStreamed(StreamingBlockScope::AllCells));
    CHECK(map.streaming->CellState(map.first) == StreamingCellState::Loading);
    REQUIRE(map.RunUntil(map.first, StreamingCellState::Activated));
    CHECK(map.streaming->Stats().startedPrepares == 1);
}

TEST(LevelCellStreaming_ReleasesMapAsset) {
    StreamedMap map("cell-streaming-close", StreamingOptions());
    REQUIRE(map.ready);
    REQUIRE(map.RunUntil(map.first, StreamingCellState::Activated));
    REQUIRE(map.scene.world->DestroyLevel(map.scene.world->MainLevel()));
    REQUIRE(map.scene.world->Tick(TickSeconds));
    REQUIRE(map.scene.world->Settle());
    CHECK(map.streaming->State() == WorldStreamingState::Idle);
    // persistent Level만 남고 맵과 셀 에셋의 lease도 모두 놓였다.
    CHECK(map.scene.Clean(1, 0));

    REQUIRE(map.Open());
    CHECK(map.RunUntil(map.first, StreamingCellState::Activated));
}

TEST(LevelCellStreaming_EndsWorldWhilePreparing) {
    StreamedMap map("cell-streaming-shutdown", StreamingOptions());
    REQUIRE(map.ready);
    REQUIRE(map.scene.world->Tick(TickSeconds));
    CHECK(map.streaming->CellState(map.first) == StreamingCellState::Loading);
}

} // namespace rocks::level_cell_streaming_tests_file
