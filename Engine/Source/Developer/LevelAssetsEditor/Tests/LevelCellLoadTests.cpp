#include "LevelCellLoadTestSupport.h"

#include <AssetRuntime/Tests/GateStreamedIoTestSupport.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelLoader.h>
#include <LevelAssets/LevelStreamingDriver.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>

// 스트리밍 셀 로드 시험이다(Docs/Design/WorldStreaming 4.3절·5.5절 WS4): 쿠킹한 셀 본문을 편입
// 없이 준비하고, 셀이 쓰는 에셋을 기다리며, 단계마다 취소하거나 그 자리에서 끝내고, 우선순위와
// 준비 시간 한도를 따르고, 실패가 World와 lease를 남기지 않는다.
namespace rocks::level_cell_load_tests_file {

using namespace level_cell_load_test;

// 셀 본문을 편입 없이 준비한다: WorldSettings 없이 셀의 Actor만 있고 World는 그대로이며, 편입하면
// GetLevelStreamingCell이 셀 번호다. lease(레벨과 셀 에셋)는 셀 Level이 지워질 때 놓인다. 본문이
// sidecar에 있든 패키지 안에 있든, 검증이 worker에서 돌든 같다.
TEST(LevelCellLoad_PreparesAdoptsAndReleases) {
    const struct {
        bool sidecar;
        CookBulkCodec codec;
        bool worker;
    } shapes[] = {{true, CookBulkCodec::None, false},
                  {true, CookBulkCodec::Zstd, false},
                  {false, CookBulkCodec::None, false},
                  {true, CookBulkCodec::Zstd, true}};
    for (const auto& shape : shapes) {
        CellSceneOptions options;
        options.cook.sidecar = shape.sidecar;
        options.cook.codec = shape.codec;
        options.workerValidation = shape.worker;
        CellLoadScene scene("level-cell-load", options);
        REQUIRE(scene.ready);
        const int32 cell = scene.CellAt(FirstCellX);
        REQUIRE(cell != NoStreamingCell);
        const usize levels = scene.LevelCount();
        const uint32 leases = scene.Leases();
        PrepareRecord record;
        auto ticket = scene.Request(record, FirstCellX);
        REQUIRE(ticket);
        // worker 검증은 끝나기를 기다린 뒤 결과가 온다(시간에 기대지 않는다).
        REQUIRE(scene.loader->FinishRequest(ticket.Value()));
        REQUIRE(record.calls == 1 && record.error == ErrorCode::None);
        CHECK(record.prepared->StreamingCell() == cell && !record.prepared->IsMain() &&
              record.prepared->Asset() == FixedId(MainId));
        const ObjectHandle level = record.prepared->Level();
        CHECK(!scene.world->HasLevel(level) && scene.LevelCount() == levels);
        CHECK(scene.Leases() == leases + 2);
        CHECK(scene.rig.IsLoaded(BaseId));

        auto adopted = AdoptPreparedLevel(*scene.world, Move(*record.prepared));
        REQUIRE(adopted);
        CHECK(adopted.Value().actors == 1 && adopted.Value().failedActors == 0);
        CHECK(ActorCount(*scene.world, level) == 1);
        CHECK(scene.world->LevelWorldSettings(level).IsNull());
        CHECK(scene.world->MainLevel() != level);
        auto stored = scene.world->GetLevelStreamingCell(level);
        CHECK(stored && stored.Value() == cell);
        CHECK(scene.Leases() == leases + 2);

        REQUIRE(scene.world->DestroyLevel(level));
        REQUIRE(scene.world->Settle());
        CHECK(scene.world->GetLevelStreamingCell(level).Error() == ErrorCode::StaleHandle);
        CHECK(scene.Clean(levels, leases));
        const LevelLoaderStats stats = scene.loader->Stats();
        CHECK(stats.requests == 1 && stats.loaded == 1 && stats.failed == 0);
    }
}

// 셀마다 표를 따로 저장하면 패키지 그래프의 필드 한도에 걸리던 크기의 맵을, 저장부터 쿠킹과 셀
// 편입까지 거친다(Docs/Design/WorldStreaming 3.12절).
TEST(LevelCellLoad_LargeMap) {
    constexpr uint32 MapSide = 128;
    CellSceneOptions options;
    options.mapSide = MapSide;
    CellLoadScene scene("level-cell-large-map", options);
    REQUIRE(scene.ready);
    constexpr int64 FarCellX = MapCellStart + MapSide - 1;
    REQUIRE(scene.CellAt(FarCellX) >= static_cast<int32>(MapSide));
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    PrepareRecord record;
    auto ticket = scene.Request(record, FarCellX);
    REQUIRE(ticket);
    REQUIRE(scene.loader->FinishRequest(ticket.Value()));
    REQUIRE(record.calls == 1 && record.error == ErrorCode::None);
    auto adopted = AdoptPreparedLevel(*scene.world, Move(*record.prepared));
    REQUIRE(adopted);
    CHECK(adopted.Value().actors == 1 && adopted.Value().failedActors == 0);
    REQUIRE(scene.world->DestroyLevel(adopted.Value().level));
    REQUIRE(scene.world->Settle());
    CHECK(scene.Clean(levels, leases));
}

// RequestLevel에 셀을 주면 그 자리에서 셀로 편입한다. 준비한 셀을 편입하지 않고 놓으면 아무것도
// 남지 않는다.
TEST(LevelCellLoad_RequestLevelAdoptsCell) {
    CellLoadScene scene("level-cell-request", {});
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    LevelLoadOptions options;
    options.streamingCell = scene.CellAt(BareCellX);
    LoadedLevel loaded;
    uint32 calls = 0;
    auto callback = LevelLoadCallback::TryCreate(scene.source.env.allocator,
                                                 [&](Result<LoadedLevel> result) noexcept {
                                                     ++calls;
                                                     if (result) {
                                                         loaded = Move(result.Value());
                                                     }
                                                 });
    REQUIRE(callback);
    auto ticket = scene.loader->RequestLevel(scene.Map(), options, Move(callback.Value()));
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    REQUIRE(calls == 1 && loaded.Actors() == 1);
    auto cell = scene.world->GetLevelStreamingCell(loaded.Level());
    CHECK(cell && cell.Value() == options.streamingCell);
    CHECK(scene.loader->UnloadLevel(Move(loaded)));
    REQUIRE(scene.world->Settle());
    CHECK(scene.Clean(levels, leases));

    PrepareRecord record;
    auto prepare = scene.Request(record, FirstCellX);
    REQUIRE(prepare);
    REQUIRE(scene.RunUntil(record));
    REQUIRE(record.error == ErrorCode::None);
    record.prepared.Reset();
    CHECK(scene.Clean(levels, leases));
}

// 셀의 navigation 데이터를 풀어 편입에 넘긴다(Docs/Design/Navigation 8.5절). Actor가 없는 셀도
// 올리고 내리고 다시 올릴 수 있고, tile이 없는 셀은 빈 데이터를 넘긴다.
TEST(LevelCellLoad_PassesNavigationData) {
    const Array<uint8> whole = level_navigation_test::StripNavigation(0.0);
    REQUIRE(!whole.IsEmpty());
    const struct {
        bool sidecar;
        CookBulkCodec codec;
    } shapes[] = {
        {true, CookBulkCodec::None}, {true, CookBulkCodec::Zstd}, {false, CookBulkCodec::None}};
    constexpr int64 TileOnlyCellX = 1;
    for (const auto& shape : shapes) {
        CellSceneOptions options;
        options.cook.sidecar = shape.sidecar;
        options.cook.codec = shape.codec;
        options.navigation = whole.View();
        CellLoadScene scene("level-cell-navigation", options);
        REQUIRE(scene.ready);
        const usize levels = scene.LevelCount();
        const uint32 leases = scene.Leases();
        uint32 adoptions = 0;
        for (const int64 x : {FirstCellX, TileOnlyCellX, BareCellX, SecondCellX, TileOnlyCellX}) {
            PrepareRecord record;
            auto ticket = scene.Request(record, x);
            REQUIRE(ticket);
            REQUIRE(scene.RunUntil(record));
            REQUIRE(record.error == ErrorCode::None);
            CHECK(scene.navigation.adoptions == adoptions);
            auto adopted = AdoptPreparedLevel(*scene.world, Move(*record.prepared));
            REQUIRE(adopted);
            CHECK(adopted.Value().actors == (x == TileOnlyCellX ? 0u : 1u));
            CHECK(scene.navigation.adoptions == ++adoptions);
            const Array<uint8> expected = level_navigation_test::ExpectedCell(whole.View(), x);
            CHECK(expected.IsEmpty() == (x == SecondCellX));
            CHECK(level_navigation_test::SameNavigation(scene.navigation.adopted.View(),
                                                        expected.View()));
            REQUIRE(scene.world->DestroyLevel(adopted.Value().level));
            REQUIRE(scene.world->Settle());
            CHECK(scene.Clean(levels, leases));
        }
    }
}

// 셀이 있는 맵을 열 수 있게 달기만 하는 정책이다. 셀은 시험이 직접 올린다.
class IdleDriver final : public LevelStreamingDriver {
public:
    void BeforeAdvance(World&, const TickContext&) noexcept override {
    }

