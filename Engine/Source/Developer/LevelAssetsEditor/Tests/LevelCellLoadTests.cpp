#include "LevelCellCookTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetRuntime/Tests/GateStreamedIoTestSupport.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelLoader.h>
#include <LevelAssets/LevelStreamingDriver.h>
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

using namespace level_cell_cook_test;
using world_fixture::CookedPayloadComponent;
using world_fixture::SaveActor;

namespace {

// 셀 둘은 Base를 쓰고 하나는 에셋이 없다(셀 칸 x).
constexpr int64 FirstCellX = 0;
constexpr int64 BareCellX = 2;
constexpr int64 SecondCellX = 5;
constexpr Vec3d FirstPlace{100.0, 100.0, 0.0};
constexpr Vec3d BarePlace{2100.0, 100.0, 0.0};
constexpr Vec3d SecondPlace{5100.0, 100.0, 0.0};
constexpr Guid SomeInstance{0x43454c4c00000000ull, 1};
constexpr double TickSeconds = 1.0 / 60.0;
// 요청 하나가 끝날 때까지 돌리는 진행 횟수의 상한이다.
constexpr uint32 LoadRounds = 8;
constexpr int32 OutsideCell = 1000;

// 결과를 받은 순서다(시험이 요청마다 준 번호).
struct PrepareOrder {
    void Add(uint32 id) noexcept {
        if (count < Capacity) {
            ids[count] = id;
        }

        ++count;
    }

    static constexpr uint32 Capacity = 8;
    uint32 ids[Capacity]{};
    uint32 count = 0;
};

struct PrepareRecord {
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
    Optional<PreparedLevel> prepared;
    PrepareOrder* order = nullptr;
    uint32 id = 0;
    // 결과를 받으면 그 안에서 finish 요청의 우선순위를 바꾸고 끝내며 driver를 단다(있으면).
    LevelLoader* loader = nullptr;
    const LevelLoadTicket* finish = nullptr;
    LevelStreamingDriver* driver = nullptr;
    // 있으면 결과를 받을 때 편입할 수 있는 자리였는지 adoptable에 적는다.
    const World* world = nullptr;
    bool adoptable = false;
    ErrorCode finished = ErrorCode::None;
    ErrorCode prioritized = ErrorCode::None;
    ErrorCode attached = ErrorCode::None;
};

PreparedLevelCallback RecordPrepared(Allocator& allocator, PrepareRecord& record) noexcept {
    auto made = PreparedLevelCallback::TryCreate(
        allocator, [&record](Result<PreparedLevel> prepared) noexcept {
            ++record.calls;
            record.error = prepared ? ErrorCode::None : prepared.Error();
            record.adoptable = record.world != nullptr && record.world->CanAdoptLevelNow();
            if (prepared) {
                record.prepared.Emplace(Move(prepared.Value()));
            }

            if (record.order != nullptr) {
                record.order->Add(record.id);
            }

            if (record.driver != nullptr) {
                auto attached = record.loader->SetStreamingDriver(record.driver);
                record.attached = attached ? ErrorCode::None : attached.Error();
            }

            if (record.finish != nullptr) {
                auto prioritized = record.loader->SetPriority(*record.finish, LoadPriority::High);
                record.prioritized = prioritized ? ErrorCode::None : prioritized.Error();
                auto finished = record.loader->FinishRequest(*record.finish);
                record.finished = finished ? ErrorCode::None : finished.Error();
            }
        });
    return made ? Move(made.Value()) : PreparedLevelCallback();
}

struct CellSceneOptions {
    CellCookOptions cook;
    // 거짓이면 Base가 매니페스트에 없다(셀 에셋 요청이 NotFound).
    bool withBase = true;
    // 참이면 Base가 다른 타입으로 바뀐 에셋(Night)을 Hard로 가리켜 로드가 TypeMismatch로 실패한다.
    bool brokenBase = false;
    bool workerValidation = false;
    // 참이면 둘째 셀에 Night를 쓰는 Actor를 하나 더 둔다. withNight가 거짓이면 Night는 매니페스트에
    // 없다.
    bool twoAssets = false;
    bool withNight = true;
    // 참이면 에셋 없는 셀의 Actor에 쿠킹 payload(CellPayload)를 싣는다.
    bool payload = false;
    uint32 streamedMaxInFlight = StreamedBulkMaxInFlight;
};

bool FrameFlag(void* context) noexcept {
    return *static_cast<const bool*>(context);
}

// 셀 셋이 있는 레벨을 쿠킹해 올린 AssetManager와, LevelLoader가 든 게임 World다.
struct CellLoadScene {
    CellLoadScene(const char* name, const CellSceneOptions& options) noexcept
        : source(name), cooked(source.env.allocator), rig(source.env), io(source.env.allocator),
          scheduler(source.env.allocator) {
        ready = source.ready && Cook(options) && Start(options);
    }

