#include "LevelCellCookTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetRuntime/Tests/GateStreamedIoTestSupport.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <Engine/EngineBlockingSection.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <Gameplay/GameplayTypes.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelLoader.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// 실행 중 맵 이동 전체 경로 시험이다(Docs/Design/WorldStreaming 4.7.2절·5.5절 WS4): 프레임 안에서
// 부른 OpenWorld가 다음 프레임에 열리면서, prepare가 LevelLoader::PrepareLevelNow로 쿠킹 레벨
// 패키지를 AssetManager에서 동기로 읽는다. AssetManager의 프레임 판정은 엔진 것과 같다
// (EngineAssetsSubsystem — 프레임 안이고 동기 구간 밖).
namespace rocks::level_travel_load_tests_file {

using namespace level_cell_cook_test;

namespace {

// 저장한 맵의 Actor 수다(0번 WorldSettings 포함).
constexpr uint32 MapActors = 2;
constexpr Guid PlacedLevel{0x54524156454c0000ull, 1};

bool FrameRunning(void* context) noexcept {
    const Engine& engine = *static_cast<const Engine*>(context);
    return engine.IsInFrame() && !engine.IsBlockingAllowed();
}

// 쿠킹 맵 하나를 여는 prepare·populate와 관찰 값이다.
struct TravelMap {
    static Result<PreparedLevel> Prepare(World& world, void* context) noexcept {
        TravelMap& map = *static_cast<TravelMap*>(context);
        ++map.prepares;
        map.inFrame = map.engine->IsInFrame();
        LevelLoader* loader = world.GetSubsystem<LevelLoader>();
        if (loader == nullptr) {
            return Result<PreparedLevel>::Failure(ErrorCode::NotFound);
        }

        if (auto bound = loader->BindManager(*map.manager); !bound) {
            return Result<PreparedLevel>::Failure(bound.Error());
        }

        SoftObjectRef<LevelAsset> level(*map.allocator);
        if (auto assigned = level.TryAssign(map.asset, ""); !assigned) {
            return Result<PreparedLevel>::Failure(assigned.Error());
        }

        LevelLoadOptions options;
        options.main = true;
        auto prepared = loader->PrepareLevelNow(level, options);
        map.error = prepared ? ErrorCode::None : prepared.Error();
        return prepared;
    }

    static Result<void> Populate(World& world, PreparedLevel* prepared, void* context) noexcept {
        TravelMap& map = *static_cast<TravelMap*>(context);
        if (prepared == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        // 구간 밖이라 편입 때의 동기 로드는 다시 막힌다.
        map.loadWhileAdopting =
            map.manager->LoadBlocking(asset_test::RequestOf(MainId), "LevelTravelLoadTests")
                .Error();
        auto adopted = AdoptPreparedLevel(world, Move(*prepared));
        if (!adopted) {
            return Result<void>::Failure(adopted.Error());
        }

        map.actors = adopted.Value().actors;
        return Result<void>::Success();
    }

    MapDesc Desc() noexcept {
        MapDesc desc;
        desc.name = "Travel";
        desc.prepare = &Prepare;
        desc.prepareContext = this;
        desc.populate = &Populate;
        desc.populateContext = this;
        return desc;
    }

    Allocator* allocator = nullptr;
    Engine* engine = nullptr;
    AssetManager* manager = nullptr;
    AssetId asset{};
    uint32 prepares = 0;
    uint32 actors = 0;
    bool inFrame = false;
    ErrorCode error = ErrorCode::None;
    ErrorCode loadWhileAdopting = ErrorCode::None;
};

// 프레임 안(BeginFrame)에서 맵을 여는 게임 코드 자리다.
class TravelHooks final : public EngineLoopHooks {
public:
    void BeginFrame(Engine&) noexcept override {
        if (action != nullptr) {
            action(actionContext);
            action = nullptr;
        }

        if (map == nullptr) {
            return;
        }

        const MapDesc desc = map->Desc();
        map = nullptr;
        requested = client->WithInstance(
            [&desc](GameInstance& instance) noexcept { return instance.OpenWorld(desc); });
    }

