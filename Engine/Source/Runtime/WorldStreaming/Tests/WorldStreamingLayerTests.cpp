#include "StreamingWorldTestSupport.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

// WorldStreamingSubsystem의 층 상태 API, 완료 질의, 서버 방식 시험이다(Docs/Design/WorldStreaming
// 4.4.4·4.7.1·4.9절, 5.5절 WS6).
namespace rocks::world_streaming_layer_tests_file {

using namespace streaming_world_test;

namespace {

constexpr AssetId UnknownLayer{Guid{0x57534c41ull, 99}};

// 받은 층 알림을 순서대로 적는다.
struct LayerLog {
    static constexpr uint32 Capacity = 8;

    static void Record(void* owner, WorldStreamingSubsystem& streaming,
                       const WorldLayerChange& change) noexcept {
        LayerLog& log = *static_cast<LayerLog*>(owner);
        if (log.count == Capacity) {
            CHECK(log.count < Capacity);
            return;
        }

        log.changes[log.count] = change;
        ++log.count;
        if (log.answer) {
            // 알림 안에서 다시 바꾼다. 이 알림은 지금 알림이 끝난 뒤 온다.
            log.answer = false;
            const uint32 before = log.count;
            CHECK(streaming.SetLayerState(change.layer, WorldLayerState::Loaded, false));
            CHECK(log.count == before);
            CHECK(streaming.AddLayerListener(&Record, nullptr).Error() == ErrorCode::Busy);
            CHECK(streaming.RemoveLayerListener(&Record, owner).Error() == ErrorCode::Busy);
        }
    }

    WorldLayerChange changes[Capacity];
    uint32 count = 0;
    bool answer = false;
};

bool Completed(const Result<bool>& result) noexcept {
    return result && result.Value();
}

bool Incomplete(const Result<bool>& result) noexcept {
    return result && !result.Value();
}

} // namespace

TEST(WorldStreaming_SwitchesLayersAtRuntime) {
    StreamingScene scene({.cells = 2, .stacked = true, .layered = true});
    REQUIRE(scene.ready);
    // 맵을 편입했지만 셀 표는 BeginPlay나 첫 판정이 읽는다.
    CHECK(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Activated, false).Error() ==
          ErrorCode::NotReady);
    CHECK(scene.streaming->GetLayerState(LayerAsset).Error() == ErrorCode::NotReady);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);

    const struct {
        WorldLayerState layer;
        StreamingCellState cell;
    } steps[] = {{WorldLayerState::Loaded, StreamingCellState::Loaded},
                 {WorldLayerState::Activated, StreamingCellState::Activated},
                 {WorldLayerState::Unloaded, StreamingCellState::Unloaded},
                 {WorldLayerState::Activated, StreamingCellState::Activated},
                 {WorldLayerState::Loaded, StreamingCellState::Loaded}};
    for (const auto& step : steps) {
        REQUIRE(scene.streaming->SetLayerState(LayerAsset, step.layer, false));
        auto own = scene.streaming->GetLayerState(LayerAsset);
        auto effective = scene.streaming->GetEffectiveLayerState(LayerAsset);
        CHECK(own && own.Value() == step.layer && effective && effective.Value() == step.layer);
        // 소스는 그대로여도 다시 고른다. 내린 셀은 옛 Level이 정리된 다음 프레임에 편입한다.
        REQUIRE(scene.Frames(2));
        CHECK(scene.StateOf(1) == step.cell);
        CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    }

    CHECK(scene.streaming->GetLayerState(UnknownLayer).Error() == ErrorCode::NotFound);
    CHECK(scene.streaming->SetLayerState(UnknownLayer, WorldLayerState::Loaded, false).Error() ==
          ErrorCode::NotFound);
}

