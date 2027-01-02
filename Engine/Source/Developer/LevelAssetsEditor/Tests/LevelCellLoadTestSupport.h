#pragma once

#include "LevelCellCookTestSupport.h"
#include "LevelLightingTestSupport.h"
#include "LevelNavigationTestSupport.h"
#include "LevelStreamingTestSupport.h"
#include "LevelVolumeTestSupport.h"
#include "RecordingNavigation.h"

#include <AssetRuntime/Tests/GateStreamedIoTestSupport.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelLoader.h>
#include <LevelAssets/LevelStreamingDriver.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Task/WorkerScheduler.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>

// 셀 셋이 있는 맵을 쿠킹해 게임 World에서 읽는 시험 도구다(LevelCellLoadTests·
// LevelCellStreamingTests·LevelLightingLoadTests).
namespace rocks::level_cell_load_test {

using namespace level_cell_cook_test;
using world_fixture::CookedPayloadComponent;
using world_fixture::SaveActor;

// 셀 둘은 Base를 쓰고 하나는 에셋이 없다(셀 칸 x).
inline constexpr int64 FirstCellX = 0;
inline constexpr int64 BareCellX = 2;
inline constexpr int64 SecondCellX = 5;
// CellSceneOptions::mapSide의 셀들이 시작하는 칸이다(x와 y 모두).
inline constexpr int64 MapCellStart = 100;
inline constexpr Vec3d FirstPlace{100.0, 100.0, 0.0};
inline constexpr Vec3d BarePlace{2100.0, 100.0, 0.0};
inline constexpr Vec3d SecondPlace{5100.0, 100.0, 0.0};
inline constexpr Guid SomeInstance{0x43454c4c00000000ull, 1};
inline constexpr double TickSeconds = 1.0 / 60.0;
// 요청 하나가 끝날 때까지 돌리는 진행 횟수의 상한이다.
inline constexpr uint32 LoadRounds = 8;
inline constexpr int32 OutsideCell = 1000;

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

inline PreparedLevelCallback RecordPrepared(Allocator& allocator, PrepareRecord& record) noexcept {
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
    // 있으면 에셋 없는 셀의 Actor와, 늘 읽는 Actor 하나를 더해 그 Actor에 무엇을 둘지 정한다.
    bool (*decorate)(DescriptorScene& scene, ObjectHandle actor) noexcept = nullptr;
    // 있으면 레벨을 짓기 전에 부른다(prepareUser를 넘긴다).
    bool (*prepare)(DescriptorScene& scene, void* user) noexcept = nullptr;
    void* prepareUser = nullptr;
    uint32 streamedMaxInFlight = StreamedBulkMaxInFlight;
    // 0이 아니면 주 격자의 로드 범위(cm)다.
    int32 loadingRange = 0;
    // 참이면 World가 WorldStreamingSubsystem도 갖는다.
    bool streaming = false;
    // 참이면 에셋 없는 셀의 Actor가 맵 층 Night(꺼진 채 시작한다)에 든다.
    bool nightLayer = false;
    // 비지 않으면 레벨에 저장할 navigation 데이터다. 묶음 칸은 셀과 같고, World는
    // CellLoadScene::navigation을 갖는다.
    Span<const uint8> navigation;
    // 참이면 World가 기록용 대신 진짜 NavigationWorldSubsystem을 갖는다.
    bool realNavigation = false;
    // 있으면 셀 셋 대신 구운 레벨(LitLevel)을 짓고 그 텍스처를 모두 에셋으로 둔다.
    const level_lighting_test::LitLevelOptions* lighting = nullptr;
    // 있으면 구운 레벨의 볼륨을 이것으로 바꾼다(lighting과 함께만 쓴다).
    const level_volume_test::VolumeSource* volume = nullptr;
    // 0이 아니면 Actor 하나짜리 셀을 이만큼의 제곱 수로 더 둔다(MapCellStart 칸부터).
    uint32 mapSide = 0;
    // 0이 아니면 매니페스트에서 뺄 텍스처다.
    uint64 missingTexture = 0;
};

inline bool FrameFlag(void* context) noexcept {
    return *static_cast<const bool*>(context);
}

// 셀 셋이 있는 레벨을 쿠킹해 올린 AssetManager와, LevelLoader가 든 게임 World다.
struct CellLoadScene {
    CellLoadScene(const char* name, const CellSceneOptions& options) noexcept
        : source(name), lit(source), cooked(source.env.allocator), rig(source.env),
          io(source.env.allocator), scheduler(source.env.allocator) {
        ready = source.ready &&
                (options.prepare == nullptr || options.prepare(source, options.prepareUser)) &&
                Cook(options) && Start(options);
    }

    ~CellLoadScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        StopScheduler();
    }