    GameInstanceClient* client = nullptr;
    TravelMap* map = nullptr;
    Result<void> requested = Result<void>::Failure(ErrorCode::NotReady);
    // 다음 프레임에 한 번 부를 일이다.
    void (*action)(void* context) noexcept = nullptr;
    void* actionContext = nullptr;
};

// 프레임 안에서 레벨을 동기 구간으로 준비해 구간 밖에서 편입하고, 편입 알림 안에서 맵 열기와 동기
// 로드를 부른다(셀을 막고 기다린 뒤의 편입과 같은 자리다).
struct InFrameAdoption {
    static void Run(void* context) noexcept {
        InFrameAdoption& self = *static_cast<InFrameAdoption*>(context);
        World* world = nullptr;
        (void)self.client->WithInstance(
            [&world](GameInstance& instance) noexcept { world = instance.CurrentWorld(); });
        LevelLoader* loader = world != nullptr ? world->GetSubsystem<LevelLoader>() : nullptr;
        SoftObjectRef<LevelAsset> level(*self.map->allocator);
        if (loader == nullptr || !level.TryAssign(self.map->asset, "")) {
            return;
        }

        LevelLoadOptions options;
        options.levelInstanceGuid = PlacedLevel;
        self.outside = loader->PrepareLevelNow(level, options).Error();
        auto prepared = Result<PreparedLevel>::Failure(ErrorCode::NotReady);
        {
            EngineBlockingSection section(*self.map->engine, "LevelTravelLoadTests");
            self.opened = section.IsOpen();
            prepared = loader->PrepareLevelNow(level, options);
        }

        if (!prepared || !world->AddLevelListener(&OnLevel, &self)) {
            return;
        }

        self.adopted = AdoptPreparedLevel(*world, Move(prepared.Value())).IsOk();
        (void)world->RemoveLevelListener(&OnLevel, &self);
    }

    static void OnLevel(void* owner, World&, ObjectHandle, LevelChange change) noexcept {
        if (change != LevelChange::Adopted) {
            return;
        }

        InFrameAdoption& self = *static_cast<InFrameAdoption*>(owner);
        ++self.notices;
        self.load =
            self.map->manager->LoadBlocking(asset_test::RequestOf(MainId), "LevelTravelLoadTests")
                .Error();
        const MapDesc desc = self.map->Desc();
        const uint32 before = self.map->prepares;
        self.travel = self.client
                          ->WithInstance([&desc](GameInstance& instance) noexcept {
                              return instance.OpenWorld(desc);
                          })
                          .IsOk();
        self.deferred = self.map->prepares == before;
    }