    ~CellLoadScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        StopScheduler();
    }

    bool Cook(const CellSceneOptions& options) noexcept {
        const auto assign = [&](ObjectHandle actor, uint64 asset) noexcept {
            return Done(source.world->With<SaveActor>(actor, [&](SaveActor& value) noexcept {
                return value.asset.TryAssign(FixedId(asset), "").IsOk();
            }));
        };
        if (!EnableStreaming(source)) {
            return false;
        }

        const ObjectHandle first = PointActor<SaveActor>(source, FirstPlace);
        const ObjectHandle bare = PointActor<SaveActor>(source, BarePlace);
        const ObjectHandle second = PointActor<SaveActor>(source, SecondPlace);
        if (bare.IsNull() || !assign(first, BaseId) || !assign(second, BaseId)) {
            return false;
        }

        if (options.twoAssets && !assign(PointActor<SaveActor>(source, SecondPlace), NightId)) {
            return false;
        }

        if (options.payload && !AddPayload(source, bare, CellPayload)) {
            return false;
        }

        const CellPayloadCooker cooker;
        LevelCookProcessor processor(source.env.allocator);
        CellCookOptions cook = options.cook;
        cook.processor = &processor;
        return processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker)
                   .IsOk() &&
               source.Save().IsOk() && CookMain(source, cooked, cook).IsOk();
    }

    bool Start(const CellSceneOptions& options) noexcept {
        asset_test::LoaderNode& node = rig.scene.Add(MainId);
        node.cookedPackage = cooked.sink.Bytes();
        node.cookedSidecar = cooked.sidecar.Bytes();
        if (options.withBase) {
            rig.scene.Add(BaseId).hookType = options.brokenBase;
        }

        if (options.brokenBase) {
            rig.scene.Add(NightId).staleType = true;
            rig.scene.Hard(BaseId, NightId);
        }

        if (options.twoAssets && options.withNight) {
            (void)rig.scene.Add(NightId);
        }

        if (!rig.Cook()) {
            return false;
        }

        for (usize index = 0; index < rig.scene.FileCount(); ++index) {
            if (!rig.scene.SidecarAt(index).IsEmpty() &&
                !io.Add(rig.scene.SidecarPathAt(index), rig.scene.SidecarAt(index).View())) {
                return false;
            }
        }

        rig.config.streamedIo = &io;
        rig.config.streamedMaxInFlight = options.streamedMaxInFlight;
        rig.config.loader.inFrame = &FrameFlag;
        rig.config.loader.inFrameContext = &inFrame;
        if (!rig.Start()) {
            return false;
        }

        if (options.workerValidation) {
            WorkerSchedulerConfig config;
            config.workerCount = 1;
            if (!scheduler.Start(config)) {
                return false;
            }

            schedulerStarted = true;
        }

        subsystems[0] = LevelLoader::Type();
        WorldDesc desc;
        desc.name = "LevelCellTarget";
        desc.context = {0x4c43454cull, 1};
        desc.timeStep = {TickSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        desc.gcScheduler = options.workerValidation ? &scheduler : nullptr;
        auto made = UniquePtr<World>::TryMake(source.env.allocator, source.env.allocator,
                                              source.env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        loader = world->GetSubsystem<LevelLoader>();
        return loader != nullptr && loader->BindManager(*rig.manager).IsOk();
    }

    void StopScheduler() noexcept {
        if (schedulerStarted) {
            CHECK(scheduler.Shutdown(WorkerShutdownMode::Cancel));
            schedulerStarted = false;
        }
    }

    SoftObjectRef<LevelAsset> Map() noexcept {
        SoftObjectRef<LevelAsset> map(source.env.allocator);
        (void)map.TryAssign(FixedId(MainId), "");
        return map;
    }

    // 칸 x의 셀 번호다(없으면 NoStreamingCell).
    int32 CellAt(int64 x) noexcept {
        int32 found = NoStreamingCell;
        auto lease = rig.manager->LoadBlocking(asset_test::RequestOf(MainId), "LevelCellLoadTests");
        if (!lease) {
            return found;
        }

        (void)rig.manager->With(lease.Value(), [&](ObjectHandle object) noexcept {
            const LevelAsset* level = Pointer<LevelAsset>(rig.manager->Registry(), object);
            for (usize index = 0; level != nullptr && index < level->streamingCells.Size();
                 ++index) {
                if (level->streamingCells[index].x == x) {
                    found = static_cast<int32>(index);
                }
            }
        });
        return found;
    }

    Result<LevelLoadTicket> Request(PrepareRecord& record, int64 x,
                                    LoadPriority priority = LoadPriority::Normal) noexcept {
        LevelLoadOptions options;
        options.streamingCell = CellAt(x);
        options.priority = priority;
        return loader->RequestPreparedLevel(Map(), options,
                                            RecordPrepared(source.env.allocator, record));
    }

    // 에셋을 상주시키고 로더 단계를 넘긴다.
    bool Run() noexcept {
        if (!rig.Settle()) {
            return false;
        }

        loader->Advance();
        return true;
    }

    // record가 결과를 받을 때까지 진행한다.
    bool RunUntil(const PrepareRecord& record) noexcept {
        for (uint32 round = 0; round < LoadRounds && record.calls == 0; ++round) {
            if (!Run()) {
                return false;
            }
        }

        return record.calls == 1;
    }

    uint32 Leases() noexcept {
        (void)rig.manager->Pump();
        AssetManagerSnapshot snapshot(source.env.allocator);
        return rig.manager->Describe(snapshot) ? snapshot.liveLeases : ~uint32{0};
    }

    usize LevelCount() noexcept {
        usize count = 0;
        world->ForEachLevel([&](ObjectHandle) noexcept { ++count; });
        return count;
    }

    // World에 남은 것이 없는지다(편입한 Level 수·lease 수·걸린 요청·만들기 허가).
    bool Clean(usize levels, uint32 leases) noexcept {
        return LevelCount() == levels && Leases() == leases && loader->Stats().live == 0 &&
               world->ExternalCreationPermits() == 0;
    }

    DescriptorScene source;
    CellCook cooked;
    asset_test::ManagerRig rig;
    asset_test::GateStreamedIo io;
    WorkerScheduler scheduler;
    bool schedulerStarted = false;
    // 참이면 엔진 프레임 안인 것처럼 LoadBlocking을 막는다.
    bool inFrame = false;
    WorldSubsystemType subsystems[1];
    UniquePtr<World> world;
    LevelLoader* loader = nullptr;
    bool ready = false;
};

usize ActorCount(World& world, ObjectHandle level) noexcept {
    auto count =
        world.With<Level>(level, [](Level& value) noexcept { return value.Actors().Size(); });
    return count ? count.Value() : 0;
}

} // namespace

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
// 결과로 InvalidArgument다. 셀을 주지 않고 주 Level도 아니면 스트리밍 레벨은 Unsupported다.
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
        ErrorCode error;
    } late[] = {{OutsideCell, ErrorCode::InvalidArgument},
                {NoStreamingCell, ErrorCode::Unsupported}};
    for (const auto& each : late) {
        LevelLoadOptions options;
        options.streamingCell = each.cell;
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