// World가 BeginPlay하면 첫 판정 전에도 층을 바꿀 수 있다. 층의 준비는 다음 판정부터 답한다.
TEST(WorldStreaming_LayerReadinessFollowsCells) {
    StreamingScene scene({.cells = 2, .stacked = true, .layered = true});
    scene.control.instant = false;
    scene.control.cells[0].ready = true;
    REQUIRE(scene.ready);
    CHECK(scene.streaming->QueryLayer(LayerAsset).Error() == ErrorCode::NotReady);
    REQUIRE(scene.world->BeginPlay());
    CHECK(scene.streaming->State() == WorldStreamingState::Running);
    REQUIRE(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Activated, false));
    auto changed = scene.streaming->QueryLayer(LayerAsset);
    REQUIRE(changed);
    CHECK(changed.Value().selecting && changed.Value().IsWaiting());
    CHECK(!changed.Value().IsCompleted());

    REQUIRE(scene.Frame());
    auto loading = scene.streaming->QueryLayer(LayerAsset);
    REQUIRE(loading);
    // 층에 든 셀만 센다.
    CHECK(!loading.Value().selecting && loading.Value().cells == 1);
    CHECK(loading.Value().reachedCells == 0 && loading.Value().IsWaiting());

    scene.control.cells[1].ready = true;
    REQUIRE(scene.Frames(2));
    auto shown = scene.streaming->QueryLayer(LayerAsset);
    REQUIRE(shown);
    CHECK(shown.Value().reachedCells == 1 && shown.Value().IsCompleted());

    // 끈 층은 셀이 다 내려가면 준비된 것이다.
    REQUIRE(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Unloaded, false));
    CHECK(scene.streaming->QueryLayer(LayerAsset).Value().IsWaiting());
    REQUIRE(scene.Frames(2));
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);
    auto hidden = scene.streaming->QueryLayer(LayerAsset);
    REQUIRE(hidden);
    CHECK(hidden.Value().cells == 0 && hidden.Value().IsCompleted());

    CHECK(scene.streaming->QueryLayer(UnknownLayer).Error() == ErrorCode::NotFound);
    StreamingScene plain({.cells = 1, .streaming = false});
    REQUIRE(plain.ready && plain.world->BeginPlay());
    CHECK(plain.streaming->QueryLayer(LayerAsset).Error() == ErrorCode::Unsupported);
}

TEST(WorldStreaming_ReportsFailedLayerCells) {
    StreamingScene scene({.cells = 2, .stacked = true, .layered = true});
    scene.control.cells[1].error = ErrorCode::CorruptData;
    REQUIRE(scene.ready && scene.world->BeginPlay());
    REQUIRE(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Activated, false));
    REQUIRE(scene.Frames(2));
    auto failed = scene.streaming->QueryLayer(LayerAsset);
    REQUIRE(failed);
    CHECK(failed.Value().failedCells == 1 && failed.Value().error == ErrorCode::CorruptData);
    CHECK(!failed.Value().IsWaiting() && !failed.Value().IsCompleted());
}

TEST(WorldStreaming_RefusesEditorLayer) {
    StreamingScene scene({.cells = 1, .layered = true, .layerType = WorldLayerType::Editor});
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.streaming->State() == WorldStreamingState::Running);
    CHECK(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Loaded, false).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.streaming->GetEffectiveLayerState(LayerAsset).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(WorldStreaming_LayersNeedStreamingMap) {
    StreamingScene scene({.cells = 1, .streaming = false});
    REQUIRE(scene.ready);
    // 첫 판정 전에도 스트리밍하지 않는 맵인 것을 안다.
    CHECK(scene.streaming->State() == WorldStreamingState::Idle);
    CHECK(scene.control.sources == 0);
    CHECK(Completed(scene.streaming->IsAllStreamingCompleted()));
    CHECK(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Loaded, false).Error() ==
          ErrorCode::Unsupported);
    REQUIRE(scene.Frame());
    CHECK(scene.streaming->State() == WorldStreamingState::Idle);
    CHECK(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Loaded, false).Error() ==
          ErrorCode::Unsupported);
    CHECK(scene.streaming->GetLayerState(LayerAsset).Error() == ErrorCode::Unsupported);

    StreamingScene failed({.cells = 1, .grid = 3, .layered = true});
    REQUIRE(failed.ready && failed.Frame());
    CHECK(failed.streaming->State() == WorldStreamingState::Failed);
    CHECK(failed.streaming->GetEffectiveLayerState(LayerAsset).Error() == ErrorCode::Unsupported);
}