    GameInstanceClient* client = nullptr;
    TravelMap* map = nullptr;
    // 구간 밖 동기 준비의 오류다.
    ErrorCode outside = ErrorCode::None;
    bool opened = false;
    bool adopted = false;
    uint32 notices = 0;
    // 편입 알림 안의 결과다.
    ErrorCode load = ErrorCode::None;
    bool travel = false;
    bool deferred = false;
};

} // namespace

// 프레임 안에서 연 레벨 패키지 맵이 열린다. 없는 맵이면 그 로드 오류로 열기가 실패하고, 그 뒤에도
// 다시 열 수 있다.
TEST(LevelTravel_InFrameOpenLoadsLevelPackage) {
    DescriptorScene source("level-travel");
    REQUIRE(source.ready);
    REQUIRE(!PointActor<Actor>(source, Vec3d(100.0, 100.0, 0.0)).IsNull());
    REQUIRE(source.Save());
    CellCook cooked(source.env.allocator);
    REQUIRE(CookMain(source, cooked, {}));

    SystemAllocator allocator;
    const WorldSubsystemType subsystems[] = {LevelLoader::Type()};
    GameInstanceConfig game;
    game.timeStep = {1.0 / 60.0, 0.25, 8};
    game.defaultMap.name = "Start";
    game.worldSubsystems = subsystems;
    GameInstanceClient client(allocator, game);
    TravelHooks hooks;
    hooks.client = &client;
    EngineConfig config;
    config.modules = &test::ProcessModules();
    config.fixedFrameDeltaSeconds = 1.0 / 60.0;
    config.client = &client;
    config.hooks = &hooks;
    asset_test::ManagerRig rig(source.env);
    asset_test::LoaderNode& node = rig.scene.Add(MainId);
    node.cookedPackage = cooked.sink.Bytes();
    node.cookedSidecar = cooked.sidecar.Bytes();
    REQUIRE(rig.Cook());
    asset_test::GateStreamedIo io(source.env.allocator);
    for (usize index = 0; index < rig.scene.FileCount(); ++index) {
        REQUIRE(rig.scene.SidecarAt(index).IsEmpty() ||
                io.Add(rig.scene.SidecarPathAt(index), rig.scene.SidecarAt(index).View()));
    }

    // 엔진 World가 쥔 lease가 먼저 놓이게 AssetManager보다 늦게 만든다.
    Engine engine(allocator);
    rig.config.streamedIo = &io;
    rig.config.loader.inFrame = &FrameRunning;
    rig.config.loader.inFrameContext = &engine;
    REQUIRE(rig.Start());
    REQUIRE(engine.Initialize(config));

    TravelMap map;
    map.allocator = &source.env.allocator;
    map.engine = &engine;
    map.manager = rig.manager.Get();
    const auto travel = [&](uint64 asset) noexcept {
        map.asset = FixedId(asset);
        hooks.map = &map;
        return engine.RunFrame().IsOk() && hooks.requested.IsOk();
    };
    REQUIRE(travel(MainId));
    CHECK(map.prepares == 1 && map.inFrame);
    CHECK(map.error == ErrorCode::None);
    CHECK(map.loadWhileAdopting == ErrorCode::WrongContext);
    CHECK(map.actors == MapActors);
    const auto mainAsset = [&]() noexcept {
        auto asset = client.WithInstance([](GameInstance& instance) noexcept {
            World* world = instance.CurrentWorld();
            auto found = world != nullptr ? world->GetLevelAsset(world->MainLevel())
                                          : Result<AssetId>::Failure(ErrorCode::NotFound);
            return found ? found.Value() : AssetId{};
        });
        return asset ? asset.Value() : AssetId{};
    };
    CHECK(mainAsset() == FixedId(MainId));

    (void)travel(MissingLayerId);
    CHECK(map.prepares == 2 && map.error == ErrorCode::NotFound);
    CHECK(mainAsset().IsNull());
    CHECK(!engine.IsBlockingAllowed());
    REQUIRE(travel(MainId));
    CHECK(map.prepares == 3 && map.error == ErrorCode::None && mainAsset() == FixedId(MainId));

    // 프레임 안 편입의 알림에서 연 맵은 편입을 끊지 않고 그 프레임의 열기 자리에서 열린다. 동기
    // 로드는 구간 밖이라 막힌다.
    InFrameAdoption adoption;
    adoption.client = &client;
    adoption.map = &map;
    hooks.action = &InFrameAdoption::Run;
    hooks.actionContext = &adoption;
    REQUIRE(engine.RunFrame());
    CHECK(adoption.outside == ErrorCode::WrongContext);
    CHECK(adoption.opened && adoption.adopted && adoption.notices == 1);
    CHECK(adoption.load == ErrorCode::WrongContext);
    CHECK(adoption.travel && adoption.deferred);
    CHECK(map.prepares == 4 && map.error == ErrorCode::None && mainAsset() == FixedId(MainId));
    CHECK(engine.Shutdown());
}

} // namespace rocks::level_travel_load_tests_file