    void AfterAdvance(World&, const TickContext&) noexcept override {
    }
};

// 쿠킹한 셀을 올리고 내리면 진짜 navmesh에 그 셀의 tile이 붙고 떨어진다. 형상으로 짓지 않는다.
TEST(LevelCellLoad_AttachesTilesToTheNavMesh) {
    const Array<uint8> whole = level_navigation_test::StripNavigation(0.0);
    REQUIRE(!whole.IsEmpty());
    CellSceneOptions options;
    options.navigation = whole.View();
    options.realNavigation = true;
    IdleDriver driver;
    CellLoadScene scene("level-cell-navmesh", options);
    REQUIRE(scene.ready);
    REQUIRE(scene.loader->SetStreamingDriver(&driver));
    NavigationWorldSubsystem* const navigation =
        scene.world->GetSubsystem<NavigationWorldSubsystem>();
    REQUIRE(navigation != nullptr);
    LevelLoadOptions main;
    main.main = true;
    PrepareRecord opened;
    auto ticket = scene.loader->RequestPreparedLevel(
        scene.Map(), main, RecordPrepared(scene.source.env.allocator, opened));
    REQUIRE(ticket);
    REQUIRE(scene.RunUntil(opened));
    REQUIRE(opened.error == ErrorCode::None);
    REQUIRE(AdoptPreparedLevel(*scene.world, Move(*opened.prepared)));
    REQUIRE(scene.world->BeginPlay());
    REQUIRE(navigation->AgentNavMesh(0).IsValid());
    CHECK(navigation->AgentNavMesh(0).TileCount() == 0u);

    Array<ObjectHandle> levels(scene.source.env.allocator);
    for (int64 x = 0; x < static_cast<int64>(level_navigation_test::StripChunks); ++x) {
        // 내렸다가 다시 올린 뒤 그대로 둔다.
        for (uint32 round = 0; round < 2; ++round) {
            PrepareRecord record;
            auto request = scene.Request(record, x);
            REQUIRE(request);
            REQUIRE(scene.RunUntil(record));
            REQUIRE(record.error == ErrorCode::None);
            auto adopted = AdoptPreparedLevel(*scene.world, Move(*record.prepared));
            REQUIRE(adopted);
            // tile은 편입한 뒤의 Tick이 붙인다(Docs/Design/Navigation 8.6.1절).
            CHECK(navigation->HasPendingLevelTiles());
            CHECK(navigation->AgentNavMesh(0).TileCount() == levels.Size());
            REQUIRE(scene.world->Tick(TickSeconds));
            CHECK(!navigation->HasPendingLevelTiles());
            CHECK(navigation->AgentNavMesh(0).TileCount() == levels.Size() + 1u);
            if (round != 0) {
                REQUIRE(levels.TryPushBack(adopted.Value().level));
                continue;
            }

            REQUIRE(scene.world->DestroyLevel(adopted.Value().level));
            REQUIRE(scene.world->Settle());
            REQUIRE(scene.world->Tick(TickSeconds));
            CHECK(navigation->AgentNavMesh(0).TileCount() == levels.Size());
        }
    }

    CHECK(navigation->AttachedLevelCount() == level_navigation_test::StripChunks + 1u);
    CHECK(navigation->BuildCount() == 0u);
}

// 셀의 navigation 데이터를 읽지 못하면 셀 번호와 함께 알리고 데이터 없이 편입한다.
TEST(LevelCellLoad_DropsUnreadableNavigationData) {
    const Array<uint8> whole = level_navigation_test::StripNavigation(0.0);
    REQUIRE(!whole.IsEmpty());
    DescriptorLogs logs("the cell is adopted without navigation data");
    REQUIRE(logs.started);
    CellSceneOptions options;
    options.navigation = whole.View();
    CellLoadScene scene("level-cell-navigation-unread", options);
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    PrepareRecord record;
    auto ticket = scene.Request(record, BareCellX);
    REQUIRE(ticket);
    scene.io.hold = true;
    // 셀은 navigation 데이터와 본문을 함께 읽는다. 먼저 건 것이 navigation 읽기다.
    constexpr usize CellReads = 2;
    for (uint32 round = 0; round < LoadRounds && scene.io.held.Size() < CellReads; ++round) {
        REQUIRE(scene.Run());
    }

    REQUIRE(scene.io.held.Size() == CellReads);
    scene.io.FailFirst(ErrorCode::IoError);
    scene.io.hold = false;
    scene.io.Complete();
    REQUIRE(scene.RunUntil(record));
    REQUIRE(record.error == ErrorCode::None);
    auto adopted = AdoptPreparedLevel(*scene.world, Move(*record.prepared));
    REQUIRE(adopted);
    CHECK(adopted.Value().actors == 1u);
    CHECK(scene.navigation.adoptions == 1u);
    CHECK(scene.navigation.adopted.IsEmpty());
    logs.Pump();
    CHECK(logs.counter.warnings == 1);
    REQUIRE(scene.world->DestroyLevel(adopted.Value().level));
    REQUIRE(scene.world->Settle());
    CHECK(scene.Clean(levels, leases));
}

// 셀 에셋이 상주한 뒤에야 본문을 읽는다. 에셋이 없는 셀은 기다리지 않는다.
TEST(LevelCellLoad_WaitsForCellAssets) {
    CellLoadScene scene("level-cell-assets", {});
    REQUIRE(scene.ready);
    PrepareRecord first;
    PrepareRecord bare;
    auto firstTicket = scene.Request(first, FirstCellX);
    auto bareTicket = scene.Request(bare, BareCellX);
    REQUIRE(firstTicket && bareTicket);
    REQUIRE(!scene.rig.IsLoaded(BaseId));
    REQUIRE(scene.Run());
    CHECK(bare.calls == 1 && first.calls == 0);
    // 셀 에셋이 오지 않는 동안은 진행해도 그대로다.
    scene.loader->Advance();
    CHECK(first.calls == 0);
    REQUIRE(scene.Run());
    CHECK(first.calls == 1 && first.error == ErrorCode::None);
    CHECK(scene.rig.IsLoaded(BaseId));
}

// 셀 에셋 하나가 없거나 로드에 실패하면 그 오류로 셀이 실패하고, 로그가 에셋과 셀을 말하며,
// World와 lease는 그대로다. 동기 준비도 같다.
TEST(LevelCellLoad_CellAssetFailure) {
    for (const bool broken : {false, true}) {
        CellSceneOptions options;
        options.withBase = broken;
        options.brokenBase = broken;
        CellLoadScene scene("level-cell-asset-failure", options);
        REQUIRE(scene.ready);
        const usize levels = scene.LevelCount();
        const uint32 leases = scene.Leases();
        PrepareRecord record;
        auto ticket = scene.Request(record, FirstCellX);
        REQUIRE(ticket);
        REQUIRE(scene.RunUntil(record));
        CHECK(record.error == (broken ? ErrorCode::TypeMismatch : ErrorCode::NotFound));
        CHECK(!record.prepared.HasValue());
        LevelLoadOptions load;
        load.streamingCell = scene.CellAt(FirstCellX);
        CHECK(scene.loader->PrepareLevelNow(scene.Map(), load).Error() == record.error);
        CHECK(scene.Clean(levels, leases));

        // 다른 셀은 그대로 된다.
        PrepareRecord bare;
        auto other = scene.Request(bare, BareCellX);
        REQUIRE(other);
        REQUIRE(scene.RunUntil(bare));
        CHECK(bare.error == ErrorCode::None);
        CHECK(scene.loader->Stats().failed == 2);
    }
}

// 셀이 에셋 둘을 쓰면 둘 다 상주한 뒤 준비하고 lease를 셋(레벨과 에셋 둘) 쥔다. 하나가 없으면 셀이
// 실패하고 다른 하나의 lease도 놓는다.
TEST(LevelCellLoad_TwoCellAssets) {
    for (const bool withNight : {true, false}) {
        CellSceneOptions options;
        options.twoAssets = true;
        options.withNight = withNight;
        CellLoadScene scene("level-cell-two-assets", options);
        REQUIRE(scene.ready);
        const usize levels = scene.LevelCount();
        const uint32 leases = scene.Leases();
        PrepareRecord record;
        auto ticket = scene.Request(record, SecondCellX);
        REQUIRE(ticket);
        REQUIRE(scene.RunUntil(record));
        CHECK(record.error == (withNight ? ErrorCode::None : ErrorCode::NotFound));
        if (withNight) {
            CHECK(scene.rig.IsLoaded(BaseId) && scene.rig.IsLoaded(NightId));
            CHECK(scene.Leases() == leases + 3);
            const ObjectHandle level = record.prepared->Level();
            auto adopted = AdoptPreparedLevel(*scene.world, Move(*record.prepared));
            REQUIRE(adopted);
            CHECK(adopted.Value().actors == 2);
            REQUIRE(scene.world->DestroyLevel(level));
            REQUIRE(scene.world->Settle());
        }

        CHECK(scene.Clean(levels, leases));
    }
}

// 셀 Actor의 쿠킹 componentData는 준비 중에 그 노드로 간다.
TEST(LevelCellLoad_AppliesComponentData) {
    for (const bool sidecar : {true, false}) {
        CellSceneOptions options;
        options.payload = true;
        options.cook.sidecar = sidecar;
        CellLoadScene scene("level-cell-component-data", options);
        REQUIRE(scene.ready);
        PrepareRecord record;
        auto ticket = scene.Request(record, BareCellX);
        REQUIRE(ticket);
        REQUIRE(scene.RunUntil(record));
        REQUIRE(record.error == ErrorCode::None);
        const ObjectHandle level = record.prepared->Level();
        REQUIRE(AdoptPreparedLevel(*scene.world, Move(*record.prepared)));
        const auto actor = scene.world->With<Level>(
            level, [](Level& value) noexcept { return value.Actors()[0]; });
        REQUIRE(actor);
        CHECK(Done(scene.world->With<CookedPayloadComponent>(
            scene.world->FindComponent<CookedPayloadComponent>(actor.Value()),
            [](CookedPayloadComponent& value) noexcept {
                return SameBytes(value.cooked.View(), CellPayload) && value.cookedReads == 1 &&
                       !value.cookedWhileRegistered;
            })));
        CHECK(scene.loader->Stats().skippedComponentData == 0);
    }
}

// 준비 중 hook이 로더를 다시 부른다.
struct ReentrantRead {
    static void Run(void* context) noexcept {
        ReentrantRead& read = *static_cast<ReentrantRead*>(context);
        ++read.runs;
        read.finished = read.loader->FinishRequest(*read.ticket).Error();
        read.loader->Advance();
        if (read.release) {
            read.ticket->Release();
        }
    }