    bool Cook(const CellSceneOptions& options) noexcept {
        if (options.lighting != nullptr) {
            const level_volume_test::VolumeSource* const volumes[] = {options.volume};
            return lit.Build(*options.lighting) &&
                   (options.volume == nullptr || level_volume_test::SetVolumes(lit, volumes)) &&
                   CookMain(source, cooked, options.cook).IsOk();
        }

        const auto assign = [&](ObjectHandle actor, uint64 asset) noexcept {
            return Done(source.world->With<SaveActor>(actor, [&](SaveActor& value) noexcept {
                return value.asset.TryAssign(FixedId(asset), "").IsOk();
            }));
        };
        if (!EnableStreaming(source)) {
            return false;
        }

        if (options.loadingRange != 0 &&
            !source.Settings([&](WorldStreamingSettings& value) noexcept {
                value.mainGrid.loadingRange = options.loadingRange;
            })) {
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

        for (uint32 index = 0; index < options.mapSide * options.mapSide; ++index) {
            const int64 x = MapCellStart + index % options.mapSide;
            const int64 y = MapCellStart + index / options.mapSide;
            const Vec3d place(static_cast<double>(x * CellSize) + FirstPlace.x,
                              static_cast<double>(y * CellSize) + FirstPlace.y, 0.0);
            if (PointActor<SaveActor>(source, place).IsNull()) {
                return false;
            }
        }

        if (options.payload && !AddPayload(source, bare, CellPayload)) {
            return false;
        }

        if (options.decorate != nullptr) {
            const ObjectHandle always = PointActor<SaveActor>(source, BarePlace);
            if (always.IsNull() ||
                !Done(source.world->With<Actor>(always,
                                                [](Actor& value) noexcept {
                                                    return value.SetSpatiallyLoaded(false).IsOk();
                                                })) ||
                !options.decorate(source, bare) || !options.decorate(source, always)) {
                return false;
            }
        }

        if (!options.navigation.IsEmpty() &&
            (!level_navigation_test::UseSmallChunks(source) ||
             !level_navigation_test::ExportBytes(sourceNavigation, options.navigation) ||
             !source.world->SetNavigationSystem(&sourceNavigation))) {
            return false;
        }

        const uint64 night[] = {NightId};
        if (options.nightLayer &&
            (!AddMapLayer(source, NightId, 0) || !SetLayers(source, bare, night))) {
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

        if (options.lighting != nullptr) {
            for (const uint64 texture : level_lighting_test::TextureIds) {
                if (texture != options.missingTexture) {
                    (void)rig.scene.Add(texture);
                }
            }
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

        usize subsystemCount = 0;
        subsystems[subsystemCount++] = LevelLoader::Type();
        if (options.streaming) {
            subsystems[subsystemCount++] = WorldStreamingSubsystem::Type();
        }

        if (options.realNavigation) {
            subsystems[subsystemCount++] = NavigationWorldSubsystem::Type();
        }

        if (!targetNames.Initialize()) {
            return false;
        }

        WorldDesc desc;
        desc.name = "LevelCellTarget";
        desc.context = {0x4c43454cull, 1};
        desc.timeStep = {TickSeconds, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, subsystemCount);
        desc.objects.names = &targetNames;
        desc.gcScheduler = options.workerValidation ? &scheduler : nullptr;
        auto made = UniquePtr<World>::TryMake(source.env.allocator, source.env.allocator,
                                              source.env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        if (!options.navigation.IsEmpty() && !options.realNavigation &&
            !world->SetNavigationSystem(&navigation)) {
            return false;
        }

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
                if (level->streamingCells.cells[index].x == x) {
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

    // World들보다 오래 산다.
    level_navigation_test::RecordingNavigation sourceNavigation;
    level_navigation_test::RecordingNavigation navigation;
    DescriptorScene source;
    level_lighting_test::LitLevel lit;
    CellCook cooked;
    asset_test::ManagerRig rig;
    asset_test::GateStreamedIo io;
    WorkerScheduler scheduler;
    bool schedulerStarted = false;
    // 참이면 엔진 프레임 안인 것처럼 LoadBlocking을 막는다.
    bool inFrame = false;
    WorldSubsystemType subsystems[3];
    // 읽는 World의 이름 pool이다(World보다 오래 산다).
    NamePool targetNames{source.env.allocator};
    UniquePtr<World> world;
    LevelLoader* loader = nullptr;
    bool ready = false;
};

inline usize ActorCount(World& world, ObjectHandle level) noexcept {
    auto count =
        world.With<Level>(level, [](Level& value) noexcept { return value.Actors().Size(); });
    return count ? count.Value() : 0;
}

} // namespace rocks::level_cell_load_test