// 층 종류의 수가 맵의 층 수와 다르면 셀을 하나도 읽지 않는다.
TEST(WorldStreaming_RefusesMismatchedLayerTypes) {
    StreamingScene scene({.cells = 1, .layered = true, .missingLayerType = true});
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.streaming->State() == WorldStreamingState::Failed);
    CHECK(scene.streaming->Cells().IsEmpty());
    CHECK(scene.control.startCount == 0);
}

// 실효 상태가 그대로면 셀을 다시 고르지 않는다.
TEST(WorldStreaming_KeepsSelectionForSameLayerState) {
    StreamingScene scene({.cells = 1, .layered = true});
    REQUIRE(scene.ready && scene.Frame());
    const uint64 selections = scene.streaming->Stats().selections;
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Unloaded, false));
        REQUIRE(scene.Frame());
    }

    CHECK(scene.streaming->Stats().selections == selections);
    REQUIRE(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Activated, false));
    REQUIRE(scene.Frame());
    CHECK(scene.streaming->Stats().selections == selections + 1);
}

TEST(WorldStreaming_NotifiesLayerListeners) {
    StreamingScene scene({.cells = 1, .layered = true});
    LayerLog first;
    LayerLog second;
    REQUIRE(scene.ready);
    REQUIRE(scene.streaming->AddLayerListener(&LayerLog::Record, &first));
    REQUIRE(scene.streaming->AddLayerListener(&LayerLog::Record, &second));
    CHECK(scene.streaming->AddLayerListener(&LayerLog::Record, &first).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(scene.streaming->AddLayerListener(nullptr, &first).Error() == ErrorCode::InvalidArgument);
    REQUIRE(scene.Frame());
    CHECK(first.count == 0);

    first.answer = true;
    REQUIRE(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Activated, false));
    for (const LayerLog* log : {&first, &second}) {
        REQUIRE(log->count == 2);
        CHECK(log->changes[0].layer == LayerAsset);
        CHECK(log->changes[0].previous == WorldLayerState::Unloaded);
        CHECK(log->changes[0].current == WorldLayerState::Activated);
        CHECK(log->changes[1].previous == WorldLayerState::Activated);
        CHECK(log->changes[1].current == WorldLayerState::Loaded);
    }

    REQUIRE(scene.streaming->RemoveLayerListener(&LayerLog::Record, &first));
    CHECK(scene.streaming->RemoveLayerListener(&LayerLog::Record, &first).Error() ==
          ErrorCode::NotFound);
    CHECK(scene.streaming->RemoveLayerListener(nullptr, &first).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Unloaded, false));
    CHECK(first.count == 2 && second.count == 3);
}

TEST(WorldStreaming_AnswersCompletion) {
    StreamingScene scene({.cells = 2});
    scene.control.instant = false;
    StreamingSource here(scene.allocator);
    StreamingSource there(scene.allocator);
    there.location = Vec3d(CellSpacing, 0.0, 0.0);
    const Span<const StreamingSource> hereOnly(&here, 1);
    const Span<const StreamingSource> thereOnly(&there, 1);
    REQUIRE(scene.ready);
    CHECK(Incomplete(scene.streaming->IsAllStreamingCompleted()));
    CHECK(Incomplete(scene.streaming->IsStreamingCompleted(hereOnly)));
    REQUIRE(scene.Frame());
    CHECK(Incomplete(scene.streaming->IsAllStreamingCompleted()));

    scene.control.cells[0].ready = true;
    REQUIRE(scene.Frame());
    CHECK(Completed(scene.streaming->IsAllStreamingCompleted()));
    CHECK(Completed(scene.streaming->IsStreamingCompleted(hereOnly)));
    // 묻기만 하고 읽지는 않는다.
    CHECK(Incomplete(scene.streaming->IsStreamingCompleted(thereOnly)));
    REQUIRE(scene.Frame());
    CHECK(scene.control.cells[1].starts == 0);
    // 소스가 없으면 위치와 무관한 셀만 본다.
    CHECK(Completed(scene.streaming->IsStreamingCompleted({})));

    // 움직인 소스는 다음 판정 전이라도 답에 든다.
    scene.MoveTo(1);
    CHECK(Incomplete(scene.streaming->IsAllStreamingCompleted()));

    there.location.x = platform::PlatformMath::Infinity<double>();
    CHECK(scene.streaming->IsStreamingCompleted(thereOnly).Error() == ErrorCode::InvalidArgument);
    scene.provider.error = ErrorCode::OutOfMemory;
    CHECK(scene.streaming->IsAllStreamingCompleted().Error() == ErrorCode::OutOfMemory);
}