    LevelLoader* loader = nullptr;
    LevelLoadTicket* ticket = nullptr;
    bool release = false;
    uint32 runs = 0;
    ErrorCode finished = ErrorCode::None;
};

// 준비 중에 부른 hook 안에서는 같은 요청을 끝낼 수 없고 진행도 하지 않는다: 준비는 한 번이다.
// hook이 티켓을 놓으면 결과가 오지 않고 준비한 레벨이 남지 않는다.
TEST(LevelCellLoad_HookReentersLoader) {
    for (const bool release : {false, true}) {
        CellSceneOptions options;
        options.payload = true;
        CellLoadScene scene("level-cell-reentrant", options);
        REQUIRE(scene.ready);
        const usize levels = scene.LevelCount();
        const uint32 leases = scene.Leases();
        PrepareRecord record;
        auto ticket = scene.Request(record, BareCellX);
        REQUIRE(ticket);
        ReentrantRead read;
        read.loader = scene.loader;
        read.ticket = &ticket.Value();
        read.release = release;
        world_fixture::SetCookedReadObserver(&ReentrantRead::Run, &read);
        const bool ran = scene.Run();
        world_fixture::SetCookedReadObserver(nullptr, nullptr);
        REQUIRE(ran);
        CHECK(read.runs == 1 && read.finished == ErrorCode::WrongContext);
        CHECK(record.calls == (release ? 0u : 1u) && record.error == ErrorCode::None);
        CHECK(record.prepared.HasValue() == !release);
        const LevelLoaderStats stats = scene.loader->Stats();
        CHECK(stats.loaded == (release ? 0u : 1u) && stats.cancelled == (release ? 1u : 0u));
        record.prepared.Reset();
        CHECK(scene.Clean(levels, leases));
    }
}

// 편입 알림을 받으면 티켓을 놓는다.
struct ReleaseOnAdopted {
    static void Run(void* owner, World&, ObjectHandle, LevelChange change) noexcept {
        ReleaseOnAdopted& release = *static_cast<ReleaseOnAdopted*>(owner);
        if (change == LevelChange::Adopted) {
            ++release.adoptions;
            release.ticket->Release();
        }
    }