// 셀 수로 물으면 기다리는 셀과 실패한 셀을 가른다.
TEST(WorldStreaming_ReadinessCountsCells) {
    // 앞의 한 셀은 x = 0, 뒤의 둘은 x = CellSpacing에 있다.
    StreamingScene scene({.cells = 3, .split = 1});
    scene.control.instant = false;
    StreamingSource there(scene.allocator);
    there.location = Vec3d(CellSpacing, 0.0, 0.0);
    const Span<const StreamingSource> sources(&there, 1);
    REQUIRE(scene.ready);
    auto starting = scene.streaming->QueryStreaming(sources);
    REQUIRE(starting);
    CHECK(starting.Value().state == WorldStreamingState::Starting);
    CHECK(starting.Value().IsWaiting() && !starting.Value().IsCompleted());

    scene.MoveTo(1);
    REQUIRE(scene.Frame());
    auto loading = scene.streaming->QueryStreaming(sources);
    REQUIRE(loading);
    CHECK(loading.Value().cells == 2 && loading.Value().reachedCells == 0);
    CHECK(loading.Value().IsWaiting());

    scene.control.cells[1].ready = true;
    scene.control.cells[2].ready = true;
    scene.control.cells[2].error = ErrorCode::CorruptData;
    REQUIRE(scene.Frames(2));
    auto settled = scene.streaming->QueryStreaming(sources);
    REQUIRE(settled);
    CHECK(settled.Value().cells == 2 && settled.Value().reachedCells == 1);
    CHECK(settled.Value().failedCells == 1 && settled.Value().failedCommonCells == 0);
    CHECK(settled.Value().error == ErrorCode::CorruptData);
    // 더 기다려도 이르지 못한다.
    CHECK(!settled.Value().IsWaiting() && !settled.Value().IsCompleted());

    StreamingScene plain({.cells = 1, .streaming = false});
    REQUIRE(plain.ready);
    auto idle = plain.streaming->QueryStreaming(sources);
    CHECK(idle && idle.Value().IsCompleted() && !idle.Value().IsWaiting());
}

TEST(WorldStreaming_CompletionFollowsWantedState) {
    StreamingScene scene;
    scene.provider.targetState = StreamingSourceTargetState::Loaded;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Loaded);
    CHECK(Completed(scene.streaming->IsAllStreamingCompleted()));

    StreamingSource source(scene.allocator);
    const Span<const StreamingSource> sources(&source, 1);
    CHECK(Incomplete(scene.streaming->IsStreamingCompleted(sources)));
    source.targetState = StreamingSourceTargetState::Loaded;
    CHECK(Completed(scene.streaming->IsStreamingCompleted(sources)));

    // 편입한 셀은 준비만 바라는 소스에도 이른 것이다.
    scene.provider.targetState = StreamingSourceTargetState::Activated;
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(Completed(scene.streaming->IsStreamingCompleted(sources)));
}

TEST(WorldStreaming_FailedCellIsNotCompleted) {
    StreamingScene scene;
    scene.control.cells[0].error = ErrorCode::CorruptData;
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Failed);
    CHECK(Incomplete(scene.streaming->IsAllStreamingCompleted()));

    StreamingScene idle({.cells = 1, .streaming = false});
    REQUIRE(idle.ready && idle.Frame());
    CHECK(Completed(idle.streaming->IsAllStreamingCompleted()));

    StreamingScene failed({.cells = 1, .grid = 3});
    REQUIRE(failed.ready && failed.Frame());
    CHECK(Incomplete(failed.streaming->IsAllStreamingCompleted()));
}

// 꺼진 층의 셀은 바라지 않으므로 기다리지 않는다.
TEST(WorldStreaming_CompletionIgnoresOffLayers) {
    StreamingScene scene({.cells = 2, .stacked = true, .layered = true});
    REQUIRE(scene.ready && scene.Frame());
    CHECK(Completed(scene.streaming->IsAllStreamingCompleted()));
    REQUIRE(scene.streaming->SetLayerState(LayerAsset, WorldLayerState::Activated, false));
    CHECK(Incomplete(scene.streaming->IsAllStreamingCompleted()));
    REQUIRE(scene.Frame());
    CHECK(Completed(scene.streaming->IsAllStreamingCompleted()));
}

// 서버는 소스와 무관하게 층이 허락하는 셀을 모두, 한꺼번에 읽는다.
TEST(WorldStreaming_ServerModeSelectsEveryCell) {
    StreamingScene scene(
        {.cells = 6, .clientOnly = true, .mode = WorldStreamingMode::AllCellsWithoutClientOnly});
    scene.provider.count = 0;
    REQUIRE(scene.ready && scene.Frame());
    for (uint32 cell = 0; cell < 5; ++cell) {
        CHECK(scene.StateOf(cell) == StreamingCellState::Activated);
    }

    CHECK(scene.StateOf(5) == StreamingCellState::Unloaded);
    CHECK(scene.control.startCount == 5);
    // 읽지 않는 셀은 기다리지 않는다.
    CHECK(Completed(scene.streaming->IsAllStreamingCompleted()));

    // 클라이언트 전용 셀도 소스를 보는 방식에서는 읽는다.
    StreamingScene near5({.cells = 6, .clientOnly = true});
    REQUIRE(near5.ready);
    near5.MoveTo(5);
    REQUIRE(near5.Frame());
    CHECK(near5.StateOf(5) == StreamingCellState::Activated);

    StreamingScene layered(
        {.cells = 2, .layered = true, .mode = WorldStreamingMode::AllCellsWithoutClientOnly});
    REQUIRE(layered.ready && layered.Frame());
    CHECK(layered.StateOf(1) == StreamingCellState::Unloaded);
    REQUIRE(layered.streaming->SetLayerState(LayerAsset, WorldLayerState::Loaded, false));
    REQUIRE(layered.Frame());
    CHECK(layered.StateOf(1) == StreamingCellState::Loaded);
}

// 서버 방식은 소스를 묻지 않는다. 제공자가 실패하거나 움직여도 처음 고른 것이 그대로다.
TEST(WorldStreaming_ServerModeIgnoresSources) {
    StreamingScene scene({.cells = 3, .mode = WorldStreamingMode::AllCellsWithoutClientOnly});
    scene.provider.error = ErrorCode::OutOfMemory;
    REQUIRE(scene.ready && scene.Frame());
    for (uint32 cell = 0; cell < 3; ++cell) {
        CHECK(scene.StateOf(cell) == StreamingCellState::Activated);
    }

    CHECK(Completed(scene.streaming->IsAllStreamingCompleted()));
    CHECK(scene.streaming->Stats().failedSelections == 0);
    scene.provider.error = ErrorCode::None;
    scene.MoveTo(2);
    REQUIRE(scene.Frame());
    CHECK(scene.streaming->Stats().selections == 1);

    // 소스를 보는 방식으로 돌아오면 지금 소스로 고른다.
    scene.world->SetStreamingMode(WorldStreamingMode::BySources);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Unloaded);
    CHECK(scene.StateOf(2) == StreamingCellState::Activated);
}

TEST(WorldStreaming_ChangesModeWhileRunning) {
    StreamingScene scene({.cells = 2});
    REQUIRE(scene.ready && scene.Frame());
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);
    CHECK(Completed(scene.streaming->IsAllStreamingCompleted()));
    scene.world->SetStreamingMode(WorldStreamingMode::AllCellsWithoutClientOnly);
    // 새 방식의 셀은 다음 판정이 고른다.
    CHECK(Incomplete(scene.streaming->IsAllStreamingCompleted()));
    REQUIRE(scene.Frame());
    CHECK(Completed(scene.streaming->IsAllStreamingCompleted()));
    CHECK(scene.StateOf(1) == StreamingCellState::Activated);
    scene.world->SetStreamingMode(WorldStreamingMode::BySources);
    REQUIRE(scene.Frame());
    CHECK(scene.StateOf(0) == StreamingCellState::Activated);
    CHECK(scene.StateOf(1) == StreamingCellState::Unloaded);
}

} // namespace rocks::world_streaming_layer_tests_file