    LevelLoadTicket* ticket = nullptr;
    uint32 adoptions = 0;
};

// 편입 중에 티켓을 놓으면 결과가 오지 않고, 편입한 레벨은 내려간다.
TEST(LevelCellLoad_ReleaseWhileAdopting) {
    CellLoadScene scene("level-cell-release-adopting", {});
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    LevelLoadOptions options;
    options.streamingCell = scene.CellAt(BareCellX);
    uint32 calls = 0;
    auto callback = LevelLoadCallback::TryCreate(
        scene.source.env.allocator, [&calls](Result<LoadedLevel>) noexcept { ++calls; });
    REQUIRE(callback);
    auto ticket = scene.loader->RequestLevel(scene.Map(), options, Move(callback.Value()));
    REQUIRE(ticket);
    ReleaseOnAdopted release;
    release.ticket = &ticket.Value();
    REQUIRE(scene.world->AddLevelListener(&ReleaseOnAdopted::Run, &release));
    REQUIRE(scene.Run());
    REQUIRE(scene.world->RemoveLevelListener(&ReleaseOnAdopted::Run, &release));
    CHECK(release.adoptions == 1 && calls == 0);
    CHECK(scene.loader->Stats().loaded == 0 && scene.loader->Stats().cancelled == 1);
    REQUIRE(scene.world->Settle());
    CHECK(scene.Clean(levels, leases));
}

// 셀과 함께 쓸 수 없는 옵션·음수 번호·빈 callback은 바로 InvalidArgument이고, 표 밖 번호는
// 결과로 InvalidArgument다. 셀을 주지 않은 스트리밍 레벨은 주 Level이 아니면 Unsupported이고, 주
// Level이어도 이 World처럼 스트리밍 Subsystem이 없으면 Unsupported다.
TEST(LevelCellLoad_Refusals) {
    CellLoadScene scene("level-cell-refusals", {});
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    LevelLoadOptions mainLevel;
    mainLevel.streamingCell = 0;
    mainLevel.main = true;
    LevelLoadOptions instance;
    instance.streamingCell = 0;
    instance.levelInstanceGuid = SomeInstance;
    LevelLoadOptions moved;
    moved.streamingCell = 0;
    moved.levelTransform.translation = Vec3d(10.0, 0.0, 0.0);
    LevelLoadOptions negative;
    negative.streamingCell = NoStreamingCell - 1;
    PrepareRecord record;
    for (const LevelLoadOptions* each : {&mainLevel, &instance, &moved, &negative}) {
        CHECK(scene.loader
                  ->RequestPreparedLevel(scene.Map(), *each,
                                         RecordPrepared(scene.source.env.allocator, record))
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(scene.loader->PrepareLevelNow(scene.Map(), *each).Error() ==
              ErrorCode::InvalidArgument);
    }

    LevelLoadOptions valid;
    valid.streamingCell = 0;
    CHECK(scene.loader->RequestPreparedLevel(scene.Map(), valid, PreparedLevelCallback()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(record.calls == 0 && scene.loader->Stats().requests == 0);

    const struct {
        int32 cell;
        bool main;
        ErrorCode error;
    } late[] = {{OutsideCell, false, ErrorCode::InvalidArgument},
                {NoStreamingCell, false, ErrorCode::Unsupported},
                {NoStreamingCell, true, ErrorCode::Unsupported}};
    for (const auto& each : late) {
        LevelLoadOptions options;
        options.streamingCell = each.cell;
        options.main = each.main;
        PrepareRecord result;
        auto ticket = scene.loader->RequestPreparedLevel(
            scene.Map(), options, RecordPrepared(scene.source.env.allocator, result));
        REQUIRE(ticket);
        REQUIRE(scene.RunUntil(result));
        CHECK(result.error == each.error);
        CHECK(scene.loader->PrepareLevelNow(scene.Map(), options).Error() == each.error);
    }

    CHECK(scene.Clean(levels, leases));
}

// 준비 중 어느 단계(레벨 에셋·셀 에셋·본문 읽기)에서 티켓을 놓아도 결과가 없고 lease와 허가가
// 남지 않는다.
TEST(LevelCellLoad_CancelEveryStage) {
    CellLoadScene scene("level-cell-cancel", {});
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    PrepareRecord record;
    for (uint32 rounds = 0; rounds < 3; ++rounds) {
        scene.io.hold = true;
        auto ticket = scene.Request(record, FirstCellX);
        REQUIRE(ticket);
        for (uint32 round = 0; round < rounds; ++round) {
            REQUIRE(scene.Run());
        }

        // 두 바퀴 뒤에는 본문 읽기가 걸려 있다.
        CHECK(scene.io.held.IsEmpty() == (rounds < 2));
        ticket.Value().Release();
        scene.io.Complete();
        scene.io.hold = false;
        REQUIRE(scene.Run());
        REQUIRE(scene.Run());
        CHECK(record.calls == 0);
        CHECK(scene.Clean(levels, leases));
    }

    CHECK(scene.loader->Stats().cancelled == 3 && scene.loader->Stats().failed == 0);
}

// 검증 중 취소: worker task가 끝난 뒤 요청이 사라지고 결과는 없다.
TEST(LevelCellLoad_CancelWhileValidating) {
    CellSceneOptions options;
    options.workerValidation = true;
    CellLoadScene scene("level-cell-cancel-validating", options);
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    auto blocker = Function<void(WorkerTaskContext&)>::TryCreate(
        scene.source.env.allocator, [](WorkerTaskContext& context) noexcept {
            while (!context.IsCancellationRequested()) {
            }
        });
    REQUIRE(blocker);
    auto held = scene.scheduler.Submit(Move(blocker.Value()));
    REQUIRE(held);
    PrepareRecord record;
    auto ticket = scene.Request(record, BareCellX);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    CHECK(record.calls == 0 && scene.loader->Stats().live == 1);
    ticket.Value().Release();
    scene.StopScheduler();
    scene.loader->Advance();
    CHECK(record.calls == 0 && scene.Clean(levels, leases));
}

// 취소한 요청의 callback이 다른 요청의 티켓을 쥐고 있으면, 지울 때 그 요청도 취소된다.
TEST(LevelCellLoad_CallbackOwnsAnotherTicket) {
    CellLoadScene scene("level-cell-chained-cancel", {});
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    PrepareRecord inner;
    PrepareRecord last;
    LevelLoadOptions options;
    options.streamingCell = scene.CellAt(BareCellX);
    // 셀 에셋을 기다리는 요청이라 다음 진행에서도 남아 있다.
    auto innerTicket = scene.Request(inner, FirstCellX);
    REQUIRE(innerTicket);
    uint32 outerCalls = 0;
    auto callback = PreparedLevelCallback::TryCreate(
        scene.source.env.allocator, [&outerCalls, held = Move(innerTicket.Value())](
                                        Result<PreparedLevel>) noexcept { ++outerCalls; });
    REQUIRE(callback);
    auto outerTicket =
        scene.loader->RequestPreparedLevel(scene.Map(), options, Move(callback.Value()));
    auto lastTicket = scene.Request(last, SecondCellX);
    REQUIRE(outerTicket && lastTicket);
    outerTicket.Value().Release();
    REQUIRE(scene.Run());
    CHECK(scene.loader->Stats().cancelled == 2 && scene.loader->Stats().live == 2);
    REQUIRE(scene.RunUntil(last));
    CHECK(outerCalls == 0 && inner.calls == 0 && last.error == ErrorCode::None);
    last.prepared.Reset();
    CHECK(scene.Clean(levels, leases));
}

// 어느 단계(레벨 에셋·셀 에셋·본문 읽기)에서 World가 끝나도 결과는 ShuttingDown 한 번이고 lease가
// 남지 않는다.
TEST(LevelCellLoad_WorldShutdownAtEachStage) {
    for (uint32 rounds = 0; rounds < 3; ++rounds) {
        CellLoadScene scene("level-cell-shutdown", {});
        REQUIRE(scene.ready);
        const uint32 leases = scene.Leases();
        scene.io.hold = true;
        scene.io.completeOnCancel = true;
        PrepareRecord record;
        auto ticket = scene.Request(record, FirstCellX);
        REQUIRE(ticket);
        for (uint32 round = 0; round < rounds; ++round) {
            REQUIRE(scene.Run());
        }

        CHECK(scene.io.held.IsEmpty() == (rounds < 2));
        REQUIRE(scene.world->Shutdown());
        scene.io.JoinCancelled();
        CHECK(record.calls == 1 && record.error == ErrorCode::ShuttingDown);
        CHECK(scene.io.held.IsEmpty() && scene.Leases() == leases);
        ticket.Value().Release();
        CHECK(record.calls == 1);
    }
}

// World Tick 안에서 실패가 정해진 프레임에 한 번 움직이는 탐침이다(OnTick 뒤, LevelStreaming 앞).
struct FailureProbe {
    static Result<void> Run(World& world, const TickContext&, void* user) noexcept {
        FailureProbe& probe = *static_cast<FailureProbe*>(user);
        if (probe.acted || probe.loader->Stats().deferredFailures == 0) {
            return Result<void>::Success();
        }

        probe.acted = true;
        probe.callsAtFailure = probe.record->calls;
        probe.adoptableAtFailure = world.CanAdoptLevelNow();
        if (probe.release != nullptr) {
            probe.release->Release();
        }

        if (probe.clearStreaming) {
            world.ClearEngineStage(EngineStage::LevelStreaming);
        }

        return Result<void>::Success();
    }

    LevelLoader* loader = nullptr;
    const PrepareRecord* record = nullptr;
    LevelLoadTicket* release = nullptr;
    bool clearStreaming = false;
    bool acted = false;
    bool adoptableAtFailure = true;
    uint32 callsAtFailure = 0;
};

// World Tick 안에서 실패한 요청의 결과도 편입할 수 있는 자리에서 온다: 그 callback 안에서 다른
// 요청을 끝낼 수 있다. 그 전에 티켓을 놓으면 결과가 없고, 자리가 오지 않은 채 World가 끝나면 그
// 오류가 한 번 온다.
TEST(LevelCellLoad_FailureWaitsForAdoptionPoint) {
    enum class After : uint8 {
        Deliver,
        Release,
        Shutdown
    };
    for (const After after : {After::Deliver, After::Release, After::Shutdown}) {
        CellSceneOptions options;
        options.withBase = false;
        CellLoadScene scene("level-cell-tick-failure", options);
        REQUIRE(scene.ready);
        PrepareRecord broken;
        PrepareRecord bare;
        broken.world = scene.world.Get();
        broken.loader = scene.loader;
        auto brokenTicket = scene.Request(broken, FirstCellX);
        auto bareTicket = scene.Request(bare, BareCellX);
        REQUIRE(brokenTicket && bareTicket);
        broken.finish = after == After::Deliver ? &bareTicket.Value() : nullptr;
        FailureProbe probe;
        probe.loader = scene.loader;
        probe.record = &broken;
        probe.release = after == After::Release ? &brokenTicket.Value() : nullptr;
        probe.clearStreaming = after == After::Shutdown;
        REQUIRE(scene.world->SetEngineStage(EngineStage::TickableSubsystems, &FailureProbe::Run,
                                            &probe));
        for (uint32 frame = 0; frame < LoadRounds && !probe.acted; ++frame) {
            REQUIRE(scene.rig.Settle());
            REQUIRE(scene.world->Tick(TickSeconds));
        }

        REQUIRE(probe.acted);
        CHECK(probe.callsAtFailure == 0 && !probe.adoptableAtFailure);
        CHECK(scene.loader->Stats().deferredFailures == 1);
        if (after == After::Deliver) {
            CHECK(broken.calls == 1 && broken.error == ErrorCode::NotFound && broken.adoptable);
            CHECK(broken.prioritized == ErrorCode::None && broken.finished == ErrorCode::None);
            CHECK(bare.calls == 1 && bare.error == ErrorCode::None);
            CHECK(scene.loader->Stats().failed == 1);
        } else if (after == After::Release) {
            CHECK(broken.calls == 0);
            CHECK(scene.loader->Stats().cancelled == 1 && scene.loader->Stats().failed == 0);
        } else {
            REQUIRE(scene.world->Tick(TickSeconds));
            CHECK(broken.calls == 0 && scene.loader->Stats().live == 2);
        }

        scene.world->ClearEngineStage(EngineStage::TickableSubsystems);
        bare.prepared.Reset();
        REQUIRE(scene.world->Shutdown());
        if (after == After::Shutdown) {
            CHECK(broken.calls == 1 && broken.error == ErrorCode::NotFound);
            CHECK(bare.calls == 1 && bare.error == ErrorCode::ShuttingDown);
        }
    }
}

// 걸린 요청을 단계마다 그 자리에서 끝낸다. 결과는 호출 안에서 한 번 오고, 끝난 요청이면 아무 일도
// 없다.
TEST(LevelCellLoad_FinishRequestAtEachStage) {
    CellLoadScene scene("level-cell-finish", {});
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    for (uint32 rounds = 0; rounds < 3; ++rounds) {
        scene.io.hold = rounds == 2;
        PrepareRecord record;
        auto ticket = scene.Request(record, FirstCellX);
        REQUIRE(ticket);
        for (uint32 round = 0; round < rounds; ++round) {
            REQUIRE(scene.Run());
        }

        REQUIRE(record.calls == 0);
        platform::Thread reader;
        if (scene.io.hold) {
            // 걸린 읽기는 다른 스레드가 끝낸다(FinishRequest는 그 끝을 기다린다).
            REQUIRE(!scene.io.held.IsEmpty());
            REQUIRE(reader.Start(
                        [](void* context) noexcept {
                            static_cast<asset_test::GateStreamedIo*>(context)->Complete();
                        },
                        &scene.io) == platform::ThreadStatus::Success);
        }

        const auto finished = scene.loader->FinishRequest(ticket.Value());
        if (scene.io.hold) {
            (void)reader.Join();
        }

        REQUIRE(finished);
        CHECK(record.calls == 1 && record.error == ErrorCode::None && record.prepared.HasValue());
        CHECK(scene.loader->Stats().live == 0);
        CHECK(scene.loader->FinishRequest(ticket.Value()));
        CHECK(record.calls == 1);
        record.prepared.Reset();
        CHECK(scene.Clean(levels, leases));
    }
}

// 끝낼 수 없는 자리면 오류이고 요청은 그대로 걸려 있다. 실패하는 요청은 결과가 오류이고
// FinishRequest는 성공이다. World가 끝나는 동안 온 결과 안에서는 ShuttingDown이다.
TEST(LevelCellLoad_FinishRequestRefusals) {
    CellSceneOptions options;
    options.withBase = false;
    CellLoadScene scene("level-cell-finish-refusals", options);
    REQUIRE(scene.ready);
    CHECK(scene.loader->FinishRequest(LevelLoadTicket()).Error() == ErrorCode::StaleHandle);
    PrepareRecord bare;
    PrepareRecord broken;
    auto bareTicket = scene.Request(bare, BareCellX);
    auto brokenTicket = scene.Request(broken, FirstCellX);
    REQUIRE(bareTicket && brokenTicket);
    scene.inFrame = true;
    CHECK(scene.loader->FinishRequest(bareTicket.Value()).Error() == ErrorCode::WrongContext);
    CHECK(bare.calls == 0 && scene.loader->Stats().live == 2);
    scene.inFrame = false;
    REQUIRE(scene.loader->FinishRequest(bareTicket.Value()));
    CHECK(bare.calls == 1 && bare.error == ErrorCode::None && broken.calls == 0);
    REQUIRE(scene.loader->FinishRequest(brokenTicket.Value()));
    CHECK(broken.calls == 1 && broken.error == ErrorCode::NotFound);

    PrepareRecord late;
    auto lateTicket = scene.Request(late, BareCellX);
    REQUIRE(lateTicket);
    late.loader = scene.loader;
    late.finish = &lateTicket.Value();
    bare.prepared.Reset();
    REQUIRE(scene.world->Shutdown());
    CHECK(late.calls == 1 && late.error == ErrorCode::ShuttingDown);
    CHECK(late.finished == ErrorCode::ShuttingDown && late.prioritized == ErrorCode::ShuttingDown);
}

// 결과 callback 안에서 다른 요청을 끝낸다: 둘 다 한 번씩 오고 남는 것이 없다.
TEST(LevelCellLoad_FinishRequestInsideCallback) {
    CellLoadScene scene("level-cell-finish-nested", {});
    REQUIRE(scene.ready);
    PrepareRecord outer;
    PrepareRecord inner;
    auto outerTicket = scene.Request(outer, BareCellX);
    auto innerTicket = scene.Request(inner, FirstCellX);
    REQUIRE(outerTicket && innerTicket);
    outer.loader = scene.loader;
    outer.finish = &innerTicket.Value();
    REQUIRE(scene.Run());
    CHECK(outer.calls == 1 && outer.error == ErrorCode::None &&
          outer.prioritized == ErrorCode::None && outer.finished == ErrorCode::None);
    CHECK(inner.calls == 1 && inner.error == ErrorCode::None);
    CHECK(scene.loader->Stats().live == 0 && scene.loader->Stats().loaded == 2);
    REQUIRE(scene.Run());
    CHECK(outer.calls == 1 && inner.calls == 1);
}

// 우선순위 바꾸기: 로더에 걸린 레벨 에셋 요청에 닿고, 범위 밖 값·빈 티켓은 오류이며, 끝난 요청은
// 그대로다.
TEST(LevelCellLoad_SetPriority) {
    CellLoadScene scene("level-cell-priority", {});
    REQUIRE(scene.ready);
    REQUIRE(scene.CellAt(FirstCellX) != NoStreamingCell);
    LevelLoadOptions options;
    options.streamingCell = scene.CellAt(FirstCellX);
    options.priority = LoadPriority::Low;
    // 셀 번호를 읽느라 상주한 레벨을 내보낸다(새로 읽는 요청이어야 로더 단위가 보인다).
    for (uint32 round = 0; round < LoadRounds && scene.rig.IsLoaded(MainId); ++round) {
        REQUIRE(scene.rig.Pump());
    }

    REQUIRE(!scene.rig.IsLoaded(MainId));
    scene.rig.io.hold = true;
    PrepareRecord record;
    auto ticket = scene.loader->RequestPreparedLevel(
        scene.Map(), options, RecordPrepared(scene.source.env.allocator, record));
    REQUIRE(ticket);
    CHECK(scene.loader->SetPriority(ticket.Value(), static_cast<LoadPriority>(LoadPriorityCount))
              .Error() == ErrorCode::InvalidArgument);
    CHECK(scene.loader->SetPriority(LevelLoadTicket(), LoadPriority::High).Error() ==
          ErrorCode::StaleHandle);
    const auto unitsAre = [&](LoadPriority priority) noexcept {
        AssetManagerSnapshot snapshot(scene.source.env.allocator);
        if (!scene.rig.manager->Describe(snapshot) || snapshot.loader.units.IsEmpty()) {
            return false;
        }

        for (const AssetLoaderUnitInfo& unit : snapshot.loader.units) {
            if (unit.priority != priority) {
                return false;
            }
        }

        return true;
    };
    CHECK(unitsAre(LoadPriority::Low));
    REQUIRE(scene.loader->SetPriority(ticket.Value(), LoadPriority::High));
    CHECK(unitsAre(LoadPriority::High));

    // 셀 에셋을 기다리는 단계에서는 셀 에셋 요청이 바뀐 값이고 다시 올릴 수 있다.
    scene.rig.io.hold = false;
    REQUIRE(scene.rig.Settle());
    scene.rig.io.hold = true;
    scene.loader->Advance();
    CHECK(unitsAre(LoadPriority::High));
    REQUIRE(scene.loader->SetPriority(ticket.Value(), LoadPriority::Critical));
    CHECK(unitsAre(LoadPriority::Critical));
    scene.rig.io.hold = false;
    REQUIRE(scene.RunUntil(record));
    CHECK(record.error == ErrorCode::None);
    CHECK(scene.loader->SetPriority(ticket.Value(), LoadPriority::Low));
}

// 아직 제출하지 않은 본문 읽기에도 닿는다: 진행 IO가 하나뿐이면 올린 요청의 읽기가 먼저 간다.
TEST(LevelCellLoad_SetPriorityReordersReads) {
    CellSceneOptions options;
    options.streamedMaxInFlight = 1;
    CellLoadScene scene("level-cell-read-priority", options);
    REQUIRE(scene.ready);
    scene.io.hold = true;
    constexpr uint32 Requests = 3;
    PrepareRecord records[Requests];
    LevelLoadTicket tickets[Requests];
    for (uint32 index = 0; index < Requests; ++index) {
        auto ticket = scene.Request(records[index], BareCellX);
        REQUIRE(ticket);
        tickets[index] = Move(ticket.Value());
    }

    REQUIRE(scene.Run());
    REQUIRE(scene.io.held.Size() == 1);
    REQUIRE(scene.loader->SetPriority(tickets[2], LoadPriority::High));
    // 첫 요청의 읽기는 이미 갔다. 그 뒤는 올린 요청, 나머지 순이다.
    const uint32 expected[Requests] = {0, 2, 1};
    for (uint32 step = 0; step < Requests; ++step) {
        scene.io.CompleteFirst();
        REQUIRE(scene.Run());
        for (uint32 rank = 0; rank < Requests; ++rank) {
            CHECK(records[expected[rank]].calls == (rank <= step ? 1u : 0u));
        }
    }
}

// 부를 때마다 정해진 만큼 가는 시계다.
struct StepClock {
    static uint64 Now(void* context) noexcept {
        StepClock& clock = *static_cast<StepClock*>(context);
        clock.now += clock.step;
        return clock.now;
    }

    uint64 now = 0;
    uint64 step = 10;
};

// 준비 시간 한도: 넘으면 다음 진행으로 미루되 한 번에 적어도 하나는 준비하고, 우선순위가 높은
// 것부터, 같으면 요청 순이다. FinishRequest는 한도를 받지 않는다. 한도를 없애면 한 번에 모두 한다.
TEST(LevelCellLoad_PrepareBudget) {
    CellLoadScene scene("level-cell-budget", {});
    REQUIRE(scene.ready);
    StepClock clock;
    scene.loader->SetPrepareBudget(LevelPrepareBudget{1, &StepClock::Now, &clock});
    PrepareOrder order;
    constexpr uint32 Requests = 4;
    PrepareRecord records[Requests];
    LevelLoadTicket tickets[Requests];
    const LoadPriority priorities[Requests] = {LoadPriority::Low, LoadPriority::Normal,
                                               LoadPriority::Normal, LoadPriority::Low};
    for (uint32 index = 0; index < Requests; ++index) {
        records[index].order = &order;
        records[index].id = index;
        auto ticket = scene.Request(records[index], BareCellX, priorities[index]);
        REQUIRE(ticket);
        tickets[index] = Move(ticket.Value());
    }

    // 마지막 요청을 가장 높게 올린다: 3, 1, 2, 0 순이다.
    REQUIRE(scene.loader->SetPriority(tickets[3], LoadPriority::Critical));
    for (uint32 done = 1; done <= Requests; ++done) {
        REQUIRE(scene.Run());
        CHECK(order.count == done);
        CHECK(scene.loader->Stats().budgetStops == (done < Requests ? done : Requests - 1));
    }

    const uint32 expected[Requests] = {3, 1, 2, 0};
    for (uint32 index = 0; index < Requests; ++index) {
        CHECK(order.ids[index] == expected[index]);
        CHECK(records[index].error == ErrorCode::None);
        records[index].prepared.Reset();
    }

    // 한도 안에 남은 요청을 골라 바로 끝낼 수 있다.
    PrepareRecord kept[3];
    LevelLoadTicket keptTickets[3];
    for (uint32 index = 0; index < 3; ++index) {
        auto ticket = scene.Request(kept[index], BareCellX);
        REQUIRE(ticket);
        keptTickets[index] = Move(ticket.Value());
    }

    REQUIRE(scene.Run());
    CHECK(kept[0].calls == 1 && kept[1].calls == 0 && kept[2].calls == 0);
    REQUIRE(scene.loader->FinishRequest(keptTickets[2]));
    CHECK(kept[2].calls == 1 && kept[1].calls == 0);
    keptTickets[1].Release();
    REQUIRE(scene.Run());
    CHECK(kept[1].calls == 0 && scene.loader->Stats().live == 0);

    scene.loader->SetPrepareBudget({});
    PrepareRecord all[2];
    auto firstTicket = scene.Request(all[0], BareCellX);
    auto secondTicket = scene.Request(all[1], FirstCellX);
    REQUIRE(firstTicket && secondTicket);
    REQUIRE(scene.Run() && scene.Run());
    CHECK(all[0].calls == 1 && all[1].calls == 1);
}

// 한도 안이면 한 번에 여럿을 준비한다. 시계를 주지 않으면 실제 시계이고, 넉넉한 한도면 모두 한다.
TEST(LevelCellLoad_PrepareBudgetFitsSeveral) {
    CellLoadScene scene("level-cell-budget-several", {});
    REQUIRE(scene.ready);
    constexpr uint32 Requests = 3;
    // 준비 하나에 시계가 한 걸음(10) 간다: 15면 둘까지 시작한다.
    constexpr uint64 TwoSteps = 15;
    constexpr uint64 Plenty = ~uint64{0};
    StepClock clock;
    const LevelPrepareBudget budgets[] = {{TwoSteps, &StepClock::Now, &clock},
                                          {Plenty, nullptr, nullptr}};
    const uint32 firstRound[] = {2, Requests};
    for (usize shape = 0; shape < 2; ++shape) {
        scene.loader->SetPrepareBudget(budgets[shape]);
        PrepareOrder order;
        PrepareRecord records[Requests];
        LevelLoadTicket tickets[Requests];
        for (uint32 index = 0; index < Requests; ++index) {
            records[index].order = &order;
            records[index].id = index;
            auto ticket = scene.Request(records[index], BareCellX);
            REQUIRE(ticket);
            tickets[index] = Move(ticket.Value());
        }

        REQUIRE(scene.Run());
        CHECK(order.count == firstRound[shape]);
        REQUIRE(scene.Run());
        CHECK(order.count == Requests);
        CHECK(scene.loader->Stats().budgetStops == 1);
    }
}

// 스트리밍 정책이다: 부른 순서를 적고, 준비된 셀을 AfterAdvance에서 편입한다.
class RecordingDriver final : public LevelStreamingDriver {
public:
    void BeforeAdvance(World& world, const TickContext&) noexcept override {
        ++before;
        allowed = allowed && world.CanAdoptLevelNow();
        callsAtBefore = record->calls;
        if (detachAt == before) {
            CHECK(loader->SetStreamingDriver(nullptr));
        }
    }

    void AfterAdvance(World& world, const TickContext&) noexcept override {
        ++after;
        allowed = allowed && world.CanAdoptLevelNow();
        if (record->calls == 1 && record->prepared.HasValue()) {
            preparedSameFrame = callsAtBefore == 0;
            level = record->prepared->Level();
            adopted = AdoptPreparedLevel(world, Move(*record->prepared)).IsOk();
            record->prepared.Reset();
        }
    }

    LevelLoader* loader = nullptr;
    PrepareRecord* record = nullptr;
    ObjectHandle level;
    uint32 before = 0;
    uint32 after = 0;
    uint32 callsAtBefore = 0;
    // 이 번째 BeforeAdvance에서 자기를 뗀다(0이면 떼지 않는다).
    uint32 detachAt = 0;
    bool allowed = true;
    bool preparedSameFrame = false;
    bool adopted = false;
};

// 정책은 LevelStreaming 자리에서 로더 진행의 앞뒤에 불리고, 준비된 셀을 그 프레임에 편입할 수
// 있다. 하나만 달 수 있고, 안에서 자기를 떼면 뒤 호출이 없으며, World가 끝나는 동안은 달 수 없다.
TEST(LevelCellLoad_StreamingDriver) {
    CellLoadScene scene("level-cell-driver", {});
    REQUIRE(scene.ready);
    PrepareRecord record;
    RecordingDriver driver;
    RecordingDriver other;
    driver.loader = scene.loader;
    driver.record = &record;
    REQUIRE(scene.loader->SetStreamingDriver(&driver));
    CHECK(scene.loader->SetStreamingDriver(&driver));
    CHECK(scene.loader->SetStreamingDriver(&other).Error() == ErrorCode::AlreadyExists);
    auto ticket = scene.Request(record, FirstCellX);
    REQUIRE(ticket);
    uint32 frames = 0;
    for (; frames < LoadRounds && !driver.adopted; ++frames) {
        REQUIRE(scene.rig.Settle());
        REQUIRE(scene.world->Tick(TickSeconds));
    }

    CHECK(driver.adopted && driver.preparedSameFrame && driver.allowed);
    CHECK(driver.before == frames && driver.after == frames);
    CHECK(scene.world->HasLevel(driver.level));

    driver.detachAt = driver.before + 1;
    REQUIRE(scene.world->Tick(TickSeconds));
    CHECK(driver.before == frames + 1 && driver.after == frames);
    REQUIRE(scene.world->Tick(TickSeconds));
    CHECK(driver.before == frames + 1);
    other.loader = scene.loader;
    other.record = &record;
    REQUIRE(scene.loader->SetStreamingDriver(&other));
    PrepareRecord late;
    late.loader = scene.loader;
    late.driver = &driver;
    auto lateTicket = scene.Request(late, BareCellX);
    REQUIRE(lateTicket);
    REQUIRE(scene.world->Shutdown());
    CHECK(late.calls == 1 && late.error == ErrorCode::ShuttingDown &&
          late.attached == ErrorCode::ShuttingDown);
}

// 동기 준비도 셀을 읽는다: 셀 에셋까지 기다려 같은 PreparedLevel을 준다.
TEST(LevelCellLoad_PrepareLevelNow) {
    CellLoadScene scene("level-cell-now", {});
    REQUIRE(scene.ready);
    const usize levels = scene.LevelCount();
    const uint32 leases = scene.Leases();
    LevelLoadOptions options;
    options.streamingCell = scene.CellAt(SecondCellX);
    REQUIRE(options.streamingCell != NoStreamingCell);
    {
        auto prepared = scene.loader->PrepareLevelNow(scene.Map(), options);
        REQUIRE(prepared);
        CHECK(prepared.Value().StreamingCell() == options.streamingCell);
        CHECK(scene.Leases() == leases + 2 && scene.rig.IsLoaded(BaseId));
    }

    CHECK(scene.Clean(levels, leases));
    scene.inFrame = true;
    CHECK(scene.loader->PrepareLevelNow(scene.Map(), options).Error() == ErrorCode::WrongContext);
    scene.inFrame = false;
    CHECK(scene.Clean(levels, leases));
}

} // namespace rocks::level_cell_load_tests_file
